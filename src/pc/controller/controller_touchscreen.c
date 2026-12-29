//Feel free to use it in your port too, but please keep authorship!
//Touch Controls made by: VDavid003
#ifdef TOUCH_CONTROLS
#include <ultra64.h>
#include <PR/ultratypes.h>
#include <PR/gbi.h>

#include "config.h"
#include "sm64.h"
#include "game/game_init.h"
#include "game/memory.h"
#include "game/segment2.h"
#include "gfx_dimensions.h"
#include "pc/gfx/gfx_pc.h"

#include "controller_api.h"
#include "controller_touchscreen.h"
#include <stdlib.h>
#include <math.h>
#include "game/game_init.h"
extern float configAnalogSens;
extern float configLayoutX[4], configLayoutY[4];
extern float configJoySize;
extern int configAnalogAutoCenter;
extern int g_sdlWinW, g_sdlWinH;

#define SCREEN_WIDTH_API 1280
#define SCREEN_HEIGHT_API 960

#define LEFT_EDGE ((int)floorf(SCREEN_WIDTH_API / 2 - SCREEN_HEIGHT_API / 2 * gfx_current_dimensions.aspect_ratio))
#define RIGHT_EDGE ((int)ceilf(SCREEN_WIDTH_API / 2 + SCREEN_HEIGHT_API / 2 * gfx_current_dimensions.aspect_ratio))

#define CORRECT_TOUCH_X(x) ((x * (RIGHT_EDGE - LEFT_EDGE)) + LEFT_EDGE)
#define CORRECT_TOUCH_Y(y) (y * SCREEN_HEIGHT_API)

#define JOYSTICK_SIZE 280

enum ControlElementType {
    Joystick,
    Button
};

struct Position {
    s32 x,y;
};

struct ControlElement {
    enum ControlElementType type;
    struct Position (*GetPos)();
    u8 touchID; //0 = not being touched, 1-255 = Finger being used
    //Joystick
    int joyX, joyY;
    //Button
    int buttonID;
    char character;
    int slideTouch;
    //Zoom baru Z+ / Z- : 0 = button game biasa, 1 = Z+ (zoom masuk), -1 = Z- (zoom keluar), buttonID = 0 biar gak ke game
    int zoomDir;
};

#include "controller_touchscreen_layouts.inc"

static struct ControlElement *ControlElements = ControlElementsDefault;
int g_editButtonMode = 0;
int g_snapGrid = 1;
float g_gridSize = 64.0f; // PPSSPP iTouchSnapGridSize default 64dp, range 2..256
static int ControlElementsLength = sizeof(ControlElementsDefault)/sizeof(struct ControlElement);

