#include <pthread.h>
#ifdef WAPI_SDL2

#ifdef __MINGW32__
#define FOR_WINDOWS 1
#else
#define FOR_WINDOWS 0
#endif

#if FOR_WINDOWS
#define GLEW_STATIC
#include <GL/glew.h>
#include <SDL2/SDL.h>
#define GL_GLEXT_PROTOTYPES 1
#include <SDL2/SDL_opengl.h>
#else
#include <SDL2/SDL.h>
#define GL_GLEXT_PROTOTYPES 1

#ifdef OSX_BUILD
#include <SDL2/SDL_opengl.h>
#else
#include <SDL2/SDL_opengles2.h>
#endif

#endif // End of OS-Specific GL defines

#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <unistd.h>
#include <sched.h>

#include "gfx_window_manager_api.h"
#include "gfx_screen_config.h"
extern void imgui_menu_init(void *window, void *gl_context);
extern void imgui_menu_frame(void);
extern void imgui_menu_process_event(void *event);
extern bool imgui_wants_capture(void);
extern void imgui_menu_toggle(void);
bool g_imgui_fullscreen = false;
#include "../pc_main.h"
#include "../configfile.h"
#include "../cliopts.h"

#include "src/pc/controller/controller_keyboard.h"
#include "src/pc/controller/controller_touchscreen.h"

// TODO: figure out if this shit even works
#ifdef VERSION_EU
# define FRAMERATE 25
#else
# define FRAMERATE 30
#endif

#ifdef __ANDROID__
extern int render_multiplier;
#endif

static SDL_Window *wnd;
static SDL_GLContext ctx = NULL;
static int inverted_scancode_table[512];

static kb_callback_t kb_key_down = NULL;
static kb_callback_t kb_key_up = NULL;
static void (*kb_all_keys_up)(void) = NULL;
static void (*touch_down_callback)(void* event);
static void (*touch_motion_callback)(void* event);
static void (*touch_up_callback)(void* event);

// whether to use timer for frame control
static bool use_timer = true;
// time between consequtive game frames, in perf counter ticks
static double frame_time = 0.0; // set in init()
// GetPerformanceFrequency
static double perf_freq = 0.0;

// Jarak antar RENDER, bukan antar tick logic. Tick tetep 30Hz;
// mode 60fps render 2x per tick (asli + interpolasi), jadi 1/60.
static void gfx_sdl_update_frame_time(void) {
    if (perf_freq > 0.0)
        frame_time = perf_freq / (config60Fps ? (2 * FRAMERATE) : FRAMERATE);
}

