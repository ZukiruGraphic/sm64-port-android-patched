// MINIMAP realtime dari atas: base map + obstacle dirender tiap frame dari
// geometri collision level (static + dynamic surface), marker entitas dari
// object list. Digambar lingkaran di imgui_menu.cpp, auto-rotate ikut kamera.
#include <ultra64.h>
#include "sm64.h"
#include "types.h"
#include "behavior_data.h"
#include "game/game_init.h"
#include "game/area.h"
#include "game/camera.h"
#include "game/interaction.h"
#include "game/level_update.h"
#include "game/object_list_processor.h"
#include "engine/surface_load.h"
#include "engine/graph_node.h"
#include <math.h>
#include <string.h>
#include <stdint.h>

struct MinimapTri { float x[3]; float z[3]; float y; int kind; int surfType; int terrain; }; // kind 0 floor,1 wall,2 dynamic floor,3 dynamic wall; surfType SURFACE_*, terrain TERRAIN_* area
struct MinimapMarker { float x; float z; int kind; }; // 0 enemy,1 npc,2 boss,3 objective,4 door,5 sign,6 item

// Gameplay murni: bukan menu/title/file select/pause, bukan
// dialog, bukan cutscene. Buat tombol log dialog.
int gameplay_active(void) {
    extern int g_menuTouchMode;
    extern unsigned int g_menuTouchModeFrame;
    extern unsigned int g_minimapPlayModeNormalFrame;
    if (gMarioState == NULL || gCurrentArea == NULL || gCurrLevelNum <= 0) return 0;
    if (g_menuTouchMode != 0 && gGlobalTimer - g_menuTouchModeFrame <= 10) return 0;
    if (gPauseScreenMode != 0) return 0;
    if (gCameraMovementFlags & CAM_MOVE_PAUSE_SCREEN) return 0;
    if (gGlobalTimer - g_minimapPlayModeNormalFrame > 2) return 0;
    if ((gMarioState->action & ACT_GROUP_MASK) == ACT_GROUP_CUTSCENE) return 0;
    return 1;
}

int minimap_active(float *marioX, float *marioY, float *marioZ,
                   float *camFx, float *camFz, float *marioYaw) {
    extern int g_menuTouchMode;
    extern unsigned int g_menuTouchModeFrame;
    if (gMarioState == NULL || gCurrentArea == NULL || gCurrLevelNum <= 0) return 0;
    if (g_menuTouchMode != 0 && gGlobalTimer - g_menuTouchModeFrame <= 10) return 0; // title/file select
    { extern short gDialogID;
      extern short gMenuMode;
      int dialogOpen = (gDialogID != -1 && gMenuMode == -1);
      // Dialog: minimap tetap tampil di semua map, sama kayak kastil.
      // Gate pause/play-mode di bawah beda perilaku course vs kastil
      // pas dialog NPC, jadi dialog override gate itu (title tetap hide).
      if (!dialogOpen) {
          if (gPauseScreenMode != 0) return 0; // pause menu: hide
          if (gCameraMovementFlags & CAM_MOVE_PAUSE_SCREEN) return 0; // lagi pause
          { extern unsigned int g_minimapPlayModeNormalFrame;
            if (gGlobalTimer - g_minimapPlayModeNormalFrame > 2) return 0; }
      } }
    // Cutscene: hide, kecuali dialog/event (baca dialog/sign, nunggu dialog).
    // Selain itu cuma pas Mario bisa digerakin (action bukan grup cutscene).
    if ((gMarioState->action & ACT_GROUP_MASK) == ACT_GROUP_CUTSCENE
        && gMarioState->action != ACT_READING_NPC_DIALOG
        && gMarioState->action != ACT_READING_AUTOMATIC_DIALOG
        && gMarioState->action != ACT_WAITING_FOR_DIALOG
        && gMarioState->action != ACT_READING_SIGN) return 0;
    *marioX = gMarioState->pos[0];
    *marioY = gMarioState->pos[1];
    *marioZ = gMarioState->pos[2];
    float fx = gLakituState.focus[0] - gLakituState.pos[0];
    float fz = gLakituState.focus[2] - gLakituState.pos[2];
    float len = sqrtf(fx * fx + fz * fz);
    if (len < 1.0f) { fx = 0.0f; fz = -1.0f; len = 1.0f; }
    *camFx = fx / len;
    *camFz = fz / len;
    *marioYaw = gMarioState->faceAngle[1] * (3.14159265f / 32768.0f);
    return 1;
}

