/* Fictional, discrete-time lubrication simulator. No device drivers or actuator interface. */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum Scenario { NORMAL, RECOVER, NO_PRESSURE, NO_FEEDBACK, RELAPSE, SCENARIOS };
enum Mode { ABSENT, READING, FROZEN, TERMINATED, MODES };
enum Phase { MAIN, VERIFY, BACKUP, COAST, POST_LUBE, HELD };
enum Delivery { NO_READER_CONFIGURED, SENT, QUEUE_FULL, READER_GONE };
enum { TICKS=13, REPEATS=5, GRACE_TICKS=4, GOOD_TICKS=2 };
static const char *const scenarios[]={"normal","recover","no_pressure","no_feedback","relapse"};
static const char *const modes[]={"absent","reading","frozen","terminated"};
static const char *const phases[]={"main","verify","backup","coast","post_lube","held"};
static const char *const deliveries[]={"absent","sent","full","gone"};

typedef struct { int main_pressure, header_pressure, running_feedback, rotor_turning, lube_complete; } Input;
typedef struct { enum Phase phase; int start_tick, streak, stop_tick, aux, drive; } Control;
typedef struct { int tick, phase, header, running, aux, drive; } Frame;
typedef struct { int fd; pid_t pid; int filled, stopped, killed; } Observer;
typedef struct { Input in; Control out; enum Delivery delivery; uint64_t decision_ns, publish_ns; } Record;

static void fail(const char *what) { perror(what); exit(1); }
static uint64_t now_ns(void) {
    struct timespec t;
    if(clock_gettime(CLOCK_MONOTONIC,&t)<0) fail("clock_gettime");
    return (uint64_t)t.tv_sec*1000000000ULL+(uint64_t)t.tv_nsec;
}

static Input plant(enum Scenario s,int t,const Control *last) {
    int failed=s!=NORMAL && t>=2;
    Input x={.main_pressure=!failed,.header_pressure=!failed,.rotor_turning=1};
    if(last->aux && t>=3 && s!=NO_FEEDBACK) x.running_feedback=1;
    if(failed) {
        if(s==NO_PRESSURE) x.header_pressure=t>=9;
        else x.header_pressure=t>=4 && !(s==RELAPSE && (t==7 || t==8));
    }
    if(last->stop_tick>=0) {
        int elapsed=t-last->stop_tick;
        x.rotor_turning=elapsed<2;
        x.lube_complete=elapsed>=4;
    }
    return x;
}

/* All state transitions depend exclusively on the plant sample and local state. */
static void protect(Control *c, Input x,int t) {
    switch(c->phase) {
        case MAIN:
            if(!x.main_pressure) { c->phase=VERIFY; c->start_tick=t; c->aux=1; }
            break;
        case VERIFY:
            c->streak=(x.header_pressure && x.running_feedback)?c->streak+1:0;
            if(c->streak>=GOOD_TICKS) c->phase=BACKUP;
            else if(t-c->start_tick>=GRACE_TICKS) c->phase=COAST;
            break;
        case BACKUP:
            if(!x.header_pressure || !x.running_feedback) c->phase=COAST;
            break;
        case COAST:
            if(!x.rotor_turning) c->phase=POST_LUBE;
            break;
        case POST_LUBE:
            if(!x.rotor_turning && x.lube_complete) { c->phase=HELD; c->aux=0; }
            break;
        case HELD:
            break; /* No automatic re-start in this demo. */
    }
    if(c->phase==COAST && c->stop_tick<0) { c->stop_tick=t; c->drive=0; }
}

