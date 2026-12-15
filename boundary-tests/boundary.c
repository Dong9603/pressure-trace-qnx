/* Exhaustive sampled-input checks for the unchanged fictional controller. */
#define main original_experiment
#include "../pump_demo.c"
#undef main
#include "../event-history/confirmation_window.h"
enum { LENGTH=6, PATTERNS=1<<LENGTH };
static int bit(unsigned pattern,unsigned i) { return (int)((pattern>>i)&1u); }
static void trace(FILE *f,int release_test,unsigned a,unsigned b) {
    Control c={.phase=MAIN,.start_tick=-1,.stop_tick=-1,.drive=1};
    ConfirmationWindow window={0};
    Input x={.rotor_turning=1};
    protect(&c,x,0);  /* Low primary pressure requests standby. */
    if(c.phase!=VERIFY || !c.aux) fail("initial standby request");
    if(release_test) {
        for(int t=1;t<=GRACE_TICKS;t++) protect(&c,x,t);
        if(c.phase!=COAST || c.drive || !c.aux) fail("initial coast");
    }
    char states[LENGTH+1]={0}, drive[LENGTH+1]={0}, aux[LENGTH+1]={0};
    char pressure[WINDOW_BITS+1]="", running[WINDOW_BITS+1]="";
    for(unsigned i=0;i<LENGTH;i++) {
        int tick=1+(int)i+(release_test?GRACE_TICKS:0);
        if(release_test) {
            x.rotor_turning=bit(a,i);
            x.lube_complete=bit(b,i);
        } else {
            x.header_pressure=bit(a,i);
            x.running_feedback=bit(b,i);
        }
        enum Phase before=c.phase;
        protect(&c,x,tick);
        uint32_t detail=capture_confirmation(&window,before,c.phase,x);
        if(detail) {
            unsigned n=(detail>>COUNT_SHIFT)&7u;
            if(n==0 || n>WINDOW_BITS) fail("confirmation count");
            sample_string(detail>>PRESSURE_SHIFT,n,pressure);
            sample_string(detail>>RUNNING_SHIFT,n,running);
        }
        states[i]=(char)('0'+c.phase);
        drive[i]=(char)('0'+c.drive);
        aux[i]=(char)('0'+c.aux);
    }
    if(fprintf(f,"%s,%u,%u,%s,%s,%s,%s,%s\n",release_test?"coast":"standby",
               a,b,states,drive,aux,pressure,running)<0) fail("sweep trace");
}
int main(void) {
    FILE *f=fopen("sweep.csv","w");
    if(!f) fail("sweep.csv");
    if(fputs("suite,pattern_a,pattern_b,states,drive,aux,verify_pressure,verify_running\n",f)<0) fail("header");
    for(int suite=0;suite<2;suite++)
        for(unsigned a=0;a<PATTERNS;a++)
            for(unsigned b=0;b<PATTERNS;b++) trace(f,suite,a,b);
    if(fclose(f)!=0) fail("sweep flush");
    printf("completed %d distinct suite/input combinations, %d observed sample steps\n",
           2*PATTERNS*PATTERNS,2*PATTERNS*PATTERNS*LENGTH);
    return 0;
}
