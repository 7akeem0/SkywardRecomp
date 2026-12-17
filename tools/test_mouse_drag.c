#include <assert.h>
#include <stdio.h>
#include "hle/mouse_sword.h"
static MouseCfg cfg(void){ return (MouseCfg){.camera=true,.combat=true,.sens=1,.deadzone_px=8,.diag_snap=MS_DEFAULT_DIAG_SNAP,.rmb_bash=false,.rmb_r=true}; }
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
        uint64_t t=30+MS_NEUTRAL_MS+MS_FLICK_MS+5; o=st(&m,false,t); assert(o.no_look);  // swing resolving
        t+=MS_SWING_LOCKOUT_MS; o=st(&m,false,t); assert(!o.no_look);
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
    { // a second slash released during the first flick waits for it: not before it ends, but within the buffer window
        MouseSword m; mouse_sword_reset(&m); uint64_t e; drag(&m,100,0,0,&e);                // first: a flick to the right
        const uint64_t fe = m.flick_until;
        st(&m,true,e+10); mouse_sword_motion(&m,0,-100,e+12); st(&m,true,e+20);
        MouseOut o = st(&m,false,e+30);                                                       // released mid-flick: up
        assert(e + 30 < fe && o.rx == MS_STICK && !o.ry);                                     // the first is still going
        int fired = 0; uint64_t first_ry = 0;
        for (uint64_t t = e + 31; t < e + 600; t += 2) {
            o = st(&m,false,t);
            if (t < fe) assert(o.ry != MS_STICK);                                             // never early
            if (o.ry == MS_STICK && !fired) { fired = 1; first_ry = t; }
        }
        assert(fired && first_ry >= fe && first_ry <= fe + MS_NEUTRAL_MS + 6);                // right after, via the rest
    }
    { // targeting (RMB held): ZL stays, the shield stays down until the swing has resolved, then returns
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); MouseOut o;
        MouseBtns hold={.lmb=true,.rmb=true}, up={.rmb=true};
        o=mouse_sword_step(&m,up,c,0); assert(o.zl && o.r);
        mouse_sword_step(&m,hold,c,10); mouse_sword_motion(&m,100,0,12); o=mouse_sword_step(&m,hold,c,20); assert(o.zl && !o.r);
        o=mouse_sword_step(&m,up,c,40); assert(o.zl && !o.r);
        uint64_t fe=m.flick_until; assert(fe);
        for(uint64_t t=41;t<fe+MS_SHIELD_LOCKOUT_MS;t+=5){ o=mouse_sword_step(&m,up,c,t); assert(o.zl && !o.r); }
        o=mouse_sword_step(&m,up,c,fe+MS_SHIELD_LOCKOUT_MS+1); assert(o.zl && o.r);
    }
    { // a tap (thrust) keeps the old behavior: R is back once LMB is up
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); MouseOut o;
        MouseBtns hold={.lmb=true,.rmb=true}, up={.rmb=true};
        mouse_sword_step(&m,hold,c,0); o=mouse_sword_step(&m,up,c,16); assert(o.rstick_click && o.r);
    }
    { // rmb_r off (the default): RMB is ZL only, through a whole slash, so the pouch (R) never opens
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); c.rmb_r=false; MouseOut o;
        MouseBtns hold={.lmb=true,.rmb=true}, up={.rmb=true};
        for(uint64_t t=0;t<20;t+=5){ o=mouse_sword_step(&m,up,c,t); assert(o.zl && !o.r); }
        mouse_sword_step(&m,hold,c,20); mouse_sword_motion(&m,100,0,22); mouse_sword_step(&m,hold,c,30);
        for(uint64_t t=40;t<700;t+=5){ o=mouse_sword_step(&m,up,c,t); assert(o.zl && !o.r); }
        MouseCfg z={0}; z.combat=true; o=mouse_sword_step(&m,up,z,800); assert(o.zl && !o.r);  // designated-init default
    }
    { // item wheel: R held -> the mouse is the right stick from centre; no camera, no sword gestures; held 40 ms after R
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); MouseOut o;
        MouseBtns w={.wheel=true}, none={0};
        o=mouse_sword_step(&m,w,c,0); assert(!o.rx && !o.ry && o.no_cam && o.no_look);
        mouse_sword_motion(&m,-100,0,5); o=mouse_sword_step(&m,w,c,10); assert(o.rx==-MS_STICK && !o.ry);   // left, full
        mouse_sword_motion(&m,0,-50,12); o=mouse_sword_step(&m,w,c,20); assert(o.rx<0 && o.ry>0);        // up-left (up = +ry)
        mouse_sword_motion(&m,500,0,22); o=mouse_sword_step(&m,w,c,30); assert(o.rx>0 && ms_len(o.rx,o.ry)<=MS_STICK+1); // clamped
        MouseBtns wl={.wheel=true,.lmb=true}; o=mouse_sword_step(&m,wl,c,35); assert(!o.use_item);        // LMB is not use-item
        mouse_sword_motion(&m,-300,0,36); o=mouse_sword_step(&m,w,c,40); int32_t hx=o.rx,hy=o.ry; assert(hx<0);
        o=mouse_sword_step(&m,none,c,50); assert(o.rx==hx && o.ry==hy && o.no_cam && o.no_look);          // R up: stick held
        o=mouse_sword_step(&m,none,c,40+MS_WHEEL_HOLD_MS+5); assert(!o.rx && !o.ry);                      // then centre
        // opening the wheel starts from centre again, and nothing the wheel did leaks into a swing or the camera
        o=mouse_sword_step(&m,w,c,200); assert(!o.rx && !o.ry);
        // wheel with R held but the mouse features off: no effect
        MouseCfg off=cfg(); off.camera=off.combat=false; o=mouse_sword_step(&m,(MouseBtns){.wheel=true},off,300); assert(!o.no_look);
        // raw motion is discarded while the wheel is open
        mouse_sword_motion(&m,30,0,310); o=mouse_sword_step(&m,w,c,320); assert(m.raw_dx==0);
    }
    { // sword pointing: the mouse sets a held stick position, which is reached no faster than MS_POINT_RAMP_MS
        MouseSword m; mouse_sword_reset(&m); MouseCfg c=cfg(); MouseOut o; MouseBtns p={.point=true};
        o=mouse_sword_step(&m,p,c,1000); assert(o.no_cam && o.no_look && !o.rx && !o.ry);
        mouse_sword_motion(&m,0,-400,1001);                                   // far past full, straight up
        int32_t prev=0; uint64_t t0=1000, tm=1000; int reached=0;
        for(uint64_t t=1016;t<1700;t+=16){
            o=mouse_sword_step(&m,p,c,t); assert(o.ry>=prev && !o.rx && o.no_cam && o.no_look);
            assert((o.ry-prev) <= (int32_t)(MS_STICK*(t-tm)/MS_POINT_RAMP_MS)+2);   // never faster than the ramp
            prev=o.ry; tm=t; if(!reached && o.ry==MS_STICK){ reached=1; assert(t-t0 >= MS_POINT_RAMP_MS-1); }
        }
        assert(reached);
        for(uint64_t t=1700;t<2000;t+=16){ o=mouse_sword_step(&m,p,c,t); assert(o.ry==MS_STICK && !o.rx); }   // held, no motion needed
        mouse_sword_motion(&m,500,0,2001); o=mouse_sword_step(&m,p,c,2016);            // sideways: the target moves along the circle
        assert(ms_len(o.rx,o.ry)<=MS_STICK+1);
        // RMB still targets; LMB starts no gesture; MMB still thrusts
        o=mouse_sword_step(&m,(MouseBtns){.point=true,.rmb=true,.lmb=true},c,2032); assert(o.zl && !o.rstick_click);
        o=mouse_sword_step(&m,(MouseBtns){.point=true,.mmb=true},c,2048); assert(o.rstick_click);
        // leaving: the stick eases back to centre, slowly, and the camera and sword stay out meanwhile
        int n=0; prev=o.ry; int32_t px=o.rx; tm=2048;
        for(uint64_t t=2064;t<4000;t+=16,n++){
            o=mouse_sword_step(&m,(MouseBtns){0},c,t);
            if(!o.rx && !o.ry){ assert(!o.no_cam || n>0); break; }
            assert(o.no_cam && o.no_look);
            assert(ms_len(o.rx-px,o.ry-prev) <= MS_STICK*16.0f/MS_POINT_RAMP_MS+3); px=o.rx; prev=o.ry;
        }
        assert(n >= (int)(MS_POINT_RAMP_MS/16)-3);                                     // it took about the ramp time
        o=mouse_sword_step(&m,(MouseBtns){0},c,5000); assert(!o.no_cam && !o.rx && !o.ry);
        // after that a drag gesture works again
        MouseOut o2=drag(&m,100,0,6000,&(uint64_t){0}); assert(o2.rx==MS_STICK);
    }
    { // pointing is off with both mouse features off, and the wheel and aim keep priority over it
        MouseSword m; mouse_sword_reset(&m); MouseOut o; MouseCfg off=cfg(); off.camera=off.combat=false;
        mouse_sword_motion(&m,0,-300,1); o=mouse_sword_step(&m,(MouseBtns){.point=true},off,10); assert(!o.no_cam && !o.rx);
        MouseSword w; mouse_sword_reset(&w); mouse_sword_motion(&w,-100,0,1);
        o=mouse_sword_step(&w,(MouseBtns){.point=true,.wheel=true},cfg(),10); assert(o.rx==-MS_STICK);   // the wheel is instant
    }
    {   // special moves: three strokes back and forth = three flicks in the order drawn
        struct { const char *name; float dx[5], dy[5]; int n; int exp_n; int ex[3], ey[3]; } g[] = {
            {"spin L-R-L",  {-60, 120, -120}, {0}, 3, 3, {-1, 1, -1}, {0, 0, 0}},
            {"spin R-L-R",  {60, -120, 120},  {0}, 3, 3, {1, -1, 1},  {0, 0, 0}},
            {"fatal U-D-U", {0},  {-60, 120, -120}, 3, 3, {0, 0, 0}, {1, -1, 1}},
            {"fatal D-U-D", {0},  {60, -120, 120},  3, 3, {0, 0, 0}, {-1, 1, -1}},
            {"4 strokes: still three flicks", {-60, 120, -120, 120}, {0}, 4, 3, {-1, 1, -1}, {0, 0, 0}},
            {"wobbly but wide: L-R-L with drift", {-60, 120, -120}, {10, -8, 12}, 3, 3, {-1, 1, -1}, {0, 0, 0}},
        };
        for (unsigned gi = 0; gi < sizeof g / sizeof *g; gi++) {
            MouseSword m; mouse_sword_reset(&m); uint64_t t = 1000; MouseOut o = st(&m, true, t);
            for (int i = 0; i < g[gi].n; i++) {
                t += 100; mouse_sword_motion(&m, g[gi].dx[i], g[gi].dy[i], t); o = st(&m, true, t + 1);
                assert(!o.rx && !o.ry);                                               // nothing while the line is drawn
            }
            t += 100; o = st(&m, false, t);
            int runs = 0, cx[8], cy[8]; uint64_t rs[8], re[8]; int32_t lx = 0, ly = 0;
            for (uint64_t u = t; u < t + 1500; u += 2) {
                o = st(&m, false, u);
                if ((o.rx || o.ry) && !(lx || ly)) { cx[runs] = o.rx > 0 ? 1 : o.rx < 0 ? -1 : 0; cy[runs] = o.ry > 0 ? 1 : o.ry < 0 ? -1 : 0; rs[runs] = u; runs++; }
                if (!(o.rx || o.ry) && (lx || ly)) re[runs - 1] = u;
                lx = o.rx; ly = o.ry;
            }
            if (runs != g[gi].exp_n) { printf("FAIL %s: %d flicks\n", g[gi].name, runs); return 1; }
            for (int i = 0; i < runs; i++) {
                assert(cx[i] == g[gi].ex[i] && cy[i] == g[gi].ey[i]);
                assert(re[i] - rs[i] >= MS_FLICK_MS - 4 && re[i] - rs[i] <= MS_FLICK_MS + 4);          // each is a full flick
                if (i) assert(rs[i] - re[i - 1] >= MS_SEQ_REST_MS - 4 && rs[i] - re[i - 1] <= MS_SEQ_REST_MS + 4);  // rested between
            }
            printf("%-34s flicks:", g[gi].name); for (int i = 0; i < runs; i++) printf(" (%d,%d)@+%llums", cx[i], cy[i], (unsigned long long)(rs[i] - t)); puts("");
        }
    }
    {   // things that are not special moves
        struct { const char *name; float dx[4], dy[4]; int n; uint64_t held_extra; int exp_n; } g[] = {
            {"one slash left",           {-150}, {0}, 1, 0, 1},
            {"two strokes only (L-R)",   {-60, 120}, {0}, 2, 0, 1},
            {"strokes too short (20px)", {-20, 40, -40}, {0}, 3, 0, 1},
            {"three strokes, too slow",  {-60, 120, -120}, {0}, 3, 1500, 1},
            {"circle-ish (net zero = a thrust)", {-60, 60, -60, 60}, {-60, 60, -60, 60}, 4, 0, 0},
        };
        for (unsigned gi = 0; gi < sizeof g / sizeof *g; gi++) {
            MouseSword m; mouse_sword_reset(&m); uint64_t t = 1000; MouseOut o = st(&m, true, t);
            for (int i = 0; i < g[gi].n; i++) { t += 100; mouse_sword_motion(&m, g[gi].dx[i], g[gi].dy[i], t); o = st(&m, true, t + 1); }
            t += 100 + g[gi].held_extra; o = st(&m, false, t);
            int runs = 0; int32_t lx = 0, ly = 0;
            for (uint64_t u = t; u < t + 1500; u += 2) { o = st(&m, false, u); if ((o.rx || o.ry) && !(lx || ly)) runs++; lx = o.rx; ly = o.ry; }
            if (g[gi].held_extra) assert(runs <= 1);
            else if (runs != g[gi].exp_n) { printf("FAIL %s: %d flicks\n", g[gi].name, runs); return 1; }
        }
    }
    {   // MMB mid-sequence cancels the rest of it; a combat toggle does too
        MouseSword m; mouse_sword_reset(&m); uint64_t t = 1000; MouseOut o = st(&m, true, t);
        t += 100; mouse_sword_motion(&m, -60, 0, t); st(&m, true, t + 1); t += 100; mouse_sword_motion(&m, 120, 0, t); st(&m, true, t + 1);
        t += 100; mouse_sword_motion(&m, -120, 0, t); st(&m, true, t + 1); t += 100; o = st(&m, false, t);
        int seen = 0; int32_t lx = 0;
        for (uint64_t u = t; u < t + 600; u += 2) {
            o = mouse_sword_step(&m, (MouseBtns){.mmb = u > t + 160}, cfg(), u);
            if (o.rx && !lx) seen++;
            lx = o.rx;
        }
        assert(seen >= 1 && seen < 3);
    }
    { // the camera is the native look's alone: moving the mouse never makes a stick, only the signal to hold L
        MouseSword m; mouse_sword_reset(&m); MouseOut o;
        mouse_sword_motion(&m, 30, -20, 1000); o = st(&m, false, 1010);
        assert(o.look && !o.rx && !o.ry && !o.no_cam && !o.no_look && m.raw_dx == 30);   // raw motion is left for the hook
        o = st(&m, false, 1200); assert(!o.look);                                           // still: L is let go
        MouseCfg off = cfg(); off.camera = false; mouse_sword_motion(&m, 30, 0, 2000); o = mouse_sword_step(&m, (MouseBtns){0}, off, 2010);
        assert(!o.look);
    }
    { // aiming wins over the item wheel (R or ZR held while aiming): 300 px is full, LMB is Y
        MouseSword m; mouse_sword_reset(&m); MouseOut o; MouseCfg c = cfg();
        MouseBtns both = {.aim = true, .wheel = true}, both_lmb = {.aim = true, .wheel = true, .lmb = true};
        mouse_sword_step(&m, both, c, 0); mouse_sword_motion(&m, 60, 0, 1);
        o = mouse_sword_step(&m, both_lmb, c, 10);
        assert(o.rx == (int32_t)(60.0f * MS_STICK / 300.0f + 0.5f) && o.use_item && o.no_cam && o.no_look);
        MouseSword w; mouse_sword_reset(&w); mouse_sword_motion(&w, 60, 0, 1);      // the wheel alone is still 100 px
        o = mouse_sword_step(&w, (MouseBtns){.wheel = true}, c, 10); assert(o.rx == (int32_t)(60.0f * MS_STICK / MS_WHEEL_PX + 0.5f) && !o.use_item);
    }
    { // the camera as a stick, for states the native look does not reach: same velocity as before, and nothing off-camera
        MouseSword m; mouse_sword_reset(&m); MouseOut o;
        mouse_sword_motion(&m, 50, -25, 1000); o = st(&m, false, 1010);
        assert(o.look && o.cam_rx > 0 && o.cam_ry > 0 && !o.rx && !o.ry);            // right and up
        o = st(&m, false, 1200); assert(!o.look && !o.cam_rx && !o.cam_ry);
        MouseSword a; mouse_sword_reset(&a); mouse_sword_motion(&a, 50, 0, 1);
        o = mouse_sword_step(&a, (MouseBtns){.aim = true}, cfg(), 10); assert(!o.cam_rx && !o.look);   // aiming is not the camera
    }
    puts("drag tests ok"); return 0;
}