// Dedupe surface pakai hash open-addressing: dulu linear scan seen[]
// per surface = O(n^2), di course ribuan surface itu jutaan compare
// per rebuild minimap. Sekarang O(1) amortized per surface.
#define SEEN_HASH_SIZE 16384
static struct Surface *s_seenHash[SEEN_HASH_SIZE];
static int tri_seen_insert(struct Surface *s) {
    unsigned int h = (unsigned int)((uintptr_t)s >> 4) * 2654435761u;
    for (int i = 0; i < SEEN_HASH_SIZE; i++) {
        struct Surface **slot = &s_seenHash[(h + i) & (SEEN_HASH_SIZE - 1)];
        if (*slot == s) return 1;
        if (*slot == NULL) { *slot = s; return 0; }
    }
    return 0;
}

int minimap_get_tris(struct MinimapTri *out, int maxOut, float cx, float cz, float radius) {
    int n = 0;
    // Terrain area buat warna minimap sinkron texture game (rumput/
    // batu/salju/pasir/spooky/air/slide), dihitung sekali per rebuild.
    int terrain = (gCurrentArea != NULL) ? (gCurrentArea->terrainType & 0x0007) : 0;
    memset(s_seenHash, 0, sizeof(s_seenHash));
    // sel partition 1024 unit, level -8192..8192
    int cellMinX = (int)((cx - radius + 8192.0f) / 1024.0f);
    int cellMaxX = (int)((cx + radius + 8192.0f) / 1024.0f);
    int cellMinZ = (int)((cz - radius + 8192.0f) / 1024.0f);
    int cellMaxZ = (int)((cz + radius + 8192.0f) / 1024.0f);
    if (cellMinX < 0) cellMinX = 0; if (cellMaxX > 15) cellMaxX = 15;
    if (cellMinZ < 0) cellMinZ = 0; if (cellMaxZ > 15) cellMaxZ = 15;
    for (int dyn = 0; dyn < 2; dyn++) {
        SpatialPartitionCell (*part)[16] = dyn ? gDynamicSurfacePartition : gStaticSurfacePartition;
        for (int cellX = cellMinX; cellX <= cellMaxX; cellX++) {
            for (int cellZ = cellMinZ; cellZ <= cellMaxZ; cellZ++) {
                for (int type = 0; type < 3; type++) {
                    if (type == SPATIAL_PARTITION_CEILS) continue; // atap nutupin map
                    struct SurfaceNode *node = part[cellZ][cellX][type].next;
                    while (node != NULL) {
                        struct Surface *s = node->surface;
                        node = node->next;
                        if (n >= maxOut) return n; // penuh: scan sisa dibuang percuma
                        if (s == NULL) continue;
                        float mx = (s->vertex1[0] + s->vertex2[0] + s->vertex3[0]) / 3.0f;
                        float mz = (s->vertex1[2] + s->vertex2[2] + s->vertex3[2]) / 3.0f;
                        float dx = mx - cx, dz = mz - cz;
                        if (dx * dx + dz * dz > (radius + 1500.0f) * (radius + 1500.0f)) continue;
                        if (tri_seen_insert(s)) continue;
                        struct MinimapTri *t = &out[n++];
                        t->x[0] = s->vertex1[0]; t->z[0] = s->vertex1[2];
                        t->x[1] = s->vertex2[0]; t->z[1] = s->vertex2[2];
                        t->x[2] = s->vertex3[0]; t->z[2] = s->vertex3[2];
                        t->y = (s->vertex1[1] + s->vertex2[1] + s->vertex3[1]) / 3.0f;
                        t->kind = (type == SPATIAL_PARTITION_WALLS ? 1 : 0) + (dyn ? 2 : 0);
                        t->surfType = s->type;
                        t->terrain = terrain;
                    }
                }
            }
        }
    }
    return n;
}

