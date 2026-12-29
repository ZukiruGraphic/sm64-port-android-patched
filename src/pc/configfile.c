// configfile.c - handles loading and saving the configuration options
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <ctype.h>

#include "platform.h"
#include "configfile.h"
#include "cheats.h"
struct Position { int x; int y; };
#include "cliopts.h"
#include "gfx/gfx_screen_config.h"
#include "gfx/gfx_window_manager_api.h"
#include "controller/controller_api.h"
#include "fs/fs.h"

#define ARRAY_LEN(arr) (sizeof(arr) / sizeof(arr[0]))

enum ConfigOptionType {
    CONFIG_TYPE_BOOL,
    CONFIG_TYPE_UINT,
    CONFIG_TYPE_FLOAT,
    CONFIG_TYPE_BIND,
};

struct ConfigOption {
    const char *name;
    enum ConfigOptionType type;
    union {
        bool *boolValue;
        unsigned int *uintValue;
        float *floatValue;
    };
};

/*
 *Config options and default values
 */

// Video/audio stuff
unsigned int g_resolutionScale = 100;
ConfigWindow configWindow       = {
    .x = WAPI_WIN_CENTERPOS,
    .y = WAPI_WIN_CENTERPOS,
    .w = DESIRED_SCREEN_WIDTH,
    .h = DESIRED_SCREEN_HEIGHT,
    .vsync = 1,
    .reset = false,
    .fullscreen = false,
    .exiting_fullscreen = false,
    .settings_changed = false,
};
unsigned int configFiltering    = 1;          // 0=force nearest, 1=linear, (TODO) 2=three-point
unsigned int configScalingFiltering = 0; // 0=Linear, 1=Nearest
unsigned int configMasterVolume = MAX_VOLUME; // 0 - MAX_VOLUME
unsigned int configMusicVolume = MAX_VOLUME;
unsigned int configSfxVolume = MAX_VOLUME;
unsigned int configEnvVolume = MAX_VOLUME;