// UI CLICKABLE MENU: tap layar di title/file-select = klik item di titik itu.
// Mode di-refresh tiap frame sama menu-nya (1=title PRESS START, 2=file select),
// jadi tap gameplay biasa gak ikut ke-queue. Klik di-consume menu yg aktif.
int g_menuTouchMode = 0;
u32 g_menuTouchModeFrame = 0;
int g_menuTouchClickPending = 0;
float g_menuTouchClickX = 0.0f; // koordinat kursor menu (-132..132)
float g_menuTouchClickY = 0.0f; // koordinat kursor menu (-90..90)
static int s_menuTouchFinger = 0;
static int s_menuTouchKind = 0; // 1=title lanjut, 2=file select, 3=kepala Mario
int g_menuTouchDragPending = 0;
float g_menuTouchDragX = 0.0f;
float g_menuTouchDragY = 0.0f;
int g_titleHeadTouchActive = 0;
int g_titleCursorTouchActive = 0;
unsigned int g_titleCursorTouchUntil = 0; // kursor tetap di posisi jari sesudah tap // kursor tangan title ngikut jari pas drag
static float s_titleTouchStartX = 0.0f;
static float s_titleTouchStartY = 0.0f;
float g_titleHeadTouchX = 0.0f; // koordinat kursor menu, sama kayak klik
float g_titleHeadTouchY = 0.0f;
// ROMBAK HUD: virtual control dihapus, sisa gerak + kamera.
// Gerak: 40% layar kiri, analog diam di titik jari pertama nekan, TANPA
// tampilan analog. Kamera: drag area kanan (di imgui_menu.cpp, tetap).
static int s_moveFinger = 0;
int g_joyActive = 0;
float g_joyOriginNX = 0.0f, g_joyOriginNY = 0.0f;
float g_joyCurNX = 0.0f, g_joyCurNY = 0.0f;
static float s_moveOriginX = 0.0f, s_moveOriginY = 0.0f;
static float s_moveCurX = 0.0f, s_moveCurY = 0.0f;
// Tap pas cutscene = skip: tap pertama toast + arm, tap kedua skip beneran.
int g_cutsceneTouchSkippable = 0; // di-refresh mario_execute_cutscene_action
int g_cutsceneTouchDialog = 0;
u32 g_cutsceneTouchFrame = 0;
static u32 s_skipArmUntil = 0;
// Pulse tombol dengan edge yang DIPAKSA: read pertama tombol dimatikan
// dulu (walau lagi nyangkut held, mis. jari A diangkat pas dialog
// kebuka sehingga release-nya kelewat), read berikutnya tombol nyala
// 3 tick. Tanpa ini buttonPressed tidak pernah muncul kalau A sudah
// ke-held dari sebelumnya, dan dialog tidak bisa lanjut pakai tap
// (kejadian di Bob-omb Buddy BOB: A ke-held pas dialog kebuka).
static int s_pulseButton = 0;
static int s_pulsePhase = 0; // 1 = read mati, 2..4 = read nyala
void touchscreen_pulse_button(int button) {
    s_pulseButton = button;
    s_pulsePhase = 1;
}
static void touchscreen_cancel_pulse(void) {
    s_pulseButton = 0;
    s_pulsePhase = 0;
}
// Tombol aksi yang ditahan jari (A/B/Z dari HUD ImGui).
static int s_heldButtons = 0;
void touchscreen_set_held(int button, int down) {
    if (down) s_heldButtons |= button;
    else s_heldButtons &= ~button;
}
// Kepemilikan gestur per jari: satu fingerId = satu owner sejak
// touch-down sampai touch-up. ImGui jalan duluan di event loop, jadi
// tombol A/B/Z, kamera, dan icon HUD klaim di sana; touch_down di
// sini TIDAK boleh klaim ulang jari yang sama jadi analog/tap
// (itu tabrakan klik pertama tombol area kiri vs analog, dan jari
// ketiga/keempat yang nimpa owner jari lain).
// touchID = SDL fingerId + 1 (fingerId 0 valid, sentinel tetap 0).
enum TouchOwner { TO_NONE=0, TO_ANALOG=1, TO_BUTTON=2, TO_CAMERA=3,
                  TO_HUD=4, TO_MENU=5, TO_TAP=6 };
