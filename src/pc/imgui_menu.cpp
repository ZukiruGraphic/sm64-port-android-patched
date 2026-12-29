#include <string>
#include <stdio.h>
#include <stdlib.h>
#include <utility>
#include <math.h>
#include "ic_delete_rgba.h"
#include "kFontInter.h"
#include "kFontJetBrainsNerdIcons.h"
#include "joystick_tex_rgba.h"
#include <GLES2/gl2.h>
#include "imgui.h"
#include "imgui_icon_ext.h"
#include "npc_icons.h" // icon profil NPC dibundel di APK (keputusan Shizeu:
// biar tidak hilang di HP lain), glyph cuma fallback icon 0.
#include "imgui_internal.h" // ClearActiveID: lepas item pas touch release
#include "imgui_impl_sdl2.h"
#include "imgui_impl_opengl3.h"
#include <SDL.h>
#include "surface_terrains.h" // SURFACE_*/TERRAIN_* buat warna minimap
extern "C" {
#include "pc/configfile.h"
#include "pc/cheats.h"
static bool g_showShaderWindow = false;
extern char g_shaderNames[32][64];
extern int g_shaderCount;
extern int g_shaderEnabled[32];
extern int g_shaderActive;
extern char g_shaderFs[32][16384];
extern void post_shader_reload(void);
extern void post_shader_scan(void);
extern const char *sys_exe_path(void);
extern const char *fs_get_write_path(const char *path);
// HAPUS SAVESTATE: include dihapus
}

static bool g_imgui_visible = false;
static bool g_showDialogLog = false;
static bool g_imgui_show_demo = false;
static int g_tab = 0;
static char sToast[64] = "";
static float sToastTimer = 0;

// Free cam drag - langsung ke game, bukan cheat
// Kamera tetep bisa digeser walau ImGui kebuka, buat debug rendering
extern "C" float g_camDragYaw = 0.0f;
extern "C" void touchscreen_set_held(int button, int down);
extern "C" int gameplay_active(void);
// Satu tombol bisa ditahan beberapa jari; held lepas cuma kalau
// jari terakhirnya lepas/geser keluar. ID jari pertama bisa 0,
// sentinel selalu -1.
static SDL_FingerID s_actFingers[3][8];
static int s_actFingerCount[3] = {0, 0, 0};
static bool act_finger_has(int i, SDL_FingerID f) {
    for (int k = 0; k < s_actFingerCount[i]; k++) if (s_actFingers[i][k] == f) return true;
    return false;
}
static void act_finger_add(int i, SDL_FingerID f) {
    if (!act_finger_has(i, f) && s_actFingerCount[i] < 8)
        s_actFingers[i][s_actFingerCount[i]++] = f;
}
static void act_finger_remove(int i, SDL_FingerID f) {
    for (int k = 0; k < s_actFingerCount[i]; k++)
        if (s_actFingers[i][k] == f) {
            s_actFingers[i][k] = s_actFingers[i][--s_actFingerCount[i]];
            return;
        }
}
// Registry kepemilikan gestur per jari (di controller_touchscreen.c):
// 1 analog, 2 tombol, 3 kamera, 4 HUD, 5 menu, 6 tap.
extern "C" int touchscreen_claim_owner(int touchID, int owner);
extern "C" int touchscreen_owner_of(int touchID);
extern "C" void touchscreen_release_owner(int touchID);
static int finger_touch_id(SDL_FingerID f) { return (int)f + 1; }
static SDL_FingerID s_hudFingerId = (SDL_FingerID)-1; // jari icon HUD (gear/log/pause)
static const int kActMask[3] = {0x8000, 0x4000, 0x2000};
static void action_button_pos(ImVec2 disp, int i, ImVec2 *c, float *r);
static ImVec2 gear_center(ImVec2 disp);
static float gear_radius(ImVec2 disp); extern "C" int g_editButtonMode;
extern "C" int g_snapGrid;
extern "C" float g_gridSize;
extern float configLayoutX[7], configLayoutY[7], configLayoutScale[7], configLayoutOpacity[7];
extern float configJoySize, configJoyOpacity;
static int s_layoutSel = 0; // 0=A 1=B 2=Z 3=Analog 4=Log 5=Settings 6=Pause 7=Minimap (locked)
static bool s_toolsMinimized = false;
static ImVec2 s_toolsPos(24, 24), s_toolsSize(640, 640);
static bool s_toolsWasOpen = false; // false = buka berikutnya reset ke posisi default
static SDL_FingerID s_toolsFinger = (SDL_FingerID)-1; // jari pemilik panel Layout Tools
static SDL_FingerID s_layoutFinger = (SDL_FingerID)-1;
static ImVec2 s_layoutStartCenter, s_layoutStartFinger;
static float layout_dp_scale(void){ float sc=ImGui::GetIO().FontGlobalScale; return sc>0?sc:1.0f; }
// Elemen editor digambar persis ukuran HUD aslinya (tidak digedein):
// yang dilihat di editor = yang dipakai pas gameplay.
// PPSSPP TouchControlLayoutScreen: grid origin = screen center, anchor =
// control center, snap = center + trunc((pos-center)/grid)*grid (fmod
// toward center, bukan round/floor). Grid dalam dp, default 16, 2..256.
static ImVec2 layout_snap(ImVec2 pos, ImVec2 disp){
    if(!g_snapGrid) return pos;
    float sc=layout_dp_scale(); float g=g_gridSize; if(g<2)g=2; if(g>256)g=256;
    ImVec2 c(disp.x*0.5f/sc, disp.y*0.5f/sc); ImVec2 q(pos.x/sc,pos.y/sc);
    q.x=c.x+truncf((q.x-c.x)/g)*g; q.y=c.y+truncf((q.y-c.y)/g)*g;
    return ImVec2(q.x*sc,q.y*sc);
}
static float minimap_radius(ImVec2 disp);
static float minimap_top_padding(ImVec2 disp);
static float hud_right_padding(ImVec2 disp);
static void layout_element_pos(ImVec2 disp,int i,ImVec2*c,float*r){
    if(i==7){ // Minimap: posisi/skala gameplay persis, dikunci di editor
        *r=minimap_radius(disp);
        *c=ImVec2(disp.x-*r-hud_right_padding(disp), *r+minimap_top_padding(disp));
        return;
    }
    if(i<3){ action_button_pos(disp,i,c,r); return; }
    if(i==3){
        *r=120.0f*configJoySize;
        *c=(configLayoutX[3]>=0&&configLayoutY[3]>=0)?ImVec2(configLayoutX[3]*disp.x,configLayoutY[3]*disp.y):ImVec2(disp.x*0.18f,disp.y*0.75f);
        return;
    }
    // 4=chat log, 5=settings gear, 6=pause. Default: log, settings,
    // pause left-to-right below minimap (posisi lama persis).
    ImVec2 center=gear_center(disp); float R=gear_radius(disp);
    if(i==4) *c=ImVec2(center.x-R*4.0f-28.0f,center.y);
    else if(i==5) *c=ImVec2(center.x-R*2.0f-14.0f,center.y);
    else *c=center;
    if(configLayoutX[i]>=0&&configLayoutY[i]>=0)
        *c=ImVec2(configLayoutX[i]*disp.x,configLayoutY[i]*disp.y);
    *r=R*configLayoutScale[i];
}
static void layout_save(void){ configfile_save(configfile_name()); }

static float hud_right_padding(ImVec2 disp);
extern "C" float g_camDragPitch = 0.0f;
extern float configSensH;
extern float configSensV;
extern float configAnalogSens;
extern int configInvertY;
extern int configInvertX;
extern int configAnalogAutoCenter;
extern "C" float g_LakituZoomDist;
extern float configZoom; // Zoom Lakitu dari Z+ / Z- baru, bukan DPad game
extern "C" int g_ZoomHold; // -1 = Z- tahan, 0 = diam, 1 = Z+ tahan
static float s_lastFingerX = -1;
static float s_camDxSmooth = 0, s_camDySmooth = 0; // filter drag, biar geser halus
static SDL_FingerID s_camFingerId = (SDL_FingerID)-1; // Jari kamera, biar gak ketimpa jari joystick
static float s_lastFingerY = -1;

extern "C" {
extern bool g_imgui_fullscreen;

void imgui_menu_init(SDL_Window *window, void *gl_context) {
    if (!window || !gl_context) return;
    SDL_GL_MakeCurrent(window, gl_context);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "1");
    SDL_SetHint(SDL_HINT_MOUSE_TOUCH_EVENTS, "1");
    float ddpi = 400.0f;
    if (SDL_GetDisplayDPI(0, &ddpi, NULL, NULL) != 0) ddpi = 400.0f;
    if (ddpi <= 0) ddpi = 400.0f;
    float scale = ddpi / 160.0f;
    if (scale < 1.6f) scale = 1.6f;
    if (scale > 2.1f) scale = 2.1f;
    io.FontGlobalScale = scale;
    // Font utama Inter (glyph Latin Extended + simbol/panah lengkap),
    // icon Nerd Font dari JetBrains khusus glyph icon PUA-nya aja (merge).
    {
        static const ImWchar glyphRanges[] = {
            0x0020, 0x024F, 0x2000, 0x2BFF, 0xFE00, 0xFE0F, 0,
        };
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        io.Fonts->AddFontFromMemoryTTF((void*)kFontInter, (int)sizeof(kFontInter),
                                       18.0f, &cfg, glyphRanges);
        static const ImWchar nerdRanges[] = {
            0xE000, 0xE0FF, 0xE200, 0xE2A9, 0xE700, 0xE7C5,
            0xEA60, 0xEBEB, 0xF000, 0xF2E0, 0xF300, 0xF375,
            0xF400, 0xF4A9, 0,
        };
        ImFontConfig iconCfg;
        iconCfg.FontDataOwnedByAtlas = false;
        iconCfg.MergeMode = true;
        iconCfg.PixelSnapH = true;
        iconCfg.GlyphMinAdvanceX = 18.0f;
        io.Fonts->AddFontFromMemoryTTF((void*)kFontJetBrainsNerdIcons,
                                       (int)sizeof(kFontJetBrainsNerdIcons),
                                       18.0f, &iconCfg, nerdRanges);
        // Atlas dibangun backend OpenGL3 pas init, jangan Build manual.
    }
    ImGui::StyleColorsDark();
    // Tampilan pengaturan game: panel gelap rounded, aksen biru, baris lega.
    {
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowRounding = 18.0f;
        st.ChildRounding = 14.0f;
        st.FrameRounding = 10.0f;
        st.GrabRounding = 10.0f;
        st.ScrollbarRounding = 10.0f;
        st.WindowBorderSize = 1.0f;
        st.FrameBorderSize = 0.0f;
        st.WindowPadding = ImVec2(12, 10);
        st.FramePadding = ImVec2(9, 6);
        st.ItemSpacing = ImVec2(10, 10);
        st.ScrollbarSize = 20.0f;
        ImVec4* c = st.Colors;
        c[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.09f, 0.13f, 0.97f);
        c[ImGuiCol_ChildBg] = ImVec4(0.10f, 0.13f, 0.18f, 1.00f);
        c[ImGuiCol_Border] = ImVec4(0.25f, 0.35f, 0.50f, 0.60f);
        c[ImGuiCol_FrameBg] = ImVec4(0.16f, 0.20f, 0.28f, 1.00f);
        c[ImGuiCol_FrameBgHovered] = ImVec4(0.20f, 0.27f, 0.38f, 1.00f);
        c[ImGuiCol_FrameBgActive] = ImVec4(0.24f, 0.34f, 0.48f, 1.00f);
        c[ImGuiCol_TitleBg] = ImVec4(0.10f, 0.14f, 0.22f, 1.00f);
        c[ImGuiCol_TitleBgActive] = ImVec4(0.13f, 0.20f, 0.32f, 1.00f);
        c[ImGuiCol_Button] = ImVec4(0.16f, 0.32f, 0.55f, 1.00f);
        c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.42f, 0.68f, 1.00f);
        c[ImGuiCol_ButtonActive] = ImVec4(0.28f, 0.52f, 0.80f, 1.00f);
        c[ImGuiCol_Header] = ImVec4(0.16f, 0.32f, 0.55f, 0.85f);
        c[ImGuiCol_HeaderHovered] = ImVec4(0.22f, 0.42f, 0.68f, 0.95f);
        c[ImGuiCol_HeaderActive] = ImVec4(0.28f, 0.52f, 0.80f, 1.00f);
        c[ImGuiCol_CheckMark] = ImVec4(0.45f, 0.85f, 1.00f, 1.00f);
        c[ImGuiCol_SliderGrab] = ImVec4(0.35f, 0.65f, 1.00f, 1.00f);
        c[ImGuiCol_SliderGrabActive] = ImVec4(0.55f, 0.80f, 1.00f, 1.00f);
        c[ImGuiCol_Separator] = ImVec4(0.25f, 0.35f, 0.50f, 0.50f);
    }
    ImGui::GetStyle().ScaleAllSizes(scale);
    io.ConfigFlags |= ImGuiConfigFlags_IsTouchScreen;
    // Drag badan/background window tidak memindah window: pindah cuma
    // dari title bar. Window lain NoMove/NoTitleBar, jadi ini cuma
    // berpengaruh ke Layout Tools (scroll-nya cuma dari scrollbar).
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImGui_ImplSDL2_InitForOpenGL(window, gl_context);
    ImGui_ImplOpenGL3_Init("#version 100");
}

static SDL_FingerID s_menuFingerId = (SDL_FingerID)-1; // jari yang lagi megang menu ImGui