// Keyboard mappings (VK_ values, by default keyboard/gamepad/mouse)
unsigned int configKeyA[MAX_BINDS]          = { 0x0026,   0x1000,     0x1103     };
unsigned int configKeyB[MAX_BINDS]          = { 0x0033,   0x1002,     0x1101     };
unsigned int configKeyStart[MAX_BINDS]      = { 0x0039,   0x1006,     VK_INVALID };
unsigned int configKeyL[MAX_BINDS]          = { 0x002A,   0x1009,     0x1104     };
unsigned int configKeyR[MAX_BINDS]          = { 0x0036,   0x100A,     0x101B     };
unsigned int configKeyZ[MAX_BINDS]          = { 0x0025,   0x1007,     0x101A     };
unsigned int configKeyCUp[MAX_BINDS]        = { 0x0148,   VK_INVALID, VK_INVALID };
unsigned int configKeyCDown[MAX_BINDS]      = { 0x0150,   VK_INVALID, VK_INVALID };
unsigned int configKeyCLeft[MAX_BINDS]      = { 0x014B,   VK_INVALID, VK_INVALID };
unsigned int configKeyCRight[MAX_BINDS]     = { 0x014D,   VK_INVALID, VK_INVALID };
unsigned int configKeyStickUp[MAX_BINDS]    = { 0x0011,   VK_INVALID, VK_INVALID };
unsigned int configKeyStickDown[MAX_BINDS]  = { 0x001F,   VK_INVALID, VK_INVALID };
unsigned int configKeyStickLeft[MAX_BINDS]  = { 0x001E,   VK_INVALID, VK_INVALID };
unsigned int configKeyStickRight[MAX_BINDS] = { 0x0020,   VK_INVALID, VK_INVALID };
unsigned int configStickDeadzone = 16; // 16*DEADZONE_STEP=4960 (the original default deadzone)
unsigned int configRumbleStrength = 50;
#ifdef EXTERNAL_DATA
bool configPrecacheRes = true;
#endif
#ifdef BETTERCAMERA
// BetterCamera settings
unsigned int configCameraXSens   = 50;
unsigned int configCameraYSens   = 50;
unsigned int configCameraAggr    = 0;
unsigned int configCameraPan     = 0;
unsigned int configCameraDegrade = 10; // 0 - 100%
bool         configCameraInvertX = true;
bool         configCameraInvertY = false;
bool         configEnableCamera  = false;
bool         configCameraAnalog  = true;
bool         configCameraMouse   = false;
#endif
bool         configSkipIntro     = 0;
bool         configHUD           = true;
bool         config60Fps         = true; // default ON, bisa dimatiin di ImGui Graphic
bool         configShowFps       = false; // FPS counter, default OFF, toggle di ImGui Graphic
float        configSensH         = 1.0f;
extern int g_snapGrid;
extern float g_gridSize;
static int configGrid24Migrated = 0; // migrasi sekali default grid lama 64 -> 24
static int configGrid16Migrated = 0; // migrasi sekali default grid 24 -> 16
static int configOpacityFixMigrated = 0; // migrasi sekali: balikin opacity non-aksi yg ke-force 0.60 di v4.2.7/4.2.8
float configLayoutX[7] = {-1,-1,-1,-1,-1,-1,-1};
float configLayoutY[7] = {-1,-1,-1,-1,-1,-1,-1};
float configLayoutScale[7] = {1,1,1,1,1,1,1};
// Default opacity per elemen: A/B/Z 0.60, Analog 0.85, Log/Settings/Pause 0.84.
// 0.60 CUMA buat tombol aksi; elemen lain jangan disapu rata (bug v4.2.7).
float configLayoutOpacity[7] = {0.60f,0.60f,0.60f,0.85f,0.84f,0.84f,0.84f};
float        configAnalogSens    = 1.0f;
float        configJoySize       = 1.0f;  // ukuran tampilan joystick
float        configJoyOpacity    = 0.85f; // opasitas joystick (analog), default sendiri
int          configInvertY       = 0;
int          configInvertX       = 0;
int          configAnalogAutoCenter = 1; // 1=floating auto-hide, 0=fixed layout
float        configZoom          = 800.0f; // Zoom Lakitu, default 800 // Horizontal Sensitivity, default 1.0 = 18000
float        configSensV         = 1.0f; // Vertical Sensitivity, default 1.0 = 9000
#ifdef DISCORDRPC
bool         configDiscordRPC    = true;
#endif