const SDL_Scancode windows_scancode_table[] = {
  /*  0                        1                            2                         3                            4                     5                            6                            7  */
  /*  8                        9                            A                         B                            C                     D                            E                            F  */
  SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_ESCAPE,         SDL_SCANCODE_1,           SDL_SCANCODE_2,              SDL_SCANCODE_3,       SDL_SCANCODE_4,              SDL_SCANCODE_5,              SDL_SCANCODE_6,          /* 0 */
  SDL_SCANCODE_7,              SDL_SCANCODE_8,              SDL_SCANCODE_9,           SDL_SCANCODE_0,              SDL_SCANCODE_MINUS,   SDL_SCANCODE_EQUALS,         SDL_SCANCODE_BACKSPACE,      SDL_SCANCODE_TAB,        /* 0 */

  SDL_SCANCODE_Q,              SDL_SCANCODE_W,              SDL_SCANCODE_E,           SDL_SCANCODE_R,              SDL_SCANCODE_T,       SDL_SCANCODE_Y,              SDL_SCANCODE_U,              SDL_SCANCODE_I,          /* 1 */
  SDL_SCANCODE_O,              SDL_SCANCODE_P,              SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET,   SDL_SCANCODE_RETURN,  SDL_SCANCODE_LCTRL,          SDL_SCANCODE_A,              SDL_SCANCODE_S,          /* 1 */

  SDL_SCANCODE_D,              SDL_SCANCODE_F,              SDL_SCANCODE_G,           SDL_SCANCODE_H,              SDL_SCANCODE_J,       SDL_SCANCODE_K,              SDL_SCANCODE_L,              SDL_SCANCODE_SEMICOLON,  /* 2 */
  SDL_SCANCODE_APOSTROPHE,     SDL_SCANCODE_GRAVE,          SDL_SCANCODE_LSHIFT,      SDL_SCANCODE_BACKSLASH,      SDL_SCANCODE_Z,       SDL_SCANCODE_X,              SDL_SCANCODE_C,              SDL_SCANCODE_V,          /* 2 */

  SDL_SCANCODE_B,              SDL_SCANCODE_N,              SDL_SCANCODE_M,           SDL_SCANCODE_COMMA,          SDL_SCANCODE_PERIOD,  SDL_SCANCODE_SLASH,          SDL_SCANCODE_RSHIFT,         SDL_SCANCODE_PRINTSCREEN,/* 3 */
  SDL_SCANCODE_LALT,           SDL_SCANCODE_SPACE,          SDL_SCANCODE_CAPSLOCK,    SDL_SCANCODE_F1,             SDL_SCANCODE_F2,      SDL_SCANCODE_F3,             SDL_SCANCODE_F4,             SDL_SCANCODE_F5,         /* 3 */

  SDL_SCANCODE_F6,             SDL_SCANCODE_F7,             SDL_SCANCODE_F8,          SDL_SCANCODE_F9,             SDL_SCANCODE_F10,     SDL_SCANCODE_NUMLOCKCLEAR,   SDL_SCANCODE_SCROLLLOCK,     SDL_SCANCODE_HOME,       /* 4 */
  SDL_SCANCODE_UP,             SDL_SCANCODE_PAGEUP,         SDL_SCANCODE_KP_MINUS,    SDL_SCANCODE_LEFT,           SDL_SCANCODE_KP_5,    SDL_SCANCODE_RIGHT,          SDL_SCANCODE_KP_PLUS,        SDL_SCANCODE_END,        /* 4 */

  SDL_SCANCODE_DOWN,           SDL_SCANCODE_PAGEDOWN,       SDL_SCANCODE_INSERT,      SDL_SCANCODE_DELETE,         SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_NONUSBACKSLASH, SDL_SCANCODE_F11,        /* 5 */
  SDL_SCANCODE_F12,            SDL_SCANCODE_PAUSE,          SDL_SCANCODE_UNKNOWN,     SDL_SCANCODE_LGUI,           SDL_SCANCODE_RGUI,    SDL_SCANCODE_APPLICATION,    SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,    /* 5 */

  SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,     SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_F13,     SDL_SCANCODE_F14,            SDL_SCANCODE_F15,            SDL_SCANCODE_F16,        /* 6 */
  SDL_SCANCODE_F17,            SDL_SCANCODE_F18,            SDL_SCANCODE_F19,         SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,    /* 6 */

  SDL_SCANCODE_INTERNATIONAL2, SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,     SDL_SCANCODE_INTERNATIONAL1, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN,    /* 7 */
  SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_INTERNATIONAL4, SDL_SCANCODE_UNKNOWN,     SDL_SCANCODE_INTERNATIONAL5, SDL_SCANCODE_UNKNOWN, SDL_SCANCODE_INTERNATIONAL3, SDL_SCANCODE_UNKNOWN,        SDL_SCANCODE_UNKNOWN     /* 7 */
};

const SDL_Scancode scancode_rmapping_extended[][2] = {
    {SDL_SCANCODE_KP_ENTER, SDL_SCANCODE_RETURN},
    {SDL_SCANCODE_RALT, SDL_SCANCODE_LALT},
    {SDL_SCANCODE_RCTRL, SDL_SCANCODE_LCTRL},
    {SDL_SCANCODE_KP_DIVIDE, SDL_SCANCODE_SLASH},
    //{SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_CAPSLOCK}
};

const SDL_Scancode scancode_rmapping_nonextended[][2] = {
    {SDL_SCANCODE_KP_7, SDL_SCANCODE_HOME},
    {SDL_SCANCODE_KP_8, SDL_SCANCODE_UP},
    {SDL_SCANCODE_KP_9, SDL_SCANCODE_PAGEUP},
    {SDL_SCANCODE_KP_4, SDL_SCANCODE_LEFT},
    {SDL_SCANCODE_KP_6, SDL_SCANCODE_RIGHT},
    {SDL_SCANCODE_KP_1, SDL_SCANCODE_END},
    {SDL_SCANCODE_KP_2, SDL_SCANCODE_DOWN},
    {SDL_SCANCODE_KP_3, SDL_SCANCODE_PAGEDOWN},
    {SDL_SCANCODE_KP_0, SDL_SCANCODE_INSERT},
    {SDL_SCANCODE_KP_PERIOD, SDL_SCANCODE_DELETE},
    {SDL_SCANCODE_KP_MULTIPLY, SDL_SCANCODE_PRINTSCREEN}
};