static int beh_is(struct Object *o, const BehaviorScript *b) {
    return o->behavior == (const BehaviorScript *)b;
}

int minimap_get_markers(struct MinimapMarker *out, int maxOut) {
    int n = 0;
    if (gObjectLists == NULL) return 0;
    for (int list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *head = &gObjectLists[list];
        struct ObjectNode *node = head->next;
        while (node != head && node != NULL) {
            struct Object *o = (struct Object *)node;
            node = node->next;
            if (o == gMarioObject) continue;
            if (!(o->activeFlags & ACTIVE_FLAG_ACTIVE)) continue;
            if (o->header.gfx.node.flags & GRAPH_RENDER_INVISIBLE) continue;
            int kind = -1;
            u32 it = o->oInteractType;
            // Boss / objective dulu, paling penting
            if (beh_is(o, bhvBowser) || beh_is(o, bhvKingBobomb)
                || beh_is(o, bhvWhompKingBoss) || beh_is(o, bhvBigBully)
                || beh_is(o, bhvBigBullyWithMinions) || beh_is(o, bhvEyerokBoss)
                || beh_is(o, bhvWigglerHead)) kind = 2;
            else if ((it & INTERACT_STAR_OR_KEY) || beh_is(o, bhvStar)
                     || beh_is(o, bhvGrandStar) || beh_is(o, bhvBowserKey)) kind = 3;
            else if ((it & (INTERACT_DOOR | INTERACT_WARP_DOOR))
                     || beh_is(o, bhvDoor) || beh_is(o, bhvStarDoor)
                     || beh_is(o, bhvDoorWarp)) kind = 4;
            else if ((it & INTERACT_TEXT) && (o->oInteractionSubtype & INT_SUBTYPE_SIGN)) kind = 5;
            else if (beh_is(o, bhvMessagePanel)) kind = 5;
            else if (((it & INTERACT_TEXT) && (o->oInteractionSubtype & INT_SUBTYPE_NPC))
                     || beh_is(o, bhvToadMessage) || beh_is(o, bhvBobombBuddy)) kind = 1;
            else if (it & INTERACT_COIN) kind = -1; // coin di-exclude
            else if ((it & (INTERACT_CAP | INTERACT_KOOPA_SHELL | INTERACT_HOOT))
                     || beh_is(o, bhv1Up) || beh_is(o, bhvExclamationBox)
                     || beh_is(o, bhvWingCap) || beh_is(o, bhvMetalCap)
                     || beh_is(o, bhvVanishCap)) kind = 6;
            else if (it & (INTERACT_DAMAGE | INTERACT_BOUNCE_TOP | INTERACT_BOUNCE_TOP2
                           | INTERACT_BULLY | INTERACT_MR_BLIZZARD | INTERACT_CLAM_OR_BUBBA
                           | INTERACT_SNUFIT_BULLET | INTERACT_KOOPA | INTERACT_FLAME
                           | INTERACT_HIT_FROM_BELOW | INTERACT_SHOCK)) kind = 0;
            else if (list == OBJ_LIST_GENACTOR || list == OBJ_LIST_PUSHABLE) kind = 0;
            if (n >= maxOut) return n;
            if (kind < 0) continue;
            out[n].x = o->oPosX;
            out[n].z = o->oPosZ;
            out[n].kind = kind;
            n++;
        }
    }
    return n;
}