void imgui_menu_process_event(void *ev) {
    SDL_Event *event = (SDL_Event*)ev;
    ImGuiIO &io = ImGui::GetIO();
    // Navigasi sistem back (Android AC_BACK / Escape): nutup
    // window paling atas dulu, terakhir pause menu game.
    if (event->type == SDL_KEYDOWN
        && (event->key.keysym.sym == SDLK_AC_BACK
            || event->key.keysym.sym == SDLK_ESCAPE)) {
        extern bool g_showShaderWindow;
        { if(g_editButtonMode){ g_editButtonMode=0; s_toolsWasOpen=false; s_toolsFinger=(SDL_FingerID)-1; io.MouseDown[0]=false; layout_save(); return; } }
        if (g_showShaderWindow) { g_showShaderWindow = false; return; }
        if (g_showDialogLog) { g_showDialogLog = false; return; }
        if (g_imgui_visible) { g_imgui_visible = false; return; }
        { extern int gBackClosePause;
          extern int gameplay_active(void);
          extern void touchscreen_pulse_button(int);
          if (gameplay_active()) {
              // Lagi gameplay, tidak pause: back = buka pause menu
              // (START), bukan buka pengaturan ImGui.
              touchscreen_pulse_button(0x1000); // START_BUTTON
          } else {
              gBackClosePause = 1; // pause screen yang konsumsi
          } }
        return;
    }
    // Screen pilih act/course intro ("BIG BOB-OMB ON THE SUMMIT"):
    // tap di mana saja = A, biar screen-nya lanjut/ketutup. Dulu
    // cuma bisa pakai tombol A/START/B fisik, di touch jadi stuck.
    { extern unsigned int gActSelectorFrame;
      extern unsigned int gGlobalTimer;
      extern int g_cutsceneTouchDialog;
      extern unsigned int g_cutsceneTouchFrame;
      int dialogAktif = g_cutsceneTouchDialog
          && gGlobalTimer - g_cutsceneTouchFrame <= 10;
      if (event->type == SDL_FINGERDOWN && !g_imgui_visible
          && !g_showDialogLog && !dialogAktif && gActSelectorFrame != 0
          && gGlobalTimer - gActSelectorFrame <= 10) {
          extern void touchscreen_pulse_button(int);
          touchscreen_pulse_button(0x8000); // A_BUTTON
      } }
    // Dialog tap di level SDL: state dialog asli (gDialogID), bypass
    // flag freshness cutscene. Tap di mana saja pas dialog = advance,
    // di-queue level-game, di-consume render_dialog_entries.
    { extern short gDialogID;
      extern short gMenuMode;
      if (event->type == SDL_FINGERDOWN && !g_imgui_visible
          && !g_showDialogLog && gDialogID != -1 && gMenuMode == -1) {
          extern void touchscreen_queue_dialog_advance(void);
          touchscreen_queue_dialog_advance();
      } }
    // Pause menu native: touch control continuous scroll + klik item.
    // Ronde perbaikan scroll halaman kastil: sentinel jari -1 (fingerId
    // SDL bisa 0, sentinel 0 bikin jari nyangkut dan scroll mati),
    // jari baru selalu ambil alih (finger-up yang hilang tidak
    // mengunci scroll), sensitivitas 1 halaman per ~6% tinggi layar
    // (dulu 3.5% terlalu liar), maks 2 halaman per event motion biar
    // tidak loncat, clamp halaman 0..15 (dulu 25, di luar jumlah
    // course bikin render nyangkut di halaman invalid).
    { extern short gMenuMode;
      if (gMenuMode == 1 && !g_imgui_visible && !g_showDialogLog
          && (event->type == SDL_FINGERDOWN
              || event->type == SDL_FINGERMOTION
              || event->type == SDL_FINGERUP)) {
          static float s_pauseAnchorY = 0.0f, s_pauseStartY = 0.0f;
          static float s_pauseAccum = 0.0f;
          static long long s_pauseFinger = -1;
          extern signed char gDialogLineNum;
          extern signed char gDialogBoxState;
          extern int gBackClosePause;
          extern int gPauseTouchScrollDir;
          extern void menu_touch_scroll_sound(void);
          const float kStep = 0.06f;
          // Kastil (HORIZONTAL=2): halaman course 0..15.
          // Course (VERTICAL=1): pilihan Continue/Exit 1..2.
          int lo = (gDialogBoxState == 2) ? 0 : 1;
          int hi = (gDialogBoxState == 2) ? 15 : 2;
          if (event->type == SDL_FINGERDOWN) {
              if (s_pauseFinger != -1) return;
              touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 5);
              s_pauseFinger = (long long) event->tfinger.fingerId;
              s_pauseAnchorY = s_pauseStartY = event->tfinger.y;
              s_pauseAccum = 0.0f;
          } else if (event->type == SDL_FINGERMOTION
                     && (long long) event->tfinger.fingerId == s_pauseFinger) {
              s_pauseAccum += event->tfinger.y - s_pauseAnchorY;
              s_pauseAnchorY = event->tfinger.y;
              int steps = 0;
              while (s_pauseAccum > kStep && steps < 2) {
                  signed char before = gDialogLineNum;
                  // Kastil wrap kayak vanilla (-1->secret, 16->0):
                  // clamp di ujung bikin halaman terasa terkunci.
                  if (gDialogLineNum < hi) gDialogLineNum++;
                  else if (gDialogBoxState == 2) gDialogLineNum = (signed char) lo;
                  if (gDialogLineNum != before) {
                      gPauseTouchScrollDir = 1;
                      menu_touch_scroll_sound();
                  }
                  s_pauseAccum -= kStep; steps++;
              }
              while (s_pauseAccum < -kStep && steps < 2) {
                  signed char before = gDialogLineNum;
                  if (gDialogLineNum > lo) gDialogLineNum--;
                  else if (gDialogBoxState == 2) gDialogLineNum = (signed char) hi;
                  if (gDialogLineNum != before) {
                      gPauseTouchScrollDir = -1;
                      menu_touch_scroll_sound();
                  }
                  s_pauseAccum += kStep; steps++;
              }
              // Sisa accum berlebih dibuang biar tidak ngejar loncat
              // pas jari berhenti (kontrol, bukan fling liar).
              if (s_pauseAccum > kStep) s_pauseAccum = kStep;
              if (s_pauseAccum < -kStep) s_pauseAccum = -kStep;
          } else if (event->type == SDL_FINGERUP
                     && (long long) event->tfinger.fingerId == s_pauseFinger) {
              s_pauseFinger = -1;
              touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
              s_pauseAccum = 0.0f;
              // Tap tanpa geser jauh = klik item terpilih.
              if (fabsf(event->tfinger.y - s_pauseStartY) < 0.02f)
                  gBackClosePause = 1;
          }
      } }
    // Save menu course-complete (SAVE & CONTINUE / SAVE & QUIT /
    // SAVE & EXIT GAME / CONTINUE, DON'T SAVE): gMenuMode 2/3, state
    // VERTICAL (1), pilihan gDialogLineNum 1..4. Dulu tidak ada handler
    // sama sekali (pause cuma mode 1, dialog cuma mode -1, tombol aksi
    // HUD mati pas cutscene) jadi menu ini mustahil disentuh.
    // Drag vertikal = scroll pilihan kontinu (clamp 1..4 kayak
    // handle_menu_scrolling asli, tidak wrap). Tap di baris item =
    // pilih + konfirmasi item itu; tap di luar baris = konfirmasi
    // pilihan sekarang. Baris item di koordinat game 320x240:
    // y=86,66,46,26 (render_save_confirmation(100,86,...,20)), pusat
    // glyph ~y+8, jadi fraksi layar dari atas pusat baris pertama
    // 1-(86+8)/240=0.608, jarak antar baris 20/240=0.0833.
    { extern short gMenuMode;
      extern signed char gDialogBoxState;
      if ((gMenuMode == 2 || gMenuMode == 3) && gDialogBoxState == 1
          && !g_imgui_visible && !g_showDialogLog
          && (event->type == SDL_FINGERDOWN
              || event->type == SDL_FINGERMOTION
              || event->type == SDL_FINGERUP)) {
          static float s_saveAnchorY = 0.0f, s_saveStartX = 0.0f, s_saveStartY = 0.0f;
          static long long s_saveFinger = -1;
          extern signed char gDialogLineNum;
          extern int gSaveTouchConfirm;
          extern void menu_touch_scroll_sound(void);
          if (event->type == SDL_FINGERDOWN) {
              if (s_saveFinger != -1) return;
              touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 5);
              s_saveFinger = (long long) event->tfinger.fingerId;
              s_saveAnchorY = s_saveStartY = event->tfinger.y;
              s_saveStartX = event->tfinger.x;
          } else if (event->type == SDL_FINGERMOTION
                     && (long long) event->tfinger.fingerId == s_saveFinger) {
              float dy = event->tfinger.y - s_saveAnchorY;
              while (dy > 0.035f) { // drag ke bawah: pilihan turun
                  if (gDialogLineNum < 4) { gDialogLineNum++; menu_touch_scroll_sound(); }
                  s_saveAnchorY += 0.035f; dy -= 0.035f;
              }
              while (dy < -0.035f) { // drag ke atas: pilihan naik
                  if (gDialogLineNum > 1) { gDialogLineNum--; menu_touch_scroll_sound(); }
                  s_saveAnchorY -= 0.035f; dy += 0.035f;
              }
          } else if (event->type == SDL_FINGERUP
                     && (long long) event->tfinger.fingerId == s_saveFinger) {
              s_saveFinger = -1;
              touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
              // Tap tanpa geser jauh = konfirmasi.
              if (fabsf(event->tfinger.y - s_saveStartY) < 0.02f
                  && fabsf(event->tfinger.x - s_saveStartX) < 0.03f) {
                  float fy = event->tfinger.y;
                  float rowTop = 0.608f - 0.0833f * 0.5f; // tepi atas baris 1
                  if (fy >= rowTop && fy < rowTop + 0.0833f * 4.0f) {
                      int row = (int)((fy - rowTop) / 0.0833f) + 1;
                      if (row < 1) row = 1;
                      if (row > 4) row = 4;
                      gDialogLineNum = (signed char) row;
                  }
                  gSaveTouchConfirm = 1;
              }
          }
      } }
    if (event->type == SDL_FINGERDOWN || event->type == SDL_FINGERMOTION || event->type == SDL_FINGERUP) {
        int w = 0, h = 0;
        SDL_Window *win = SDL_GetWindowFromID(event->tfinger.windowID);
        if (win) SDL_GetWindowSize(win, &w, &h);
        if (w == 0) { w = (int)io.DisplaySize.x; h = (int)io.DisplaySize.y; }
        {
          if (g_editButtonMode) {
              ImVec2 disp((float)w,(float)h);
              float px=event->tfinger.x*w, py=event->tfinger.y*h;
              bool inTools = px>=s_toolsPos.x && px<=s_toolsPos.x+s_toolsSize.x && py>=s_toolsPos.y && py<=s_toolsPos.y+s_toolsSize.y;
              // Jari yang mulai di panel = pemilik panel sampai lepas,
              // walau geser keluar panel (scrollbar di tepi kanan dan
              // slider gampang kepleset keluar). Jari lain tetap bisa
              // drag elemen di layar bersamaan.
              if (s_toolsFinger!=(SDL_FingerID)-1 && event->tfinger.fingerId==s_toolsFinger) {
                  io.MousePos=ImVec2(px,py);
                  if(event->type==SDL_FINGERDOWN) io.MouseDown[0]=true;
                  if(event->type==SDL_FINGERUP){ io.MouseDown[0]=false; s_toolsFinger=(SDL_FingerID)-1; touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId)); }
                  ImGui_ImplSDL2_ProcessEvent(event); return;
              }
              if (inTools && s_layoutFinger==(SDL_FingerID)-1) {
                  if (event->type==SDL_FINGERDOWN) {
                      if (s_toolsFinger!=(SDL_FingerID)-1) return; // panel sudah dipegang jari lain
                      touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 5);
                      s_toolsFinger=event->tfinger.fingerId;
                      io.MousePos=ImVec2(px,py); io.MouseDown[0]=true;
                      ImGui_ImplSDL2_ProcessEvent(event); return;
                  }
                  return; // motion/up tanpa down di panel: bukan gestur panel
              }
              if(event->type==SDL_FINGERDOWN && s_layoutFinger==(SDL_FingerID)-1){
                  for(int i=7;i>=0;i--){ if(i==3&&configAnalogAutoCenter) continue; ImVec2 c; float r; layout_element_pos(disp,i,&c,&r);
                      float dx=px-c.x, dy=py-c.y;
                      float hitR2=r*r*(i==7?1.0f:1.44f); // minimap hitbox persis lingkarannya
                      if(dx*dx+dy*dy<=hitR2){
                          if(i==7){ s_layoutSel=7; break; } // minimap locked: cuma kepilih, drag tidak pernah mulai
                          touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 2); s_layoutSel=i; s_layoutFinger=event->tfinger.fingerId; s_layoutStartCenter=c; s_layoutStartFinger=ImVec2(px,py); break; } }
              } else if(event->type==SDL_FINGERMOTION && event->tfinger.fingerId==s_layoutFinger){
                  ImVec2 pos(s_layoutStartCenter.x+(px-s_layoutStartFinger.x), s_layoutStartCenter.y+(py-s_layoutStartFinger.y));
                  pos=layout_snap(pos,disp);
                  if(pos.x<0)pos.x=0; if(pos.x>disp.x)pos.x=disp.x;
                  if(pos.y<0)pos.y=0; if(pos.y>disp.y)pos.y=disp.y;
                  configLayoutX[s_layoutSel]=pos.x/disp.x; configLayoutY[s_layoutSel]=pos.y/disp.y;
              } else if(event->type==SDL_FINGERUP && event->tfinger.fingerId==s_layoutFinger){
                  s_layoutFinger=(SDL_FingerID)-1; touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId)); layout_save();
              }
              io.MousePos=ImVec2(px,py); io.MouseDown[0]=false;
              return;
          } }
        // Menu kebuka = SEMUA sentuhan punya menu. Jari pertama yang
        // nekan jadi jari menu; jari lain diabaikan total biar tidak
        // nimpa MousePos/MouseDown (scroll loncat) dan tidak bocor
        // jadi move/camera di luar menu.
        if (g_imgui_visible || g_showDialogLog) {
            if (event->type == SDL_FINGERDOWN && s_menuFingerId == (SDL_FingerID)-1) {
                touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 5);
                s_menuFingerId = event->tfinger.fingerId;
            }
            if (event->tfinger.fingerId != s_menuFingerId) return;
            io.MousePos = ImVec2(event->tfinger.x * w, event->tfinger.y * h);
            if (event->type == SDL_FINGERDOWN) io.MouseDown[0] = true;
            if (event->type == SDL_FINGERUP) {
                io.MouseDown[0] = false;
                s_menuFingerId = (SDL_FingerID)-1;
                touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
            }
            // Kamera/move dimatikan total selama menu kebuka.
            if (s_camFingerId != (SDL_FingerID)-1) touchscreen_release_owner(finger_touch_id(s_camFingerId));
            s_camFingerId = (SDL_FingerID)-1; s_lastFingerX = -1; s_lastFingerY = -1;
            g_camDragYaw = 0; g_camDragPitch = 0;
            ImGui_ImplSDL2_ProcessEvent(event);
            return;
        }
        s_menuFingerId = (SDL_FingerID)-1;
        // Mouse ImGui cuma milik jari HUD/menu. Jari analog/kamera/
        // tombol TIDAK boleh nimpa MousePos/MouseDown: itu yang bikin
        // jari ketiga membatalkan klik icon dan geser posisi mouse.
        if (event->tfinger.fingerId == s_hudFingerId) {
            io.MousePos = ImVec2(event->tfinger.x * w, event->tfinger.y * h);
            if (event->type == SDL_FINGERUP) {
                io.MouseDown[0] = false;
                s_hudFingerId = (SDL_FingerID)-1;
                touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
                return;
            }
            return;
        }

        // Free cam: drag jari di area game = muter kamera, cuma pas
        // menu ImGui TERTUTUP (menu kebuka ditangani di atas).
        // Tombol aksi A/B/Z: jari di lingkaran = tombol ditahan.
        { extern int gameplay_active(void);
          {
              int gpAktif = gameplay_active();
              ImVec2 disp((float)w, (float)h);
              float px = event->tfinger.x * w, py = event->tfinger.y * h;
              // Jari yang sudah jadi pemilik tombol: konsumsi total,
              // geser keluar = lepas jari itu saja (held tetap kalau
              // jari lain masih nahan tombol yang sama).
              for (int i = 0; i < 3; i++) {
                  if (!act_finger_has(i, event->tfinger.fingerId)) continue;
                  ImVec2 c; float r;
                  action_button_pos(disp, i, &c, &r);
                  float ddx = px - c.x, ddy = py - c.y;
                  if (event->type == SDL_FINGERUP
                      || ddx * ddx + ddy * ddy > r * r * 1.96f) {
                      act_finger_remove(i, event->tfinger.fingerId);
                      if (s_actFingerCount[i] == 0)
                          touchscreen_set_held(kActMask[i], 0);
                      if (event->type == SDL_FINGERUP)
                          touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
                  }
                  return;
              }
              // Sentuhan PERTAMA di dalam tombol = klaim tombol, menang
              // atas zona analog kiri (tombol hasil layout editor bisa
              // di area kiri). Slide-in dari luar tidak pernah klaim:
              // cuma FINGERDOWN yang dicek di sini.
              if (gpAktif && event->type == SDL_FINGERDOWN
                  && touchscreen_owner_of(finger_touch_id(event->tfinger.fingerId)) == 0) {
                  for (int i = 0; i < 3; i++) {
                      ImVec2 c; float r;
                      action_button_pos(disp, i, &c, &r);
                      float ddx = px - c.x, ddy = py - c.y;
                      if (ddx * ddx + ddy * ddy <= r * r * 1.44f) {
                          touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 2);
                          act_finger_add(i, event->tfinger.fingerId);
                          touchscreen_set_held(kActMask[i], 1);
                          return;
                      }
                  }
              }
              // Icon HUD (log/gear/pause): klaim sebagai jari HUD dan
              // satu-satunya yang menggerakkan mouse ImGui, biar tap
              // jari ketiga tetap klik walau analog+kamera ditahan.
              if (gpAktif && event->type == SDL_FINGERDOWN
                  && s_hudFingerId == (SDL_FingerID)-1
                  && touchscreen_owner_of(finger_touch_id(event->tfinger.fingerId)) == 0) {
                  for (int i = 4; i < 7; i++) {
                      ImVec2 c; float R; layout_element_pos(disp, i, &c, &R);
                      float ddx = px - c.x, ddy = py - c.y;
                      if (ddx * ddx + ddy * ddy <= (R + 8) * (R + 8)) {
                          touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 4);
                          s_hudFingerId = event->tfinger.fingerId;
                          io.MousePos = ImVec2(px, py);
                          io.MouseDown[0] = true;
                          return;
                      }
                  }
              }
          } }
        { extern short gMenuMode;
          if (gMenuMode == 1 || gMenuMode == 2 || gMenuMode == 3) { // pause/save menu: kamera mati, drag buat scroll item
              if (s_camFingerId != (SDL_FingerID)-1) touchscreen_release_owner(finger_touch_id(s_camFingerId));
              s_camFingerId = (SDL_FingerID)-1; s_lastFingerX = -1; s_lastFingerY = -1;
              g_camDragYaw = 0; g_camDragPitch = 0;
              return;
          } }
        if (g_editButtonMode) { if (s_camFingerId != (SDL_FingerID)-1) touchscreen_release_owner(finger_touch_id(s_camFingerId)); s_camFingerId = (SDL_FingerID)-1; s_lastFingerX = -1; s_lastFingerY = -1; g_camDragYaw = 0; g_camDragPitch = 0; } // BLOCK: pas edit, drag area kosong jangan jadi jari kamera
        else if (event->type == SDL_FINGERDOWN) {
            // Block 40% kiri buat joystick + bedain jari pake fingerId
            // Kalo jari kamera udah ada, jangan timpa sama jari joystick / jari kedua
            ImVec2 joyC; float joyR; layout_element_pos(ImVec2((float)w,(float)h),3,&joyC,&joyR);
            float joyPx=event->tfinger.x*w-joyC.x, joyPy=event->tfinger.y*h-joyC.y;
            bool joyBlock = configAnalogAutoCenter ? (event->tfinger.x < 0.4f)
                                                   : (joyPx*joyPx+joyPy*joyPy <= joyR*joyR);
            if (joyBlock || s_camFingerId != (SDL_FingerID)-1
                || touchscreen_owner_of(finger_touch_id(event->tfinger.fingerId)) != 0) {
                // Bukan jari kamera (zona analog / kamera sudah ada /
                // jari ini sudah punya owner), biarin
            } else {
                touchscreen_claim_owner(finger_touch_id(event->tfinger.fingerId), 3);
                s_camFingerId = event->tfinger.fingerId;
                s_lastFingerX = event->tfinger.x;
                s_lastFingerY = event->tfinger.y;
            }
        } else if (event->type == SDL_FINGERMOTION && !g_editButtonMode && s_lastFingerX >= 0 && event->tfinger.fingerId == s_camFingerId) { // BLOCK: pas edit, jangan muter kamera
            float dxRaw = event->tfinger.x - s_lastFingerX;
            float dyRaw = event->tfinger.y - s_lastFingerY;
            // LOW-PASS: 55% input baru + 45% lama, ngilangin geter jari, gerakan nyambung walau tick 30Hz
            s_camDxSmooth = s_camDxSmooth * 0.45f + dxRaw * 0.55f;
            s_camDySmooth = s_camDySmooth * 0.45f + dyRaw * 0.55f;
            float dx = s_camDxSmooth;
            float dy = s_camDySmooth;
            g_camDragYaw -= dx * 18000.0f * configSensH * (configInvertX ? -1.0f : 1.0f); // 12000, naik 1.5x dari 8000, biar lebih sensitif! // 8000, dari 80000 kegedean 10x = mental! // 10x (8000*10) // 3x, dikurangi dari 3.5x // 3.5x (8000*3.5), turun dari 30x, 30x kegedean // 30x (8000*30) // x10 (8000*10) // 5x (8000*5)
            g_camDragPitch += dy * 9000.0f * configSensV * (configInvertY ? -1.0f : 1.0f); // 6000, naik 1.5x dari 4000! // 4000, dari 40000! // 10x (4000*10) // 3x, dikurangi dari 3.5x // 3.5x (4000*3.5) // 30x (4000*30) // x10 (4000*10) // 5x (4000*5)
            s_lastFingerX = event->tfinger.x;
            s_lastFingerY = event->tfinger.y;
        } else if (event->type == SDL_FINGERUP) {
            // Cuma reset kalo yang diangkat itu jari kamera, bukan jari joystick
            if (event->tfinger.fingerId == s_camFingerId) {
                s_lastFingerX = -1;
                s_lastFingerY = -1;
                s_camFingerId = (SDL_FingerID)-1; s_camDxSmooth = 0; s_camDySmooth = 0;
                touchscreen_release_owner(finger_touch_id(event->tfinger.fingerId));
            }
        }
    }
    ImGui_ImplSDL2_ProcessEvent(event);
}

