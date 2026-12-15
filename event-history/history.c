/* Event history in the QNX oil-pump simulator. No physical I/O. */
#ifndef _QNX_SOURCE
#define _QNX_SOURCE
#endif
#define main original_experiment
#include "../pump_demo.c"
#undef main
#include <inttypes.h>
#include <stdatomic.h>
#include <sys/mman.h>
#include "confirmation_window.h"

enum { CAPACITY=8, SMALL_CAPACITY=2, ROUNDS=20 };
enum Test { LIVE, PAUSE, RESTART, LATE, OVERFLOW, TEST_COUNT };
static const char *const tests[]={"live","paused","restarted","late_start","overflow"};
typedef struct {
    atomic_ullong slots[CAPACITY];
    atomic_uint head, finished;
} History;
_Static_assert(sizeof(unsigned long long)==8 && ATOMIC_LLONG_LOCK_FREE==2 &&
               sizeof(unsigned)==4 && ATOMIC_INT_LOCK_FREE==2,"lock-free atomics required");
typedef struct { uint32_t kind, first, last, sample; } Entry;
enum { EVENT=1, GAP=2 };

static uint32_t snapshot(int t,Control c,Input x) {
    return (uint32_t)t<<12 | (uint32_t)c.phase<<8 | (uint32_t)x.main_pressure<<6 |
           (uint32_t)x.header_pressure<<5 | (uint32_t)x.running_feedback<<4 |
           (uint32_t)x.rotor_turning<<3 | (uint32_t)x.lube_complete<<2 |
           (uint32_t)c.drive<<1 | (uint32_t)c.aux;
}
/* Exactly one publisher. Sequence numbers start at one for each 13-tick trial. */
static void remember(History *h,unsigned capacity,unsigned seq,uint32_t sample) {
    unsigned long long word=(unsigned long long)seq<<32 | sample;
    atomic_store_explicit(&h->slots[(seq-1)%capacity],word,memory_order_release);
    atomic_store_explicit(&h->head,seq,memory_order_release);
}
static void sleep_half_millisecond(void) {
    struct timespec ts={0,500000};
    while(nanosleep(&ts,&ts)<0) if(errno!=EINTR) fail("nanosleep");
}
/* Each trial has a private reader ledger. Complete rows are its resume cursor. */
static FILE *open_ledger(const char *name,unsigned *cursor) {
    FILE *f=fopen(name,"a+b");
    if(!f || fseek(f,0,SEEK_END)!=0) fail("open ledger");
    long end=ftell(f);
    if(end<0) fail("ledger length");
    long complete=end-end%(long)sizeof(Entry);
    if(end!=complete && ftruncate(fileno(f),complete)<0) fail("trim incomplete row");
    *cursor=0;
    if(complete) {
        Entry e;
        if(fseek(f,complete-(long)sizeof e,SEEK_SET)!=0 || fread(&e,sizeof e,1,f)!=1) fail("read cursor");
        if((e.kind!=EVENT && e.kind!=GAP) || !e.first || e.first>e.last) fail("invalid cursor");
        *cursor=e.last;
    }
    if(fseek(f,0,SEEK_END)!=0) fail("seek end");
    return f;
}
static void append(FILE *f,Entry e) {
    if(fwrite(&e,sizeof e,1,f)!=1 || fflush(f)!=0) fail("append ledger");
}
static int reader(History *h,unsigned capacity,const char *name,int ack) {
    alarm(15);
    if(mprotect(h,sizeof *h,PROT_READ)<0) fail("read-only history");
    unsigned cursor;
    FILE *log=open_ledger(name,&cursor);
    for(;;) {
        unsigned done=atomic_load_explicit(&h->finished,memory_order_acquire);
        unsigned head=atomic_load_explicit(&h->head,memory_order_acquire);
        if(cursor==head) {
            if(done) break;
            sleep_half_millisecond();
            continue;
        }
        unsigned next=cursor+1;
        unsigned oldest=head>capacity ? head-capacity+1 : 1;
        if(next<oldest) {
            append(log,(Entry){GAP,next,oldest-1,0});
            cursor=oldest-1;
            continue;
        }
        unsigned long long word=atomic_load_explicit(&h->slots[(next-1)%capacity],memory_order_acquire);
        if((unsigned)(word>>32)!=next) continue; /* overwrite raced this read */
        append(log,(Entry){EVENT,next,next,(uint32_t)word});
        cursor=next;
        if(ack>=0 && cursor==1) {
            if(write(ack,"1",1)!=1) fail("announce first complete row");
            close(ack); ack=-1;
        }
    }
    if(ack>=0) close(ack);
    return fclose(log)!=0;
}
static pid_t launch(History *h,unsigned cap,const char *name,int *ack) {
    int fds[2]={-1,-1};
    if(ack && pipe(fds)<0) fail("test synchronization pipe");
    pid_t p=fork();
    if(p<0) fail("launch private reader");
    if(!p) {
        if(ack) close(fds[0]);
        _exit(reader(h,cap,name,fds[1]));
    }
    if(ack) {close(fds[1]); *ack=fds[0];}
    return p;
}
static void complete_child(pid_t pid) {
    int status;
    wait_exact(pid,&status,0);
    if(!WIFEXITED(status) || WEXITSTATUS(status)!=0) fail("reader failed");
}
static void record_ledger(FILE *dest,FILE *details,const char *name,const char *label) {
    FILE *f=fopen(name,"rb");
    if(!f) fail("open finished ledger");
    Entry e;
    while(fread(&e,sizeof e,1,f)==1) {
        if(fprintf(dest,"%s,%s,%u,%u,%" PRIu32 "\n",label,e.kind==EVENT?"event":"gap",
                   e.first,e.last,e.sample & SNAPSHOT_MASK)<0) fail("write observed events");
        unsigned n=(e.sample>>COUNT_SHIFT)&7u;
        if(n>WINDOW_BITS) fail("invalid confirmation history length");
        if(e.kind==EVENT && n) {
            char pressure[WINDOW_BITS+1],running[WINDOW_BITS+1];
            sample_string((e.sample>>PRESSURE_SHIFT)&SIGNAL_MASK,n,pressure);
            sample_string((e.sample>>RUNNING_SHIFT)&SIGNAL_MASK,n,running);
            unsigned end=(e.sample & SNAPSHOT_MASK)>>12;
            if(fprintf(details,"%s,%u,%u,%u,%s,%s\n",label,e.first,end+1-n,end,pressure,running)<0)
                fail("write observed confirmation samples");
        }
    }
    if(ferror(f) || fclose(f)!=0) fail("read finished ledger");
}
typedef struct { uint32_t sample; unsigned seq; uint64_t record_ns; } Sample;
typedef Input (*InputSource)(enum Scenario,int,const Control *);
static void run_trial(FILE *raw,FILE *seen,FILE *runs,FILE *details,enum Scenario s,
                      const char *tag,InputSource source,enum Test test,int rep) {
    unsigned cap=test==OVERFLOW?SMALL_CAPACITY:CAPACITY;
    History *h=mmap(NULL,sizeof *h,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANON,-1,0);
    if(h==MAP_FAILED) fail("mmap");
    atomic_init(&h->head,0); atomic_init(&h->finished,0);
    for(unsigned i=0;i<CAPACITY;i++) atomic_init(&h->slots[i],0);
    char name[80],label[80];
    snprintf(name,sizeof name,"reader-%s-%d-%d.bin",tag,test,rep);
    snprintf(label,sizeof label,"%s,%s,%d",tag,tests[test],rep);
    int ack=-1,stopped=0,killed=0;
    pid_t pid=-1,first_pid=-1;
    if(test!=LATE) pid=first_pid=launch(h,cap,name,&ack);
    Control c={.phase=MAIN,.start_tick=-1,.stop_tick=-1,.drive=1};
    ConfirmationWindow window={0};
    unsigned seq=0;
    Sample rows[TICKS];
    for(int t=0;t<TICKS;t++) {
        if(t==1 && ack>=0) {
            char first;
            if(read(ack,&first,1)!=1 || first!='1') fail("first row check");
            close(ack); ack=-1;
            int status;
            if(test==PAUSE || test==OVERFLOW) {
                if(kill(pid,SIGSTOP)<0) fail("pause private reader");
                wait_exact(pid,&status,WUNTRACED);
                if(!WIFSTOPPED(status) || WSTOPSIG(status)!=SIGSTOP) fail("verify pause");
                stopped=1;
            } else if(test==RESTART) {
                if(kill(pid,SIGKILL)<0) fail("terminate private reader");
                wait_exact(pid,&status,0);
                if(!WIFSIGNALED(status) || WTERMSIG(status)!=SIGKILL) fail("verify termination");
                killed=1; pid=-1;
            }
        }
        Control prior=c;
        Input x=source(s,t,&prior);
        protect(&c,x,t);
        uint32_t detail=capture_confirmation(&window,prior.phase,c.phase,x);
        rows[t].sample=snapshot(t,c,x);
        rows[t].seq=0;
        rows[t].record_ns=0;
        if(!t || c.phase!=prior.phase || c.aux!=prior.aux || c.drive!=prior.drive) {
            uint64_t start=now_ns();
            rows[t].seq=++seq;
            remember(h,cap,seq,rows[t].sample | detail);
            rows[t].record_ns=now_ns()-start;
        }
        sleep_half_millisecond(); /* test pacing, no equipment timing requirement */
    }
    atomic_store_explicit(&h->finished,1,memory_order_release);
    if(pid<0) pid=launch(h,cap,name,NULL);
    if(stopped && kill(pid,SIGCONT)<0) fail("resume private reader");
    complete_child(pid);
    if(fprintf(runs,"%s,%u,%u,%d,%d,%ld,%ld\n",label,cap,seq,stopped,killed,(long)first_pid,(long)pid)<0) fail("runs");
    for(int t=0;t<TICKS;t++)
        if(fprintf(raw,"%s,%d,%" PRIu32 ",%u,%" PRIu64 "\n",label,t,rows[t].sample,rows[t].seq,rows[t].record_ns)<0) fail("trace");
    record_ledger(seen,details,name,label);
    if(munmap(h,sizeof *h)<0) fail("munmap");
}
static FILE *csv(const char *name,const char *header) {
    FILE *f=fopen(name,"w");
    if(!f || fprintf(f,"%s\n",header)<0) fail(name);
    return f;
}
static Input with_one_pressure_pulse(enum Scenario s,int t,const Control *previous) {
    Input x=plant(s,t,previous);
    if(t==4) x.header_pressure=1;
    return x;
}
int main(int argc,char **argv) {
    int paired=argc==2 && strcmp(argv[1],"--pulse-pair")==0;
    if(argc!=1 && !paired) { fputs("usage: history [--pulse-pair]\n",stderr); return 2; }
    alarm(180);
    FILE *raw=csv("controller.csv","scenario,mode,repeat,tick,sample,event_seq,record_ns");
    FILE *seen=csv("reader.csv","scenario,mode,repeat,kind,first,last,sample");
    FILE *runs=csv("runs.csv","scenario,mode,repeat,capacity,events,stopped,killed,first_pid,final_pid");
    FILE *details=csv("confirmation.csv","scenario,mode,repeat,event,from_tick,to_tick,pressure,running");
    if(paired) {
        run_trial(raw,seen,runs,details,NO_PRESSURE,"no_pulse",plant,RESTART,1);
        run_trial(raw,seen,runs,details,NO_PRESSURE,"one_pulse",with_one_pressure_pulse,RESTART,1);
    } else for(int rep=1;rep<=ROUNDS;rep++)
        for(int s=0;s<SCENARIOS;s++)
            for(int m=0;m<TEST_COUNT;m++) run_trial(raw,seen,runs,details,(enum Scenario)s,scenarios[s],plant,(enum Test)((m+rep)%TEST_COUNT),rep);
    if(fclose(raw)!=0 || fclose(seen)!=0 || fclose(runs)!=0 || fclose(details)!=0) fail("flush results");
    printf("completed %d trials, %d control samples\n",paired?2:ROUNDS*SCENARIOS*TEST_COUNT,(paired?2:ROUNDS*SCENARIOS*TEST_COUNT)*TICKS);
    return 0;
}