#define IS_FULLSCREEN() ((SDL_GetWindowFlags(wnd) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0)

static inline void sys_sleep(const uint64_t us) {
    // TODO: not everything has usleep()
    usleep(us);
}

int g_sdlWinW = 1280;
int g_sdlWinH = 720;
static int test_vsync(void) {
    // Even if SDL_GL_SetSwapInterval succeeds, it doesn't mean that VSync actually works.
    // A 60 Hz monitor should have a swap interval of 16.67 milliseconds.
    // Try to detect the length of a vsync by swapping buffers some times.
    // Since the graphics card may enqueue a fixed number of frames,
    // first send in four dummy frames to hopefully fill the queue.
    // This method will fail if the refresh rate is changed, which, in
    // combination with that we can't control the queue size (i.e. lag)
    // is a reason this generic SDL2 backend should only be used as last resort.

    for (int i = 0; i < 8; ++i)
        SDL_GL_SwapWindow(wnd);

    Uint32 start = SDL_GetTicks();
    SDL_GL_SwapWindow(wnd);
    SDL_GL_SwapWindow(wnd);
    SDL_GL_SwapWindow(wnd);
    SDL_GL_SwapWindow(wnd);
    Uint32 end = SDL_GetTicks();

    const float average = 4.0 * 1000.0 / (end - start);

#ifndef __ANDROID__
    if (average > 27.0f && average < 33.0f) return 1;
    if (average > 57.0f && average < 63.0f) return 2;
    if (average > 86.0f && average < 94.0f) return 3;
    if (average > 115.0f && average < 125.0f) return 4;
    if (average > 234.0f && average < 246.0f) return 8;

    return 0;
#else
    /*Android's vsync seems finicky but timer based sync seems unusable too.
     * I think vsync does kind of work but not half-vsync and stuff like that.
     * Let's try to render multiple times if neccessary to lower the framerate.
     * I don't think this is a great solution but it works.
     * On SGI models, turning vsync off will help with framerate, but the best is 60fps patch.
     * The actual solution would be to render or copy the buffer to a texture
     * and then render that to the screen.*/
    // Layar 60Hz + 60fps: multiplier 1, karena produce_one_frame sendiri
    // udah render 2x. Kalo tetep 2 kayak mode 30fps, 1 tick jadi
    // 4x swap = stutter / setengah speed. Layar 120Hz: multiplier 2.
    const int target = config60Fps ? 60 : 30;
    render_multiplier = (int)((average + target / 2) / target);
    if (render_multiplier < 1)
        render_multiplier = 1;
    if (render_multiplier > 4)
        render_multiplier = 4;
    printf("display ~%.1fHz, target %dfps, render_multiplier %d\n", average, target, render_multiplier);

    return 1;
#endif
}

static inline void gfx_sdl_set_vsync(const bool enabled) {
    gfx_sdl_update_frame_time();
    if (enabled) {
        // try to detect refresh rate
        SDL_GL_SetSwapInterval(1);
#ifdef __ANDROID__
        // test_vsync di Android sekalian ngitung render_multiplier,
        // jadi harus selalu dipanggil walau ada --syncframes.
        const int vblanks = test_vsync();
#else
        const int vblanks = gCLIOpts.SyncFrames ? (int)gCLIOpts.SyncFrames : test_vsync();
#endif
        if (vblanks) {
#ifdef __ANDROID__
            // 60fps: tiap render cukup nunggu 1 vblank (2 render = 33ms).
            // Dikunci 2 kayak dulu bikin 1 tick 66ms: game lambat,
            // audio kehabisan buffer terus pecah. 30fps tetep 2.
            const int swap_interval = config60Fps ? 1 : 2;
            printf("determined swap interval: %d\n", swap_interval);
            SDL_GL_SetSwapInterval(swap_interval);
            use_timer = false;
            return;
#else
            // vblanks = vblank per tick 30Hz. Mode 60fps render 2x,
            // jadi per render setengahnya. Monitor 30Hz gak bisa 60fps,
            // jatuh ke timer sync di bawah.
            const int swap_interval = config60Fps ? vblanks / 2 : vblanks;
            if (swap_interval >= 1 && (!config60Fps || vblanks % 2 == 0)) {
                printf("determined swap interval: %d\n", swap_interval);
                SDL_GL_SetSwapInterval(swap_interval);
                use_timer = false;
                return;
            }
            printf("refresh rate gak habis dibagi 60, falling back to timer sync\n");
#endif
        } else {
            printf("could not determine swap interval, falling back to timer sync\n");
        }
    }

    use_timer = true;
    SDL_GL_SetSwapInterval(0);
}

