#pragma once
#include <stdint.h>
#include <stdbool.h>
enum { DARK=0, RED=0xff0000, BLUE=0x0000ff, GREEN=0x00ff00, WHITE=0xffffff,
       CYAN=0x00ffff, PURPLE=0xc000ff, YELLOW=0xffff00, ORANGE=0xff5000 };
typedef struct {
    int64_t boot,alert,pulse;
    unsigned color;
    int grade;
    bool sim;
} lights_t;
static inline bool mono_light(int64_t elapsed,bool fault,bool online,bool joining,unsigned subs){
    if(fault) return elapsed%160<80;
    if(elapsed<2000) return true;
    int64_t t=elapsed-2000;
    if(!online) return joining ? t%333>=167 : t%2000>=1760;
    int phase=t%3000;
    if(subs && phase<200) return false;
    if(subs==3 && phase>=400 && phase<600) return false;
    return true;
}
static inline void feedback(lights_t *l,int64_t now,unsigned op,int value,unsigned old_mode,int old_target){
    if(op==5){
        if(old_mode==5 && value==old_target) return;
        l->sim=false;l->color=WHITE;
    }else if(op==17){
        int delta=value-l->grade;
        if(l->sim && delta<50 && delta>-50) return;
        l->grade=value;l->sim=true;l->color=CYAN;
    }else return;
    l->pulse=now+150;
}
static inline unsigned render(const lights_t *l,int64_t now,bool online,bool joining,
                            bool retry,unsigned subs,bool moving,bool stale,unsigned brightness){
    unsigned c;
    unsigned t=(unsigned)(now-l->boot);
    if(now<l->alert) c=((1000-(l->alert-now))%333<166)?RED:DARK;
    else if(t<1000) c=WHITE;
    else if(!online){
        unsigned period=retry||!joining?2000:333;
        c=(t-1000)%period<period/2?(retry?ORANGE:BLUE):DARK;
    }else if(stale) c=t%333<166?RED:DARK;
    else if(now<l->pulse) c=l->color;
    else if(subs==0) c=BLUE;
    else if(subs==1) c=PURPLE;
    else if(subs==2) c=YELLOW;
    else {
        c=GREEN;
        if(moving && brightness){
            // 2.4 s cycle. Quadratic ramp with short holds at both ends.
            unsigned x=t%2400;
            if(x>1200) x=2400-x;
            x=x<100?0:(x>1100?1000:x-100);
            brightness=1+((brightness-1)*x*x+500000)/1000000;
        }
    }
    return (((c>>16)*brightness/255)<<16)|((((c>>8)&255)*brightness/255)<<8)|((c&255)*brightness/255);
}