// Tombol aksi A/B/Z kanan bawah (gameplay saja). Cluster digeser agak
// ke tengah: tepi kanan cluster (tombol A) dan tepi bawah cluster
// (tombol B) sama-sama inset hud_right_padding() dari tepi layar,
// padding yang sama kayak minimap + tombol settings. Susunan relatif
// A/B/Z dan ukurannya persis kayak sebelumnya, cuma cluster-nya yang
// ditranslasi. Fungsi ini satu-satunya sumber posisi: gambar tombol
// dan hit-test sentuhan dua-duanya lewat sini, jadi selalu sinkron.
static void action_button_pos(ImVec2 disp, int i, ImVec2 *c, float *r) {
    float base = disp.y * 0.085f;
    float pad = hud_right_padding(disp);
    if (i == 0) { *c = ImVec2(disp.x - pad - base, disp.y - pad - base * 1.37f); *r = base; }
    else if (i == 1) { *c = ImVec2(disp.x - pad - base * 2.95f, disp.y - pad - base * 0.82f); *r = base * 0.82f; }
    else { *c = ImVec2(disp.x - pad - base * 2.75f, disp.y - pad - base * 2.77f); *r = base * 0.82f; }
    if (configLayoutX[i] >= 0 && configLayoutY[i] >= 0)
        *c = ImVec2(configLayoutX[i] * disp.x, configLayoutY[i] * disp.y);
    *r *= configLayoutScale[i];
}
static float minimap_radius(ImVec2 disp) {
    float R = disp.y * 0.16f;
    if (R < 90.0f) R = 90.0f;
    if (R > 190.0f) R = 190.0f;
    return R;
}
static float gear_radius(ImVec2 disp) {
    float R = disp.y * 0.045f;
    if (R < 36.0f) R = 36.0f;
    if (R > 52.0f) R = 52.0f;
    return R;
}
// Padding kanan HUD: 22 dari 240 unit tinggi layar (dulu jarak glyph
// kamera/Lakitu ke tepi kanan sebelum HUD itu pindah ke bawah star
// count). Minimap, gear/settings, dan cluster tombol aksi A/B/Z
// (kanan + bawah) pakai padding yang sama.
static float hud_right_padding(ImVec2 disp) {
    return disp.y * (22.0f / 240.0f);
}
// Padding atas minimap = setengah padding atas HUD star/life count:
// glyph HUD di HUD_TOP_Y=209 tinggi 16, tepi atasnya 225 dari 240 unit,
// padding penuhnya 15/240 tinggi layar, setengahnya 7.5/240.
static float minimap_top_padding(ImVec2 disp) {
    return disp.y * (7.5f / 240.0f);
}
static ImVec2 gear_center(ImVec2 disp) {
    // Tombol setting di bawah minimap, padding kanan hud_right_padding,
    // jarak 14dp di bawah minimap (FontGlobalScale ~ faktor dp).
    float R = gear_radius(disp);
    float mapBottom = minimap_top_padding(disp) + minimap_radius(disp) * 2.0f;
    float gap = 14.0f * ImGui::GetIO().FontGlobalScale;
    return ImVec2(disp.x - R - hud_right_padding(disp), mapBottom + gap + R);
}
bool imgui_wants_capture() {
    if (g_editButtonMode) return false; // editor: HUD icon tidak menangkap input
    ImGuiIO &io = ImGui::GetIO();
    if (!g_imgui_visible) {
        ImVec2 p = io.MousePos;
        { extern int gameplay_active(void);
          if (!gameplay_active()) return false; }
        for (int i = 4; i < 7; i++) {
            ImVec2 c; float R; layout_element_pos(io.DisplaySize, i, &c, &R);
            float dx = p.x - c.x, dy = p.y - c.y;
            if (dx * dx + dy * dy <= (R + 8) * (R + 8)) return true;
        }
        return false;
    }
    // Menu kebuka: semua input punya menu, di mana pun jarinya.
    // WantCaptureMouse cuma true pas hover window dan nilainya basi
    // pas event datang, itu yang bikin input bocor ke move/camera.
    return true;
}

void imgui_menu_toggle() { g_imgui_visible = !g_imgui_visible; }
void imgui_show_toast(const char *text) {
    snprintf(sToast, sizeof(sToast), "%s", text);
    sToastTimer = 3.0f;
}
bool imgui_menu_is_visible() { return g_imgui_visible; }
int imgui_menu_open(void) { return (g_imgui_visible || g_showDialogLog) ? 1 : 0; }

// Hitbox tombol close (X title bar) digedein: tombol tak terlihat
// selebar ~1.9x tinggi title bar di pojok kanan atas window, X aslinya
// tetap kelihatan di bawahnya. Panggil tepat sesudah Begin().
static void big_close_hitbox(bool *visible, bool blocked = false) {
    // Layer depan (mis. Shaders di atas Pengaturan) ngeblokir total
    // input layer belakang: hitbox manual ini bypass occlusion ImGui,
    // jadi tanpa guard, satu tap X di window depan ikut nutup window
    // belakang di frame yang sama (hitbox-nya overlap).
    if (blocked) return;
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    // Hitbox close digedein jauh: lebar 3.4x, tinggi 2.4x frame,
    // nempel pojok kanan atas window di atas X aslinya.
    float hitW = ImGui::GetFrameHeight() * 3.4f;
    float hitH = ImGui::GetFrameHeight() * 2.4f;
    // Deteksi klik rect langsung: InvisibleButton ketutup child
    // content yang digambar sesudahnya, jadi susah kena.
    ImVec2 mp = ImGui::GetIO().MousePos;
    if (ImGui::IsMouseClicked(0)
        && mp.x >= wp.x + ws.x - hitW && mp.x <= wp.x + ws.x
        && mp.y >= wp.y && mp.y <= wp.y + hitH)
        *visible = false;
}