static void gfx_sdl_set_fullscreen(void) {
    if (configWindow.reset)
        configWindow.fullscreen = false;
    if (configWindow.fullscreen == IS_FULLSCREEN())
        return;
    if (configWindow.fullscreen) {
        SDL_SetWindowFullscreen(wnd, SDL_WINDOW_FULLSCREEN_DESKTOP);
        SDL_ShowCursor(SDL_DISABLE);
    } else {
        SDL_SetWindowFullscreen(wnd, 0);
        SDL_ShowCursor(SDL_ENABLE);
        configWindow.exiting_fullscreen = true;
    }
}

static void gfx_sdl_reset_dimension_and_pos(void) {
    if (configWindow.exiting_fullscreen)
        configWindow.exiting_fullscreen = false;

    if (configWindow.reset) {
        configWindow.x = WAPI_WIN_CENTERPOS;
        configWindow.y = WAPI_WIN_CENTERPOS;
        configWindow.w = DESIRED_SCREEN_WIDTH;
        configWindow.h = DESIRED_SCREEN_HEIGHT;
        configWindow.reset = false;
    } else if (!configWindow.settings_changed) {
        return;
    }

    int xpos = (configWindow.x == WAPI_WIN_CENTERPOS) ? SDL_WINDOWPOS_CENTERED : configWindow.x;
    int ypos = (configWindow.y == WAPI_WIN_CENTERPOS) ? SDL_WINDOWPOS_CENTERED : configWindow.y;

    SDL_SetWindowSize(wnd, configWindow.w, configWindow.h);
    SDL_SetWindowPosition(wnd, xpos, ypos);
    // in case vsync changed
    gfx_sdl_set_vsync(configWindow.vsync);
}

static void gfx_sdl_init(const char *window_title) {
    SDL_Init(SDL_INIT_VIDEO);

    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");

    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);

    #ifdef USE_GLES
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);  // These attributes allow for hardware acceleration on RPis.
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    #endif

    //SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
    //SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);

    int xpos = (configWindow.x == WAPI_WIN_CENTERPOS) ? SDL_WINDOWPOS_CENTERED : configWindow.x;
    int ypos = (configWindow.y == WAPI_WIN_CENTERPOS) ? SDL_WINDOWPOS_CENTERED : configWindow.y;

    wnd = SDL_CreateWindow(
        window_title,
        xpos, ypos, configWindow.w, configWindow.h,
        SDL_WINDOW_OPENGL | SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE
    );
    ctx = SDL_GL_CreateContext(wnd);
    if (wnd && ctx) imgui_menu_init(wnd, ctx);

    gfx_sdl_set_vsync(configWindow.vsync);

    gfx_sdl_set_fullscreen();

    perf_freq = SDL_GetPerformanceFrequency();
    gfx_sdl_update_frame_time();

    for (size_t i = 0; i < sizeof(windows_scancode_table) / sizeof(SDL_Scancode); i++) {
        inverted_scancode_table[windows_scancode_table[i]] = i;
    }

    for (size_t i = 0; i < sizeof(scancode_rmapping_extended) / sizeof(scancode_rmapping_extended[0]); i++) {
        inverted_scancode_table[scancode_rmapping_extended[i][0]] = inverted_scancode_table[scancode_rmapping_extended[i][1]] + 0x100;
    }

    for (size_t i = 0; i < sizeof(scancode_rmapping_nonextended) / sizeof(scancode_rmapping_nonextended[0]); i++) {
        inverted_scancode_table[scancode_rmapping_nonextended[i][0]] = inverted_scancode_table[scancode_rmapping_nonextended[i][1]];
        inverted_scancode_table[scancode_rmapping_nonextended[i][1]] += 0x100;
    }
}

static void gfx_sdl_main_loop(void (*run_one_game_iter)(void)) {
    run_one_game_iter();
}

static void gfx_sdl_get_dimensions(uint32_t *width, uint32_t *height) {
    // Dimensi = drawable size device beneran (resolusi asli layar),
    // BUKAN ukuran window logis yang bisa lebih rendah (640x480).
    // 100% resolution scale = native device, tidak di-cap di bawahnya.
    int dw = 0, dh = 0;
    SDL_GL_GetDrawableSize(wnd, &dw, &dh);
    if (dw > 0 && dh > 0) { g_sdlWinW = dw; g_sdlWinH = dh; }
    if (width) *width = (uint32_t)g_sdlWinW;
    if (height) *height = (uint32_t)g_sdlWinH;
}