#define TOUCH_OWNER_SLOTS 16
static int s_ownerTouch[TOUCH_OWNER_SLOTS];
static int s_ownerKind[TOUCH_OWNER_SLOTS];
int touchscreen_owner_of(int touchID) {
    for (int i = 0; i < TOUCH_OWNER_SLOTS; i++)
        if (s_ownerTouch[i] == touchID) return s_ownerKind[i];
    return TO_NONE;
}
int touchscreen_claim_owner(int touchID, int owner) {
    if (touchID == 0) return 0;
    int cur = touchscreen_owner_of(touchID);
    if (cur != TO_NONE) return cur == owner;
    for (int i = 0; i < TOUCH_OWNER_SLOTS; i++)
        if (s_ownerTouch[i] == 0) {
            s_ownerTouch[i] = touchID; s_ownerKind[i] = owner; return 1;
        }
    return 0;
}
void touchscreen_release_owner(int touchID) {
    for (int i = 0; i < TOUCH_OWNER_SLOTS; i++)
        if (s_ownerTouch[i] == touchID) { s_ownerTouch[i] = 0; s_ownerKind[i] = TO_NONE; }
}
static int s_tapFinger = 0;
// Antrean advance dialog level-game: tap pas dialog langsung di-queue
// di touch_down (bukan nunggu touch_up + pulse A). Jalur lama rapuh:
// gate drag vertikal ~49px / hold >30 tick / slot tap ketimpa jari
// lain bikin tap tidak pernah jadi pulse, dan edge pulse yang jatuh
// di state OPENING/HORIZONTAL terbuang permanen. Queue ini di-consume
// render_dialog_entries pas state VERTICAL, bypass edge controller.
static int s_dialogAdvancePending = 0;
static u32 s_dialogAdvanceFrame = 0;
void touchscreen_queue_dialog_advance(void) {
    s_dialogAdvancePending = 1;
    s_dialogAdvanceFrame = gGlobalTimer;
}
int touchscreen_consume_dialog_advance(void) {
    if (!s_dialogAdvancePending) return 0;
    s_dialogAdvancePending = 0;
    // Kedaluwarsa: cukup melewati OPENING 12 + HORIZONTAL 8 tick,
    // jangan sampai bocor advance dialog berikutnya.
    return gGlobalTimer - s_dialogAdvanceFrame <= 90;
}
void touchscreen_clear_dialog_advance(void) {
    s_dialogAdvancePending = 0;
}
// Cutscene/dialog aktif: flag di-refresh tiap tick mario_execute_cutscene_action.
extern int gameplay_active(void);
int imgui_cutscene_active(void) {
    return g_cutsceneTouchFrame != 0
        && gGlobalTimer - g_cutsceneTouchFrame <= 10;
}
static float s_tapStartX = 0.0f, s_tapStartY = 0.0f;
static u32 s_tapStartFrame = 0;
static void menu_touch_pos(struct TouchEvent* event, float *x, float *y) {
    *x = CORRECT_TOUCH_X(event->x) / 4.0f - 160.0f;
    *y = 120.0f - CORRECT_TOUCH_Y(event->y) / 4.0f;
    // Start menu: jarak geser kursor JANGAN dibatasi, biarin sejauh jari.
    // File select tetap di-clamp area kursor bawaannya.
    if (g_menuTouchMode != 1) {
        if (*x > 132.0f) *x = 132.0f;
        if (*x < -132.0f) *x = -132.0f;
        if (*y > 90.0f) *y = 90.0f;
        if (*y < -90.0f) *y = -90.0f;
    }
}

#define TRIGGER_DETECT(size) (((pos.x + size / 2 > CORRECT_TOUCH_X(event->x)) && (pos.x - size / 2 < CORRECT_TOUCH_X(event->x))) &&\
                              ((pos.y + size / 2 > CORRECT_TOUCH_Y(event->y)) && (pos.y - size / 2 < CORRECT_TOUCH_Y(event->y))))