// Drag scroll + lerp + fling kayak UI native Android, per window.
// Aturan anti-tabrakan:
// - drag mulai di isi window (bukan item, bukan strip scrollbar)
//   = scroll menu ini, lerp ngejar target, lepas = fling.
// - drag mulai di strip scrollbar = scrollbar bawaan ImGui yang
//   pegang kendali penuh: lerp DIAM total (target disync ke posisi
//   asli tiap frame), walau jari keluar area scrollbar di tengah drag.
// - drag mulai di item interaktif = item menang, lerp diam.
// - blocked=true (window lain lagi di atas) = gestur tidak boleh
//   tembus ke window ini, lerp diam dan target disync.
struct DragScrollState {
    bool dragging = false;
    bool pending = false; // jari nekan, belum lewat touch slop
    float startX = 0.0f, startY = 0.0f, startScroll = 0.0f;
    float target = -1.0f; // -1 = belum sync
    float vel = 0.0f;     // px/detik
};
// Rect slider frame sebelumnya: drag yang mulai di atas slider
// dikunci ke slider kayak scrollbar, keluar area slider pun tetap
// slider yang pegang gestur, tidak tabrakan scroll menu.
static ImVec2 s_sliderRectMin[64], s_sliderRectMax[64];
static int s_sliderRectCount = 0;
static ImVec2 s_sliderRectMinCur[64], s_sliderRectMaxCur[64];
static int s_sliderRectCountCur = 0;
static void register_slider_rect(void) {
    if (s_sliderRectCountCur >= 64) return;
    s_sliderRectMinCur[s_sliderRectCountCur] = ImGui::GetItemRectMin();
    s_sliderRectMaxCur[s_sliderRectCountCur] = ImGui::GetItemRectMax();
    s_sliderRectCountCur++;
}
static bool point_in_slider(ImVec2 mp) {
    for (int i = 0; i < s_sliderRectCount; i++) {
        if (mp.x >= s_sliderRectMin[i].x && mp.x <= s_sliderRectMax[i].x
            && mp.y >= s_sliderRectMin[i].y && mp.y <= s_sliderRectMax[i].y)
            return true;
    }
    return false;
}
static bool slider_float(const char *label, float *v, float mn, float mx,
                         const char *fmt = "%.3f") {
    bool r = ImGui::SliderFloat(label, v, mn, mx, fmt);
    register_slider_rect();
    return r;
}
static bool slider_int(const char *label, int *v, int mn, int mx) {
    bool r = ImGui::SliderInt(label, v, mn, mx);
    register_slider_rect();
    return r;
}
static void drag_scroll_lerp(DragScrollState &st, bool blocked) {
    ImVec2 wp = ImGui::GetWindowPos();
    ImVec2 ws = ImGui::GetWindowSize();
    ImVec2 mp = ImGui::GetIO().MousePos;
    float dt = ImGui::GetIO().DeltaTime;
    if (dt <= 0.0f) dt = 1.0f / 60.0f;
    if (dt > 0.05f) dt = 0.05f;
    float maxScroll = ImGui::GetScrollMaxY();
    if (st.target < 0.0f) st.target = ImGui::GetScrollY();
    float sbStrip = ImGui::GetStyle().ScrollbarSize * 1.6f;
    bool inContent = mp.x >= wp.x && mp.x < wp.x + ws.x - sbStrip
                  && mp.y >= wp.y && mp.y < wp.y + ws.y;
    if (blocked) {
        st.dragging = false;
        st.pending = false;
        st.vel = 0.0f;
        st.target = ImGui::GetScrollY();
        return;
    }
    if (ImGui::IsMouseClicked(0)) {
        // Kandidat scroll dicatat di mana pun di isi window, termasuk
        // di atas item: klik biasa tetap kepicu kalau jari diangkat
        // sebelum lewat touch slop.
        st.pending = inContent && !point_in_slider(mp);
        st.dragging = false;
        st.startX = mp.x;
        st.startY = mp.y;
        st.startScroll = st.target;
        st.vel = 0.0f;
    }
    if (st.pending && ImGui::IsMouseDown(0) && !st.dragging) {
        // Touch slop kayak Android native: geser vertikal melewati
        // slop = item batal (ClearActiveID, klik tidak kepicu pas
        // release), scroll yang ambil alih. Geser horizontal tetap
        // punya slider.
        float dx = mp.x - st.startX;
        float dy = mp.y - st.startY;
        float slop = 10.0f * ImGui::GetIO().FontGlobalScale;
        if (fabsf(dy) > slop && fabsf(dy) > fabsf(dx) * 1.2f) {
            st.dragging = true;
            st.pending = false;
            st.startY = mp.y; // mulai dari sini, tidak loncat
            st.startScroll = st.target;
            ImGui::ClearActiveID();
        }
    }
    if (!ImGui::IsMouseDown(0)) st.pending = false;
    if (ImGui::IsMouseDown(0) && !st.dragging) {
        // Scrollbar / item interaktif lagi dipegang: lerp diam total,
        // target ngikut posisi asli. Ini yang mencegah scrollbar
        // ditarik balik lerp pas jari keluar area scrollbar.
        st.target = ImGui::GetScrollY();
        st.vel = 0.0f;
        return;
    }
    if (st.dragging && ImGui::IsMouseDown(0)) {
        float prevTarget = st.target;
        st.target = st.startScroll - (mp.y - st.startY);
        if (st.target < 0.0f) st.target = 0.0f;
        if (st.target > maxScroll) st.target = maxScroll;
        float instVel = (st.target - prevTarget) / dt;
        st.vel = st.vel * 0.7f + instVel * 0.3f;
    } else {
        st.dragging = false;
        if (fabsf(st.vel) > 1.0f) {
            st.target += st.vel * dt;
            st.vel *= expf(-3.5f * dt);
            if (st.target < 0.0f) { st.target = 0.0f; st.vel = 0.0f; }
            if (st.target > maxScroll) { st.target = maxScroll; st.vel = 0.0f; }
        } else {
            st.vel = 0.0f;
            if (fabsf(ImGui::GetScrollY() - st.target) > maxScroll * 0.5f
                && maxScroll > 0.0f) {
                st.target = ImGui::GetScrollY(); // ganti tab dsb
            }
        }
    }
    float cur = ImGui::GetScrollY();
    float rate = st.dragging ? 18.0f : 12.0f;
    float next = cur + (st.target - cur) * (1.0f - expf(-rate * dt));
    if (fabsf(st.target - next) < 0.5f) next = st.target;
    ImGui::SetScrollY(next);
}