static int translate_scancode(int scancode) {
    if (scancode < 512) {
        return inverted_scancode_table[scancode];
    } else {
        return 0;
    }
}

static void gfx_sdl_onkeydown(int scancode) {
    if (kb_key_down)
        kb_key_down(translate_scancode(scancode));

    const Uint8 *state = SDL_GetKeyboardState(NULL);

    if (state[SDL_SCANCODE_LALT] && state[SDL_SCANCODE_RETURN]) {
        configWindow.fullscreen = !configWindow.fullscreen;
        configWindow.settings_changed = true;
    }
}

static void gfx_sdl_onkeyup(int scancode) {
    if (kb_key_up)
        kb_key_up(translate_scancode(scancode));
}

#ifdef TOUCH_CONTROLS
static void gfx_sdl_fingerdown(SDL_TouchFingerEvent sdl_event) {
    struct TouchEvent event;
    event.x = sdl_event.x;
    event.y = sdl_event.y;
    event.touchID = sdl_event.fingerId + 1;
    if (touch_down_callback != NULL) {
        touch_down_callback((void*)&event);
    }
}

static void gfx_sdl_fingermotion(SDL_TouchFingerEvent sdl_event) {
    struct TouchEvent event;
    event.x = sdl_event.x;
    event.y = sdl_event.y;
    event.touchID = sdl_event.fingerId + 1;
    if (touch_motion_callback != NULL) {
        touch_motion_callback((void*)&event);
    }
}

static void gfx_sdl_fingerup(SDL_TouchFingerEvent sdl_event) {
    struct TouchEvent event;
    event.x = sdl_event.x;
    event.y = sdl_event.y;
    event.touchID = sdl_event.fingerId + 1;
    if (touch_up_callback != NULL) {
        touch_up_callback((void*)&event);
    }
}
#endif

static void gfx_sdl_handle_events(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        imgui_menu_process_event(&event); // Biar ImGui bisa klik / drag / slider!
        switch (event.type) {
#ifndef TARGET_WEB
            // Scancodes are broken in Emscripten SDL2: https://bugzilla.libsdl.org/show_bug.cgi?id=3259
            case SDL_KEYDOWN:
                gfx_sdl_onkeydown(event.key.keysym.scancode);
                break;
            case SDL_KEYUP:
                gfx_sdl_onkeyup(event.key.keysym.scancode);
                break;
#endif
#ifdef TOUCH_CONTROLS
	    case SDL_FINGERDOWN:
                gfx_sdl_fingerdown(event.tfinger);
                break;
	    case SDL_FINGERMOTION:
                gfx_sdl_fingermotion(event.tfinger);
                break;
	    case SDL_FINGERUP:
                gfx_sdl_fingerup(event.tfinger);
                break;
#endif
            case SDL_WINDOWEVENT: // TODO: Check if this makes sense to be included in the Web build
                if (!IS_FULLSCREEN()) {
                    switch (event.window.event) {
                        case SDL_WINDOWEVENT_MOVED:
                            if (!configWindow.exiting_fullscreen) {
                                if (event.window.data1 >= 0) configWindow.x = event.window.data1;
                                if (event.window.data2 >= 0) configWindow.y = event.window.data2;
                            }
                            break;
                        case SDL_WINDOWEVENT_SIZE_CHANGED:
                            configWindow.w = event.window.data1;
                            configWindow.h = event.window.data2;
                            break;
                    }
                }
                break;
            case SDL_QUIT:
                game_exit();
                break;
        }
    }

    if (configWindow.settings_changed) {
        gfx_sdl_set_fullscreen();
        gfx_sdl_reset_dimension_and_pos();
        configWindow.settings_changed = false;
    }
}

static void gfx_sdl_set_keyboard_callbacks(kb_callback_t on_key_down, kb_callback_t on_key_up, void (*on_all_keys_up)(void)) {
    kb_key_down = on_key_down;
    kb_key_up = on_key_up;
    kb_all_keys_up = on_all_keys_up;
}

static void gfx_sdl_set_touchscreen_callbacks(void (*down)(void* event), void (*motion)(void* event), void (*up)(void* event)) {
    touch_down_callback = down;
    touch_motion_callback = motion;
    touch_up_callback = up;
}