void touch_down(struct TouchEvent* event) {
    struct Position pos;
    // Jari sudah diklaim ImGui (tombol/kamera/HUD/menu): jangan
    // klaim ulang jadi analog di sini. Pengecualian: jari kamera di
    // title/file-select harus jadi jari menu-touch, dan jari kamera
    // pas cutscene tetap kandidat tap skip (kamera tidak menghalangi
    // tap singkat), tanpa mengambil alih analog.
    { int ow = touchscreen_owner_of(event->touchID);
      if (ow == TO_CAMERA && !g_editButtonMode && g_menuTouchMode != 0
          && gGlobalTimer - g_menuTouchModeFrame <= 10) {
          touchscreen_release_owner(event->touchID);
      } else if (ow != TO_NONE) {
          if (ow == TO_CAMERA && s_tapFinger == 0
              && g_cutsceneTouchSkippable
              && gGlobalTimer - g_cutsceneTouchFrame <= 10) {
              s_tapFinger = event->touchID;
              s_tapStartX = event->x; s_tapStartY = event->y;
              s_tapStartFrame = gGlobalTimer;
          }
          return;
      } }
    // Menu clickable: tap di mana aja = klik di titik itu, jangan aktifin
    // tombol/joystick virtual di bawahnya (biar gak dobel A/START di kursor lama).
    // Tap di area ImGui tetap buat ImGui.
    if (!g_editButtonMode && g_menuTouchMode != 0
        && gGlobalTimer - g_menuTouchModeFrame <= 10) {
        extern int imgui_wants_capture(void);
        if (!imgui_wants_capture()) {
            float mx, my;
            menu_touch_pos(event, &mx, &my);
            if (s_menuTouchFinger != 0) return; // jari menu pertama menang
            if (!touchscreen_claim_owner(event->touchID, TO_MENU)) return;
            s_menuTouchFinger = event->touchID;
            if (g_menuTouchMode == 1) {
                // Kursor tangan title ngikut jari dari titik sentuh pertama.
                g_titleCursorTouchActive = 1;
                g_titleHeadTouchX = mx;
                g_titleHeadTouchY = my;
                s_titleTouchStartX = mx;
                s_titleTouchStartY = my;
                if (mx >= -78.0f && mx <= 78.0f && my >= -70.0f && my <= 90.0f) {
                    // HITBOX KEPALA MARIO seukuran kepalanya: area ini khusus
                    // interaksi Mario (grab/tarik muka), DIBLOKIR dari lanjut
                    // ke menu berikutnya. Tap singkat di luar kepala = lanjut.
                    s_menuTouchKind = 3;
                    g_titleHeadTouchActive = 1;
                } else {
                    s_menuTouchKind = 1;
                }
            } else if (g_menuTouchMode == 2) {
                // File select: kursor ngikut jari selama drag, klik pas jari
                // diangkat di item-nya.
                s_menuTouchKind = 2;
                g_menuTouchDragX = mx;
                g_menuTouchDragY = my;
                g_menuTouchDragPending = 1;
            }
            return;
        }
    }
    // Gameplay: catat kandidat tap (buat skip cutscene) + analog gerak kiri.
    { extern int imgui_wants_capture(void);
      extern int imgui_menu_open(void);
      // Pas dialog/cutscene, tap di mana pun (termasuk area icon HUD
      // yang lagi sembunyi) tetap dicatat buat lanjutin dialog.
      extern short gDialogID;
      extern short gMenuMode;
      int dialogTap = (gDialogID != -1 && gMenuMode == -1)
          || (g_cutsceneTouchDialog && g_cutsceneTouchSkippable
              && gGlobalTimer - g_cutsceneTouchFrame <= 10);
      if (!g_editButtonMode && !imgui_menu_open() && dialogTap) {
          // Tap dialog: queue advance SEKARANG di jari turun. Tidak
          // peduli drag/durasi/jari lain resting, dialog pasti lanjut.
          touchscreen_queue_dialog_advance();
      }
      if (!g_editButtonMode && !imgui_menu_open()
          && (dialogTap || !imgui_wants_capture())) {
          // Kandidat tap pertama menang; jari ketiga/keempat tidak
          // nimpa tap yang lagi jalan.
          if (s_tapFinger == 0) {
              s_tapFinger = event->touchID;
              s_tapStartX = event->x;
              s_tapStartY = event->y;
              s_tapStartFrame = gGlobalTimer;
          }
          float joyCx = (configLayoutX[3] >= 0 && configLayoutY[3] >= 0) ? configLayoutX[3] : 0.18f;
          float joyCy = (configLayoutX[3] >= 0 && configLayoutY[3] >= 0) ? configLayoutY[3] : 0.75f;
          float joyDx = (event->x - joyCx) * (float)(g_sdlWinW > 0 ? g_sdlWinW : 1280);
          float joyDy = (event->y - joyCy) * (float)(g_sdlWinH > 0 ? g_sdlWinH : 720);
          float joyR = 120.0f * configJoySize;
          int joyHit = configAnalogAutoCenter ? (event->x < 0.4f)
                                              : (joyDx * joyDx + joyDy * joyDy <= joyR * joyR);
          if (joyHit && s_moveFinger == 0 && gameplay_active()
              && touchscreen_claim_owner(event->touchID, TO_ANALOG)) {
              s_moveFinger = event->touchID;
              float ox = configAnalogAutoCenter ? event->x : joyCx;
              float oy = configAnalogAutoCenter ? event->y : joyCy;
              s_moveOriginX = CORRECT_TOUCH_X(ox);
              s_moveOriginY = CORRECT_TOUCH_Y(oy);
              s_moveCurX = CORRECT_TOUCH_X(event->x);
              s_moveCurY = CORRECT_TOUCH_Y(event->y);
              g_joyActive = 1;
              g_joyOriginNX = ox; g_joyOriginNY = oy;
              g_joyCurNX = event->x; g_joyCurNY = event->y;
          } else if (s_tapFinger == event->touchID) {
              touchscreen_claim_owner(event->touchID, TO_TAP);
          }
      } }
}

