// Hook points: instructions of the game's code that call into the runtime (tools/patches.py HOOKS). The generated
// code at a hook site runs `rt_hook(c, site)` first; what a hook does lives here, so changing it rebuilds the app,
// not the game code.
//
// rt_hook returns 0: run the site's own instruction, 1: the hook did it all, 2..: jump to the site's targets
// (HOOKS[site][1], in order).
#include <math.h>
#include <string.h>
#include "../cpu.h"
#include "../rt.h"
#include "../settings.h"
#include "ss_cheats.h"

// Native mouse look (tools/patches.py HOOKS at 0x7000b65300, the last instruction of updateView's active-camera
// branch; the pending-view branch jumps over it, so scripted/transition cameras are not orbited). The camera
// manager's updateView (f_7000b65268) has just copied the active camera's view into its context - position at
// ctx+192..200, target at ctx+204..212 - and is about to derive yaw/pitch from it. Orbit the position around the
// target by the frame's accumulated mouse motion (g_mouse_dyaw/g_mouse_dpitch, fed by runtime/hle/input.c, zeroed
// here) so the camera turns 1:1 with the mouse. The angle derivation after the merge reads the position through its
// register copies (x8 = ctx+192, x10 = ctx+200), so those get the new bits too.
extern float g_mouse_dyaw, g_mouse_dpitch;  // runtime/hle/input.c
extern int game_in_play(void);              // runtime/hle/warp.c

// The view is re-copied from the camera object every frame, so the orbit angles persist here (the per-frame
// g_mouse_dyaw/dpitch globals are only transport: zeroed after consumption).
static float ml_yaw, ml_pitch;

// Gate: orbit only the main gameplay camera. f_7000b65268 (updateView) picks the camera it copies from the active
// index - a sign-extended int32 at ctx+0xf98 - through the pointer array at ctx+0xf78 (x8 = ctx + idx*8, then
// x0 = LD64(x8+0xf78)); at the hook site x19 is still that ctx. Index 0 = main gameplay camera, 2 = event camera,
// 3 = map (decomp). Off-gameplay (title, file select) or another camera: discard the transport deltas and reset
// the persistent angles so the camera doesn't jump when it comes back.
static void rt_mouselook_orbit(Cpu *c) {
    int32_t cam_idx = *(const int32_t *)(uintptr_t)(c->x[19] + 0xf98);
    int gated = !game_in_play() || cam_idx != 0;
    static long ncall;  // rate-limited liveness log (one line per 300 hook calls)
    if ((ncall++ % 300) == 0)
        LOG("[mouselook] hook hit ctx=%p cam=%d %s yaw=%g pitch=%g\n", (void *)c->x[19], cam_idx,
            gated ? "gated" : "orbit", ml_yaw, ml_pitch);
    if (gated) {
        g_mouse_dyaw = g_mouse_dpitch = 0;
        ml_yaw = ml_pitch = 0;
        return;
    }
    ml_yaw += g_mouse_dyaw;
    ml_pitch += g_mouse_dpitch;
    g_mouse_dyaw = g_mouse_dpitch = 0;
    float yaw = ml_yaw, pitch = ml_pitch;
    if (!(yaw || pitch)) return;
    float *ctx = (float *)(uintptr_t)c->x[19];
    float *pos = ctx + 48, *tgt = ctx + 51;  // ctx+192, ctx+204
    float x = pos[0] - tgt[0], y = pos[1] - tgt[1], z = pos[2] - tgt[2];
    float r2 = x * x + y * y + z * z;
    if (r2 < 1e-6f) return;  // r < 1e-3: pos on tgt, nothing to orbit
    float r = sqrtf(r2);
    float h = atan2f(x, z) + yaw;
    float s = y / r;
    float v = asinf(s > 1 ? 1 : s < -1 ? -1 : s) + pitch;
    if (v > 1.4f) v = 1.4f;
    if (v < -1.4f) v = -1.4f;
    float cv = cosf(v);
    pos[0] = tgt[0] + r * cv * sinf(h);
    pos[1] = tgt[1] + r * sinf(v);
    pos[2] = tgt[2] + r * cv * cosf(h);
    uint32_t b0, b2;
    memcpy(&b0, &pos[0], 4);
    memcpy(&b2, &pos[2], 4);
    c->x[8] = b0;
    c->x[10] = b2;
}

int rt_hook(Cpu *c, uint64_t site) {
    if (site == 0x7000b65300ull) {  // MOUSELOOK_ORBIT_SITE: run the site's own instruction after the orbit
        rt_mouselook_orbit(c);
        return 0;
    }
    return 0;
}

// tools/patches.py's SS HD cheat sites: each keeps its own instruction when the menu's setting is off.
int rt_ss_invincible(void) { return g_settings.cheat_invincible; }
float rt_ss_move_speed(void) { return ss_speed(g_settings.cheat_move_speed); }
float rt_ss_run_speed(void) { return ss_speed(g_settings.cheat_run_speed); }
int rt_ss_beetle(void) { return g_settings.cheat_beetle; }
int rt_ss_hit_range(void) { return g_settings.cheat_hit_range; }
float rt_ss_game_speed(void) { return ss_game_speed(g_settings.cheat_game_speed); }
