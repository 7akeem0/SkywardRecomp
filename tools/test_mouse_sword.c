// Mouse state machine (runtime/hle/mouse_sword.h): the camera signal, drag-to-slash, thrust, aim and the shield. The
// drag gestures in depth (special moves, the item wheel, sword pointing) are tools/test_mouse_drag.c.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include "hle/mouse_sword.h"

static MouseCfg base_cfg(void) { return (MouseCfg){.camera = true, .combat = true, .sens = 1.0f}; }
static MouseOut step_c(MouseSword *m, MouseBtns b, MouseCfg c, uint64_t t) { return mouse_sword_step(m, b, c, t); }
static MouseOut step(MouseSword *m, MouseBtns b, uint64_t t) { return mouse_sword_step(m, b, base_cfg(), t); }

// A drag from t: LMB down, the motion (dx, dy), LMB up 40 ms on. Only the line from press to release counts, and it is
// seen on release: the stick rests MS_NEUTRAL_MS and then flicks (a line inside the deadzone, a click, is a thrust
// pulse instead). Returns the output of that first flick (or thrust) step, at t + 40 + MS_NEUTRAL_MS.
static MouseOut drag_c(MouseSword *m, MouseCfg c, float dx, float dy, uint64_t t) {
    MouseOut o = step_c(m, (MouseBtns){.lmb = true}, c, t);
    assert(o.rx == 0 && o.ry == 0 && o.no_cam && o.no_look);  // the press: the stick rests, the camera stays out
    if (dx || dy) mouse_sword_motion(m, dx, dy, t + 5);
    o = step_c(m, (MouseBtns){.lmb = true}, c, t + 20);
    assert(o.rx == 0 && o.ry == 0 && o.no_cam);                // held: still at rest, however the mouse moves
    o = step_c(m, (MouseBtns){0}, c, t + 40);
    assert(o.rx == 0 && o.ry == 0);                            // released: it rests first, so the game sees a new flick
    return step_c(m, (MouseBtns){0}, c, t + 40 + MS_NEUTRAL_MS);
}
static MouseOut drag(MouseSword *m, float dx, float dy, uint64_t t) { return drag_c(m, base_cfg(), dx, dy, t); }

static void near(int32_t got, int32_t want) { assert(got >= want - 1 && got <= want + 1); }

