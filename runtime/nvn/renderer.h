// Interface between the NVN executor (renderer.m) and the Metal plumbing (metal.m).
#pragma once
#ifdef __OBJC__
#import <Metal/Metal.h>
void renderer_init(id<MTLDevice> dev);
id<MTLCommandQueue> renderer_queue(void);
id<MTLTexture> renderer_texture(NvnTexture *t, id<MTLBlitCommandEncoder> blit, bool for_render);
MTLPixelFormat renderer_pixel_format(uint32_t nvn_format);
bool renderer_format_alpha_one(uint32_t nvn_format);
extern id<MTLBuffer> g_guest_buffer;
extern uint64_t g_guest_buffer_base;

// Per-frame 3D scene camera & depth capture for MetalFX temporal upscaling.
typedef struct {
    double vp[16];          // unjittered Proj * View (row-major)
    float view[16];         // camera View (row-major, row 3 = {0,0,0,1})
    float zn, zf;
    float jx, jy;           // Halton jitter applied to this frame (render pixels)
    bool depth_minus_one;
    bool depth_reversed;
    bool flip_y;
    bool valid;
    uint8_t temporal_mode;  // 0 = off, 1 = temporal upscale, 2 = native AA / dynamic temporal (per-frame snapshot)
    NvnTexture *depth;
    id<MTLTexture> depth_tex;
    id<MTLTexture> pre_ui_tex;  // 3D scene snapshot before 2D UI/text draws (prevents temporal un-jitter on text)
} MtlMotionCap;
bool renderer_motion_take(MtlMotionCap *out);
void metalfx_temporal_output_size(uint32_t *w, uint32_t *h);
void renderer_note_present_cb(id<MTLCommandBuffer> c);
#endif
#include <SDL3/SDL_events.h>

bool renderer_is_gpu_owned(NvnTexture *t);
void renderer_flush(void);  // finish all recorded GPU work
bool renderer_origin_lower_left(void);
const char *renderer_stats(void);
bool renderer_format_is_depth(uint32_t f);
bool renderer_format_has_stencil(uint32_t f);
void renderer_mark_gpu_owned(NvnTexture *t);
void input_handle_event(const SDL_Event *e);
void input_rumble_poll(void);
void input_rumble_stop(void);
void input_rumble_shutdown(void);  // input_rumble_stop + RenHDrum released: before every exit while playing
void input_led_poll(void);  // controller light: UI thread, after input_rumble_poll
void input_led_stop(void);
bool input_user_blocked(const SDL_Event *e);
void input_cursor_event(const SDL_Event *e);  // hide the mouse cursor on pad / key play, show it on mouse use
void input_cursor_show(void);  // a menu opened: the pointer is a pointer again, shown before the mouse moves
bool input_mouse_captured(void);  // the mouse steers the game (camera / sword): the window grabs it (relative mode)
// g_settings.bg_input -> SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS (before SDL_Init, and again when the setting
// changes: SDL reads the hint live)
void input_apply_background(void);
void input_load_user_mappings(void);  // after SDL_Init: the data root's gamecontrollerdb.txt, if there is one
