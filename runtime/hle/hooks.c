// Hook points: instructions of the game's code that call into the runtime (tools/patches.py HOOKS). The generated
// code at a hook site runs `rt_hook(c, site)` first; what a hook does lives here, so changing it rebuilds the app,
// not the game code.
//
// rt_hook returns 0: run the site's own instruction, 1: the hook did it all, 2..: jump to the site's targets
// (HOOKS[site][1], in order).
<<<<<<< HEAD
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
=======
>>>>>>> 34c9c211c7e01db86fbddb2811e9f2e249f8bb3a
#include "../cpu.h"
#include "../rt.h"
#include "../settings.h"
#include "ss_cheats.h"

<<<<<<< HEAD
// Native mouse look (tools/patches.py HOOKS at 0x7000b55eb0, f_7000b51e38's polar->position conversion). The frame's
// mouse motion (g_mouse_dyaw/g_mouse_dpitch, fed by runtime/hle/input.c, zeroed here) is added to the stack pitch/yaw
// before they are converted to the camera position, so it turns the camera 1:1 with no easing and persists across
// frames (next frame re-derives the angles from the written position).
extern float g_mouse_dyaw, g_mouse_dpitch;  // runtime/hle/input.c
extern int game_in_play(void);              // runtime/hle/warp.c

// Mouselook polar injection at f_7000b51e38's L_7000b55eb0 (the polar->position conversion). The function works in
// distance/pitch/yaw on the stack (sp+0x158/0x15c/0x160); adding the frame's mouse delta here, before the conversion,
// persists (next frame re-derives angles from the written position) with no easing applied to it.
static void rt_mouselook_polar(Cpu *c) {
    if (!game_in_play()) { g_mouse_dyaw = g_mouse_dpitch = 0; return; }  // clear stale deltas off-play so no jump on return
    float *pitch = (float *)(uintptr_t)(c->sp + 0x15c);
    float *yaw   = (float *)(uintptr_t)(c->sp + 0x160);
    *yaw   = remainderf(*yaw + g_mouse_dyaw * 57.29578f, 360.0f);
    *pitch = fmaxf(-60.0f, fminf(60.0f, *pitch + g_mouse_dpitch * 57.29578f));
    g_mouse_dyaw = g_mouse_dpitch = 0;
}

int rt_hook(Cpu *c, uint64_t site) {
    if (site == 0x7000b55eb0ull) {  // MOUSELOOK_POLAR_SITE: add mouse pitch/yaw before f_7000b51e38's polar->position
        rt_mouselook_polar(c);
        return 0;
    }
=======
// SS has no hook sites yet (tools/patches.py HOOKS is empty): a new one gets its own name in the patch table and a
// case here.
int rt_hook(Cpu *c, uint64_t site) {
    (void)c, (void)site;
>>>>>>> 34c9c211c7e01db86fbddb2811e9f2e249f8bb3a
    return 0;
}

// tools/patches.py's SS HD cheat sites: each keeps its own instruction when the menu's setting is off.
int rt_ss_invincible(void) { return g_settings.cheat_invincible; }
float rt_ss_move_speed(void) { return ss_speed(g_settings.cheat_move_speed); }
float rt_ss_run_speed(void) { return ss_speed(g_settings.cheat_run_speed); }
int rt_ss_beetle(void) { return g_settings.cheat_beetle; }
int rt_ss_hit_range(void) { return g_settings.cheat_hit_range; }
float rt_ss_game_speed(void) { return ss_game_speed(g_settings.cheat_game_speed); }
