#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

#ifdef TARGET_WEB
#include <emscripten.h>
#include <emscripten/html5.h>
#endif

#include "sm64.h"

#include "game/memory.h"
#include "audio/external.h"

#include "gfx/gfx_pc.h"

#include "gfx/gfx_opengl.h"
#include "gfx/gfx_direct3d11.h"
#include "gfx/gfx_direct3d12.h"

#include "gfx/gfx_dxgi.h"
#include "gfx/gfx_sdl.h"

#include "audio/audio_api.h"
#include "audio/audio_sdl.h"
#include "audio/audio_null.h"

#include "pc_main.h"
#include "cliopts.h"
#include "configfile.h"
#include "pc/cheats.h"
// HAPUS SAVESTATE: // // HAPUS SAVESTATE: include dihapus
extern float g_LakituZoomDist;
extern int g_ZoomHold;
#include "controller/controller_api.h"
#include "controller/controller_keyboard.h"
#include "controller/controller_touchscreen.h"
#include "fs/fs.h"

#include "game/game_init.h"
#include "game/main.h"
#include "game/thread6.h"

#ifdef DISCORDRPC
#include "pc/discord/discordrpc.h"
#endif


#ifdef __ANDROID__
#include <signal.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
/* v4.1.5: crash log installed from a libmain constructor. SDL calls
 * main_func() directly (getMainFunction), NOT main(), so the old handler
 * installed in main() never ran -- that is why v4.1.4 crashes wrote
 * nothing. Constructor runs at loadLibrary("main"), before SDL main. */
static char sm64_breadcrumb[256] = "stage=libmain-loaded";
static void sm64_write_all(int fd, const char *s) {
    size_t n = 0; while (s[n]) n++;
    while (n) { ssize_t w = write(fd, s, n); if (w <= 0) break; s += w; n -= (size_t)w; }
}
static void sm64_append_log(const char *path, const char *msg) {
    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (fd >= 0) { sm64_write_all(fd, msg); fsync(fd); close(fd); }
}
void sm64_breadcrumb_set(const char *stage) {
    /* plain copy; read by signal handler (best effort) */
    size_t i = 0;
    const char *pre = "stage=";
    while (pre[i] && i < sizeof(sm64_breadcrumb) - 1) { sm64_breadcrumb[i] = pre[i]; i++; }
    size_t j = 0;
    while (stage[j] && i < sizeof(sm64_breadcrumb) - 1) sm64_breadcrumb[i++] = stage[j++];
    sm64_breadcrumb[i] = 0;
    char line[320];
    int n = 0;
    const char *p = "breadcrumb version=4.2.5 ";
    while (p[n]) { line[n] = p[n]; n++; }
    for (size_t k = 0; sm64_breadcrumb[k] && n < (int)sizeof(line) - 2; k++) line[n++] = sm64_breadcrumb[k];
    line[n++] = '\n'; line[n] = 0;
    sm64_append_log("/storage/emulated/0/SuperMario64/crash.log", line);
}
static void sm64_crash_handler(int sig, siginfo_t *info, void *uctx) {
    (void)uctx;
    char buf[640]; int n = 0;
    const char *pre = "\n=== Native crash signal=";
    while (pre[n]) { buf[n] = pre[n]; n++; }
    buf[n++] = '0' + (sig / 10) % 10; buf[n++] = '0' + sig % 10;
    const char *mid = " fault_addr=0x";
    for (int i = 0; mid[i]; i++) buf[n++] = mid[i];
    unsigned long addr = (unsigned long)(info ? info->si_addr : 0);
    char hex[17]; int hi = 0;
    if (!addr) hex[hi++] = '0';
    while (addr) { int d = addr & 0xf; hex[hi++] = d < 10 ? '0' + d : 'a' + d - 10; addr >>= 4; }
    while (hi > 0) buf[n++] = hex[--hi];
    const char *post = " version=4.2.5 ";
    for (int i = 0; post[i]; i++) buf[n++] = post[i];
    for (int i = 0; sm64_breadcrumb[i] && n < (int)sizeof(buf) - 6; i++) buf[n++] = sm64_breadcrumb[i];
    const char *tail = " ===\n";
    for (int i = 0; tail[i]; i++) buf[n++] = tail[i];
    buf[n] = 0;
    sm64_append_log("/storage/emulated/0/SuperMario64/crash.log", buf);
    const char *priv = getenv("SM64_CRASHLOG");
    if (priv && priv[0]) sm64_append_log(priv, buf);
    signal(sig, SIG_DFL);
    raise(sig);
}
static void sm64_install_crash_handler(void) {
    static int done = 0;
    if (done) return;
    done = 1;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = sm64_crash_handler;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGSEGV, &sa, NULL);
    sigaction(SIGBUS, &sa, NULL);
    sigaction(SIGILL, &sa, NULL);
    sigaction(SIGFPE, &sa, NULL);
    sigaction(SIGABRT, &sa, NULL);
}
__attribute__((constructor)) static void sm64_early_init(void) {
    sm64_install_crash_handler();
    sm64_breadcrumb_set("libmain-loaded");
}
#endif