int main(void) {
    const MouseBtns none = {0};
    const MouseBtns lmb = {.lmb = true};
    const MouseBtns mmb = {.mmb = true};
    const MouseBtns rmb = {.rmb = true};
    const MouseBtns aim = {.aim = true};
    const MouseBtns aim_lmb = {.aim = true, .lmb = true};
    MouseOut o;

    // Camera: the native look turns it 1:1, so the mouse is never a stick here (rx / ry stay 0). `look` says the mouse is
    // moving (the caller holds L, the game's camera mode); cam_rx / cam_ry are the same motion as a stick for the states
    // the look does not reach (aiming, first person): the last MS_CAM_WINDOW_MS is a velocity, 2 px/ms is full deflection.
    {
        MouseSword m = {0};
        mouse_sword_motion(&m, 100, 0, 0);
        o = step(&m, none, 10);
        assert(o.cam_rx == 32767 && o.cam_ry == 0 && o.look);
        assert(o.rx == 0 && o.ry == 0 && !o.no_cam && !o.no_look);
        o = step(&m, none, 200);  // the motion is out of the window
        assert(o.cam_rx == 0 && o.cam_ry == 0 && !o.look);
    }
    {
        MouseSword m = {0};
        mouse_sword_motion(&m, 0, -100, 0);  // mouse up = stick up
        o = step(&m, none, 10);
        assert(o.cam_ry == 32767 && o.cam_rx == 0 && o.look && o.rx == 0 && o.ry == 0);
    }
    {
        // 50 px in the window is 8191 at sens 0.5 and 100 px is 16383 (the formula: px * sens * 32767 / 100).
        MouseSword m = {0};
        MouseCfg c = base_cfg();
        c.sens = 0.5f;
        mouse_sword_motion(&m, 50, 0, 0);
        o = step_c(&m, none, c, 10);
        near(o.cam_rx, 8191);
        MouseSword n = {0};
        mouse_sword_motion(&n, 100, 0, 0);
        o = step_c(&n, none, c, 10);
        near(o.cam_rx, 16383);
    }
    {
        MouseSword m = {0};
        MouseCfg c = base_cfg();
        c.camera = false;  // mouse camera off: no look, no stick
        mouse_sword_motion(&m, 100, 100, 0);
        o = step_c(&m, none, c, 10);
        assert(o.cam_rx == 0 && o.cam_ry == 0 && !o.look && o.rx == 0 && o.ry == 0);
    }

    // Slash: the line from press to release is snapped to 8 directions and flicked MS_NEUTRAL_MS after the release.
    {
        const struct { float dx, dy; int32_t rx, ry; } dirs[] = {
            {80, 0, MS_STICK, 0}, {-80, 0, -MS_STICK, 0}, {0, 80, 0, -MS_STICK}, {0, -80, 0, MS_STICK},  // (mouse up = stick up)
            {70, -70, MS_DIAG, MS_DIAG}, {-70, 70, -MS_DIAG, -MS_DIAG}, {70, 70, MS_DIAG, -MS_DIAG}, {-70, -70, -MS_DIAG, MS_DIAG}};
        for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {
            MouseSword m = {0};
            o = drag(&m, dirs[i].dx, dirs[i].dy, 50);
            assert(o.rx == dirs[i].rx && o.ry == dirs[i].ry && o.no_cam && o.no_look);
        }
    }
    {
        // The flick holds MS_FLICK_MS, then the swing resolves for MS_SWING_LOCKOUT_MS (no camera, no look), then the camera is back.
        MouseSword m = {0};
        drag(&m, 80, 0, 50);
        const uint64_t e = m.flick_until;
        assert(e - m.flick_start == MS_FLICK_MS);
        o = step(&m, none, e - 1);
        assert(o.rx == MS_STICK && o.ry == 0 && o.no_cam);
        o = step(&m, none, e);
        assert(o.rx == 0 && o.ry == 0 && o.no_cam && o.no_look);
        o = step(&m, none, e + MS_SWING_LOCKOUT_MS - 1);
        assert(o.no_cam && o.no_look);
        o = step(&m, none, e + MS_SWING_LOCKOUT_MS);
        assert(!o.no_cam && !o.no_look && o.rx == 0 && o.ry == 0);
    }

    // A camera turn just before the press does not carry into the swing: the stick rests, and the camera is out.
    {
        MouseSword m = {0};
        mouse_sword_motion(&m, 10, 0, 0);
        o = step(&m, none, 10);
        assert(o.look && o.cam_rx > 0 && o.rx == 0);  // the camera is turning right
        o = step(&m, lmb, 30);
        assert(o.rx == 0 && o.ry == 0 && o.no_cam && o.no_look && !o.look && o.cam_rx == 0);
    }

    // LMB held: the mouse only draws the line. The stick stays at rest and the camera out however far it goes, and the
    // motion is dropped rather than saved up for the look.
    {
        MouseSword m = {0};
        step(&m, lmb, 1000);
        for (int i = 0; i < 10; i++) mouse_sword_motion(&m, 20, 0, 1005 + i * 10);
        o = step(&m, lmb, 1100);
        assert(o.rx == 0 && o.ry == 0 && o.no_cam && o.no_look && !o.look);
        assert(m.raw_dx == 0 && m.raw_dy == 0);
    }

    // A click is a thrust, and leaves no direction behind: the next click is a thrust too.
    {
        MouseSword m = {0};
        o = drag(&m, 80, 0, 50);
        assert(o.rx == MS_STICK && !o.rstick_click);
        step(&m, none, 1000);
        o = drag(&m, 0, 0, 2000);
        assert(o.rstick_click && o.rx == 0 && o.ry == 0);
    }

    // combat off: the buttons do nothing, the camera still works.
    {
        MouseSword m = {0};
        MouseCfg c = base_cfg();
        c.combat = false;
        MouseBtns all = {true, true, true, true};
        mouse_sword_motion(&m, 80, 0, 0);
        o = step_c(&m, all, c, 10);
        assert(!o.rstick_click && !o.zl && !o.r && !o.use_item && !o.no_cam && o.rx == 0);
        near(o.cam_rx, 26214);  // only the camera: 80 px / 50 ms
    }

    // Thrust: one pulse per MMB press.
    {
        MouseSword m = {0};
        o = step(&m, mmb, 0);
        assert(o.rstick_click);
        o = step(&m, mmb, MS_THRUST_MS - 1);
        assert(o.rstick_click);
        o = step(&m, mmb, MS_THRUST_MS + 1);
        assert(!o.rstick_click);
        o = step(&m, none, MS_THRUST_MS + 5);
        assert(!o.rstick_click);
        o = step(&m, mmb, 500);
        assert(o.rstick_click);
    }

    // RMB targets: ZL while held. It sends R (the Adventure Pouch) only with rmb_r, which is off by default.
    {
        MouseSword m = {0};
        o = step(&m, rmb, 0);
        assert(o.zl && !o.r);
        o = step(&m, none, 10);
        assert(!o.zl && !o.r);
        MouseCfg c = base_cfg();
        c.rmb_r = true;
        MouseSword n = {0};
        o = step_c(&n, rmb, c, 0);
        assert(o.zl && o.r);
        o = step_c(&n, none, c, 10);
        assert(!o.zl && !o.r);
    }

    // Aim (M4): the mouse is an analog stick, camera is off, LMB uses the item.
    {
        MouseSword m = {0};
        o = step(&m, aim, 0);
        mouse_sword_motion(&m, 150, 0, 0);
        o = step(&m, aim, 5);
        near(o.rx, 16383);
        assert(o.ry == 0 && o.no_cam);
        mouse_sword_motion(&m, 200, 0, 6);
        mouse_sword_motion(&m, 200, 0, 6);
        mouse_sword_motion(&m, 0, -200, 6);
        mouse_sword_motion(&m, 0, -200, 6);
        mouse_sword_motion(&m, 0, -200, 6);
        o = step(&m, aim, 7);
        assert(o.rx > 0 && o.ry > 0);
        assert((int64_t)o.rx * o.rx + (int64_t)o.ry * o.ry <= (int64_t)32768 * 32768);
        o = step(&m, none, 10);  // released: back to the camera, nothing left over
        assert(o.rx == 0 && o.ry == 0 && !o.no_cam && !o.look);
    }
    {
        MouseSword m = {0};
        o = step(&m, aim, 0);
        mouse_sword_motion(&m, 10000, 0, 0);  // counts as MS_MAX_DELTA
        o = step(&m, aim, 5);
        near(o.rx, 21844);
    }
    {
        MouseSword m = {0};
        o = step(&m, aim, 0);
        o = step(&m, aim_lmb, 10);
        assert(o.use_item && o.rx == 0 && o.ry == 0 && o.no_cam);
        o = step(&m, aim, 20);
        assert(!o.use_item);
    }

    // Reset: a swing in flight is gone, and so is the drag.
    {
        MouseSword m = {0};
        o = drag(&m, 80, 0, 50);
        assert(o.rx == MS_STICK);
        mouse_sword_reset(&m);
        o = step(&m, none, 130);
        assert(!o.no_cam && !o.no_look && o.rx == 0 && o.ry == 0);
        o = drag(&m, 0, 0, 1000);
        assert(o.rstick_click && o.rx == 0);  // a click again, not the old right
    }

    // A 1 kHz mouse (1 px/ms for 200 ms): the ring must hold the camera's window, and a drag must add up every event.
    {
        MouseSword m = {0};
        for (uint64_t t = 0; t < 200; t++) mouse_sword_motion(&m, 1, 0, t);
        o = step(&m, none, 199);
        near(o.cam_rx, 16383);  // 50 px in the 50 ms window
        MouseSword d = {0};
        step(&d, lmb, 0);
        for (uint64_t t = 1; t <= 100; t++) mouse_sword_motion(&d, 1, 0, t);
        step(&d, none, 101);
        assert(d.rel_x == 100 && d.drag_events == 100);
        o = step(&d, none, 101 + MS_NEUTRAL_MS);  // 100 px right
        assert(o.rx == MS_STICK && o.ry == 0 && o.no_cam);
    }

    // A NaN or infinite sens (a bad ini) must not reach the int cast or poison the aim position.
    {
        const float bad[2] = {NAN, INFINITY};
        for (int i = 0; i < 2; i++) {
            MouseCfg c = base_cfg();
            c.sens = bad[i];
            MouseSword m = {0};
            o = step_c(&m, none, c, 0);  // no motion
            assert(o.rx == 0 && o.ry == 0 && o.cam_rx == 0 && o.cam_ry == 0);
            mouse_sword_motion(&m, 100, -100, 1);
            o = step_c(&m, none, c, 2);  // camera
            assert(o.cam_rx >= -32767 && o.cam_rx <= 32767 && o.cam_ry >= -32767 && o.cam_ry <= 32767);
            o = step_c(&m, aim, c, 3);  // aim, no motion
            assert(o.rx == 0 && o.ry == 0);
            mouse_sword_motion(&m, 150, 150, 4);
            o = step_c(&m, aim, c, 5);  // aim with motion
            assert(o.rx >= -32767 && o.rx <= 32767 && o.ry >= -32767 && o.ry <= 32767);
            o = step_c(&m, none, c, 6);  // released: recovers
            assert(o.rx == 0 && o.ry == 0 && !o.no_cam);
            o = step(&m, aim, 7);  // (a sane sens)
            mouse_sword_motion(&m, 150, 0, 7);
            o = step(&m, aim, 8);
            near(o.rx, 16383);  // aim works again with a sane sens
        }
    }

    // After a flick or thrust the camera leaves out the motion made until the swing has resolved: no lurch, later motion counts.
    {
        MouseSword m = {0};
        drag(&m, 80, 0, 50);
        const uint64_t e = m.flick_until, q = e + MS_SWING_LOCKOUT_MS;
        mouse_sword_motion(&m, 60, 0, e - 10);  // follow-through inside the flick
        o = step(&m, none, e + 1);
        assert(o.no_cam && o.no_look && !o.look && o.cam_rx == 0);
        mouse_sword_motion(&m, 60, 0, q - 5);  // and inside the lockout
        o = step(&m, none, q);
        assert(!o.no_cam && !o.look && o.cam_rx == 0 && o.cam_ry == 0);
        mouse_sword_motion(&m, 100, 0, q + 5);
        o = step(&m, none, q + 10);
        assert(o.look && o.cam_rx == 32767);
    }
    {
        MouseSword m = {0};
        o = step(&m, mmb, 0);  // thrust until MS_THRUST_MS
        mouse_sword_motion(&m, 100, 0, MS_THRUST_MS - 10);
        o = step(&m, none, MS_THRUST_MS + 1);
        assert(o.cam_rx == 0 && !o.look && o.no_cam);
        const uint64_t q = MS_THRUST_MS + MS_SWING_LOCKOUT_MS;
        mouse_sword_motion(&m, 100, 0, q + 5);
        o = step(&m, none, q + 10);
        assert(o.look && o.cam_rx == 32767);
    }

    // The camera floor: a deflection shorter than MS_CAM_FLOOR scales up along its own direction (the mouse's when the
    // stick is centred). Longer ones, and a centred stick with no mouse, pass unchanged.
    {
        int32_t x, y;
        x = 1000, y = 0;
        ms_camera_floor(&x, &y, 1, 0);
        assert(x == MS_CAM_FLOOR && y == 0);
        x = -1000, y = 0;  // the mouse pulls the other way: the stick keeps its own direction
        ms_camera_floor(&x, &y, 5, 0);
        assert(x == -MS_CAM_FLOOR && y == 0);
        x = 0, y = 0;  // centred: the mouse's direction
        ms_camera_floor(&x, &y, 0, -3);
        assert(x == 0 && y == -MS_CAM_FLOOR);
        x = 1000, y = 1000;
        ms_camera_floor(&x, &y, 0, 0);
        near(x, 5657);
        near(y, 5657);
        x = -3000, y = 4000;  // length 5000: scaled by 1.6
        ms_camera_floor(&x, &y, 0, 0);
        near(x, -4800);
        near(y, 6400);
        x = 30000, y = 0;
        ms_camera_floor(&x, &y, 1, 0);
        assert(x == 30000 && y == 0);
        x = 0, y = 0;
        ms_camera_floor(&x, &y, 0, 0);
        assert(x == 0 && y == 0);
    }

    // Phase 2: Canonical 8-direction resolver + ms_dir_vec + ms_snap.
    {
        struct { float sx, sy; SwordDir dir; int32_t vx, vy; } cases[] = {
            {  0.0f,   0.0f, SWORD_DIR_NONE,        0,  0 },
            {  0.0f, -20.0f, SWORD_DIR_UP,          0,  1 },
            { 20.0f, -20.0f, SWORD_DIR_UP_RIGHT,    1,  1 },
            { 20.0f,   0.0f, SWORD_DIR_RIGHT,       1,  0 },
            { 20.0f,  20.0f, SWORD_DIR_DOWN_RIGHT,  1, -1 },
            {  0.0f,  20.0f, SWORD_DIR_DOWN,        0, -1 },
            {-20.0f,  20.0f, SWORD_DIR_DOWN_LEFT,  -1, -1 },
            {-20.0f,   0.0f, SWORD_DIR_LEFT,       -1,  0 },
            {-20.0f, -20.0f, SWORD_DIR_UP_LEFT,    -1,  1 },
        };
        for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
            SwordDir d = ms_resolve_dir(cases[i].sx, cases[i].sy, MS_DEFAULT_DEADZONE, MS_DEFAULT_DIAG_SNAP);
            assert(d == cases[i].dir);
            int32_t vx = 99, vy = 99;
            ms_dir_vec(d, &vx, &vy);
            assert(vx == cases[i].vx && vy == cases[i].vy);
            int32_t sx = 99, sy = 99;
            ms_snap(cases[i].sx, cases[i].sy, &sx, &sy);
            assert(sx == cases[i].vx && sy == cases[i].vy);
        }
    }

    // Phase 2: Custom deadzone_px & diag_snap + sanitization of NaN/negative/huge values.
    {
        assert(ms_resolve_dir(8.0f, 0.0f, 12.0f, MS_DEFAULT_DIAG_SNAP) == SWORD_DIR_NONE);
        assert(ms_resolve_dir(15.0f, 0.0f, 12.0f, MS_DEFAULT_DIAG_SNAP) == SWORD_DIR_RIGHT);
        assert(ms_resolve_dir(100.0f, -50.0f, 0.0f, MS_DEFAULT_DIAG_SNAP) == SWORD_DIR_UP_RIGHT);
        assert(ms_resolve_dir(100.0f, -50.0f, 0.0f, 0.65f) == SWORD_DIR_RIGHT);
        assert(ms_resolve_dir(100.0f, -80.0f, 0.0f, 0.65f) == SWORD_DIR_UP_RIGHT);

        // Sanitization inside ms_resolve_dir.
        assert(ms_resolve_dir(1.0f, 0.0f, -5.0f, -1.0f) == SWORD_DIR_RIGHT);
        assert(ms_resolve_dir(1.0f, 0.0f, NAN, NAN) == SWORD_DIR_RIGHT);
        assert(ms_resolve_dir(NAN, 0.0f, 4.0f, 0.4142f) == SWORD_DIR_NONE);
        assert(ms_resolve_dir(100.0f, -15.0f, 0.0f, 0.05f) == SWORD_DIR_RIGHT);    // clamped to 0.25f
        assert(ms_resolve_dir(100.0f, -25.0f, 0.0f, 0.05f) == SWORD_DIR_RIGHT); // 25 <= 0.25*100
        assert(ms_resolve_dir(100.0f, -80.0f, 0.0f, 5.0f) == SWORD_DIR_RIGHT);     // clamped to 0.80f
        assert(ms_resolve_dir(100.0f, -90.0f, 0.0f, 5.0f) == SWORD_DIR_UP_RIGHT);  // 90 > 0.80*100

        // End-to-end via mouse_sword_step: custom deadzone_px (12 px) and diag_snap (0.65). A line inside the deadzone is
        // a thrust (a click), not a slash in the last direction.
        MouseSword m = {0};
        MouseCfg cfg = {true, true, 1.0f, 12.0f, 0.65f, false};
        o = drag_c(&m, cfg, 0.0f, -20.0f, 0);
        assert(o.rx == 0 && o.ry == MS_STICK && !o.rstick_click);
        o = drag_c(&m, cfg, 8.0f, 0.0f, 1000);  // 8 px right is below the 12 px deadzone
        assert(o.rstick_click && o.rx == 0 && o.ry == 0);
        o = drag_c(&m, cfg, 100.0f, -50.0f, 2000);  // diag_snap 0.65: RIGHT, not UP_RIGHT
        assert(o.rx == MS_STICK && o.ry == 0);
        o = drag_c(&m, cfg, 100.0f, -80.0f, 3000);  // ... and UP_RIGHT beyond it
        assert(o.rx == MS_DIAG && o.ry == MS_DIAG);

        // Sanitization inside mouse_sword_step: huge deadzone clamps to 32, NaN/neg falls back to 4/0.4142.
        MouseSword n = {0};
        MouseCfg huge_dz = {true, true, 1.0f, 200.0f, 5.0f, false};
        o = drag_c(&n, huge_dz, 20.0f, 0.0f, 0);  // < 32 px: a thrust
        assert(o.rstick_click && o.rx == 0 && o.ry == 0);
        o = drag_c(&n, huge_dz, 70.0f, 0.0f, 1000);  // >= 32 px: RIGHT
        assert(o.rx == MS_STICK && o.ry == 0);

        MouseSword p = {0};
        MouseCfg bad_cfg = {true, true, 1.0f, NAN, -1.0f, false};
        o = drag_c(&p, bad_cfg, 3.0f, 0.0f, 0);  // < 4 px default: a thrust
        assert(o.rstick_click && o.rx == 0 && o.ry == 0);
        o = drag_c(&p, bad_cfg, 5.0f, 0.0f, 1000);  // >= 4 px: RIGHT
        assert(o.rx == MS_STICK && o.ry == 0);
        o = drag_c(&p, bad_cfg, 100.0f, -50.0f, 2000);  // the default diag_snap: UP_RIGHT
        assert(o.rx == MS_DIAG && o.ry == MS_DIAG);
    }

    // Phase 3: a slash released while another is in flight waits for it, rests, then flicks; a late poll drops it.
    {
        MouseSword m = {0};
        o = drag(&m, 80.0f, 0.0f, 60);  // flick 1 (RIGHT) from 60 + 40 + MS_NEUTRAL_MS
        assert(o.rx == MS_STICK && o.ry == 0 && o.no_cam);
        const uint64_t f1e = m.flick_until;
        step(&m, lmb, 140);  // a second drag, released inside flick 1: UP is buffered
        mouse_sword_motion(&m, 0.0f, -80.0f, 142);
        step(&m, lmb, 145);
        o = step(&m, none, 150);
        assert(o.rx == MS_STICK && o.ry == 0 && o.no_cam && f1e > 150);  // flick 1 carries on
        o = step(&m, none, f1e - 1);
        assert(o.rx == MS_STICK && o.ry == 0);  // ... not cut short, and UP not early
        o = step(&m, none, f1e);  // at its end the buffered flick rests first
        assert(o.rx == 0 && o.ry == 0 && o.no_cam);
        o = step(&m, none, f1e + MS_NEUTRAL_MS - 1);
        assert(o.rx == 0 && o.ry == 0 && o.no_cam);
        o = step(&m, none, f1e + MS_NEUTRAL_MS);
        assert(o.rx == 0 && o.ry == MS_STICK && o.no_cam);
        o = step(&m, none, f1e + MS_NEUTRAL_MS + MS_FLICK_MS);
        assert(o.rx == 0 && o.ry == 0 && o.no_cam);  // (resolving: the camera is still out)

        // Expired buffer is discarded: polled only after it ran out, the queued slash is dropped.
        MouseSword e = {0};
        drag(&e, 80.0f, 0.0f, 60);
        step(&e, lmb, 140);
        mouse_sword_motion(&e, 0.0f, -80.0f, 142);
        mouse_sword_step(&e, none, base_cfg(), 150);  // released: buffered until 150 + MS_BUFFER_WINDOW_MS
        o = step(&e, none, 150 + MS_BUFFER_WINDOW_MS + 1);
        assert(o.rx == 0 && o.ry == 0);
        o = step(&e, none, 150 + MS_BUFFER_WINDOW_MS + 1 + MS_NEUTRAL_MS);
        assert(o.rx == 0 && o.ry == 0);  // and no flick comes later
    }

    // Phase 3: MMB (a thrust) cancels a slash resting before its flick, and a queued one.
    {
        MouseSword m = {0};
        step(&m, lmb, 0);
        mouse_sword_motion(&m, 80.0f, 0.0f, 5);
        step(&m, lmb, 20);
        step(&m, none, 40);  // released: the flick rests until 40 + MS_NEUTRAL_MS
        o = step(&m, mmb, 50);
        assert(o.rstick_click && o.rx == 0 && o.ry == 0);
        o = step(&m, none, 40 + MS_NEUTRAL_MS);
        assert(o.rx == 0 && o.ry == 0);
        o = step(&m, none, 40 + MS_NEUTRAL_MS + MS_FLICK_MS);
        assert(o.rx == 0 && o.ry == 0);  // the flick never came

        MouseSword q = {0};
        drag(&q, 80.0f, 0.0f, 0);  // flick 1 [73, 143)
        step(&q, lmb, 80);
        mouse_sword_motion(&q, 0.0f, -80.0f, 85);
        step(&q, lmb, 90);
        step(&q, none, 100);  // buffers flick 2
        o = step(&q, mmb, 110);  // cancels queued flick 2
        assert(o.rstick_click && o.rx == MS_STICK);  // (flick 1 carries on)
        // The next poll comes after the thrust (110 + MS_THRUST_MS) and inside the buffer window (to 280): only the
        // cancel keeps the queued slash from flicking now.
        o = step(&q, none, 175);
        assert(o.rx == 0 && o.ry == 0);
        o = step(&q, none, 175 + MS_NEUTRAL_MS);
        assert(o.rx == 0 && o.ry == 0);
    }

    // Phase 4: RMB shield bash pulse (lstick_click), cooldown, rmb_bash=false, and aim suppression. (With rmb_r on: the
    // bash is a pulse on top of the shield.)
    {
        MouseSword m = {0};
        MouseCfg bash_on = {true, true, 1.0f, 4.0f, 0.4142f, true, true};
        o = mouse_sword_step(&m, rmb, bash_on, 100);
        assert(o.zl && o.r && o.lstick_click);
        o = mouse_sword_step(&m, rmb, bash_on, 100 + MS_BASH_MS - 1);
        assert(o.zl && o.r && o.lstick_click);
        o = mouse_sword_step(&m, rmb, bash_on, 100 + MS_BASH_MS);
        assert(o.zl && o.r && !o.lstick_click);

        // Cooldown blocks re-trigger before 100 + MS_BASH_COOLDOWN_MS.
        o = mouse_sword_step(&m, none, bash_on, 170);
        assert(!o.zl && !o.r && !o.lstick_click);
        o = mouse_sword_step(&m, rmb, bash_on, 200);
        assert(o.zl && o.r && !o.lstick_click);

        // Cooldown elapsed: fresh RMB press triggers bash again.
        o = mouse_sword_step(&m, none, bash_on, 250);
        o = mouse_sword_step(&m, rmb, bash_on, 100 + MS_BASH_COOLDOWN_MS);
        assert(o.zl && o.r && o.lstick_click);

        // rmb_bash = false: never pulses lstick_click.
        MouseSword off = {0};
        MouseCfg bash_off = {true, true, 1.0f, 4.0f, 0.4142f, false, true};
        o = mouse_sword_step(&off, rmb, bash_off, 100);
        assert(o.zl && o.r && !o.lstick_click);

        // The bash works without rmb_r too (the default): the shield pulse, with ZL only.
        MouseSword plain = {0};
        MouseCfg bash_only = {true, true, 1.0f, 4.0f, 0.4142f, true};
        o = mouse_sword_step(&plain, rmb, bash_only, 100);
        assert(o.zl && !o.r && o.lstick_click);

        // Aiming suppresses bash pulse even with rmb_bash = true.
        MouseSword aim_m = {0};
        MouseBtns aim_rmb = {.aim = true, .rmb = true};
        o = mouse_sword_step(&aim_m, aim_rmb, bash_on, 100);
        assert(o.zl && o.r && !o.lstick_click && o.no_cam);
    }
    // RMB + LMB together (rmb_r on): ZL stays, R (shield) drops while the drag is held and for the slash that follows,
    // and returns once it has resolved. A click (a thrust) has no flick to wait for: R is back as LMB is up.
    {
        MouseSword m = {0};
        MouseCfg cfg = {true, true, 1.0f, 4.0f, 0.4142f, false, true};
        MouseBtns both = {.lmb = true, .rmb = true}, rmb_only = {.rmb = true};
        o = mouse_sword_step(&m, rmb_only, cfg, 1000);
        assert(o.zl && o.r);
        o = mouse_sword_step(&m, both, cfg, 1010);
        assert(o.zl && !o.r);
        o = mouse_sword_step(&m, rmb_only, cfg, 1200);
        assert(o.zl && o.r);

        MouseSword s = {0};
        mouse_sword_step(&s, both, cfg, 2000);
        mouse_sword_motion(&s, 80.0f, 0.0f, 2005);
        mouse_sword_step(&s, both, cfg, 2020);
        o = mouse_sword_step(&s, rmb_only, cfg, 2040);  // released: a slash is coming
        assert(o.zl && !o.r);
        const uint64_t e = s.flick_until;
        o = mouse_sword_step(&s, rmb_only, cfg, e + MS_SHIELD_LOCKOUT_MS - 1);
        assert(o.zl && !o.r);  // the shield stays down through the flick and its lockout
        o = mouse_sword_step(&s, rmb_only, cfg, e + MS_SHIELD_LOCKOUT_MS);
        assert(o.zl && o.r);
    }
    puts("mouse sword ok");
    return 0;
}
