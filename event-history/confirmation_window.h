#ifndef PUMP_CONFIRMATION_WINDOW_H
#define PUMP_CONFIRMATION_WINDOW_H

/* In this simulator snapshot bits 0..11 carry state and signals. Bits
   12..20 retain the sample index. The remaining 11 bits fit the history
   of the controller's four-sample standby confirmation window. */
#include <stdint.h>
enum { WINDOW_BITS=4, SNAPSHOT_BITS=21, COUNT_SHIFT=21, PRESSURE_SHIFT=24,
       RUNNING_SHIFT=28, SIGNAL_MASK=15 };
#define SNAPSHOT_MASK ((UINT32_C(1)<<SNAPSHOT_BITS)-1)
_Static_assert((int)GRACE_TICKS==(int)WINDOW_BITS && TICKS<=512,
               "revise wire format if simulation window or horizon grows");
typedef struct { unsigned count, pressure, running; } ConfirmationWindow;

/* Runs after protect(). Its inputs are copies. No actuator or reader handle. */
static uint32_t capture_confirmation(ConfirmationWindow *w,enum Phase before,enum Phase after,Input x) {
    if(before!=VERIFY) {
        if(after==VERIFY) *w=(ConfirmationWindow){0};
        return 0;
    }
    w->pressure=((w->pressure<<1) | (unsigned)!!x.header_pressure) & SIGNAL_MASK;
    w->running=((w->running<<1) | (unsigned)!!x.running_feedback) & SIGNAL_MASK;
    ++w->count;
    if(after==VERIFY) return 0;
    return (uint32_t)w->count<<COUNT_SHIFT | (uint32_t)w->pressure<<PRESSURE_SHIFT |
           (uint32_t)w->running<<RUNNING_SHIFT;
}
static void sample_string(uint32_t bits,unsigned n,char out[WINDOW_BITS+1]) {
    for(unsigned j=0;j<n;j++) out[j]=(bits & (1u<<(n-1-j)))?'1':'0';
    out[n]='\0';
}
#endif
