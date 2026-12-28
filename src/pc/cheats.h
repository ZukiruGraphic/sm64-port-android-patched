#ifndef _CHEATS_H
#define _CHEATS_H

#include <stdbool.h>

struct CheatList {
    bool         EnableCheats;
    bool         MoonJump;
    bool         GodMode;
    bool         InfiniteLives;
    bool         SuperSpeed;
    bool         Responsive;
    bool         ExitAnywhere;
    bool         HugeMario;
    bool         TinyMario;
    bool         NoClip;
};

/* Kecepatan NoClip: horizontal maks stickMag(64)*0.70 = ~45
   unit/frame (setara lari Mario), vertikal 55 lebih cepat dari
   horizontal tapi tidak berlebihan. */
#define NOCLIP_HSPEED_FACTOR 0.70f
#define NOCLIP_VSPEED 55.0f
/* Fly naik/turun: sedikit di atas kecepatan gerak standar
   (~45 unit/frame, setara lari Mario). */
#define FLY_VSPEED 50.0f

extern struct CheatList Cheats;

#endif // _CHEATS_H