/* This read-only rule-based stand-in provides an observation in one direction. */
static const char *explain(Frame f) {
    switch(f.phase) {
        case VERIFY:
            if(!f.running) return "Check standby running feedback; start has been requested.";
            if(!f.header) return "Standby reports running; header pressure is still low. Check supply path.";
            return "Pressure and running feedback present; awaiting confirmation.";
        case BACKUP: return "Header pressure confirmed; inspect primary supply.";
        case COAST: return "Drive command removed; lubrication is still requested.";
        case POST_LUBE: return "Rotor stopped; lubrication is still requested.";
        case HELD: return "Restart remains inhibited.";
        default: return "Primary operation.";
    }
}
static int observe(int fd,enum Scenario s,enum Mode m,int rep) {
    FILE *log=fopen("advice.csv","a");
    if(!log) return 1;
    Frame f;
    size_t used=0;
    for(;;) {
        ssize_t n=read(fd,(char *)&f+used,sizeof f-used);
        if(n<0 && errno==EINTR) continue;
        if(n<0) return 2;
        if(n==0) break;
        used+=(size_t)n;
        if(used==sizeof f) {
            if(f.tick>=0 && fprintf(log,"%s,%s,%d,%d,%s\n",scenarios[s],modes[m],rep,f.tick,explain(f))<0) return 3;
            used=0;
        }
    }
    return used==0 && fclose(log)==0 ? 0 : 4;
}
static void wait_exact(pid_t pid,int *status,int options) {
    pid_t ret;
    do {ret=waitpid(pid,status,options);} while(ret<0 && errno==EINTR);
    if(ret!=pid) fail("waitpid");
}
static Observer start_observer(enum Scenario s,enum Mode m,int rep) {
    Observer o={.fd=-1,.pid=-1};
    if(m==ABSENT) return o;
    int fds[2];
    if(pipe(fds)<0) fail("pipe");
    int flags=fcntl(fds[1],F_GETFL);
    if(flags<0 || fcntl(fds[1],F_SETFL,flags|O_NONBLOCK)<0) fail("nonblocking pipe");
    o.pid=fork();
    if(o.pid<0) fail("fork");
    if(o.pid==0) {
        close(fds[1]); _exit(observe(fds[0],s,m,rep));
    }
    close(fds[0]); o.fd=fds[1];
    return o;
}
static enum Delivery publish(int fd,const Frame *f) {
    if(fd<0) return NO_READER_CONFIGURED;
    ssize_t n=write(fd,f,sizeof *f);
    if(n==(ssize_t)sizeof *f) return SENT;
    if(n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) return QUEUE_FULL;
    if(n<0 && errno==EPIPE) return READER_GONE;
    fail("telemetry write");
    return READER_GONE;
}
static void kill_observer(Observer *o) {
    int status;
    if(o->pid<=0 || kill(o->pid,SIGKILL)<0) fail("kill private child");
    wait_exact(o->pid,&status,0);
    if(!WIFSIGNALED(status) || WTERMSIG(status)!=SIGKILL) fail("child termination");
    o->killed=1; o->pid=-1;
}
static void inject(Observer *o,enum Mode m) {
    if(m==TERMINATED) {kill_observer(o);return;}
    if(m!=FROZEN) return;
    int status;
    if(o->pid<=0 || kill(o->pid,SIGSTOP)<0) fail("stop private child");
    wait_exact(o->pid,&status,WUNTRACED);
    if(!WIFSTOPPED(status) || WSTOPSIG(status)!=SIGSTOP) fail("child stop");
    o->stopped=1;
    Frame padding={.tick=-1};
    enum Delivery d;
    while((d=publish(o->fd,&padding))==SENT) o->filled++;
    if(d!=QUEUE_FULL) fail("fill telemetry pipe");
}
static void finish(Observer *o,enum Mode m) {
    if(o->fd>=0) close(o->fd);
    if(m==FROZEN) kill_observer(o);
    if(m==READING) {
        int status; wait_exact(o->pid,&status,0);
        if(!WIFEXITED(status) || WEXITSTATUS(status)!=0) fail("reader completion");
    }
}
static void trial(FILE *trace,FILE *runs,enum Scenario s,enum Mode m,int rep) {
    Observer o=start_observer(s,m,rep);
    Control c={.phase=MAIN,.start_tick=-1,.stop_tick=-1,.drive=1};
    Record rows[TICKS];
    for(int t=0;t<TICKS;t++) {
        if(t==1) inject(&o,m); /* Test harness only, before the fault sample at t=2. */
        Record *r=&rows[t];
        r->in=plant(s,t,&c);
        uint64_t t0=now_ns();
        protect(&c,r->in,t);
        r->out=c;
        uint64_t t1=now_ns();
        Frame f={t,c.phase,r->in.header_pressure,r->in.running_feedback,c.aux,c.drive};
        r->delivery=publish(o.fd,&f);
        uint64_t t2=now_ns();
        r->decision_ns=t1-t0; r->publish_ns=t2-t1;
        struct timespec pacing={0,1000000L};
        while(nanosleep(&pacing,&pacing)<0) if(errno!=EINTR) fail("nanosleep");
    }
    finish(&o,m);
    for(int t=0;t<TICKS;t++) {
        Record r=rows[t];
        fprintf(trace,"%s,%s,%d,%d,%d,%d,%d,%d,%d,%s,%d,%d,%s,%llu,%llu\n",
                scenarios[s],modes[m],rep,t,r.in.main_pressure,r.in.header_pressure,r.in.running_feedback,
                r.in.rotor_turning,r.in.lube_complete,phases[r.out.phase],r.out.drive,r.out.aux,
                deliveries[r.delivery],(unsigned long long)r.decision_ns,(unsigned long long)r.publish_ns);
    }
    fprintf(runs,"%s,%s,%d,%d,%d,%d\n",scenarios[s],modes[m],rep,o.stopped,o.killed,o.filled);
}
int main(void) {
    if(signal(SIGPIPE,SIG_IGN)==SIG_ERR) fail("ignore SIGPIPE");
    alarm(90);
    FILE *trace=fopen("trace.csv","w"),*runs=fopen("runs.csv","w"),*a=fopen("advice.csv","w");
    if(!trace || !runs || !a) fail("logs");
    fputs("scenario,mode,repeat,tick,main_ok,header_ok,aux_running,rotor_turning,lube_complete,state,drive_cmd,aux_cmd,delivery,decision_ns,publish_ns\n",trace);
    fputs("scenario,mode,repeat,stopped,killed,prefill_frames\n",runs);
    fputs("scenario,mode,repeat,tick,message\n",a);
    if(fclose(a)!=0) fail("advice header");
    for(int rep=1;rep<=REPEATS;rep++)
        for(int s=0;s<SCENARIOS;s++)
            for(int m=0;m<MODES;m++) trial(trace,runs,(enum Scenario)s,(enum Mode)m,rep);
    if(fclose(trace)!=0 || fclose(runs)!=0) fail("flush logs");
    printf("completed %d trials, %d observations\n",REPEATS*SCENARIOS*MODES,REPEATS*SCENARIOS*MODES*TICKS);
    return 0;
}