#ifdef __ANDROID__
#include <time.h>
/* v4.1.2: frame-drop log -> SuperMario64/framedrop.log.
 * Aggregated per second: worst tick (logic + renders) over threshold,
 * with draw calls/tris, screen state, shaders, resolution scale, so a
 * frame-drop report carries its own cause. Capped/rotated at 256KB. */
extern unsigned long g_perfDrawCalls, g_perfTris;
double g_perfLogicMs=0,g_perfAudioMs=0,g_perfRenderMs=0,g_perfImguiMs=0,g_perfMinimapMs=0,g_perfSleepMs=0,g_perfSwapMs=0;
extern unsigned int g_resolutionScale;
extern int g_shaderCount, g_shaderEnabled[32];
extern char g_shaderNames[32][64];
extern s16 gCurrLevelNum, gCurrCourseNum, gMenuMode, gDialogID;
extern void file_select_get_menu_state(s8 *selectedButtonID, s8 *menuLevel);
static double fd_now_ms(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000.0 + ts.tv_nsec / 1000000.0;
}
static void fd_state(char *out, size_t cap) {
    s8 btn = -99, lvl = -99;
    file_select_get_menu_state(&btn, &lvl);
    const char *screen = "gameplay";
    if (btn >= 7 && btn <= 10) screen = "score-file";       /* SCORE_FILE_A..D */
    else if (btn == 4) screen = "score-menu";
    else if (btn >= 0 && btn <= 3) screen = "file-select";
    else if (btn > 10) screen = "file-submenu";
    else if (gDialogID != -1) screen = "dialog";
    else if (gMenuMode == 1) screen = "pause";
    else if (gMenuMode == 2 || gMenuMode == 3) screen = "save-menu";
    snprintf(out, cap, "%s level=%d course=%d menuBtn=%d menuLvl=%d menuMode=%d dialog=%d",
             screen, gCurrLevelNum, gCurrCourseNum, btn, lvl, gMenuMode, gDialogID);
}
static double fd_worst_parts[7];
static void fd_log_tick(double tick_ms) {
    static double win_start = 0, worst_ms = 0;
    static int frames = 0, drops = 0, header_done = 0;
    static unsigned long worst_draws = 0, worst_tris = 0;
    static char worst_state[160] = "";
    double now = fd_now_ms();
    if (!win_start) win_start = now;
    frames++;
    if (tick_ms > 36.0) drops++;
    if (tick_ms > worst_ms) {
        worst_ms = tick_ms; worst_draws = g_perfDrawCalls; worst_tris = g_perfTris;
        fd_worst_parts[0]=g_perfLogicMs; fd_worst_parts[1]=g_perfAudioMs;
        fd_worst_parts[2]=tick_ms-g_perfLogicMs-g_perfAudioMs-g_perfImguiMs-g_perfSleepMs-g_perfSwapMs; if(fd_worst_parts[2]<0)fd_worst_parts[2]=0; fd_worst_parts[3]=g_perfImguiMs;
        fd_worst_parts[4]=g_perfMinimapMs; fd_worst_parts[5]=g_perfSleepMs;
        fd_worst_parts[6]=g_perfSwapMs;
        fd_state(worst_state, sizeof(worst_state));
    }
    if (now - win_start < 1000.0) return;
    { /* v4.1.5: last-state breadcrumb, flushed+fsynced every second */
        char state[160]; fd_state(state, sizeof(state));
        char line[384];
        snprintf(line, sizeof(line),
                 "breadcrumb version=4.2.5 t=%lld frames=%d worst=%.1fms %s parts logic=%.1f audio=%.1f render=%.1f imgui=%.1f minimap=%.1f sleep=%.1f swap=%.1f\n",
                 (long long)time(NULL), frames, worst_ms, state,
                 fd_worst_parts[0], fd_worst_parts[1], fd_worst_parts[2],
                 fd_worst_parts[3], fd_worst_parts[4], fd_worst_parts[5],
                 fd_worst_parts[6]);
        const char *bp = "/storage/emulated/0/SuperMario64/breadcrumb.log";
        int bfd = open(bp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (bfd >= 0) { sm64_write_all(bfd, line); fsync(bfd); close(bfd); }
        snprintf(sm64_breadcrumb, sizeof(sm64_breadcrumb), "stage=running %s", state);
    }
    if (drops > 0) {
        const char *path = "/storage/emulated/0/SuperMario64/framedrop.log";
        struct stat st;
        if (stat(path, &st) == 0 && st.st_size > 256 * 1024) {
            FILE *t = fopen(path, "w"); if (t) fclose(t); header_done = 0;
        }
        FILE *f = fopen(path, "a");
        if (f) {
            if (!header_done) {
                fprintf(f, "=== framedrop session version=4.2.5 (tick=logic+render(s), budget 33.3ms) ===\n");
                header_done = 1;
            }
            char shaders[256] = ""; int nsh = 0;
            for (int i = 0; i < g_shaderCount && i < 32; i++) if (g_shaderEnabled[i]) {
                size_t u = strlen(shaders);
                snprintf(shaders + u, sizeof(shaders) - u, "%s%s", nsh ? "," : "", g_shaderNames[i]);
                nsh++;
            }
            fprintf(f, "t=%lld worst=%.1fms fps~%.0f frames=%d drops=%d draws=%lu tris=%lu 60fps=%d resScale=%u shaders=%d[%s] %s\n",
                    (long long)time(NULL), worst_ms, worst_ms > 0 ? (config60Fps ? 2000.0 : 1000.0) / worst_ms : 0,
                    frames, drops, worst_draws, worst_tris,
                    config60Fps ? 1 : 0, g_resolutionScale, nsh, shaders, worst_state);
            fprintf(f, "  parts logic=%.1f audio=%.1f render=%.1f imgui=%.1f minimap=%.1f sleep=%.1f swap=%.1f\n",
                    fd_worst_parts[0],fd_worst_parts[1],fd_worst_parts[2],fd_worst_parts[3],
                    fd_worst_parts[4],fd_worst_parts[5],fd_worst_parts[6]);
            fclose(f);
        }
    }
    win_start = now; frames = 0; drops = 0; worst_ms = 0;
    worst_draws = worst_tris = 0; worst_state[0] = 0;
}
#endif

OSMesg D_80339BEC;
OSMesgQueue gSIEventMesgQueue;

s8 gResetTimer;
s8 D_8032C648;
s8 gDebugLevelSelect;
s8 gShowProfiler;
s8 gShowDebugText;

s32 gRumblePakPfs;
struct RumbleData gRumbleDataQueue[3];
struct StructSH8031D9B0 gCurrRumbleSettings;

static struct AudioAPI *audio_api;
static struct GfxWindowManagerAPI *wm_api;
static struct GfxRenderingAPI *rendering_api;

extern void gfx_run(Gfx *commands);
extern void thread5_game_loop(void *arg);
extern void create_next_audio_buffer(s16 *samples, u32 num_samples);
void game_loop_one_iteration(void);

void dispatch_audio_sptask(struct SPTask *spTask) {
}

void set_vblank_handler(s32 index, struct VblankHandler *handler, OSMesgQueue *queue, OSMesg *msg) {
}

static bool inited = false;

#include "game/display.h" // for gGlobalTimer
void send_display_list(struct SPTask *spTask) {
    if (!inited) return;
    gfx_run((Gfx *)spTask->task.t.data_ptr);
}

#ifdef VERSION_EU
#define SAMPLES_HIGH 656
#define SAMPLES_LOW 640
#else
#define SAMPLES_HIGH 544
#define SAMPLES_LOW 528
#endif

static inline void patch_interpolations(void) {
    extern void mtx_patch_interpolated(void);
    extern void patch_screen_transition_interpolated(void);
    extern void patch_title_screen_scales(void);
    extern void patch_interpolated_dialog(void);
    extern void patch_interpolated_hud(void);
    extern void patch_interpolated_paintings(void);
    extern void patch_interpolated_bubble_particles(void);
    extern void patch_interpolated_snow_particles(void);
    mtx_patch_interpolated();
    patch_screen_transition_interpolated();
    patch_title_screen_scales();
    patch_interpolated_dialog();
    patch_interpolated_hud();
    patch_interpolated_paintings();
    patch_interpolated_bubble_particles();
    patch_interpolated_snow_particles();
}

void produce_one_frame(void) {
#ifdef __ANDROID__
    double fd_t0 = fd_now_ms();
    g_perfDrawCalls = 0; g_perfTris = 0;
    g_perfLogicMs=g_perfAudioMs=g_perfRenderMs=g_perfImguiMs=g_perfMinimapMs=g_perfSleepMs=g_perfSwapMs=0;
#endif
    gfx_start_frame();

    const f32 master_mod = (f32)configMasterVolume / 128.0f;
    set_sequence_player_volume(SEQ_PLAYER_LEVEL, (f32)configMusicVolume / 128.0f * master_mod);
    set_sequence_player_volume(SEQ_PLAYER_SFX, (f32)configSfxVolume / 128.0f * master_mod);
    set_sequence_player_volume(SEQ_PLAYER_ENV, (f32)configEnvVolume / 128.0f * master_mod);

#ifdef __ANDROID__
    { double t=fd_now_ms(); game_loop_one_iteration(); thread6_rumble_loop(NULL); g_perfLogicMs=fd_now_ms()-t; }
#else
    game_loop_one_iteration();
    thread6_rumble_loop(NULL);
#endif

#ifdef __ANDROID__
    double fd_audio_t0 = fd_now_ms();
#endif
    int samples_left = audio_api->buffered();
    u32 num_audio_samples = samples_left < audio_api->get_desired_buffered() ? SAMPLES_HIGH : SAMPLES_LOW;
    s16 audio_buffer[SAMPLES_HIGH * 2 * 2];
    /* Audio 60Hz saat 60fps nyala: satu buffer 528/544 frame (16.7ms di
     * 32kHz) digenerate + diqueue sebelum tiap render, jadi submission
     * nyebar 60x/detik, bukan burst 1056/1088 sekali per tick 30Hz.
     * Total sample, tempo sequence, dan pitch tidak berubah: tiap
     * create_next_audio_buffer tetap 4 update sequence, 8 per tick.
     * 60fps mati: dua buffer sekaligus seperti sebelumnya (30Hz). */
    create_next_audio_buffer(audio_buffer, num_audio_samples);
    if (!config60Fps) {
        create_next_audio_buffer(audio_buffer + num_audio_samples * 2, num_audio_samples);
        audio_api->play((u8 *)audio_buffer, 2 * num_audio_samples * 4);
    } else {
        audio_api->play((u8 *)audio_buffer, num_audio_samples * 4);
    }
#ifdef __ANDROID__
    g_perfAudioMs = fd_now_ms() - fd_audio_t0;
    { double t=fd_now_ms(); gfx_end_frame(); g_perfRenderMs += fd_now_ms()-t; }
#else
    gfx_end_frame();
#endif

    // 60fps = render interpolasi di antara 2 tick 30Hz, BUKAN naikin logic.
    // Logic tetap sekali per tick; audio paruh kedua digenerate di sini,
    // 16.7ms setelah paruh pertama, jadi update/submission audio 60Hz
    // tanpa double-speed dan tanpa pitch berubah.
    if (config60Fps) {
#ifdef __ANDROID__
        double fd_audio2_t0 = fd_now_ms();
#endif
        create_next_audio_buffer(audio_buffer + num_audio_samples * 2, num_audio_samples);
        audio_api->play((u8 *)(audio_buffer + num_audio_samples * 2), num_audio_samples * 4);
#ifdef __ANDROID__
        g_perfAudioMs += fd_now_ms() - fd_audio2_t0;
#endif
        gfx_start_frame();
        patch_interpolations();
        send_display_list(gGfxSPTask);
#ifdef __ANDROID__
        { double t=fd_now_ms(); gfx_end_frame(); g_perfRenderMs += fd_now_ms()-t; }
#else
        gfx_end_frame();
#endif
    }
#ifdef __ANDROID__
    fd_log_tick(fd_now_ms() - fd_t0);
#endif
}

void audio_shutdown(void) {
    if (audio_api) {
        if (audio_api->shutdown) audio_api->shutdown();
        audio_api = NULL;
    }
}

void game_deinit(void) {
#ifdef DISCORDRPC
    discord_shutdown();
#endif
    configZoom = g_LakituZoomDist; // Simpen zoom terakhir sebelum save!
    configfile_save(configfile_name());
    controller_shutdown();
    audio_shutdown();
    gfx_shutdown();
    inited = false;
}

void game_exit(void) {
    game_deinit();
#ifndef TARGET_WEB
    exit(0);
#endif
}

#ifdef TARGET_WEB
static void em_main_loop(void) {
}

static void request_anim_frame(void (*func)(double time)) {
    EM_ASM(requestAnimationFrame(function(time) {
        dynCall("vd", $0, [time]);
    }), func);
}

static void on_anim_frame(double time) {
    static double target_time;

    time *= 0.03; // milliseconds to frame count (33.333 ms -> 1)

    if (time >= target_time + 10.0) {
        // We are lagging 10 frames behind, probably due to coming back after inactivity,
        // so reset, with a small margin to avoid potential jitter later.
        target_time = time - 0.010;
    }

    for (int i = 0; i < 2; i++) {
        // If refresh rate is 15 Hz or something we might need to generate two frames
        if (time >= target_time) {
            produce_one_frame();
            target_time = target_time + 1.0;
        }
    }

    if (inited) // only continue if the init flag is still set
        request_anim_frame(on_anim_frame);
}
#endif

#ifdef __ANDROID__
#include "platform.h"
extern const char* SDL_AndroidGetInternalStoragePath();
extern const char* SDL_AndroidGetExternalStoragePath();

void move_to_new_dir(char* file) {
    const char *basedir = SDL_AndroidGetExternalStoragePath();
    char original_loc[SYS_MAX_PATH];
    char new_loc[SYS_MAX_PATH];
    snprintf(original_loc, sizeof(original_loc), "%s/%s", basedir, file);
    snprintf(new_loc, sizeof(new_loc), "%s/%s/%s", basedir, gCLIOpts.GameDir[0] ? gCLIOpts.GameDir : FS_BASEDIR, file);
    rename(original_loc, new_loc);
}

void move_to_new_dir_user(char* file) {
    const char *olddir = SDL_AndroidGetInternalStoragePath();
    const char *basedir = SDL_AndroidGetExternalStoragePath();
    char original_loc[SYS_MAX_PATH];
    char new_loc[SYS_MAX_PATH];
    snprintf(original_loc, sizeof(original_loc), "%s/%s", basedir, file);
    snprintf(new_loc, sizeof(new_loc), "%s/%s/%s", basedir, gCLIOpts.GameDir[0] ? gCLIOpts.GameDir : FS_BASEDIR, file);
    rename(original_loc, new_loc);
}
#endif

void main_func(void) {
#ifdef __ANDROID__
    sm64_install_crash_handler();
    sm64_breadcrumb_set("main_func");
    // Java gate sets SM64_GAMEDIR to the app-private processed res dir
    // (getFilesDir()/res) before libmain loads. Only fall back to the
    // legacy Android/data/.../files/res layout when it is unset.
    const char *env_gamedir = getenv("SM64_GAMEDIR");
    char gamedir[SYS_MAX_PATH];
    if (env_gamedir && env_gamedir[0]) {
        snprintf(gamedir, sizeof(gamedir), "%s", env_gamedir);
    } else {
        //Move old stuff to new path
        const char *basedir = SDL_AndroidGetExternalStoragePath();
        snprintf(gamedir, sizeof(gamedir), "%s/%s", basedir, gCLIOpts.GameDir[0] ? gCLIOpts.GameDir : FS_BASEDIR);
        if (stat(gamedir, NULL) == -1) {
            mkdir(gamedir, 0770);
        }
        move_to_new_dir("sound");
        move_to_new_dir("gfx");
        move_to_new_dir("base.zip");
    }
#else
    const char *gamedir = gCLIOpts.GameDir[0] ? gCLIOpts.GameDir : FS_BASEDIR;
#endif
    const char *userpath = gCLIOpts.SavePath[0] ? gCLIOpts.SavePath : sys_user_path();
    fs_init(sys_ropaths, gamedir, userpath);
#ifdef EXTERNAL_DATA
    // Attract-demo inputs are ROM data, not embedded: load demos/*.bin
    // from the processed res dir if the extractor wrote them.
    { extern void demo_data_load_external(void); demo_data_load_external(); }
#endif
    configfile_load(configfile_name()); // LOAD DARI FILE YANG SAMA KAYAK SAVE! Biar gak ke-reset!
// HAPUS SAVESTATE: // // mkdir savestate AMAN - cek userpath NULL dulu!
// HAPUS SAVESTATE: // { const char *sp = fs_get_write_path("savestate"); if (sp && sp[0]) mkdir(sp, 0777); } // AMAN - pake fs_writepath, bukan userpath dangling!
// HAPUS SAVESTATE: // savestate_init(); // AMAN - slot_path udah cek NULL, init cek path[0]==0!

    // Hacks + Debug GAK KE-SAVE, balik default tiap buka game!
    // Hacks + Debug GAK KE-SAVE, balik default tiap buka game! (AMAN, sesudah configfile_load)
    // Hacks sekarang kesimpan di config, tidak di-reset lagi.
    g_LakituZoomDist = configZoom; // Pake zoom yang udah ke-load, jangan reset ke 800!
    g_ZoomHold = 0;

    if (gCLIOpts.FullScreen == 1)
        configWindow.fullscreen = true;
    else if (gCLIOpts.FullScreen == 2)
        configWindow.fullscreen = false;


    const size_t poolsize = gCLIOpts.PoolSize ? gCLIOpts.PoolSize : DEFAULT_POOL_SIZE;
    u64 *pool = malloc(poolsize);
    if (!pool) sys_fatal("Could not alloc %u bytes for main pool.\n", poolsize);
    main_pool_init(pool, pool + poolsize / sizeof(pool[0]));
    gEffectsMemoryPool = mem_pool_init(0x4000, MEMORY_POOL_LEFT);

    #if defined(WAPI_SDL1) || defined(WAPI_SDL2)
    wm_api = &gfx_sdl;
    #elif defined(WAPI_DXGI)
    wm_api = &gfx_dxgi;
    #else
    #error No window API!
    #endif

    #if defined(RAPI_D3D11)
    rendering_api = &gfx_direct3d11_api;
    # define RAPI_NAME "DirectX 11"
    #elif defined(RAPI_D3D12)
    rendering_api = &gfx_direct3d12_api;
    # define RAPI_NAME "DirectX 12"
    #elif defined(RAPI_GL) || defined(RAPI_GL_LEGACY)
    rendering_api = &gfx_opengl_api;
    # ifdef USE_GLES
    #  define RAPI_NAME "OpenGL ES"
    # else
    #  define RAPI_NAME "OpenGL"
    # endif
    #else
    #error No rendering API!
    #endif

    char window_title[96] =
    "Super Mario 64 EX (" RAPI_NAME ")"
    #ifdef NIGHTLY
    " nightly " GIT_HASH
    #endif
    ;

    sm64_breadcrumb_set("gfx_init");
    gfx_init(wm_api, rendering_api, window_title);
    sm64_breadcrumb_set("gfx_init-done");
    wm_api->set_keyboard_callbacks(keyboard_on_key_down, keyboard_on_key_up, keyboard_on_all_keys_up);
#ifdef TOUCH_CONTROLS
    wm_api->set_touchscreen_callbacks((void *)touch_down, (void *)touch_motion, (void *)touch_up);
#endif

    #if defined(AAPI_SDL1) || defined(AAPI_SDL2)
    if (audio_api == NULL && audio_sdl.init()) 
        audio_api = &audio_sdl;
    #endif

    if (audio_api == NULL) {
        audio_api = &audio_null;
    }

    audio_init();
    sound_init();

    sm64_breadcrumb_set("thread5");
    thread5_game_loop(NULL);
    sm64_breadcrumb_set("first-frame");

    inited = true;

#ifdef EXTERNAL_DATA
    // precache data if needed
    if (configPrecacheRes) {
        fprintf(stdout, "precaching data\n");
        fflush(stdout);
        gfx_precache_textures();
    }
#endif

#ifdef DISCORDRPC
    discord_init();
#endif

#ifdef TARGET_WEB
    emscripten_set_main_loop(em_main_loop, 0, 0);
    request_anim_frame(on_anim_frame);
#else
    while (true) {
        wm_api->main_loop(produce_one_frame);
#ifdef DISCORDRPC
        discord_update_rich_presence();
#endif
    }
#endif
}

int main(int argc, char *argv[]) {
#ifdef __ANDROID__
    sm64_install_crash_handler();
#endif
    parse_cli_opts(argc, argv);
    main_func();
    return 0;
}
