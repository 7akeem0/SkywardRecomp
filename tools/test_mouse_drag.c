#include <assert.h>
#include <stdio.h>
#include "hle/mouse_sword.h"
static MouseCfg cfg(void){ return (MouseCfg){.camera=true,.combat=true,.sens=1,.deadzone_px=8,.diag_snap=MS_DEFAULT_DIAG_SNAP,.rmb_bash=false}; }
static MouseOut st(MouseSword*m,bool lmb,uint64_t t){ return mouse_sword_step(m,(MouseBtns){.lmb=lmb},cfg(),t); }
// returns the stick the flick produces after release
static MouseOut drag(MouseSword*m,float dx,float dy,uint64_t t0, uint64_t *end){
    MouseOut o=st(m,true,t0); assert(o.no_look && o.no_cam && !o.rx && !o.ry);
    mouse_sword_motion(m,dx,dy,t0+5);
    o=st(m,true,t0+20); assert(o.no_look && !o.rx && !o.ry);   // held: stick at rest, no look
    o=st(m,false,t0+40); assert(o.no_look && !o.rx);           // release: rest period
    o=st(m,false,t0+40+MS_NEUTRAL_MS); *end=t0+40+MS_NEUTRAL_MS; return o;
}
int main(void){
    struct {float dx,dy; int rx,ry;} cases[]={
        {0,-100,0,MS_STICK},{0,100,0,-MS_STICK},{100,0,MS_STICK,0},{-100,0,-MS_STICK,0},
        {100,-100,MS_DIAG,MS_DIAG},{-100,100,-MS_DIAG,-MS_DIAG},{100,100,MS_DIAG,-MS_DIAG},{-100,-100,-MS_DIAG,MS_DIAG},
        {100,-30,MS_STICK,0},{100,-50,MS_DIAG,MS_DIAG}, {5,-300,0,MS_STICK}};
    for(unsigned i=0;i<sizeof cases/sizeof*cases;i++){
        MouseSword m; mouse_sword_reset(&m); uint64_t e;
        MouseOut o=drag(&m,cases[i].dx,cases[i].dy,1000,&e);
        assert(o.rx==cases[i].rx && o.ry==cases[i].ry && o.no_cam && o.no_look);
        o=st(&m,false,e+MS_FLICK_MS+1); assert(!o.rx && !o.ry);
    }
    { // length and speed do not matter: 20 px in 1 ms vs 400 px over 2 s
        MouseSword m; mouse_sword_reset(&m); uint64_t e; MouseOut o;
        o=st(&m,true,0); for(int i=0;i<40;i++) mouse_sword_motion(&m,10,0,10+i*50);
        o=st(&m,false,2100); o=st(&m,false,2100+MS_NEUTRAL_MS); assert(o.rx==MS_STICK);
        mouse_sword_reset(&m); o=drag(&m,20,0,0,&e); assert(o.rx==MS_STICK);
    }
    { // click inside the deadzone = thrust
        MouseSword m; mouse_sword_reset(&m); MouseOut o;
        st(&m,true,0); mouse_sword_motion(&m,3,-3,2); st(&m,true,10);
        o=st(&m,false,20); assert(o.rstick_click && !o.rx && !o.ry);
        o=st(&m,false,20+MS_THRUST_MS+1); assert(!o.rstick_click);
    }
    { // press+release latched inside one poll still thrusts (press seen, release next poll)
        MouseSword m; mouse_sword_reset(&m); st(&m,true,0); MouseOut o=st(&m,false,16); assert(o.rstick_click);
    }
    { // no look while held; raw motion discarded; look resumes after the flick/thrust
        MouseSword m; mouse_sword_reset(&m); mouse_sword_motion(&m,50,0,0);
        MouseOut o=st(&m,false,5); assert(!o.no_look && m.raw_dx==50); m.raw_dx=m.raw_dy=0;
        st(&m,true,10); mouse_sword_motion(&m,30,0,12); o=st(&m,true,16); assert(o.no_look && m.raw_dx==0);
        o=st(&m,false,30); assert(o.no_look);
        uint64_t t=30+MS_NEUTRAL_MS+MS_FLICK_MS+5; o=st(&m,false,t); assert(!o.no_look);
        mouse_sword_motion(&m,7,0,t+1); assert(m.raw_dx==7);
    }
    { // combat off: no gesture, look is free, and a drag cut short by toggling does nothing
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); c.combat=false;
        MouseOut o=mouse_sword_step(&m,(MouseBtns){.lmb=true},c,0); assert(!o.no_look);
        mouse_sword_reset(&m); st(&m,true,0); mouse_sword_motion(&m,100,0,5); st(&m,true,10);
        c.combat=false; mouse_sword_step(&m,(MouseBtns){.lmb=true},c,20); o=st(&m,false,30);
        assert(!o.rstick_click && !o.no_cam);  // nothing fired (rx is the old stick camera, which still sees the motion)
    }
    { // aim: LMB is use item, no slash or thrust on release
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); MouseOut o;
        mouse_sword_step(&m,(MouseBtns){.aim=true,.lmb=true},c,0);
        mouse_sword_step(&m,(MouseBtns){.aim=true},c,10); o=mouse_sword_step(&m,(MouseBtns){0},c,20);
        assert(!o.rstick_click && !o.rx);
    }
    { // second drag released during the first flick is buffered, then fires
        MouseSword m; mouse_sword_reset(&m); uint64_t e; drag(&m,100,0,0,&e);
        st(&m,true,e+10); mouse_sword_motion(&m,0,-100,e+12); st(&m,true,e+20); MouseOut o=st(&m,false,e+30); assert(!o.rx||o.rx==MS_STICK);
        uint64_t t=e+MS_FLICK_MS; for(;t<e+400;t+=5){ o=st(&m,false,t); if(o.ry==MS_STICK){ goto ok; } }
        assert(!"buffered slash never fired"); ok:;
    }
    puts("drag tests ok"); return 0;
}