void imgui_menu_frame() {
    // HAPUS SAVESTATE: savestate_tick dihapus
    if (sToastTimer > 0) sToastTimer -= 1.0f/60.0f;
    { extern int gameplay_active(void);
      if (!gameplay_active()) {
          for (int i = 0; i < 3; i++) {
              for (int k = 0; k < s_actFingerCount[i]; k++)
                  touchscreen_release_owner(finger_touch_id(s_actFingers[i][k]));
              s_actFingerCount[i] = 0;
              touchscreen_set_held(kActMask[i], 0);
          }
      } }
    g_imgui_fullscreen = configWindow.fullscreen;
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplSDL2_NewFrame();
    ImGui::NewFrame();
    {
      if (g_editButtonMode) {
        // Layer editor: game + HUD native ori di bawah, frame hitam
        // semi transparan 20% menuhin layar di atasnya, grid di atas
        // frame itu, lalu semua HUD custom (minimap/analog background
        // drawlist sesudah ini + icon/panel foreground) di depan grid.
        // Overlay cuma gambar, tidak menangkap input editor sama sekali.
        ImDrawList* dl = ImGui::GetBackgroundDrawList(); ImVec2 sz=ImGui::GetIO().DisplaySize;
        dl->AddRectFilled(ImVec2(0,0),sz,IM_COL32(0,0,0,51)); // hitam opasitas 20%
        if (g_snapGrid) {
        float step=g_gridSize*layout_dp_scale(); if(step<2)step=2;
        float cx=sz.x*0.5f, cy=sz.y*0.5f;
        for(float x=cx; x<sz.x; x+=step) dl->AddLine(ImVec2(x,0),ImVec2(x,sz.y),IM_COL32(255,255,255,64),1.0f);
        for(float x=cx-step; x>0; x-=step) dl->AddLine(ImVec2(x,0),ImVec2(x,sz.y),IM_COL32(255,255,255,64),1.0f);
        for(float y=cy; y<sz.y; y+=step) dl->AddLine(ImVec2(0,y),ImVec2(sz.x,y),IM_COL32(255,255,255,64),1.0f);
        for(float y=cy-step; y>0; y-=step) dl->AddLine(ImVec2(0,y),ImVec2(sz.x,y),IM_COL32(255,255,255,64),1.0f);
        dl->AddLine(ImVec2(cx,0),ImVec2(cx,sz.y),IM_COL32(255,255,255,180),3.0f);
        dl->AddLine(ImVec2(0,cy),ImVec2(sz.x,cy),IM_COL32(255,255,255,180),3.0f);
        }
      } }
    if (sToastTimer > 0 && sToast[0]) { ImGui::SetNextWindowPos(ImVec2(20, 20), ImGuiCond_Always); ImGui::Begin("##toast", NULL, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize); ImGui::Text("%s", sToast); ImGui::End(); }

    extern double g_perfMinimapMs; double mm_t0 = ImGui::GetTime();
    // MINIMAP LINGKARAN kanan atas: base map + obstacle realtime dari atas
    // (geometri collision), marker entitas, auto-rotate ikut arah kamera.
    {
        struct MinimapTri { float x[3]; float z[3]; float y; int kind; int surfType; int terrain; };
        struct MinimapMarker { float x; float z; int kind; };
        extern int minimap_active(float*, float*, float*, float*, float*, float*);
        extern int minimap_get_tris(MinimapTri*, int, float, float, float);
        extern int minimap_get_markers(MinimapMarker*, int);
        float mx, my, mz, cfx, cfz, myaw;
        if (minimap_active(&mx, &my, &mz, &cfx, &cfz, &myaw)) {
            ImVec2 disp = ImGui::GetIO().DisplaySize;
            float R = minimap_radius(disp);
            // Kanan atas: padding atas = 1/2 star/life, kanan = hud_right_padding.
            ImVec2 C(disp.x - R - hud_right_padding(disp),
                     R + minimap_top_padding(disp));
            const float WORLD_R = 5200.0f;
            float scale = R / WORLD_R;
            float rx = -cfz, rz = cfx; // kanan kamera di bidang XZ
            auto toMap = [&](float wx, float wz) {
                float dx = wx - mx, dz = wz - mz;
                return ImVec2(C.x + (dx * rx + dz * rz) * scale,
                              C.y - (dx * cfx + dz * cfz) * scale);
            };
            ImDrawList* dl = ImGui::GetBackgroundDrawList();
            dl->AddCircleFilled(C, R, IM_COL32(10, 18, 28, 205), 48);
            // Optimasi minimap (BOB/course berat): titik 40-gon clip
            // dihitung SEKALI per frame, bukan cos/sin 80x per tri tepi.
            static ImVec2 circ[40]; static float circR=-1; static ImVec2 circC(-1,-1);
            if (circR != R || circC.x != C.x || circC.y != C.y) {
                for (int e = 0; e < 40; e++) {
                    float a = e * 6.2831853f / 40.0f;
                    circ[e] = ImVec2(C.x + cosf(a) * R, C.y + sinf(a) * R);
                }
                circR = R; circC = C;
            }
            // Clip poligon ke lingkaran (approx 40-gon) biar gak bocor sudut
            auto clipCircle = [&](ImVec2* pts, int npts) {
                static ImVec2 poly[16]; int np = npts; // static: return pointer ke poly, jangan dangling stack
                for (int i = 0; i < npts; i++) poly[i] = pts[i];
                for (int e = 0; e < 40 && np > 0; e++) {
                    ImVec2 p1 = circ[e], p2 = circ[(e + 1) % 40];
                    float ex = p2.x - p1.x, ey = p2.y - p1.y;
                    float cen = ex * (C.y - p1.y) - ey * (C.x - p1.x);
                    ImVec2 out[16]; int no = 0;
                    for (int i = 0; i < np; i++) {
                        ImVec2 cur = poly[i], prv = poly[(i + np - 1) % np];
                        float cc = ex * (cur.y - p1.y) - ey * (cur.x - p1.x);
                        float pc = ex * (prv.y - p1.y) - ey * (prv.x - p1.x);
                        bool curIn = (cen >= 0) ? (cc >= 0) : (cc <= 0);
                        bool prvIn = (cen >= 0) ? (pc >= 0) : (pc <= 0);
                        if (curIn != prvIn && no < 16) {
                            float t = pc / (pc - cc);
                            out[no++] = ImVec2(prv.x + (cur.x - prv.x) * t,
                                               prv.y + (cur.y - prv.y) * t);
                        }
                        if (curIn && no < 16) out[no++] = cur;
                    }
                    np = no;
                    for (int i = 0; i < np; i++) poly[i] = out[i];
                }
                return std::pair<int, ImVec2*>(np, poly);
            };
            // Koleksi tri collision di-cache 10Hz / gerak >200 unit:
            // scan partition + dedupe ribuan surface tiap frame 60fps
            // itu beban CPU terbesar minimap di course. Gambar tetap
            // tiap frame pakai posisi/kamera terkini, jadi map tetap
            // geser+muter halus; tri dinamis refresh 10Hz.
            static MinimapTri tris[8192];
            static int nTri = 0;
            static float cacheX = 1e9f, cacheZ = 1e9f;
            static double cacheT = -1.0;
            double nowT = ImGui::GetTime();
            float cdx = mx - cacheX, cdz = mz - cacheZ;
            if (nowT - cacheT >= 0.1 || cdx * cdx + cdz * cdz > 200.0f * 200.0f) {
                nTri = minimap_get_tris(tris, 8192, mx, mz, WORLD_R);
                cacheX = mx; cacheZ = mz; cacheT = nowT;
            }
            for (int i = 0; i < nTri; i++) {
                ImVec2 pts[3] = { toMap(tris[i].x[0], tris[i].z[0]),
                                  toMap(tris[i].x[1], tris[i].z[1]),
                                  toMap(tris[i].x[2], tris[i].z[2]) };
                // Reject cepat tri di luar lingkaran: dulu tri luar pun
                // masuk clip 40 sisi. BBox + jarak centroid vs radius
                // tri membuang mayoritas tri tepi/luar tanpa clip.
                float minX = pts[0].x, maxX = pts[0].x;
                float minY = pts[0].y, maxY = pts[0].y;
                for (int k = 1; k < 3; k++) {
                    if (pts[k].x < minX) minX = pts[k].x;
                    if (pts[k].x > maxX) maxX = pts[k].x;
                    if (pts[k].y < minY) minY = pts[k].y;
                    if (pts[k].y > maxY) maxY = pts[k].y;
                }
                if (maxX < C.x - R || minX > C.x + R
                    || maxY < C.y - R || minY > C.y + R) continue;
                float cenX = (pts[0].x + pts[1].x + pts[2].x) / 3.0f - C.x;
                float cenY = (pts[0].y + pts[1].y + pts[2].y) / 3.0f - C.y;
                float triR2 = 0.0f;
                bool inside = true;
                for (int k = 0; k < 3; k++) {
                    float ddx = pts[k].x - C.x, ddy = pts[k].y - C.y;
                    if (ddx * ddx + ddy * ddy > R * R) inside = false;
                    float vx = pts[k].x - C.x - cenX, vy = pts[k].y - C.y - cenY;
                    float d2 = vx * vx + vy * vy;
                    if (d2 > triR2) triR2 = d2;
                }
                float cenD2 = cenX * cenX + cenY * cenY;
                float lim = R + sqrtf(triR2);
                if (cenD2 > lim * lim) continue;
                // Tri sub-pixel tidak kelihatan, skip gambarnya.
                float area2 = (pts[1].x - pts[0].x) * (pts[2].y - pts[0].y)
                            - (pts[1].y - pts[0].y) * (pts[2].x - pts[0].x);
                if (area2 < 1.5f && area2 > -1.5f) continue;
                float h = (tris[i].y - my) / 1600.0f;
                if (h < -1.0f) h = -1.0f; if (h > 1.0f) h = 1.0f;
                // Warna obstacle sinkron texture game: collision tidak
                // bawa referensi texture, jadi warna diambil dari
                // terrain area (texture dominan level) + tipe surface
                // khusus (lava/air/es/pasir hisap/dll). Wall = versi
                // tanah/batu lebih gelap dari terrain-nya, floor =
                // warna permukaan level, shading ketinggian tetap.
                //            terrain:        GRASS        STONE        SNOW         SAND         SPOOKY       WATER        SLIDE
                static const int kFloorRGB[7][3] = {{ 74,168, 62},{176,168,152},{232,240,248},{232,204,140},{ 96, 88,108},{ 64,140,200},{196,164,120}};
                static const int kWallRGB [7][3] = {{166,106, 58},{128,118,104},{168,196,224},{196,160, 96},{ 66, 60, 80},{ 48,104,160},{140,112, 80}};
                int terr = tris[i].terrain & 7; if (terr > 6) terr = 0;
                bool wall = (tris[i].kind & 1) != 0;
                bool dyn  = (tris[i].kind & 2) != 0;
                int r = wall ? kWallRGB[terr][0] : kFloorRGB[terr][0];
                int g = wall ? kWallRGB[terr][1] : kFloorRGB[terr][1];
                int b = wall ? kWallRGB[terr][2] : kFloorRGB[terr][2];
                int a = 228;
                switch (tris[i].surfType) {
                    case SURFACE_BURNING:            r = 240; g =  84; b =  32; break; // lava
                    case SURFACE_WATER:
                    case SURFACE_FLOWING_WATER:      r =  56; g = 144; b = 224; a = 215; break;
                    case SURFACE_ICE:                r = 190; g = 230; b = 244; break;
                    case SURFACE_SHALLOW_QUICKSAND:
                    case SURFACE_DEEP_QUICKSAND:
                    case SURFACE_INSTANT_QUICKSAND:
                    case SURFACE_DEEP_MOVING_QUICKSAND:
                    case SURFACE_SHALLOW_MOVING_QUICKSAND:
                    case SURFACE_QUICKSAND:
                    case SURFACE_MOVING_QUICKSAND:
                    case SURFACE_INSTANT_MOVING_QUICKSAND:
                                                     r = 214; g = 178; b = 104; break; // pasir hisap
                    case SURFACE_DEATH_PLANE:        r =  42; g =  42; b =  52; break;
                    case SURFACE_VANISH_CAP_WALLS:   r = 150; g = 200; b = 230; a = 170; break;
                    case SURFACE_SWITCH:             r = 220; g = 180; b =  60; break;
                    case SURFACE_NOT_SLIPPERY:       // dinding panjat: batu
                    case SURFACE_HARD_NOT_SLIPPERY:  r = 150; g = 138; b = 122; break;
                    default: break;
                }
                // Dynamic (platform/objek bergerak): warna terrain
                // diterangin dikit biar kebaca beda dari static,
                // bukan cyan/magenta lagi.
                float shade = 0.84f + (h + 1.0f) * 0.16f; // 0.84..1.16
                if (dyn) shade *= 1.12f;
                r = (int)(r * shade); if (r > 255) r = 255;
                g = (int)(g * shade); if (g > 255) g = 255;
                b = (int)(b * shade); if (b > 255) b = 255;
                ImU32 col = IM_COL32(r, g, b, a);
                if (inside) {
                    dl->AddTriangleFilled(pts[0], pts[1], pts[2], col);
                } else {
                    auto clipped = clipCircle(pts, 3);
                    if (clipped.first >= 3)
                        dl->AddConvexPolyFilled(clipped.second, clipped.first, col);
                }
            }
            // Marker di-cache 10Hz sejajar tri: dulu scan semua object
            // list + ~20 beh_is per objek TIAP frame 60fps, padahal
            // posisi marker tidak berubah secepat itu (apalagi dialog).
            static MinimapMarker marks[512];
            static int nMark = 0;
            static double markCacheT = -1.0;
            if (nowT - markCacheT >= 0.1) {
                nMark = minimap_get_markers(marks, 512);
                markCacheT = nowT;
            }
            for (int i = 0; i < nMark; i++) {
                ImVec2 p = toMap(marks[i].x, marks[i].z);
                float ddx = p.x - C.x, ddy = p.y - C.y;
                float dist = sqrtf(ddx * ddx + ddy * ddy);
                int kind = marks[i].kind;
                if (dist > R - 8.0f) {
                    if (kind != 2 && kind != 3) continue; // boss/objective nempel tepi
                    p.x = C.x + ddx / dist * (R - 10.0f);
                    p.y = C.y + ddy / dist * (R - 10.0f);
                }
                switch (kind) {
                    case 0: dl->AddCircleFilled(p, 4.5f, IM_COL32(235, 45, 45, 255)); break; // musuh
                    case 1: dl->AddCircleFilled(p, 5.0f, IM_COL32(60, 230, 110, 255)); break; // npc
                    case 2: { // boss: diamond magenta gede
                        ImVec2 d[4] = {{p.x, p.y - 10}, {p.x + 8, p.y}, {p.x, p.y + 10}, {p.x - 8, p.y}};
                        dl->AddConvexPolyFilled(d, 4, IM_COL32(255, 0, 200, 255));
                        dl->AddPolyline(d, 4, IM_COL32(255,255,255,255), ImDrawFlags_Closed, 2.0f);
                        break; }
                    case 3: // objective: kuning ring
                        dl->AddCircleFilled(p, 6.5f, IM_COL32(255, 215, 0, 255));
                        dl->AddCircle(p, 9.5f, IM_COL32(255, 215, 0, 255), 20, 2.5f);
                        break;
                    case 4: dl->AddRectFilled(ImVec2(p.x - 5, p.y - 5), ImVec2(p.x + 5, p.y + 5),
                                             IM_COL32(170, 105, 45, 255)); break; // pintu
                    case 5: dl->AddRectFilled(ImVec2(p.x - 4.5f, p.y - 4.5f), ImVec2(p.x + 4.5f, p.y + 4.5f),
                                             IM_COL32(40, 210, 235, 255)); break; // sign/dialog
                    default: dl->AddCircleFilled(p, 4.5f, IM_COL32(255, 150, 30, 255)); break; // item
                }
            }
            // Mario di tengah: panah arah hadap relatif kamera
            float fx = sinf(myaw), fz = cosf(myaw);
            float sx = fx * rx + fz * rz;
            float sy = -(fx * cfx + fz * cfz);
            float sl = sqrtf(sx * sx + sy * sy);
            if (sl < 0.01f) { sx = 0; sy = -1; sl = 1; }
            sx /= sl; sy /= sl;
            ImVec2 tip(C.x + sx * 13.0f, C.y + sy * 13.0f);
            ImVec2 bl(C.x - sy * 8.0f - sx * 7.0f, C.y + sx * 8.0f - sy * 7.0f);
            ImVec2 br(C.x + sy * 8.0f - sx * 7.0f, C.y - sx * 8.0f - sy * 7.0f);
            dl->AddTriangleFilled(tip, bl, br, IM_COL32(255, 40, 40, 255));
            dl->AddTriangle(tip, bl, br, IM_COL32(255, 255, 255, 255), 2.0f);
            dl->AddCircle(C, R, IM_COL32(235, 240, 245, 255), 64, 3.5f);
            dl->AddCircle(C, R - 4.0f, IM_COL32(20, 30, 45, 160), 64, 2.0f);
        }
    }

    g_perfMinimapMs += (ImGui::GetTime() - mm_t0) * 1000.0;
    if (configShowFps) {
        char fpsBuf[32];
        snprintf(fpsBuf, sizeof(fpsBuf), "FPS %.0f", ImGui::GetIO().Framerate);
        ImDrawList* dl = ImGui::GetForegroundDrawList();
        // Padding kiri gede: jangan mepet tepi, teks ketutupan sudut bezel HP.
        dl->AddRectFilled(ImVec2(72, 28), ImVec2(214, 74), IM_COL32(0, 0, 0, 160), 8.0f);
        dl->AddText(ImGui::GetFont(), 30.0f, ImVec2(88, 36), IM_COL32(80, 255, 120, 255), fpsBuf);
    }

    // Tampilan joystick auto-center: texture HUD custom (assets/hud),
    // bukan icon/texture native game. Posisi/ukuran/opasitas dari Control.
    {
        extern int g_joyActive;
        extern float g_joyOriginNX, g_joyOriginNY, g_joyCurNX, g_joyCurNY;
        extern float configJoySize, configJoyOpacity;
        extern int gameplay_active(void);
        // Dialog/cutscene: joystick tidak muncul.
        if (gameplay_active() && (!configAnalogAutoCenter || g_joyActive)) {
            static unsigned int s_joyBaseTex = 0, s_joyKnobTex = 0;
            if (!s_joyBaseTex) {
                glGenTextures(1, &s_joyBaseTex); glBindTexture(GL_TEXTURE_2D, s_joyBaseTex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kJoyBaseW, kJoyBaseH, 0, GL_RGBA, GL_UNSIGNED_BYTE, kJoyBaseRGBA);
                glGenTextures(1, &s_joyKnobTex); glBindTexture(GL_TEXTURE_2D, s_joyKnobTex);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, kJoyKnobW, kJoyKnobH, 0, GL_RGBA, GL_UNSIGNED_BYTE, kJoyKnobRGBA);
            }
            ImVec2 disp = ImGui::GetIO().DisplaySize;
            float baseR = 120.0f * configJoySize;
            float knobR = 52.0f * configJoySize;
            ImVec2 center;
            if (configAnalogAutoCenter) center = ImVec2(g_joyOriginNX * disp.x, g_joyOriginNY * disp.y);
            else { float lr; layout_element_pos(disp, 3, &center, &lr); }
            ImVec2 cur = g_joyActive ? ImVec2(g_joyCurNX * disp.x, g_joyCurNY * disp.y) : center;
            float dx = cur.x - center.x, dy = cur.y - center.y;
            float len = sqrtf(dx * dx + dy * dy);
            float maxOff = baseR - knobR * 0.4f;
            if (len > maxOff && len > 0.0f) { dx *= maxOff / len; dy *= maxOff / len; }
            ImVec2 knob(center.x + dx, center.y + dy);
            int alpha = (int)(configJoyOpacity * 255.0f);
            if (alpha < 0) alpha = 0; if (alpha > 255) alpha = 255;
            ImDrawList* dl = ImGui::GetBackgroundDrawList();
            dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)s_joyBaseTex),
                         ImVec2(center.x - baseR, center.y - baseR),
                         ImVec2(center.x + baseR, center.y + baseR),
                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, alpha));
            dl->AddImage(ImTextureRef((ImTextureID)(intptr_t)s_joyKnobTex),
                         ImVec2(knob.x - knobR, knob.y - knobR),
                         ImVec2(knob.x + knobR, knob.y + knobR),
                         ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, alpha));
        }
    }
    if (g_imgui_visible) {
        ImVec2 disp = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(disp.x * 0.88f, disp.y * 0.90f), ImGuiCond_Always);
        // Window gak bisa dipindah/resize: drag di menu = scroll isinya.
        // Modal layering: selama window depan (Shaders/Demo) kebuka,
        // Pengaturan di belakang NoInputs total - klik/drag/scroll/X
        // tidak tembus, nutup window depan tidak ikut nutup belakang.
        bool settingsBlocked = g_showShaderWindow || g_imgui_show_demo;
        ImGui::Begin("\xEF\x80\x93  Pengaturan", &g_imgui_visible,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar |
                     (settingsBlocked ? ImGuiWindowFlags_NoInputs : 0));
        big_close_hitbox(&g_imgui_visible, settingsBlocked);
        const char *tabs[] = { "\xEF\x84\x88  Graphic", "\xEF\x80\xA8  Audio",
                               "\xEF\x84\x9B  Control", "\xEF\x82\xAD  Hacks",
                               "\xEF\x82\x85  System", "\xEF\x86\x88  Debug" };
        float sidebarW = 0.0f;
        for (int i = 0; i < 6; i++) {
            float tw = ImGui::CalcTextSize(tabs[i]).x;
            if (tw > sidebarW) sidebarW = tw;
        }
        sidebarW += ImGui::GetStyle().FramePadding.x * 2.0f
                  + ImGui::GetStyle().WindowPadding.x * 2.0f + 12.0f;
        if (sidebarW < disp.x * 0.15f) sidebarW = disp.x * 0.15f;
        if (sidebarW > disp.x * 0.28f) sidebarW = disp.x * 0.28f;
        ImGui::BeginChild("##sidebar", ImVec2(sidebarW, 0), true);
        for (int i = 0; i < 6; i++) {
            if (ImGui::Selectable(tabs[i], g_tab == i, 0,
                                  ImVec2(0, ImGui::GetTextLineHeight() * 1.9f))) g_tab = i;
        }
        ImGui::EndChild();
        ImGui::SameLine();
        ImGui::BeginChild("##content", ImVec2(0, 0), true);
        // Drag scroll isi menu: diblokir total pas window Shaders
        // lagi di atas, gestur tidak tembus ke menu di belakangnya.
        {
            static DragScrollState s_contentScroll;
            drag_scroll_lerp(s_contentScroll, g_showShaderWindow);
        }
        if (g_tab == 0) {
            ImGui::TextWrapped("Graphic - sama kayak DISPLAY bawaan game");
            ImGui::Separator();
            if (ImGui::Checkbox("Fullscreen", &configWindow.fullscreen)) { configWindow.settings_changed = true; configfile_save(configfile_name()); } // Auto-save, gak pake Apply!
            ImGui::Separator();
            ImGui::Text("Zoom");
            ImGui::SetNextItemWidth(-1);
            if (slider_float("##zoomLakitu", &g_LakituZoomDist, 200.0f, 2000.0f, "%.0f")) { configZoom = g_LakituZoomDist; configfile_save(configfile_name()); } // Auto-save zoom!
            float halfBtn = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
            if (ImGui::Button("Z+ (Zoom In)", ImVec2(halfBtn, 0))) { g_LakituZoomDist -= 50.0f; if (g_LakituZoomDist < 200.0f) g_LakituZoomDist = 200.0f; configZoom = g_LakituZoomDist; configfile_save(configfile_name()); } // Auto-save!
            if (ImGui::IsItemActive()) { g_ZoomHold = 1; }
            ImGui::SameLine();
            if (ImGui::Button("Z- (Zoom Out)", ImVec2(halfBtn, 0))) { g_LakituZoomDist += 50.0f; if (g_LakituZoomDist > 2000.0f) g_LakituZoomDist = 2000.0f; configZoom = g_LakituZoomDist; configfile_save(configfile_name()); } // Auto-save!
            if (ImGui::IsItemActive()) { g_ZoomHold = -1; }
            ImGui::Separator();
            ImGui::Text("Resolution");
            { extern int g_sdlWinW, g_sdlWinH; extern unsigned int g_resolutionScale;
              int sc = (int)g_resolutionScale; if (sc < 10) sc = 10; if (sc > 100) sc = 100;
              ImGui::TextWrapped("Render game %dx%d dari native %dx%d (%d%%). UI/menu/HUD tetap cap 90%% layar.",
                                 g_sdlWinW * sc / 100, g_sdlWinH * sc / 100,
                                 g_sdlWinW, g_sdlWinH, sc); }
            ImGui::SetNextItemWidth(-1);
            static float s_resScale = -1.0f; if (s_resScale < 0) { extern unsigned int g_resolutionScale; s_resScale = (float)g_resolutionScale; } // SYNC: slider ngikutin yang ke-save, bukan selalu 100
            if (slider_float("##resScale", &s_resScale, 10.0f, 100.0f, "%.0f%%")) {
                // Step 5% - bulatin ke kelipatan 5
                s_resScale = (float)((int)(s_resScale / 5.0f + 0.5f) * 5);
                if (s_resScale < 10.0f) s_resScale = 10.0f;
                if (s_resScale > 100.0f) s_resScale = 100.0f;
                // 100% = resolusi layar penuh, turun 5% = render lebih kecil, di-upscale ke layar
                extern unsigned int g_resolutionScale; g_resolutionScale = (int)s_resScale;
                // Jangan ubah configWindow, biar gak flicker - resolusi diatur di viewport, bukan window
                configfile_save(configfile_name());
            }
            ImGui::Separator();
            if (ImGui::Checkbox("VSync", &configWindow.vsync)) { configWindow.settings_changed = true; configfile_save(configfile_name()); } // Auto-save!
            if (ImGui::Checkbox("Show FPS", &configShowFps)) { configfile_save(configfile_name()); } // Auto-save, persist antar restart
            if (ImGui::Checkbox("60 FPS (Interpolasi)", &config60Fps)) { configWindow.settings_changed = true; configfile_save(configfile_name()); } // Auto-save + pacing langsung diganti, gak perlu restart
            ImGui::TextWrapped("Logic + audio tetep 30Hz, yang 60 cuma gambarnya.");
            if (ImGui::Button("Shaders", ImVec2(-1, 0))) { g_showShaderWindow = true; }
            ImGui::Text("Scaling Filtering");
            { const char* scalingFilters[] = { "Linear", "Nearest" }; int tmpScaling = (int)configScalingFiltering; ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##scaling_filter", &tmpScaling, scalingFilters, 2)) { configScalingFiltering = (unsigned int)tmpScaling; configfile_save(configfile_name()); } }
            ImGui::Text("Texture Filtering");
            const char *filters[] = { "Nearest", "Linear" };
            int tmpFilter = (int)configFiltering;
            ImGui::SetNextItemWidth(-1);
            if (ImGui::Combo("##filter", &tmpFilter, filters, 2)) { configFiltering = (unsigned int)tmpFilter; configfile_save(configfile_name()); } // Auto-save!
            if (ImGui::Checkbox("HUD", &configHUD)) { configfile_save(configfile_name()); } // Auto-save!
            ImGui::Spacing();
            ImGui::TextWrapped("Auto-save: Graphic langsung ke-save, gak pake Apply!");
        }
        // Shader Manager window baru
        if (g_showShaderWindow) {
            ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
            ImGui::SetNextWindowSize(ImVec2(disp.x * 0.84f, disp.y * 0.86f), ImGuiCond_Always);
            if (ImGui::Begin("Shaders", &g_showShaderWindow,
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                             ImGuiWindowFlags_NoCollapse)) {
                big_close_hitbox(&g_showShaderWindow);
                {
                    static DragScrollState s_shaderScroll;
                    drag_scroll_lerp(s_shaderScroll, false);
                }
                ImGui::Text("Shaders folder: SuperMario64/shaders/");
                if (ImGui::Button("Reload")) { post_shader_reload(); }
                ImGui::SameLine();
                if (ImGui::Button("Scan")) { post_shader_scan(); }
                ImGui::SameLine();
                if (ImGui::Button("Add Main Shaders")) {
                    struct MainSh { const char *name; const char *src; };
                    static const MainSh mains[] = {
                        { "Bloom.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform sampler2D uLowTex;\nuniform sampler2D uPrevLowTex0;\nuniform sampler2D uPrevLowTex1;\n\n// Bloom beneran: soft-threshold di ruang linear + composite exponential-screen.\n// Glow jelas, tapi nggak color burn: base nggak digelapin, channel nggak\n// clipping sendiri-sendiri (hue tetap), highlight jenuh pelan-pelan ke putih.\nvoid main() {\n  vec4 base = texture2D(uTex, vUV);\n\n  // temporal: frame ini paling berat, history cuma buat stabilin glow\n  vec3 blur = texture2D(uLowTex, vUV).rgb * 0.55\n            + texture2D(uPrevLowTex0, vUV).rgb * 0.30\n            + texture2D(uPrevLowTex1, vUV).rgb * 0.15;\n\n  vec3 baseLin = pow(base.rgb, vec3(2.2));\n  vec3 blurLin = pow(blur, vec3(2.2));\n\n  // soft knee: cuma bagian terang yang jadi sumber glow, transisinya halus\n  float lum = dot(blurLin, vec3(0.2126, 0.7152, 0.0722));\n  float knee = smoothstep(0.22, 0.65, lum);\n  // jaga saturasi warna glow biar nggak pucat\n  vec3 glowCol = max(mix(vec3(lum), blurLin, 1.15), vec3(0.0));\n  vec3 glow = glowCol * knee * 1.25;\n\n  // exponential screen: nambah cahaya tanpa pernah clipping / color burn\n  vec3 result = 1.0 - (1.0 - baseLin) * exp(-glow);\n\n  gl_FragColor = vec4(pow(result, vec3(1.0 / 2.2)), base.a);\n}\n" },
                        { "CAS.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uTexelSize;\n\n// CAS (Contrast Adaptive Sharpening) versi ringan.\n// u_sharpness 0.0 = mati, 1.0 = maksimal. Default 0.45 biar tidak\n// terlalu kuat / tidak bikin halo di texture low-res SM64.\nconst float u_sharpness = 0.45;\n\nvoid main() {\n    vec2 p = uTexelSize;\n\n    // a b c\n    // d e f\n    // g h i\n    vec3 b = texture2D(uTex, vUV + vec2( 0.0, -p.y)).rgb;\n    vec3 d = texture2D(uTex, vUV + vec2(-p.x,  0.0)).rgb;\n    vec3 e = texture2D(uTex, vUV).rgb;\n    vec3 f = texture2D(uTex, vUV + vec2( p.x,  0.0)).rgb;\n    vec3 h = texture2D(uTex, vUV + vec2( 0.0,  p.y)).rgb;\n\n    // min/max cross + center: daerah kontras tinggi otomatis\n    // dapat sharpening lebih kecil (anti halo / anti ringing).\n    vec3 mn = min(min(min(b, d), min(f, h)), e);\n    vec3 mx = max(max(max(b, d), max(f, h)), e);\n\n    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, vec3(0.0001)), 0.0, 1.0));\n\n    // peak -0.125 (lembut) .. -0.2 (maksimal), diskala sharpness\n    float peak = -1.0 / mix(8.0, 5.0, u_sharpness);\n    vec3 w = amp * peak;\n\n    vec3 result = ((b + d + f + h) * w + e) / (1.0 + 4.0 * w);\n    result = clamp(result, 0.0, 1.0);\n\n    gl_FragColor = vec4(result, 1.0);\n}" },
                        { "CRT.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uResolution;\n\nvoid main() {\n  vec2 cc = vUV - 0.5;\n  float r2 = dot(cc, cc);\n  vec2 uv = vUV + cc * r2 * 0.08;\n  \n  if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {\n    gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);\n    return;\n  }\n\n  vec4 c = texture2D(uTex, uv);\n\n  float scan = 0.85 + 0.15 * sin(uv.y * uResolution.y * 3.14159);\n  c.rgb *= scan;\n\n  float grille = 0.92 + 0.08 * sin(uv.x * uResolution.x * 3.14159);\n  c.rgb *= grille;\n\n  vec2 vc = uv - 0.5;\n  vc.x *= uResolution.x / uResolution.y;\n  float vig = smoothstep(1.15, 0.65, length(vc));\n  c.rgb *= mix(1.0, vig, 0.55);\n\n  c.rgb = pow(c.rgb, vec3(1.15));\n\n  gl_FragColor = c;\n}" },
                        { "FXAA.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uTexelSize;\n\nvoid main() {\n  vec4 c = texture2D(uTex, vUV);\n  vec4 n = texture2D(uTex, vUV + vec2(0.0, uTexelSize.y));\n  vec4 s = texture2D(uTex, vUV - vec2(0.0, uTexelSize.y));\n  vec4 e = texture2D(uTex, vUV + vec2(uTexelSize.x, 0.0));\n  vec4 w = texture2D(uTex, vUV - vec2(uTexelSize.x, 0.0));\n  \n  vec4 ne = texture2D(uTex, vUV + uTexelSize);\n  vec4 sw = texture2D(uTex, vUV - uTexelSize);\n\n  float lum = (c.r + c.g + c.b) * 0.3333;\n  float lumN = (n.r + n.g + n.b) * 0.3333;\n  float lumS = (s.r + s.g + s.b) * 0.3333;\n  float edge = abs(lumN - lum) + abs(lumS - lum);\n\n  float mixAmt = clamp(edge * 6.0, 0.0, 0.8);\n  vec4 avg = (n + s + e + w + ne + sw) * 0.1666;\n  \n  gl_FragColor = mix(c, avg, mixAmt);\n}" },
                        { "HDR.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uResolution;\nuniform vec2 uTexelSize;\n\nvoid main() {\n  vec4 c = texture2D(uTex, vUV);\n  vec3 col = c.rgb;\n  col *= 0.98;\n \n  float lum = dot(col, vec3(0.299, 0.587, 0.114));\n\n  float shadowW = 1.0 - smoothstep(0.0, 0.6, lum);\n  float highlightW = smoothstep(0.25, 0.85, lum);\n  float mask = max(shadowW, highlightW);\n\n  float reinhardLum = lum / (1.0 + lum * 0.35) * 1.35;\n  reinhardLum = reinhardLum * 0.95 + 0.02 * shadowW;\n\n  float newLum = mix(lum, reinhardLum, mask * 1.0);\n\n  float ratio = newLum / max(lum, 0.0001);\n \n  col *= ratio;\n  col = pow(col, vec3(1.05));\n\n  gl_FragColor = vec4(col, 1.0);\n}" },
                        { "Vignette.glsl", "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uResolution;\n\nvoid main() {\n  vec4 c = texture2D(uTex, vUV);\n\n  vec2 uv = vUV - 0.5;\n  uv.x *= uResolution.x / uResolution.y;\n  float dist = length(uv);\n  \n  float vig = smoothstep(1.5, 0.2, dist);\n  vig = clamp(mix(1.0, vig, 0.5), 0.0, 1.0);\n\n  c.rgb *= vig;\n  \n  gl_FragColor = c;\n}\n" },
                    };
                    for (int mi = 0; mi < (int)(sizeof(mains)/sizeof(mains[0])); mi++) { char mp[1024]; snprintf(mp, sizeof(mp), "%s/shaders/%s", sys_exe_path(), mains[mi].name); FILE *wf = fopen(mp, "w"); if (wf) { fputs(mains[mi].src, wf); fclose(wf); } }
                    post_shader_scan(); post_shader_reload();
                }
                ImGui::SameLine();
if (ImGui::Button("Close")) { g_showShaderWindow = false; }
                ImGui::Separator();
                ImGui::Text("List shaders (nama ngikutin nama file):");
                for (int i = 0; i < g_shaderCount; i++) {
                    char label[128]; snprintf(label, sizeof(label), "%s##shader%d", g_shaderNames[i], i);
                    bool en = g_shaderEnabled[i] != 0;
                    if (ImGui::Checkbox(label, &en)) { g_shaderEnabled[i] = en ? 1 : 0; if (en) g_shaderActive = i; else if (g_shaderActive == i) { g_shaderActive = -1; for (int k = 0; k < g_shaderCount; k++) if (g_shaderEnabled[k]) { g_shaderActive = k; break; } } post_shader_reload(); }
                    ImGui::SameLine();
                    if (ImGui::Button(("Up##up"+std::to_string(i)).c_str())) { if (i > 0) { char tmp[64]; snprintf(tmp, sizeof(tmp), "%s", g_shaderNames[i]); snprintf(g_shaderNames[i], 64, "%s", g_shaderNames[i-1]); snprintf(g_shaderNames[i-1], 64, "%s", tmp); int te = g_shaderEnabled[i]; g_shaderEnabled[i] = g_shaderEnabled[i-1]; g_shaderEnabled[i-1] = te; { char tmpFs[16384]; snprintf(tmpFs, sizeof(tmpFs), "%s", g_shaderFs[i]); snprintf(g_shaderFs[i], sizeof(g_shaderFs[i]), "%s", g_shaderFs[i-1]); snprintf(g_shaderFs[i-1], sizeof(g_shaderFs[i-1]), "%s", tmpFs); } if (g_shaderActive == i) g_shaderActive = i-1; else if (g_shaderActive == i-1) g_shaderActive = i; } post_shader_reload(); }
                    ImGui::SameLine();
                    if (ImGui::Button(("Down##down"+std::to_string(i)).c_str())) { if (i < g_shaderCount - 1) { char tmp[64]; snprintf(tmp, sizeof(tmp), "%s", g_shaderNames[i]); snprintf(g_shaderNames[i], 64, "%s", g_shaderNames[i+1]); snprintf(g_shaderNames[i+1], 64, "%s", tmp); int te = g_shaderEnabled[i]; g_shaderEnabled[i] = g_shaderEnabled[i+1]; g_shaderEnabled[i+1] = te; { char tmpFs[16384]; snprintf(tmpFs, sizeof(tmpFs), "%s", g_shaderFs[i]); snprintf(g_shaderFs[i], sizeof(g_shaderFs[i]), "%s", g_shaderFs[i+1]); snprintf(g_shaderFs[i+1], sizeof(g_shaderFs[i+1]), "%s", tmpFs); } if (g_shaderActive == i) g_shaderActive = i+1; else if (g_shaderActive == i+1) g_shaderActive = i; } post_shader_reload(); }
                    ImGui::SameLine();
                    { char delLabel[64]; snprintf(delLabel, sizeof(delLabel), "\xF0\x9F\x97\x91##del%d", i); if ([&]() {
                        static unsigned int s_delTex = 0;
                        if (!s_delTex) {
                            glGenTextures(1, &s_delTex); glBindTexture(GL_TEXTURE_2D, s_delTex); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE); glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, ic_delete_w, ic_delete_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, ic_delete_rgba);
                        }
                        if (s_delTex) return ImGui::ImageButton(delLabel, ImTextureRef((ImTextureID)(intptr_t)s_delTex), ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
                        return ImGui::Button(delLabel);
                    }()) { char dp1[1024]; snprintf(dp1, sizeof(dp1), "%s/shaders/%s", sys_exe_path(), g_shaderNames[i]); remove(dp1); if (g_shaderActive == i) g_shaderActive = -1; post_shader_scan(); post_shader_reload(); } }
                }
                ImGui::Separator();
                ImGui::Text("Add new shader:");
                static char newName[64] = {0};
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.55f);
                ImGui::InputText("##newshader", newName, sizeof(newName));
                ImGui::SameLine();
                if (ImGui::Button("Add")) { if (newName[0]) { char path[1024]; snprintf(path, sizeof(path), "%s/shaders/%s.glsl", sys_exe_path(), newName); FILE *w = fopen(path, "w"); if (w) { const char *def = "precision mediump float;\nvarying vec2 vUV;\nuniform sampler2D uTex;\nuniform vec2 uResolution;\nuniform vec2 uTexelSize;\nuniform sampler2D uLowTex;\nuniform sampler2D uPrevLowTex0;\nuniform sampler2D uPrevLowTex1;\nvoid main() {\n  vec4 c = texture2D(uTex, vUV);\n  // uResolution = resolusi layar, uTexelSize = 1.0/uResolution (buat AA/sharpen)\n  // uLowTex/uBlurTex = blur Kawase beneran 1/8 resolusi 5 iterasi, radius jauh (~110px @1080p) + halus (buat bloom)\n  // uPrevLowTex0/uPrevBlurTex0 = blur 1 frame lalu, uPrevLowTex1 = 2 frame lalu (ghost/motionblur)\n  // shader color-only (sample uTex cuma di vUV) otomatis di-fuse jadi 1 pass\n  // contoh bloom: vec3 bloom = texture2D(uLowTex, vUV).rgb;\n  gl_FragColor = c;\n}\n"; fputs(def, w); fclose(w); } newName[0] = 0; post_shader_scan(); } }
                ImGui::TextWrapped("Edit file-nya di ZArchiver, terus Reload, gak perlu relog.");
            }
            ImGui::End();
        }
        if (g_tab == 1) {
            ImGui::TextWrapped("Audio - sama kayak AUDIO bawaan game");
            ImGui::Separator();
            int tmpMaster = (int)configMasterVolume;
            int tmpMusic = (int)configMusicVolume;
            int tmpSfx = (int)configSfxVolume;
            int tmpEnv = (int)configEnvVolume;
            ImGui::Text("Master Volume");
            ImGui::SetNextItemWidth(-1);
            if (slider_int("##master", &tmpMaster, 0, 128)) { configMasterVolume = (unsigned int)tmpMaster; configfile_save(configfile_name()); }
            ImGui::Text("Music Volume");
            ImGui::SetNextItemWidth(-1);
            if (slider_int("##music", &tmpMusic, 0, 128)) { configMusicVolume = (unsigned int)tmpMusic; configfile_save(configfile_name()); }
            ImGui::Text("SFX Volume");
            ImGui::SetNextItemWidth(-1);
            if (slider_int("##sfx", &tmpSfx, 0, 128)) { configSfxVolume = (unsigned int)tmpSfx; configfile_save(configfile_name()); }
            ImGui::Text("Env Volume");
            ImGui::SetNextItemWidth(-1);
            if (slider_int("##env", &tmpEnv, 0, 128)) { configEnvVolume = (unsigned int)tmpEnv; configfile_save(configfile_name()); }
        } else if (g_tab == 2) {
            ImGui::Text("Camera Sensitivity"); ImGui::Separator();
            ImGui::Text("Horizontal Sensitivity"); ImGui::SetNextItemWidth(-1);
            if (slider_float("##sensH", &configSensH, 0.1f, 5.0f, "%.1f")) configfile_save(configfile_name());
            ImGui::Text("Vertical Sensitivity"); ImGui::SetNextItemWidth(-1);
            if (slider_float("##sensV", &configSensV, 0.1f, 5.0f, "%.1f")) configfile_save(configfile_name());
            ImGui::TextWrapped("Default 1.0, Max 5.0");
            bool invertX = configInvertX != 0;
            if (ImGui::Checkbox("Invert X", &invertX)) { configInvertX = invertX ? 1 : 0; configfile_save(configfile_name()); }
            ImGui::SameLine();
            bool invertY = configInvertY != 0;
            if (ImGui::Checkbox("Invert Y", &invertY)) { configInvertY = invertY ? 1 : 0; configfile_save(configfile_name()); }
            ImGui::Separator(); ImGui::Text("Analog Stick Sensitivity"); ImGui::SetNextItemWidth(-1);
            if (slider_float("##analogSens", &configAnalogSens, 0.5f, 3.0f, "%.1f")) configfile_save(configfile_name());
            ImGui::Separator(); ImGui::Text("Touch Layout");
            bool autoCenter = configAnalogAutoCenter != 0;
            if (ImGui::Checkbox("Auto Center Analog", &autoCenter)) { configAnalogAutoCenter = autoCenter ? 1 : 0; if (autoCenter && s_layoutSel == 3) s_layoutSel = 0; configfile_save(configfile_name()); }
            ImGui::TextWrapped(configAnalogAutoCenter
                ? "Analog floating di area kiri layar dan auto-hide kalau tidak dipakai."
                : "Analog selalu tampil di posisi layout editor; hitbox gerak hanya di analog.");
            if (ImGui::Button("Open Touch Layout Editor", ImVec2(-1, 0))) { if (configAnalogAutoCenter && s_layoutSel == 3) s_layoutSel = 0; g_editButtonMode = 1; g_imgui_visible = false; }
        } else if (g_tab == 3) {
            ImGui::TextWrapped("Hacks - sama kayak CHEATS bawaan game");
            ImGui::Separator();
            if (ImGui::Checkbox("Enable Cheats", &Cheats.EnableCheats)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Fly (hold A)", &Cheats.MoonJump)) configfile_save(configfile_name());
            if (ImGui::Checkbox("God Mode", &Cheats.GodMode)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Infinite Lives", &Cheats.InfiniteLives)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Super Speed", &Cheats.SuperSpeed)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Responsive", &Cheats.Responsive)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Exit Anywhere", &Cheats.ExitAnywhere)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Huge Mario", &Cheats.HugeMario)) configfile_save(configfile_name());
            if (ImGui::Checkbox("Tiny Mario", &Cheats.TinyMario)) configfile_save(configfile_name());
            if (ImGui::Checkbox("NoClip (nembus objek, ground tetap)", &Cheats.NoClip)) configfile_save(configfile_name());
        } else if (g_tab == 4) {
            ImGui::Text("System");
            ImGui::Separator();
            ImGui::Text("SM64 Port Android + ImGui");
            ImGui::Text("FPS: %.1f", ImGui::GetIO().Framerate);
            if (ImGui::Button("Close Menu")) g_imgui_visible = false;
        } else if (g_tab == 5) {
            ImGui::Text("Debug");
            ImGui::Separator();
            ImGui::Text("Demo window taro sini");
            if (ImGui::Button("Open Demo Window")) g_imgui_show_demo = true;
            if (ImGui::Button("Close Demo Window")) g_imgui_show_demo = false;
            ImGui::Text("Camera drag: %.1f", g_camDragYaw);
        }
        ImGui::EndChild();
        ImGui::End();
        if (g_imgui_show_demo) {
            ImGui::ShowDemoWindow(&g_imgui_show_demo);
        }
    } else if (g_showDialogLog) {
        // Log dialog gaya aplikasi chat: avatar icon karakter/NPC,
        // nama, bubble teks, berurutan dari yang pertama muncul.
        extern char gDialogLogText[256][384];
        extern char gDialogLogName[256][32];
        extern int gDialogLogIcon[256];
        extern int gDialogLogCount;
        ImVec2 disp = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowPos(ImVec2(disp.x * 0.5f, disp.y * 0.5f),
                                ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(disp.x * 0.88f, disp.y * 0.90f),
                                 ImGuiCond_Always);
        ImGui::Begin("\xEF\x85\x9C  Log Dialog", &g_showDialogLog,
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoScrollbar);
        big_close_hitbox(&g_showDialogLog);
        ImGui::BeginChild("##chatlog", ImVec2(0, 0), true);
        { static DragScrollState s_logScroll;
          drag_scroll_lerp(s_logScroll, false); }
        if (gDialogLogCount == 0) {
            ImGui::TextWrapped("Belum ada dialog yang muncul.");
        }
        const char *icons[] = { "\xEF\x80\x87", "\xEF\x80\xB0",
                                "\xEF\x80\x84", "\xEF\x81\x9A",
                                "\xEF\x86\x8D" };
        ImU32 avatarCols[] = { IM_COL32(70, 130, 200, 255),
                               IM_COL32(230, 170, 40, 255),
                               IM_COL32(240, 120, 170, 255),
                               IM_COL32(140, 110, 70, 255),
                               IM_COL32(200, 60, 60, 255) };
        float avail = ImGui::GetContentRegionAvail().x;
        float avatarR = ImGui::GetTextLineHeight() * 1.1f;
        for (int i = 0; i < gDialogLogCount; i++) {
            int ic = gDialogLogIcon[i];
            if (ic < 0 || ic > 18) ic = 0;
            ImVec2 pos = ImGui::GetCursorScreenPos();
            ImDrawList *dl = ImGui::GetWindowDrawList();
            ImVec2 av(pos.x + avatarR, pos.y + avatarR);
            dl->AddCircleFilled(av, avatarR, avatarCols[ic < 5 ? ic : 0], 32);
            {
                // Profil NPC dari artwork yang dibundel di APK
                // (npc_icons.h), texture dibuat sekali per icon.
                // Tanpa asset (icon 0): glyph font.
                static unsigned int s_npcTex[19] = {0};
                const unsigned char *img = (ic >= 0 && ic < 19)
                                               ? kNpcIcons[ic] : nullptr;
                if (img != nullptr) {
                    if (s_npcTex[ic] == 0) {
                        glGenTextures(1, &s_npcTex[ic]);
                        glBindTexture(GL_TEXTURE_2D, s_npcTex[ic]);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, NPC_ICON_SIZE, NPC_ICON_SIZE, 0,
                                     GL_RGBA, GL_UNSIGNED_BYTE, img);
                    }
                    dl->AddImageRounded(
                        ImTextureRef((ImTextureID)(intptr_t)s_npcTex[ic]),
                        ImVec2(av.x - avatarR, av.y - avatarR),
                        ImVec2(av.x + avatarR, av.y + avatarR),
                        ImVec2(0, 0), ImVec2(1, 1),
                        IM_COL32(255, 255, 255, 255), avatarR);
                } else {
                    ImGuiExt::DrawIconCentered(dl, av, avatarR * 1.55f,
                                               icons[ic < 5 ? ic : 0],
                                               IM_COL32(255, 255, 255, 255));
                }
            }
            float bubbleX = pos.x + avatarR * 2.0f + 12.0f;
            float bubbleW = avail - avatarR * 2.0f - 28.0f;
            float wrapW = bubbleW - 28.0f;
            ImVec2 nameSize = ImGui::CalcTextSize(gDialogLogName[i]);
            ImVec2 textSize = ImGui::CalcTextSize(gDialogLogText[i], NULL,
                                                  false, wrapW);
            float bubbleH = nameSize.y + textSize.y + 26.0f;
            dl->AddRectFilled(ImVec2(bubbleX, pos.y),
                              ImVec2(bubbleX + bubbleW, pos.y + bubbleH),
                              IM_COL32(38, 52, 74, 255), 14.0f);
            dl->AddText(ImVec2(bubbleX + 14.0f, pos.y + 8.0f),
                        avatarCols[ic < 5 ? ic : 0], gDialogLogName[i]);
            // Teks di-clip ketat di dalam bubble; token input
            // Nintendo [C]/[R]/[A]/[B]/[Z] digambar bold + warna
            // kuning biar kebaca sebagai simbol tombol.
            ImVec2 textPos(bubbleX + 14.0f, pos.y + 11.0f + nameSize.y);
            dl->PushClipRect(ImVec2(bubbleX + 4.0f, pos.y + 4.0f),
                             ImVec2(bubbleX + bubbleW - 4.0f,
                                    pos.y + bubbleH - 4.0f), true);
            {
                const char *t = gDialogLogText[i];
                float x = textPos.x, y = textPos.y;
                float lineH = ImGui::GetTextLineHeight();
                float spaceW = ImGui::CalcTextSize(" ").x;
                const char *word = t;
                for (const char *p2 = t; ; p2++) {
                    if (*p2 == ' ' || *p2 == '\0') {
                        int len = (int)(p2 - word);
                        if (len > 0) {
                            ImVec2 ws = ImGui::CalcTextSize(word, word + len);
                            if (x + ws.x > textPos.x + wrapW
                                && x > textPos.x) {
                                x = textPos.x; y += lineH;
                            }
                            bool isBtn = (len >= 3 && word[0] == '['
                                          && word[len - 1] == ']');
                            if (isBtn) {
                                // bold semu: gambar 3x geser 1px
                                for (int k = 0; k < 3; k++)
                                    dl->AddText(ImVec2(x + (k == 1 ? 1.0f : 0.0f),
                                                       y + (k == 2 ? 1.0f : 0.0f)),
                                                IM_COL32(255, 210, 80, 255),
                                                word, word + len);
                            } else {
                                dl->AddText(ImVec2(x, y),
                                            IM_COL32(240, 245, 255, 255),
                                            word, word + len);
                            }
                            x += ws.x + spaceW;
                        }
                        if (*p2 == '\0') break;
                        word = p2 + 1;
                    }
                }
            }
            dl->PopClipRect();
            ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + bubbleH + 12.0f));
            ImGui::Dummy(ImVec2(avail, 1.0f));
        }
        ImGui::EndChild();
        ImGui::End();
    } else {
        // Toggle menu: icon gear + tombol log dialog (dokumen teks)
        // di sebelahnya, di bawah minimap.
        ImDrawList *dl = ImGui::GetForegroundDrawList();
        ImGuiIO &io = ImGui::GetIO();
        ImVec2 mp = io.MousePos;
        ImVec2 gearC; float R; layout_element_pos(io.DisplaySize, 5, &gearC, &R);
        float dx = mp.x - gearC.x, dy = mp.y - gearC.y;
        bool hover = !g_editButtonMode && (dx * dx + dy * dy <= (R + 8) * (R + 8)); // editor: icon cuma di-drag, tap tidak membuka settings
        int gearA=(int)(configLayoutOpacity[5]*255.0f); if(gearA<0)gearA=0; if(gearA>255)gearA=255;
        { extern int gameplay_active(void);
          if (!gameplay_active()) goto skip_log_button; }
        dl->AddCircleFilled(gearC, R, hover ? IM_COL32(40, 90, 160, gearA)
                                              : IM_COL32(18, 28, 44, gearA), 48);
        dl->AddCircle(gearC, R, IM_COL32(140, 190, 240, gearA), 48, 3.0f);
        ImGuiExt::DrawIconCentered(dl, gearC, R * 1.05f, "\xEF\x80\x93",
                                   IM_COL32(255, 255, 255, gearA)); // nf-fa-gear
        { extern int gameplay_active(void);
          if (!gameplay_active()) goto skip_log_button; }
        if (hover && ImGui::IsMouseClicked(0)) g_imgui_visible = true;
        {
        // Urutan kiri->kanan: chat log, settings (gear), pause.
        ImVec2 pc; float pR; layout_element_pos(io.DisplaySize, 6, &pc, &pR);
        dx = mp.x - pc.x; dy = mp.y - pc.y;
        bool hoverPause = !g_editButtonMode && (dx * dx + dy * dy <= (pR + 8) * (pR + 8)); // editor: tap tidak pause
        int pauseA=(int)(configLayoutOpacity[6]*255.0f); if(pauseA<0)pauseA=0; if(pauseA>255)pauseA=255;
        dl->AddCircleFilled(pc, pR, hoverPause ? IM_COL32(40, 90, 160, pauseA)
                                              : IM_COL32(18, 28, 44, pauseA), 48);
        dl->AddCircle(pc, pR, IM_COL32(140, 190, 240, pauseA), 48, 3.0f);
        ImGuiExt::DrawIconCentered(dl, pc, pR * 1.05f, "\xEF\x81\x8C",
                                   IM_COL32(255, 255, 255, pauseA)); // nf-fa-pause
        if (hoverPause && ImGui::IsMouseClicked(0)) {
            extern void touchscreen_pulse_button(int);
            touchscreen_pulse_button(0x1000); // START: pause native
        }
        ImVec2 lc; float lR; layout_element_pos(io.DisplaySize, 4, &lc, &lR);
        dx = mp.x - lc.x; dy = mp.y - lc.y;
        bool hoverLog = !g_editButtonMode && (dx * dx + dy * dy <= (lR + 8) * (lR + 8)); // editor: tap tidak membuka log
        int logA=(int)(configLayoutOpacity[4]*255.0f); if(logA<0)logA=0; if(logA>255)logA=255;
        dl->AddCircleFilled(lc, lR, hoverLog ? IM_COL32(40, 90, 160, logA)
                                            : IM_COL32(18, 28, 44, logA), 48);
        dl->AddCircle(lc, lR, IM_COL32(140, 190, 240, logA), 48, 3.0f);
        ImGuiExt::DrawIconCentered(dl, lc, lR * 1.05f, "\xEF\x85\x9C",
                                   IM_COL32(255, 255, 255, logA)); // nf-fa-file_text
        if (hoverLog && ImGui::IsMouseClicked(0)) g_showDialogLog = true;
        }
            // Tombol aksi A/B/Z.
        if (gameplay_active()) {
            const char *labels[3] = {"A", "B", "Z"};
            for (int i = 0; i < 3; i++) {
                ImVec2 c; float r;
                action_button_pos(io.DisplaySize, i, &c, &r);
                bool down = s_actFingerCount[i] > 0;
                int ba=(int)(configLayoutOpacity[i]*255.0f); if(ba<0)ba=0; if(ba>255)ba=255;
                dl->AddCircleFilled(c, r, down ? IM_COL32(90, 170, 255, 220) : IM_COL32(20, 30, 50, ba), 48);
                dl->AddCircle(c, r, IM_COL32(140, 190, 240, 255), 48, 3.0f);
                ImVec2 ts = ImGui::CalcTextSize(labels[i]);
                dl->AddText(ImVec2(c.x - ts.x * 0.5f, c.y - ts.y * 0.5f), IM_COL32(255, 255, 255, 255), labels[i]);
            }
        }
    skip_log_button:;
    }
    {
      if (g_editButtonMode) {
        ImVec2 disp=ImGui::GetIO().DisplaySize; ImDrawList* dl=ImGui::GetForegroundDrawList();
        const char* labels[8]={"A","B","Z","Analog","Log","Settings","Pause","Minimap"};
        float sc=layout_dp_scale();
        // Minimap bagian editor tapi dikunci: digelapin + icon kunci
        // (cuma minimap yang pakai icon ini), posisi/skala tidak berubah.
        // Digambar sebelum lingkaran elemen lain biar elemen yang
        // numpuk di atas minimap tetap terang di depannya.
        { ImVec2 c; float r; layout_element_pos(disp,7,&c,&r);
          dl->AddCircleFilled(c,r,IM_COL32(0,0,0,145),64);
          dl->AddCircle(c,r,s_layoutSel==7?IM_COL32(255,220,80,255):IM_COL32(120,130,145,255),64,s_layoutSel==7?5.0f:3.0f);
          ImGuiExt::DrawIconCentered(dl,ImVec2(c.x,c.y-r*0.14f),r*0.55f,"\xEF\x80\xA3",IM_COL32(255,255,255,235)); // nf-fa-lock
          ImVec2 ts=ImGui::CalcTextSize(labels[7]); dl->AddText(ImVec2(c.x-ts.x*0.5f,c.y+r*0.34f),IM_COL32(255,255,255,220),labels[7]);
        }
        for(int i=0;i<7;i++){ if(i==3&&configAnalogAutoCenter) continue; ImVec2 c; float r; layout_element_pos(disp,i,&c,&r);
            float op=i==3?configJoyOpacity:configLayoutOpacity[i]; if(op<0.5f)op=0.5f; // PPSSPP editor floor 50%
            int a=(int)(op*255.0f);
            dl->AddCircleFilled(c,r,IM_COL32(20,30,50,a),48);
            dl->AddCircle(c,r,i==s_layoutSel?IM_COL32(255,220,80,255):IM_COL32(140,190,240,255),48,i==s_layoutSel?5.0f:3.0f);
            ImVec2 ts=ImGui::CalcTextSize(labels[i]); dl->AddText(ImVec2(c.x-ts.x*0.5f,c.y-ts.y*0.5f),IM_COL32(255,255,255,255),labels[i]);
            dl->AddCircleFilled(c,4.0f,IM_COL32(255,255,255,255),16);
        }
        // Panel Layout Tools: lebih lebar (maks 320dp), tinggi dibatasi
        // maks 64% layar / 360dp, isi scroll cuma lewat scrollbar
        // (drag badan panel tidak scroll, tidak memindah window;
        // pindah cuma drag title bar, size tetap dikunci NoResize).
        // Header Minimize/Done nempel di atas, tidak ikut scroll.
        float panelW=disp.x*0.36f;
        if(panelW<240.0f*sc)panelW=240.0f*sc;
        if(panelW>320.0f*sc)panelW=320.0f*sc;
        if(panelW>disp.x*0.94f)panelW=disp.x*0.94f;
        float panelH=disp.y*0.64f;
        if(panelH>360.0f*sc)panelH=360.0f*sc;
        float frameH=ImGui::GetFrameHeight();
        if(s_toolsMinimized)
            panelH=frameH*2.5f+ImGui::GetStyle().WindowPadding.y*2.0f+ImGui::GetStyle().ItemSpacing.y;
        // Posisi default tiap editor dibuka: tengah atas, padding
        // atas sama persis padding atas minimap. Selama editor
        // kebuka panel bebas dipindah drag title bar.
        bool forcePos=false;
        if(!s_toolsWasOpen){
            s_toolsPos=ImVec2((disp.x-panelW)*0.5f, minimap_top_padding(disp));
            s_toolsWasOpen=true;
            forcePos=true;
        }
        // Panel selalu utuh di layar biar scrollbar tidak keluar layar.
        bool clampPos=false;
        if(s_toolsPos.x>disp.x-panelW){ s_toolsPos.x=disp.x-panelW; clampPos=true; }
        if(s_toolsPos.y>disp.y-panelH){ s_toolsPos.y=disp.y-panelH; clampPos=true; }
        if(s_toolsPos.x<0){ s_toolsPos.x=0; clampPos=true; }
        if(s_toolsPos.y<0){ s_toolsPos.y=0; clampPos=true; }
        ImGui::SetNextWindowPos(s_toolsPos,(forcePos||clampPos)?ImGuiCond_Always:ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowSize(ImVec2(panelW,panelH),ImGuiCond_Always);
        if(ImGui::Begin("Layout Tools",NULL,ImGuiWindowFlags_NoCollapse|ImGuiWindowFlags_NoSavedSettings|ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoScrollWithMouse)){
            s_toolsPos=ImGui::GetWindowPos(); s_toolsSize=ImGui::GetWindowSize();
            ImGuiStyle& style=ImGui::GetStyle();
            // Item panel persis ukuran window Pengaturan: frame padding,
            // scrollbar, dan tinggi button/slider/checkbox default
            // (tidak digedein). Hitbox tetap selebar item-nya.
            float btnH=0.0f; // 0 = tinggi frame default, sama kayak Pengaturan
            float halfW=(ImGui::GetContentRegionAvail().x-style.ItemSpacing.x)*0.5f;
            if(ImGui::Button(s_toolsMinimized?"Expand":"Minimize",ImVec2(halfW,btnH))) s_toolsMinimized=!s_toolsMinimized;
            ImGui::SameLine();
            if(ImGui::Button("Done",ImVec2(halfW,btnH))){ g_editButtonMode=0; s_toolsWasOpen=false; layout_save(); }
            if(!s_toolsMinimized){
                // Satu-satunya jalan scroll: thumb/track scrollbar ini.
                // drag_scroll_lerp sengaja TIDAK dipanggil di sini.
                if(ImGui::BeginChild("##layoutScroll",ImVec2(0,0),false,ImGuiWindowFlags_AlwaysVerticalScrollbar|ImGuiWindowFlags_NoScrollWithMouse)){
                    ImGui::TextWrapped("Move: drag tombol di layar.");
                    if(s_layoutSel==3&&configAnalogAutoCenter) s_layoutSel=0;
                    // Tombol pemilih elemen: grid sama lebar, tinggi
                    // default kayak button Pengaturan.
                    int visible[8], nv=0;
                    for(int i=0;i<8;i++){ if(i==3&&configAnalogAutoCenter) continue; visible[nv++]=i; }
                    int cols=nv<4?nv:4;
                    float selW=(ImGui::GetContentRegionAvail().x-style.ItemSpacing.x*(cols-1))/cols;
                    float selH=0.0f; // tinggi frame default
                    for(int k=0;k<nv;k++){ int i=visible[k];
                        if(k%cols) ImGui::SameLine();
                        bool sel=(i==s_layoutSel);
                        if(sel){
                            ImGui::PushStyleColor(ImGuiCol_Button,ImVec4(0.28f,0.52f,0.80f,1.00f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered,ImVec4(0.34f,0.60f,0.90f,1.00f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonActive,ImVec4(0.40f,0.68f,1.00f,1.00f));
                        }
                        if(ImGui::Button(labels[i],ImVec2(selW,selH))) s_layoutSel=i;
                        if(sel) ImGui::PopStyleColor(3);
                    }
                    bool layoutLocked=(s_layoutSel==7); // minimap: posisi/skala/opacity dikunci
                    ImGui::Text("Selected: %s%s",labels[s_layoutSel],layoutLocked?" (Locked)":"");
                    if(layoutLocked) ImGui::TextWrapped("Minimap is locked for now: its position and scale cannot be changed yet.");
                    static float lockedScale=1.0f, lockedOpacity=1.0f;
                    float* scalePtr=layoutLocked?&lockedScale:(s_layoutSel==3?&configJoySize:&configLayoutScale[s_layoutSel]);
                    float* opPtr=layoutLocked?&lockedOpacity:(s_layoutSel==3?&configJoyOpacity:&configLayoutOpacity[s_layoutSel]);
                    ImGui::BeginDisabled(layoutLocked);
                    ImGui::Text("Resize"); ImGui::SetNextItemWidth(-1);
                    if(slider_float("##layoutResize",scalePtr,0.5f,3.0f,"%.2f")&&!layoutLocked) layout_save();
                    ImGui::Text("Opacity"); ImGui::SetNextItemWidth(-1);
                    if(slider_float("##layoutOpacity",opPtr,0.1f,1.0f,"%.2f")&&!layoutLocked) layout_save();
                    ImGui::EndDisabled();
                    bool snap=g_snapGrid!=0;
                    if(ImGui::Checkbox("Snap to Grid (anchor center)",&snap)){g_snapGrid=snap?1:0;layout_save();}
                    ImGui::Text("Grid Size (dp)"); ImGui::SetNextItemWidth(-1);
                    if(slider_float("##layoutGrid",&g_gridSize,2.0f,256.0f,"%.0f")) layout_save();
                    // Reset Layout TIDAK ngereset toggle Snap to Grid / nilai grid.
                    if(ImGui::Button("Reset Layout",ImVec2(-1,btnH))){ const float defOp[7]={0.60f,0.60f,0.60f,0.85f,0.84f,0.84f,0.84f}; for(int i=0;i<7;i++){configLayoutX[i]=-1;configLayoutY[i]=-1;configLayoutScale[i]=1;configLayoutOpacity[i]=defOp[i];} configJoySize=1;configJoyOpacity=0.85f;layout_save(); }
                }
                ImGui::EndChild();
            }
            s_toolsPos=ImGui::GetWindowPos(); s_toolsSize=ImGui::GetWindowSize();
        }
        ImGui::End();
      } }
    // Item langsung lepas pas jari diangkat, tapi HARUS sesudah semua
    // widget memproses release frame ini (klik button kepicu pas
    // release, kalau dibersihkan sebelum widget jalan kliknya batal).
    if (ImGui::IsMouseReleased(0)) {
        ImGui::ClearActiveID();
    }
    // Rect slider frame ini jadi acuan klik frame berikutnya.
    s_sliderRectCount = s_sliderRectCountCur;
    for (int i = 0; i < s_sliderRectCount; i++) {
        s_sliderRectMin[i] = s_sliderRectMinCur[i];
        s_sliderRectMax[i] = s_sliderRectMaxCur[i];
    }
    s_sliderRectCountCur = 0;
    // Overlay ZU / ZD DISABLE - FORCE CLOSE PAS OPEN, DisplaySize masih 0 pas baru open + NoMove + Always bikin ImGui crash
    // Balikin ke yang udah aman: virtual P / M + ImGui menu Z+ / Z- di Tab Debug, overlay dimatiin dulu!
    ImGui::Render();
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

void imgui_menu_shutdown() {
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
}

} // extern "C"