static const struct ConfigOption options[] = {
    {.name = "fullscreen",           .type = CONFIG_TYPE_BOOL, .boolValue = &configWindow.fullscreen},
    // window_x/y/w/h DIHAPUS, di Android ngasih -1 / 2310 / 972 sampah, bikin ke-reset!
    {.name = "hud",                  .type = CONFIG_TYPE_BOOL, .boolValue = &configHUD},
    {.name = "resolution_scale", .type = CONFIG_TYPE_UINT, .uintValue = &g_resolutionScale},
    {.name = "vsync",                .type = CONFIG_TYPE_BOOL, .boolValue = &configWindow.vsync},
    {.name = "enable_60fps",         .type = CONFIG_TYPE_BOOL, .boolValue = &config60Fps},
    {.name = "show_fps",             .type = CONFIG_TYPE_BOOL, .boolValue = &configShowFps},
    {.name = "cheat_enable",         .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.EnableCheats},
    {.name = "cheat_moonjump",       .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.MoonJump},
    {.name = "cheat_godmode",        .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.GodMode},
    {.name = "cheat_infinite_lives", .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.InfiniteLives},
    {.name = "cheat_super_speed",    .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.SuperSpeed},
    {.name = "cheat_responsive",     .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.Responsive},
    {.name = "cheat_exit_anywhere",  .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.ExitAnywhere},
    {.name = "cheat_huge_mario",     .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.HugeMario},
    {.name = "cheat_tiny_mario",     .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.TinyMario},
    {.name = "cheat_noclip",         .type = CONFIG_TYPE_BOOL, .boolValue = &Cheats.NoClip},
    {.name = "texture_filtering",    .type = CONFIG_TYPE_UINT, .uintValue = &configFiltering},
    {.name = "scaling_filtering",    .type = CONFIG_TYPE_UINT, .uintValue = &configScalingFiltering},
    {.name = "analog_sens", .type = CONFIG_TYPE_FLOAT, .floatValue = &configAnalogSens},
    {.name = "joy_size", .type = CONFIG_TYPE_FLOAT, .floatValue = &configJoySize},
    {.name = "joy_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configJoyOpacity},
    {.name = "invert_y", .type = CONFIG_TYPE_BOOL, .boolValue = &configInvertY},
    {.name = "invert_x", .type = CONFIG_TYPE_BOOL, .boolValue = &configInvertX},
    {.name = "analog_auto_center", .type = CONFIG_TYPE_BOOL, .boolValue = &configAnalogAutoCenter},
    {.name = "sens_h",               .type = CONFIG_TYPE_FLOAT, .floatValue = &configSensH},
    {.name = "sens_v",               .type = CONFIG_TYPE_FLOAT, .floatValue = &configSensV},
    {.name = "snap_grid", .type = CONFIG_TYPE_BOOL, .boolValue = &g_snapGrid},
    {.name = "grid_size", .type = CONFIG_TYPE_FLOAT, .floatValue = &g_gridSize},
    {.name = "grid_default_24_migrated", .type = CONFIG_TYPE_BOOL, .boolValue = &configGrid24Migrated},
    {.name = "grid_default_16_migrated", .type = CONFIG_TYPE_BOOL, .boolValue = &configGrid16Migrated},
    {.name = "opacity_default_fix_migrated", .type = CONFIG_TYPE_BOOL, .boolValue = &configOpacityFixMigrated},
    {.name = "layout_a_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[0]},
    {.name = "layout_a_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[0]},
    {.name = "layout_b_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[1]},
    {.name = "layout_b_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[1]},
    {.name = "layout_z_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[2]},
    {.name = "layout_z_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[2]},
    {.name = "layout_joy_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[3]},
    {.name = "layout_joy_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[3]},
    {.name = "layout_a_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[0]},
    {.name = "layout_b_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[1]},
    {.name = "layout_z_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[2]},
    {.name = "layout_a_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[0]},
    {.name = "layout_b_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[1]},
    {.name = "layout_z_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[2]},
    {.name = "layout_log_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[4]},
    {.name = "layout_log_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[4]},
    {.name = "layout_settings_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[5]},
    {.name = "layout_settings_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[5]},
    {.name = "layout_pause_x", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutX[6]},
    {.name = "layout_pause_y", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutY[6]},
    {.name = "layout_log_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[4]},
    {.name = "layout_settings_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[5]},
    {.name = "layout_pause_scale", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutScale[6]},
    {.name = "layout_log_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[4]},
    {.name = "layout_settings_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[5]},
    {.name = "layout_pause_opacity", .type = CONFIG_TYPE_FLOAT, .floatValue = &configLayoutOpacity[6]},
    {.name = "zoom",                 .type = CONFIG_TYPE_FLOAT, .floatValue = &configZoom},
    {.name = "master_volume",        .type = CONFIG_TYPE_UINT, .uintValue = &configMasterVolume},
    {.name = "music_volume",         .type = CONFIG_TYPE_UINT, .uintValue = &configMusicVolume},
    {.name = "sfx_volume",           .type = CONFIG_TYPE_UINT, .uintValue = &configSfxVolume},
    {.name = "env_volume",           .type = CONFIG_TYPE_UINT, .uintValue = &configEnvVolume},
    {.name = "key_a",                .type = CONFIG_TYPE_BIND, .uintValue = configKeyA},
    {.name = "key_b",                .type = CONFIG_TYPE_BIND, .uintValue = configKeyB},
    {.name = "key_start",            .type = CONFIG_TYPE_BIND, .uintValue = configKeyStart},
    {.name = "key_l",                .type = CONFIG_TYPE_BIND, .uintValue = configKeyL},
    {.name = "key_r",                .type = CONFIG_TYPE_BIND, .uintValue = configKeyR},
    {.name = "key_z",                .type = CONFIG_TYPE_BIND, .uintValue = configKeyZ},
    {.name = "key_cup",              .type = CONFIG_TYPE_BIND, .uintValue = configKeyCUp},
    {.name = "key_cdown",            .type = CONFIG_TYPE_BIND, .uintValue = configKeyCDown},
    {.name = "key_cleft",            .type = CONFIG_TYPE_BIND, .uintValue = configKeyCLeft},
    {.name = "key_cright",           .type = CONFIG_TYPE_BIND, .uintValue = configKeyCRight},
    {.name = "key_stickup",          .type = CONFIG_TYPE_BIND, .uintValue = configKeyStickUp},
    {.name = "key_stickdown",        .type = CONFIG_TYPE_BIND, .uintValue = configKeyStickDown},
    {.name = "key_stickleft",        .type = CONFIG_TYPE_BIND, .uintValue = configKeyStickLeft},
    {.name = "key_stickright",       .type = CONFIG_TYPE_BIND, .uintValue = configKeyStickRight},
    {.name = "stick_deadzone",       .type = CONFIG_TYPE_UINT, .uintValue = &configStickDeadzone},
    {.name = "rumble_strength",      .type = CONFIG_TYPE_UINT, .uintValue = &configRumbleStrength},
    #ifdef EXTERNAL_DATA
    {.name = "precache",             .type = CONFIG_TYPE_BOOL, .boolValue = &configPrecacheRes},
    #endif
    #ifdef BETTERCAMERA
    {.name = "bettercam_enable",     .type = CONFIG_TYPE_BOOL, .boolValue = &configEnableCamera},
    {.name = "bettercam_analog",     .type = CONFIG_TYPE_BOOL, .boolValue = &configCameraAnalog},
    {.name = "bettercam_mouse_look", .type = CONFIG_TYPE_BOOL, .boolValue = &configCameraMouse},
    {.name = "bettercam_invertx",    .type = CONFIG_TYPE_BOOL, .boolValue = &configCameraInvertX},
    {.name = "bettercam_inverty",    .type = CONFIG_TYPE_BOOL, .boolValue = &configCameraInvertY},
    {.name = "bettercam_xsens",      .type = CONFIG_TYPE_UINT, .uintValue = &configCameraXSens},
    {.name = "bettercam_ysens",      .type = CONFIG_TYPE_UINT, .uintValue = &configCameraYSens},
    {.name = "bettercam_aggression", .type = CONFIG_TYPE_UINT, .uintValue = &configCameraAggr},
    {.name = "bettercam_pan_level",  .type = CONFIG_TYPE_UINT, .uintValue = &configCameraPan},
    {.name = "bettercam_degrade",    .type = CONFIG_TYPE_UINT, .uintValue = &configCameraDegrade},
    #endif
    {.name = "skip_intro",           .type = CONFIG_TYPE_BOOL, .boolValue = &configSkipIntro},
    #ifdef DISCORDRPC
    {.name = "discordrpc_enable",    .type = CONFIG_TYPE_BOOL, .boolValue = &configDiscordRPC},
    #endif 
};

// Reads an entire line from a file (excluding the newline character) and returns an allocated string
// Returns NULL if no lines could be read from the file
static char *read_file_line(fs_file_t *file) {
    char *buffer;
    size_t bufferSize = 8;
    size_t offset = 0; // offset in buffer to write

    buffer = malloc(bufferSize);
    while (1) {
        // Read a line from the file
        if (fs_readline(file, buffer + offset, bufferSize - offset) == NULL) {
            free(buffer);
            return NULL; // Nothing could be read.
        }
        offset = strlen(buffer);
        assert(offset > 0);

        // If a newline was found, remove the trailing newline and exit
        if (buffer[offset - 1] == '\n') {
            buffer[offset - 1] = '\0';
            break;
        }

        if (fs_eof(file)) // EOF was reached
            break;

        // If no newline or EOF was reached, then the whole line wasn't read.
        bufferSize *= 2; // Increase buffer size
        buffer = realloc(buffer, bufferSize);
        assert(buffer != NULL);
    }

    return buffer;
}

// Returns the position of the first non-whitespace character
static char *skip_whitespace(char *str) {
    while (isspace(*str))
        str++;
    return str;
}

// NULL-terminates the current whitespace-delimited word, and returns a pointer to the next word
static char *word_split(char *str) {
    // Precondition: str must not point to whitespace
    assert(!isspace(*str));

    // Find either the next whitespace char or end of string
    while (!isspace(*str) && *str != '\0')
        str++;
    if (*str == '\0') // End of string
        return str;

    // Terminate current word
    *(str++) = '\0';

    // Skip whitespace to next word
    return skip_whitespace(str);
}

// Splits a string into words, and stores the words into the 'tokens' array
// 'maxTokens' is the length of the 'tokens' array
// Returns the number of tokens parsed
static unsigned int tokenize_string(char *str, int maxTokens, char **tokens) {
    int count = 0;

    str = skip_whitespace(str);
    while (str[0] != '\0' && count < maxTokens) {
        tokens[count] = str;
        str = word_split(str);
        count++;
    }
    return count;
}

// Gets the config file path and caches it
const char *configfile_name(void) {
    return (gCLIOpts.ConfigFile[0]) ? gCLIOpts.ConfigFile : CONFIGFILE_DEFAULT;
}


// Config cuma satu: SuperMario64/sm64config.txt (SM64_EXEPATH).
// Load dan save selalu file itu; user/sm64config.txt tidak pernah
// dibaca atau ditulis lagi (duplikat lama diabaikan).
static const char *configfile_path(const char *filename) {
    static char path[1024];
    const char *exe = getenv("SM64_EXEPATH");
    if (exe && exe[0] && strcmp(filename, CONFIGFILE_DEFAULT) == 0) {
        snprintf(path, sizeof(path), "%s/%s", exe, filename);
        return path;
    }
    return fs_get_write_path(filename);
}

// Loads the config file specified by 'filename'
void configfile_load(const char *filename) {
    FILE *file;
    char linebuf[512];
    char *line;

    printf("Loading configuration from '%s'\n", filename);

    file = fopen(configfile_path(filename), "r");
    if (file == NULL) {
        // Create a new config file and save defaults
        printf("Config file '%s' not found. Creating it.\n", filename);
        configGrid24Migrated = 1; configGrid16Migrated = 1; configOpacityFixMigrated = 1; // config baru langsung default bener
        configfile_save(filename);
        return;
    }

    // Go through each line in the file
    while (fgets(linebuf, sizeof(linebuf), file) != NULL) {
        line = linebuf;
        char *p = line;
        char *tokens[1 + MAX_BINDS];
        int numTokens;

        while (isspace(*p))
            p++;

        if (!*p || *p == '#') // comment or empty line
            continue;

        numTokens = tokenize_string(p, sizeof(tokens) / sizeof(tokens[0]), tokens);
        if (numTokens != 0) {
            if (numTokens >= 2) {
                const struct ConfigOption *option = NULL;

                for (unsigned int i = 0; i < ARRAY_LEN(options); i++) {
                    if (strcmp(tokens[0], options[i].name) == 0) {
                        option = &options[i];
                        break;
                    }
                }
                if (option == NULL)
                    printf("unknown option '%s'\n", tokens[0]);
                else {
                    switch (option->type) {
                        case CONFIG_TYPE_BOOL:
                            *option->boolValue = (strcmp(tokens[1], "true") == 0 || strcmp(tokens[1], "1") == 0 ||
                                                  strcmp(tokens[1], "on") == 0 || strcmp(tokens[1], "yes") == 0);
                            break;
                        case CONFIG_TYPE_UINT:
                            sscanf(tokens[1], "%u", option->uintValue);
                            break;
                        case CONFIG_TYPE_BIND:
                            for (int i = 0; i < MAX_BINDS && i < numTokens - 1; ++i)
                                sscanf(tokens[i + 1], "%x", option->uintValue + i);
                            break;
                        case CONFIG_TYPE_FLOAT:
                            sscanf(tokens[1], "%f", option->floatValue);
                            break;
                        default:
                            assert(0); // bad type
                    }
                    printf("option: '%s', value:", tokens[0]);
                    for (int i = 1; i < numTokens; ++i) printf(" '%s'", tokens[i]);
                    printf("\n");
                }
            } else
                puts("error: expected value");
        }
    }

    fclose(file);
    // Default grid berubah 64 -> 24 -> 16: config yang masih persis
    // di default lama yang belum disentuh ikut pindah sekali saja.
    // 64 cuma dimigrasi kalau config-nya memang dari sebelum migrasi
    // 24 (64 yang dipilih sengaja sesudah itu dipertahankan); nilai
    // lain pilihan user tidak disentuh. 24 yang dipilih sengaja di
    // v4.2.7 tidak bisa dibedakan dari default-nya, jadi ikut ke 16
    // sekali ini saja, sesudah itu bebas dipilih lagi.
    if (!configGrid24Migrated) {
        if (g_gridSize == 64.0f) g_gridSize = 24.0f;
        configGrid24Migrated = 1;
    }
    if (!configGrid16Migrated) {
        if (g_gridSize == 24.0f) g_gridSize = 16.0f;
        configGrid16Migrated = 1;
    }
    // v4.2.7/4.2.8 nyapu default+reset opacity SEMUA elemen jadi 0.60,
    // dan normalisasi di bawah mempersist nilai itu ke config. Sekali
    // saja: elemen non-aksi (Analog/Log/Settings/Pause) yg persis 0.60
    // dibalikin ke default aslinya. A/B/Z tetap 0.60 (memang default-nya).
    // Nilai lain pilihan user tidak disentuh; sesudah flag ini nyala,
    // 0.60 yg dipilih sengaja lewat slider dihormati selamanya.
    if (!configOpacityFixMigrated) {
        if (configJoyOpacity == 0.60f) configJoyOpacity = 0.85f;
        if (configLayoutOpacity[3] == 0.60f) configLayoutOpacity[3] = 0.85f;
        for (int i = 4; i < 7; i++)
            if (configLayoutOpacity[i] == 0.60f) configLayoutOpacity[i] = 0.84f;
        configOpacityFixMigrated = 1;
    }
    configfile_save(filename); // normalisasi SuperMario64/sm64config.txt
}

// Writes the config file to 'filename'
void configfile_save(const char *filename) {
    FILE *file;

    printf("Saving configuration to '%s'\n", filename);

    file = fopen(configfile_path(filename), "w");
    if (file == NULL) {
        // error
        return;
    }

    for (unsigned int i = 0; i < ARRAY_LEN(options); i++) {
        const struct ConfigOption *option = &options[i];

        switch (option->type) {
            case CONFIG_TYPE_BOOL:
                fprintf(file, "%s %s\n", option->name, *option->boolValue ? "true" : "false");
                break;
            case CONFIG_TYPE_UINT:
                fprintf(file, "%s %u\n", option->name, *option->uintValue);
                break;
            case CONFIG_TYPE_FLOAT:
                fprintf(file, "%s %f\n", option->name, *option->floatValue);
                break;
            case CONFIG_TYPE_BIND:
                fprintf(file, "%s ", option->name);
                for (int i = 0; i < MAX_BINDS; ++i)
                    fprintf(file, "%04x ", option->uintValue[i]);
                fprintf(file, "\n");
                break;
            default:
                assert(0); // unknown type
        }
    }

    fflush(file);
    fclose(file);
}
