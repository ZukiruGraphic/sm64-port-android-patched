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

struct MinimapTri { float x[3]; float z[3]; float y; int kind; }; // 0 floor,1 wall,2 dynamic floor,3 dynamic wall
struct MinimapMarker { float x; float z; int kind; }; // 0 enemy,1 npc,2 boss,3 objective,4 door,5 sign,6 item

int minimap_active(float *marioX, float *marioY, float *marioZ,
                   float *camFx, float *camFz, float *marioYaw) {
    extern int g_menuTouchMode;
    extern unsigned int g_menuTouchModeFrame;
    if (gMarioState == NULL || gCurrentArea == NULL || gCurrLevelNum <= 0) return 0;
    if (g_menuTouchMode != 0 && gGlobalTimer - g_menuTouchModeFrame <= 10) return 0; // title/file select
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

static int tri_seen(struct Surface **seen, int n, struct Surface *s) {
    for (int i = 0; i < n; i++) if (seen[i] == s) return 1;
    return 0;
}

int minimap_get_tris(struct MinimapTri *out, int maxOut, float cx, float cz, float radius) {
    static struct Surface *seen[8192];
    int nSeen = 0, n = 0;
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
                        if (s == NULL || n >= maxOut) continue;
                        if (tri_seen(seen, nSeen, s)) continue;
                        if (nSeen < 8192) seen[nSeen++] = s;
                        float mx = (s->vertex1[0] + s->vertex2[0] + s->vertex3[0]) / 3.0f;
                        float mz = (s->vertex1[2] + s->vertex2[2] + s->vertex3[2]) / 3.0f;
                        float dx = mx - cx, dz = mz - cz;
                        if (dx * dx + dz * dz > (radius + 1500.0f) * (radius + 1500.0f)) continue;
                        struct MinimapTri *t = &out[n++];
                        t->x[0] = s->vertex1[0]; t->z[0] = s->vertex1[2];
                        t->x[1] = s->vertex2[0]; t->z[1] = s->vertex2[2];
                        t->x[2] = s->vertex3[0]; t->z[2] = s->vertex3[2];
                        t->y = (s->vertex1[1] + s->vertex2[1] + s->vertex3[1]) / 3.0f;
                        t->kind = (type == SPATIAL_PARTITION_WALLS ? 1 : 0) + (dyn ? 2 : 0);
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
            if (kind < 0 || n >= maxOut) continue;
            out[n].x = o->oPosX;
            out[n].z = o->oPosZ;
            out[n].kind = kind;
            n++;
        }
    }
    return n;
}

// ---- SHOW HITBOX (ImGui System) ----
struct HitboxTri { float v[3][3]; int kind; }; // 0 floor,1 wall,2 ceil,3 dynamic
struct HitboxObj { float x, y, z, r, h; int kind; };

void minimap_camera(float *pos, float *focus) {
    pos[0] = gLakituState.pos[0]; pos[1] = gLakituState.pos[1]; pos[2] = gLakituState.pos[2];
    focus[0] = gLakituState.focus[0]; focus[1] = gLakituState.focus[1]; focus[2] = gLakituState.focus[2];
}

int minimap_get_hitbox_tris(struct HitboxTri *out, int maxOut, float cx, float cz, float radius) {
    static struct Surface *seen[8192];
    int nSeen = 0, n = 0;
    int cellMinX = (int)((cx - radius + 8192.0f) / 1024.0f);
    int cellMaxX = (int)((cx + radius + 8192.0f) / 1024.0f);
    int cellMinZ = (int)((cz - radius + 8192.0f) / 1024.0f);
    int cellMaxZ = (int)((cz + radius + 8192.0f) / 1024.0f);
    if (cellMinX < 0) cellMinX = 0; if (cellMaxX > 15) cellMaxX = 15;
    if (cellMinZ < 0) cellMinZ = 0; if (cellMaxZ > 15) cellMaxZ = 15;
    for (int dyn = 0; dyn < 2; dyn++) {
        SpatialPartitionCell (*part)[16] = dyn ? gDynamicSurfacePartition : gStaticSurfacePartition;
        for (int cellX = cellMinX; cellX <= cellMaxX; cellX++)
        for (int cellZ = cellMinZ; cellZ <= cellMaxZ; cellZ++)
        for (int type = 0; type < 3; type++) {
            struct SurfaceNode *node = part[cellZ][cellX][type].next;
            while (node != NULL) {
                struct Surface *sf = node->surface;
                node = node->next;
                if (sf == NULL || n >= maxOut || tri_seen(seen, nSeen, sf)) continue;
                if (nSeen < 8192) seen[nSeen++] = sf;
                float mx = (sf->vertex1[0] + sf->vertex2[0] + sf->vertex3[0]) / 3.0f;
                float mz = (sf->vertex1[2] + sf->vertex2[2] + sf->vertex3[2]) / 3.0f;
                float dx = mx - cx, dz = mz - cz;
                if (dx * dx + dz * dz > radius * radius) continue;
                struct HitboxTri *t = &out[n++];
                t->v[0][0] = sf->vertex1[0]; t->v[0][1] = sf->vertex1[1]; t->v[0][2] = sf->vertex1[2];
                t->v[1][0] = sf->vertex2[0]; t->v[1][1] = sf->vertex2[1]; t->v[1][2] = sf->vertex2[2];
                t->v[2][0] = sf->vertex3[0]; t->v[2][1] = sf->vertex3[1]; t->v[2][2] = sf->vertex3[2];
                t->kind = dyn ? 3 : type;
            }
        }
    }
    return n;
}

int minimap_get_hitbox_objs(struct HitboxObj *out, int maxOut) {
    int n = 0;
    if (gObjectLists == NULL) return 0;
    for (int list = 0; list < NUM_OBJ_LISTS; list++) {
        struct ObjectNode *head = &gObjectLists[list];
        struct ObjectNode *node = head->next;
        while (node != head && node != NULL) {
            struct Object *o = (struct Object *)node;
            node = node->next;
            if (!(o->activeFlags & ACTIVE_FLAG_ACTIVE)) continue;
            if (o->hitboxRadius <= 0.0f && o != gMarioObject) continue;
            if (n >= maxOut) continue;
            out[n].x = o->oPosX; out[n].y = o->oPosY; out[n].z = o->oPosZ;
            out[n].r = o->hitboxRadius > 0.0f ? o->hitboxRadius : 50.0f;
            out[n].h = o->hitboxHeight > 0.0f ? o->hitboxHeight : 100.0f;
            out[n].kind = (o == gMarioObject) ? 8 : (o->oInteractType & INTERACT_COIN) ? 6 : 7;
            n++;
        }
    }
    return n;
}