void touch_motion(struct TouchEvent* event) {
    { int ow = touchscreen_owner_of(event->touchID);
      if (ow == TO_BUTTON || ow == TO_CAMERA || ow == TO_HUD) return; }
    // Dialog/cutscene: joystick batal, tidak boleh muncul.
    if (!gameplay_active() && s_moveFinger != 0) {
        touchscreen_release_owner(s_moveFinger); s_moveFinger = 0; g_joyActive = 0;
    }
    // Drag pas dialog: lepas input A/B dulu, biar teks yang lagi
    // scroll bisa dibaca, tidak ke-skip/kecepat sama input nempel.
    if (event->touchID == s_tapFinger && g_cutsceneTouchDialog
        && !gameplay_active()) {
        float _dx = event->x - s_tapStartX;
        float _dy = event->y - s_tapStartY;
        if (_dx * _dx + _dy * _dy > 0.045f * 0.045f) {
            touchscreen_cancel_pulse();
            s_skipArmUntil = 0;
        }
    }
    // Menu ImGui kebuka: batalkan jari move yang lagi jalan, sentuhan
    // menu tidak boleh bocor jadi gerak Mario.
    { extern int imgui_menu_open(void);
      if (imgui_menu_open()) {
          if (s_moveFinger != 0) touchscreen_release_owner(s_moveFinger);
          s_moveFinger = 0;
          g_joyActive = 0;
          return;
      } }
    if (event->touchID == s_menuTouchFinger) {
        float mx, my;
        menu_touch_pos(event, &mx, &my);
        if (s_menuTouchKind == 2) { // kursor tangan ngikut jari pas drag
            g_menuTouchDragX = mx;
            g_menuTouchDragY = my;
            g_menuTouchDragPending = 1;
        } else if (s_menuTouchKind == 1 || s_menuTouchKind == 3) { // kursor/tarik muka ngikut jari
            g_titleHeadTouchX = mx;
            g_titleHeadTouchY = my;
        }
        return; // jari klik menu, bukan slide tombol
    }
    if (event->touchID == s_moveFinger) {
        float dx, dy, len;
        s_moveCurX = CORRECT_TOUCH_X(event->x);
        s_moveCurY = CORRECT_TOUCH_Y(event->y);
        // Analog DIAM di posisi pertama jari nekan: origin tidak pernah
        // geser ngikutin jari. Jari keluar radius = stick mentok, knob
        // visual di-clamp di tepi base (di imgui_menu.cpp).
        (void)dx; (void)dy; (void)len;
        g_joyCurNX = event->x; g_joyCurNY = event->y;
    }
}

static void handle_touch_up(int i) {//seperated for when the layout changes
    ControlElements[i].touchID = 0;
    switch (ControlElements[i].type) {
        case Joystick:
            ControlElements[i].joyX = 0;
            ControlElements[i].joyY = 0;
            break;
        case Button:
            break;
    }
}