static bool gfx_sdl_start_frame(void) {
    // Dulu ini ngebandingin SDL_GetTicks() (milidetik) sama frame_time
    // (tick performance counter, ~33 juta): hasilnya ngaco, frame bisa
    // ke-drop acak. Frame ke-drop = gak ada swap = gak ada pacing,
    // tick berikutnya langsung jalan: itu sumber stutter + speed naik.
    // Pacing udah diurus swap interval / timer di swap_buffers_begin,
    // jadi di sini selalu render.
    return true;
}

static inline void sync_framerate_with_timer(void) {
    // Deadline tetap per render. Cara lama ngitung rata-rata 1 detik:
    // habis frame telat, frame berikutnya ngebut tanpa sleep buat
    // ngejar rata-rata, gambarnya jadi judder dan audio gak rata.
    // Di sini kalo telat lebih dari 1 frame, deadline di-reset,
    // gak ada burst catch-up.
    static double next_deadline = 0.0;
    const double now = SDL_GetPerformanceCounter();
    if (next_deadline == 0.0 || now > next_deadline + frame_time) {
        next_deadline = now + frame_time;
        return;
    }
    if (now < next_deadline) {
        /* v4.1.5: hybrid pacing but BOUNDED. v4.1.4 spun on
         * sched_yield() until the deadline with no escape: if the
         * perf counter/deadline is ever bogus (freq unset, counter
         * stall) that is an infinite busy loop at startup = apparent
         * instant crash/ANR with no signal, so nothing in crash.log.
         * Now: sanity-check freq/deadline, coarse sleep, then spin at
         * most ~2ms of wall time / 200k yields, then give up. */
        if (perf_freq <= 0.0 || frame_time <= 0.0 ||
            next_deadline - now > perf_freq * 0.05) {
            next_deadline = now + (frame_time > 0.0 ? frame_time : 0.0);
            return;
        }
        double remain_us = (next_deadline - now) / perf_freq * 1000000.0;
        if (remain_us > 2500.0)
            sys_sleep((uint64_t)(remain_us - 1000.0));
        const double spin_end = SDL_GetPerformanceCounter() + perf_freq * 0.002;
        for (int i = 0; i < 200000; i++) {
            const double t = SDL_GetPerformanceCounter();
            if (t >= next_deadline || t >= spin_end) break;
            sched_yield();
        }
    }
    next_deadline += frame_time;
}

extern double g_perfImguiMs, g_perfSleepMs, g_perfSwapMs;
static void gfx_sdl_swap_buffers_begin(void) {
#ifdef __ANDROID__
    Uint64 t0 = SDL_GetPerformanceCounter();
    imgui_menu_frame();
    Uint64 t1 = SDL_GetPerformanceCounter();
    if (use_timer) sync_framerate_with_timer();
    Uint64 t2 = SDL_GetPerformanceCounter();
    SDL_GL_SwapWindow(wnd);
    Uint64 t3 = SDL_GetPerformanceCounter();
    double f = perf_freq > 0 ? 1000.0 / perf_freq : 0;
    g_perfImguiMs += (t1 - t0) * f;
    g_perfSleepMs += (t2 - t1) * f;
    g_perfSwapMs  += (t3 - t2) * f;
#else
    imgui_menu_frame();
    if (use_timer) sync_framerate_with_timer();
    SDL_GL_SwapWindow(wnd);
#endif
}

static void gfx_sdl_swap_buffers_end(void) {
}

static double gfx_sdl_get_time(void) {
    return 0.0;
}


static void gfx_sdl_shutdown(void) {
    if (SDL_WasInit(0)) {
        if (ctx) { SDL_GL_DeleteContext(ctx); ctx = NULL; }
        if (wnd) { SDL_DestroyWindow(wnd); wnd = NULL; }
        SDL_Quit();
    }
}

struct GfxWindowManagerAPI gfx_sdl = {
    gfx_sdl_init,
    gfx_sdl_set_keyboard_callbacks,
    gfx_sdl_set_touchscreen_callbacks,
    gfx_sdl_main_loop,
    gfx_sdl_get_dimensions,
    gfx_sdl_handle_events,
    gfx_sdl_start_frame,
    gfx_sdl_swap_buffers_begin,
    gfx_sdl_swap_buffers_end,
    gfx_sdl_get_time,
    gfx_sdl_shutdown
};

#endif // BACKEND_WM