void touch_up(struct TouchEvent* event) {
    if (event->touchID == s_menuTouchFinger) {
        if (s_menuTouchKind == 2) { // klik item pas jari diangkat
            menu_touch_pos(event, &g_menuTouchClickX, &g_menuTouchClickY);
            g_menuTouchClickPending = 1;
        } else if (s_menuTouchKind == 1) {
            float mx, my, dx, dy;
            menu_touch_pos(event, &mx, &my);
            dx = mx - s_titleTouchStartX;
            dy = my - s_titleTouchStartY;
            // Tap singkat di luar kepala = lanjut menu berikutnya.
            // Drag jauh = cuma mindahin kursor, gak lanjut.
            if (dx * dx + dy * dy < 15.0f * 15.0f
                && !(mx >= -78.0f && mx <= 78.0f && my >= -70.0f && my <= 90.0f)) {
                g_menuTouchClickX = mx;
                g_menuTouchClickY = my;
                g_menuTouchClickPending = 1;
            }
            // Tap doang: kursor TETAP di posisi jari (tanpa batas) sesudah
            // jari diangkat, jangan langsung balik kena border Goddard.
            // Posisi akhir jari juga diterusin ke kursor file select, biar
            // pas menu berikutnya kebuka kursornya udah di posisi jari.
            g_titleHeadTouchX = mx;
            g_titleHeadTouchY = my;
            g_menuTouchDragX = mx;
            g_menuTouchDragY = my;
            g_menuTouchDragPending = 1;
            g_titleCursorTouchActive = 0;
            g_titleCursorTouchUntil = gGlobalTimer + 45;
        } else if (s_menuTouchKind == 3) {
            g_titleHeadTouchActive = 0; // lepas muka Mario
            g_titleCursorTouchActive = 0;
            g_titleCursorTouchUntil = gGlobalTimer + 45;
        }
        s_menuTouchFinger = 0;
        s_menuTouchKind = 0;
        touchscreen_release_owner(event->touchID);
        return;
    }
    if (event->touchID == s_moveFinger) { s_moveFinger = 0; g_joyActive = 0; }
    if (event->touchID == s_tapFinger) {
        float dx = event->x - s_tapStartX;
        float dy = event->y - s_tapStartY;
        s_tapFinger = 0;
        // Tap singkat (bukan drag gerak/kamera) pas cutscene/dialog:
        extern short gMenuMode;
        if (dx * dx + dy * dy < 0.045f * 0.045f
            && gGlobalTimer - s_tapStartFrame <= 30
            && gMenuMode != 2 && gMenuMode != 3
            && g_cutsceneTouchSkippable
            && gGlobalTimer - g_cutsceneTouchFrame <= 10) {
            if (g_cutsceneTouchDialog) {
                // Dialog sudah di-advance lewat queue di touch_down;
                // pulse A di sini malah bisa dobel-advance halaman.
                s_skipArmUntil = 0;
            } else if (gGlobalTimer <= s_skipArmUntil) {
                // Tap kedua: skip cutscene beneran pake START.
                touchscreen_pulse_button(START_BUTTON);
                s_skipArmUntil = 0;
            } else {
                extern void imgui_show_toast(const char *text);
                imgui_show_toast("Tap lagi buat skip cutscene");
                s_skipArmUntil = gGlobalTimer + 90; // ~3 detik
            }
        }
    }
    touchscreen_release_owner(event->touchID);
}

ALIGNED8 static const u8 texture_button[] = {
#include "textures/touchcontrols/touch_button.rgba16.inc.c"
};

ALIGNED8 static const u8 texture_button_dark[] = {
#include "textures/touchcontrols/touch_button_dark.rgba16.inc.c"
};

//Sprite drawing code stolen from src/game/print.c

static void select_button_texture(int dark) {
    const u8 *const *glyphs = segmented_to_virtual(main_hud_lut);

    gDPPipeSync(gDisplayListHead++);
    if (!dark) {
        gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texture_button);
    }
    else {
        gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, texture_button_dark);
    }
    gSPDisplayList(gDisplayListHead++, dl_hud_img_load_tex_block);
}

static void select_char_texture(char num) {
    const u8 *const *glyphs = segmented_to_virtual(main_hud_lut);

    gDPPipeSync(gDisplayListHead++);
    gDPSetTextureImage(gDisplayListHead++, G_IM_FMT_RGBA, G_IM_SIZ_16b, 1, glyphs[num - 87]);
    gSPDisplayList(gDisplayListHead++, dl_hud_img_load_tex_block);
}

static void DrawSprite(s32 x, s32 y, int scaling) {
    gSPTextureRectangle(gDisplayListHead++, x - (15 << scaling), y - (15 << scaling), x + (15 << scaling),
                        y + (15 << scaling), G_TX_RENDERTILE, 0, 0, 4 << (11 - scaling), 1 << (11 - scaling));
}


// SKIN DOANG - Shaolin Monks Rangga Casper, mode Xbox - V4 FINAL
// V1 gagal: pake 'A'/'B' besar, padahal layout lu 'a'/'b' kecil + gak ada MODULATE
// V4: mapping pake buttonID + zoomDir, combine dipaksa MODULATE biar warna nempel
// Urutan: base -> overlay solid -> outline lagi -> huruf. Outline gak ketimpa.
static void shaolin_skin_set_prim(int buttonID, int zoomDir, int pressed) {
    if (!pressed) {
        gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
        return;
    }
    gDPSetCombineMode(gDisplayListHead++, G_CC_MODULATERGB, G_CC_MODULATERGB);
    if (zoomDir == 1) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 82, 176, 66, 255); return; }
    if (zoomDir == -1) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 232, 17, 35, 255); return; }
    if (buttonID == A_BUTTON) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 82, 176, 66, 255); return; }
    if (buttonID == B_BUTTON) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 232, 17, 35, 255); return; }
    if (buttonID == START_BUTTON) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255); return; }
    if (buttonID == Z_TRIG) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 180, 180, 180, 255); return; }
    if (buttonID == R_TRIG) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 80, 80, 90, 255); return; }
    if (buttonID == U_CBUTTONS) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 185, 0, 255); return; }
    if (buttonID == D_CBUTTONS) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 0, 120, 215, 255); return; }
    if (buttonID == L_CBUTTONS) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 0, 120, 215, 255); return; }
    if (buttonID == R_CBUTTONS) { gDPSetPrimColor(gDisplayListHead++, 0, 0, 0, 120, 215, 255); return; }
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
}
static void shaolin_skin_reset_combine(void) {
    gDPSetCombineMode(gDisplayListHead++, G_CC_DECALRGBA, G_CC_DECALRGBA);
    gDPSetPrimColor(gDisplayListHead++, 0, 0, 255, 255, 255, 255);
}

void render_touch_controls(void) {
    // ROMBAK HUD: virtual control dihapus total, gak ada tampilan analog/
    // tombol dulu. Gerak + kamera tetap jalan tanpa HUD.
    return;
}

static void touchscreen_init(void) {
}

static void touchscreen_read(OSContPad *pad) {
    extern int g_ZoomHold;
    g_ZoomHold = 0; // tombol zoom virtual udah dihapus
    if (g_editButtonMode) { pad->button = 0; pad->stick_x = 0; pad->stick_y = 0; return; }
    pad->button |= s_heldButtons;
    if (s_pulseButton) {
        if (s_pulsePhase == 1) {
            // Read mati: paksa lepas biar read nyala berikutnya jadi
            // buttonPressed edge, bukan held yang sudah lama nempel.
            pad->button &= ~s_pulseButton;
            s_heldButtons &= ~s_pulseButton;
            s_pulsePhase = 2;
        } else {
            pad->button |= s_pulseButton;
            if (++s_pulsePhase > 4) touchscreen_cancel_pulse();
        }
    }
    if (s_moveFinger != 0) {
        float dx = s_moveCurX - s_moveOriginX;
        float dy = s_moveCurY - s_moveOriginY;
        float len = sqrtf(dx * dx + dy * dy);
        if (len > 12.0f) { // deadzone kecil
            float mag = (len - 12.0f) / (140.0f - 12.0f);
            if (mag > 1.0f) mag = 1.0f;
            pad->stick_x = (int)(dx / len * mag * 127.0f * configAnalogSens);
            pad->stick_y = (int)(-dy / len * mag * 127.0f * configAnalogSens);
            if (pad->stick_x > 127) pad->stick_x = 127;
            if (pad->stick_x < -128) pad->stick_x = -128;
            if (pad->stick_y > 127) pad->stick_y = 127;
            if (pad->stick_y < -128) pad->stick_y = -128;
        }
    }
}

static u32 touchscreen_rawkey(void) { //dunno what this does but I'll skip it for now
    return VK_INVALID;
}

struct ControllerAPI controller_touchscreen = {
    0,
    touchscreen_init,
    touchscreen_read,
    touchscreen_rawkey,
    NULL,
    NULL,
    NULL,
    NULL
};
#endif
