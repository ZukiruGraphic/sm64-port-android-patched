#include <dirent.h>
#include <sys/stat.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#ifdef RAPI_GL

#include <stdint.h>
#include <stdbool.h>

#ifndef _LANGUAGE_C
# define _LANGUAGE_C
#endif
#include <PR/gbi.h>

#ifdef __MINGW32__
# define FOR_WINDOWS 1
#else
# define FOR_WINDOWS 0
#endif

#if FOR_WINDOWS || defined(OSX_BUILD)
# define GLEW_STATIC
# include <GL/glew.h>
#endif

#define GL_GLEXT_PROTOTYPES 1

#ifdef WAPI_SDL2
# include <SDL2/SDL.h>
# ifdef USE_GLES
#  include <SDL2/SDL_opengles2.h>
# else
#  include <SDL2/SDL_opengl.h>
# endif
#elif defined(WAPI_SDL1)
# include <SDL/SDL.h>
# ifndef GLEW_STATIC
#  include <SDL/SDL_opengl.h>
# endif
#endif

#include "../platform.h"
#include "../configfile.h"
#include "gfx_cc.h"
#include "gfx_rendering_api.h"

#define TEX_CACHE_STEP 512

struct ShaderProgram {
    uint32_t shader_id;
    GLuint opengl_program_id;
    uint8_t num_inputs;
    bool used_textures[2];
    uint8_t num_floats;
    GLint attrib_locations[7];
    GLint uniform_locations[5];
    uint8_t attrib_sizes[7];
    uint8_t num_attribs;
    bool used_noise;
};

struct GLTexture {
    GLuint gltex;
    GLfloat size[2];
    bool filter;
};

static struct ShaderProgram shader_program_pool[64];
static uint8_t shader_program_pool_size;
static GLuint opengl_vbo;

static int tex_cache_size = 0;
static int num_textures = 0;
static struct GLTexture *tex_cache = NULL;

static struct ShaderProgram *opengl_prg = NULL;
static struct GLTexture *opengl_tex[2];
static GLuint s_boundTexId[2] = {0, 0};
static int s_boundTexValid[2] = {0, 0};
static int opengl_curtex = 0;

static uint32_t frame_count;

static bool gfx_opengl_z_is_from_0_to_1(void) {
    return false;
}

static void gfx_opengl_vertex_array_set_attribs(struct ShaderProgram *prg) {
    size_t num_floats = prg->num_floats;
    size_t pos = 0;

    for (int i = 0; i < prg->num_attribs; i++) {
        glEnableVertexAttribArray(prg->attrib_locations[i]);
        glVertexAttribPointer(prg->attrib_locations[i], prg->attrib_sizes[i], GL_FLOAT, GL_FALSE, num_floats * sizeof(float), (void *) (pos * sizeof(float)));
        pos += prg->attrib_sizes[i];
    }
}

static inline void gfx_opengl_set_shader_uniforms(struct ShaderProgram *prg) {
    if (prg->used_noise)
        glUniform1f(prg->uniform_locations[4], (float)frame_count);
}

static inline void gfx_opengl_set_texture_uniforms(struct ShaderProgram *prg, const int tile) {
    if (prg->used_textures[tile] && opengl_tex[tile]) {
        glUniform2f(prg->uniform_locations[tile*2 + 0], opengl_tex[tile]->size[0], opengl_tex[tile]->size[1]);
        glUniform1i(prg->uniform_locations[tile*2 + 1], opengl_tex[tile]->filter);
    }
}

static void gfx_opengl_unload_shader(struct ShaderProgram *old_prg) {
    if (old_prg != NULL) {
        for (int i = 0; i < old_prg->num_attribs; i++)
            glDisableVertexAttribArray(old_prg->attrib_locations[i]);
        if (old_prg == opengl_prg)
            opengl_prg = NULL;
    } else {
        opengl_prg = NULL;
    }
}

static void gfx_opengl_load_shader(struct ShaderProgram *new_prg) {
    opengl_prg = new_prg;
    glUseProgram(new_prg->opengl_program_id);
    gfx_opengl_vertex_array_set_attribs(new_prg);
    gfx_opengl_set_shader_uniforms(new_prg);
    gfx_opengl_set_texture_uniforms(new_prg, 0);
    gfx_opengl_set_texture_uniforms(new_prg, 1);
}

static void append_str(char *buf, size_t *len, const char *str) {
    while (*str != '\0') buf[(*len)++] = *str++;
}

static void append_line(char *buf, size_t *len, const char *str) {
    while (*str != '\0') buf[(*len)++] = *str++;
    buf[(*len)++] = '\n';
}

static const char *shader_item_to_str(uint32_t item, bool with_alpha, bool only_alpha, bool inputs_have_alpha, bool hint_single_element) {
    if (!only_alpha) {
        switch (item) {
            case SHADER_0:
                return with_alpha ? "vec4(0.0, 0.0, 0.0, 0.0)" : "vec3(0.0, 0.0, 0.0)";
            case SHADER_INPUT_1:
                return with_alpha || !inputs_have_alpha ? "vInput1" : "vInput1.rgb";
            case SHADER_INPUT_2:
                return with_alpha || !inputs_have_alpha ? "vInput2" : "vInput2.rgb";
            case SHADER_INPUT_3:
                return with_alpha || !inputs_have_alpha ? "vInput3" : "vInput3.rgb";
            case SHADER_INPUT_4:
                return with_alpha || !inputs_have_alpha ? "vInput4" : "vInput4.rgb";
            case SHADER_TEXEL0:
                return with_alpha ? "texVal0" : "texVal0.rgb";
            case SHADER_TEXEL0A:
                return hint_single_element ? "texVal0.a" :
                    (with_alpha ? "vec4(texelVal0.a, texelVal0.a, texelVal0.a, texelVal0.a)" : "vec3(texelVal0.a, texelVal0.a, texelVal0.a)");
            case SHADER_TEXEL1:
                return with_alpha ? "texVal1" : "texVal1.rgb";
        }
    } else {
        switch (item) {
            case SHADER_0:
                return "0.0";
            case SHADER_INPUT_1:
                return "vInput1.a";
            case SHADER_INPUT_2:
                return "vInput2.a";
            case SHADER_INPUT_3:
                return "vInput3.a";
            case SHADER_INPUT_4:
                return "vInput4.a";
            case SHADER_TEXEL0:
                return "texVal0.a";
            case SHADER_TEXEL0A:
                return "texVal0.a";
            case SHADER_TEXEL1:
                return "texVal1.a";
        }
    }
}

static void append_formula(char *buf, size_t *len, uint8_t c[2][4], bool do_single, bool do_multiply, bool do_mix, bool with_alpha, bool only_alpha, bool opt_alpha) {
    if (do_single) {
        append_str(buf, len, shader_item_to_str(c[only_alpha][3], with_alpha, only_alpha, opt_alpha, false));
    } else if (do_multiply) {
        append_str(buf, len, shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        append_str(buf, len, " * ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
    } else if (do_mix) {
        append_str(buf, len, "mix(");
        append_str(buf, len, shader_item_to_str(c[only_alpha][1], with_alpha, only_alpha, opt_alpha, false));
        append_str(buf, len, ", ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        append_str(buf, len, ", ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
        append_str(buf, len, ")");
    } else {
        append_str(buf, len, "(");
        append_str(buf, len, shader_item_to_str(c[only_alpha][0], with_alpha, only_alpha, opt_alpha, false));
        append_str(buf, len, " - ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][1], with_alpha, only_alpha, opt_alpha, false));
        append_str(buf, len, ") * ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][2], with_alpha, only_alpha, opt_alpha, true));
        append_str(buf, len, " + ");
        append_str(buf, len, shader_item_to_str(c[only_alpha][3], with_alpha, only_alpha, opt_alpha, false));
    }
}

static struct ShaderProgram *gfx_opengl_create_and_load_new_shader(uint32_t shader_id) {
    uint8_t c[2][4];
    for (int i = 0; i < 4; i++) {
        c[0][i] = (shader_id >> (i * 3)) & 7;
        c[1][i] = (shader_id >> (12 + i * 3)) & 7;
    }
    bool opt_alpha = (shader_id & SHADER_OPT_ALPHA) != 0;
    bool opt_fog = (shader_id & SHADER_OPT_FOG) != 0;
    bool opt_texture_edge = (shader_id & SHADER_OPT_TEXTURE_EDGE) != 0;
    bool opt_noise = (shader_id & SHADER_OPT_NOISE) != 0;

    bool used_textures[2] = { 0, 0 };
    int num_inputs = 0;
    for (int i = 0; i < 2; i++) {
        for (int j = 0; j < 4; j++) {
            if (c[i][j] >= SHADER_INPUT_1 && c[i][j] <= SHADER_INPUT_4) {
                if (c[i][j] > num_inputs) {
                    num_inputs = c[i][j];
                }
            }
            if (c[i][j] == SHADER_TEXEL0 || c[i][j] == SHADER_TEXEL0A) {
                used_textures[0] = true;
            }
            if (c[i][j] == SHADER_TEXEL1) {
                used_textures[1] = true;
            }
        }
    }
    bool do_single[2] = { c[0][2] == 0, c[1][2] == 0 };
    bool do_multiply[2] = { c[0][1] == 0 && c[0][3] == 0, c[1][1] == 0 && c[1][3] == 0 };
    bool do_mix[2] = { c[0][1] == c[0][3], c[1][1] == c[1][3] };
    bool color_alpha_same = (shader_id & 0xfff) == ((shader_id >> 12) & 0xfff);

    char vs_buf[1024];
    char fs_buf[2048];
    size_t vs_len = 0;
    size_t fs_len = 0;
    size_t num_floats = 4;

    // Vertex shader
#ifdef USE_GLES
    append_line(vs_buf, &vs_len, "#version 100");
#else
    append_line(vs_buf, &vs_len, "#version 120");
#endif
    append_line(vs_buf, &vs_len, "attribute vec4 aVtxPos;");
    if (used_textures[0] || used_textures[1]) {
        append_line(vs_buf, &vs_len, "attribute vec2 aTexCoord;");
        append_line(vs_buf, &vs_len, "varying vec2 vTexCoord;");
        num_floats += 2;
    }
    if (opt_fog) {
        append_line(vs_buf, &vs_len, "attribute vec4 aFog;");
        append_line(vs_buf, &vs_len, "varying vec4 vFog;");
        num_floats += 4;
    }
    for (int i = 0; i < num_inputs; i++) {
        vs_len += sprintf(vs_buf + vs_len, "attribute vec%d aInput%d;\n", opt_alpha ? 4 : 3, i + 1);
        vs_len += sprintf(vs_buf + vs_len, "varying vec%d vInput%d;\n", opt_alpha ? 4 : 3, i + 1);
        num_floats += opt_alpha ? 4 : 3;
    }
    append_line(vs_buf, &vs_len, "void main() {");
    if (used_textures[0] || used_textures[1]) {
        append_line(vs_buf, &vs_len, "vTexCoord = aTexCoord;");
    }
    if (opt_fog) {
        append_line(vs_buf, &vs_len, "vFog = aFog;");
    }
    for (int i = 0; i < num_inputs; i++) {
        vs_len += sprintf(vs_buf + vs_len, "vInput%d = aInput%d;\n", i + 1, i + 1);
    }
    append_line(vs_buf, &vs_len, "gl_Position = aVtxPos;");
    append_line(vs_buf, &vs_len, "}");

    // Fragment shader
#ifdef USE_GLES
    append_line(fs_buf, &fs_len, "#version 100");
    append_line(fs_buf, &fs_len, "precision mediump float;");
#else
    append_line(fs_buf, &fs_len, "#version 120");
#endif

    if (used_textures[0] || used_textures[1]) {
        append_line(fs_buf, &fs_len, "varying vec2 vTexCoord;");
    }
    if (opt_fog) {
        append_line(fs_buf, &fs_len, "varying vec4 vFog;");
    }
    for (int i = 0; i < num_inputs; i++) {
        fs_len += sprintf(fs_buf + fs_len, "varying vec%d vInput%d;\n", opt_alpha ? 4 : 3, i + 1);
    }
    if (used_textures[0]) {
        append_line(fs_buf, &fs_len, "uniform sampler2D uTex0;");
        append_line(fs_buf, &fs_len, "uniform vec2 uTex0Size;");
        append_line(fs_buf, &fs_len, "uniform bool uTex0Filter;");
    }
    if (used_textures[1]) {
        append_line(fs_buf, &fs_len, "uniform sampler2D uTex1;");
        append_line(fs_buf, &fs_len, "uniform vec2 uTex1Size;");
        append_line(fs_buf, &fs_len, "uniform bool uTex1Filter;");
    }

    // 3 point texture filtering
    // Original author: ArthurCarvalho
    // Slightly modified GLSL implementation by twinaphex, mupen64plus-libretro project.

    if (used_textures[0] || used_textures[1]) {
        if (configFiltering == 2) {
            append_line(fs_buf, &fs_len, "#define TEX_OFFSET(off) texture2D(tex, texCoord - (off)/texSize)");
            append_line(fs_buf, &fs_len, "vec4 filter3point(in sampler2D tex, in vec2 texCoord, in vec2 texSize) {");
            append_line(fs_buf, &fs_len, "  vec2 offset = fract(texCoord*texSize - vec2(0.5));");
            append_line(fs_buf, &fs_len, "  offset -= step(1.0, offset.x + offset.y);");
            append_line(fs_buf, &fs_len, "  vec4 c0 = TEX_OFFSET(offset);");
            append_line(fs_buf, &fs_len, "  vec4 c1 = TEX_OFFSET(vec2(offset.x - sign(offset.x), offset.y));");
            append_line(fs_buf, &fs_len, "  vec4 c2 = TEX_OFFSET(vec2(offset.x, offset.y - sign(offset.y)));");
            append_line(fs_buf, &fs_len, "  return c0 + abs(offset.x)*(c1-c0) + abs(offset.y)*(c2-c0);");
            append_line(fs_buf, &fs_len, "}");
            append_line(fs_buf, &fs_len, "vec4 sampleTex(in sampler2D tex, in vec2 uv, in vec2 texSize, in bool dofilter) {");
            append_line(fs_buf, &fs_len, "if (dofilter)");
            append_line(fs_buf, &fs_len, "return filter3point(tex, uv, texSize);");
            append_line(fs_buf, &fs_len, "else");
            append_line(fs_buf, &fs_len, "return texture2D(tex, uv);");
            append_line(fs_buf, &fs_len, "}");
        } else {
            append_line(fs_buf, &fs_len, "vec4 sampleTex(in sampler2D tex, in vec2 uv, in vec2 texSize, in bool dofilter) {");
            append_line(fs_buf, &fs_len, "return texture2D(tex, uv);");
            append_line(fs_buf, &fs_len, "}");
        }
    }

    if (opt_alpha && opt_noise) {
        append_line(fs_buf, &fs_len, "uniform float frame_count;");

        append_line(fs_buf, &fs_len, "float random(in vec3 value) {");
        append_line(fs_buf, &fs_len, "    float random = dot(sin(value), vec3(12.9898, 78.233, 37.719));");
#ifdef USE_GLES
        append_line(fs_buf, &fs_len, "    return fract(sin(random) * 143.7585453);");
#else
        append_line(fs_buf, &fs_len, "    return fract(sin(random) * 143758.5453);");
#endif
        append_line(fs_buf, &fs_len, "}");
    }

    append_line(fs_buf, &fs_len, "void main() {");

    if (used_textures[0]) {
        append_line(fs_buf, &fs_len, "vec4 texVal0 = sampleTex(uTex0, vTexCoord, uTex0Size, uTex0Filter);");
    }
    if (used_textures[1]) {
        append_line(fs_buf, &fs_len, "vec4 texVal1 = sampleTex(uTex1, vTexCoord, uTex1Size, uTex1Filter);");
    }

    append_str(fs_buf, &fs_len, opt_alpha ? "vec4 texel = " : "vec3 texel = ");
    if (!color_alpha_same && opt_alpha) {
        append_str(fs_buf, &fs_len, "vec4(");
        append_formula(fs_buf, &fs_len, c, do_single[0], do_multiply[0], do_mix[0], false, false, true);
        append_str(fs_buf, &fs_len, ", ");
        append_formula(fs_buf, &fs_len, c, do_single[1], do_multiply[1], do_mix[1], true, true, true);
        append_str(fs_buf, &fs_len, ")");
    } else {
        append_formula(fs_buf, &fs_len, c, do_single[0], do_multiply[0], do_mix[0], opt_alpha, false, opt_alpha);
    }
    append_line(fs_buf, &fs_len, ";");

    if (opt_texture_edge && opt_alpha) {
        append_line(fs_buf, &fs_len, "if (texel.a > 0.3) texel.a = 1.0; else discard;");
    }
    // TODO discard if alpha is 0?
    if (opt_fog) {
        if (opt_alpha) {
            append_line(fs_buf, &fs_len, "texel = vec4(mix(texel.rgb, vFog.rgb, vFog.a), texel.a);");
        } else {
            append_line(fs_buf, &fs_len, "texel = mix(texel, vFog.rgb, vFog.a);");
        }
    }

    if (opt_alpha && opt_noise) 
        append_line(fs_buf, &fs_len, "texel.a *= floor(random(floor(vec3(gl_FragCoord.xy, frame_count))) + 0.5);");

    if (opt_alpha) {
        append_line(fs_buf, &fs_len, "gl_FragColor = texel;");
    } else {
        append_line(fs_buf, &fs_len, "gl_FragColor = vec4(texel, 1.0);");
    }
    append_line(fs_buf, &fs_len, "}");

    vs_buf[vs_len] = '\0';
    fs_buf[fs_len] = '\0';

    /*puts("Vertex shader:");
    puts(vs_buf);
    puts("Fragment shader:");
    puts(fs_buf);
    puts("End");*/

    const GLchar *sources[2] = { vs_buf, fs_buf };
    const GLint lengths[2] = { vs_len, fs_len };
    GLint success;

    GLuint vertex_shader = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(vertex_shader, 1, &sources[0], &lengths[0]);
    glCompileShader(vertex_shader);
    glGetShaderiv(vertex_shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLint max_length = 0;
        glGetShaderiv(vertex_shader, GL_INFO_LOG_LENGTH, &max_length);
        char error_log[1024];
        fprintf(stderr, "Vertex shader compilation failed\n");
        glGetShaderInfoLog(vertex_shader, max_length, &max_length, &error_log[0]);
        fprintf(stderr, "%s\n", &error_log[0]);
#ifdef __ANDROID__
        { FILE *cl = fopen("/storage/emulated/0/SuperMario64/crash.log", "a");
           if (cl) { fprintf(cl, "shader compile fail vertex version=4.1.5: %s\n", &error_log[0]); fflush(cl); fclose(cl); } }
#endif
        sys_fatal("vertex shader compilation failed (see crash.log)");
    }

    GLuint fragment_shader = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(fragment_shader, 1, &sources[1], &lengths[1]);
    glCompileShader(fragment_shader);
    glGetShaderiv(fragment_shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        GLint max_length = 0;
        glGetShaderiv(fragment_shader, GL_INFO_LOG_LENGTH, &max_length);
        char error_log[1024];
        fprintf(stderr, "Fragment shader compilation failed\n");
        glGetShaderInfoLog(fragment_shader, max_length, &max_length, &error_log[0]);
        fprintf(stderr, "%s\n", &error_log[0]);
#ifdef __ANDROID__
        { FILE *cl = fopen("/storage/emulated/0/SuperMario64/crash.log", "a");
           if (cl) { fprintf(cl, "shader compile fail fragment version=4.1.5: %s\n", &error_log[0]); fflush(cl); fclose(cl); } }
#endif
        sys_fatal("fragment shader compilation failed (see crash.log)");
    }

    GLuint shader_program = glCreateProgram();
    glAttachShader(shader_program, vertex_shader);
    glAttachShader(shader_program, fragment_shader);
    glLinkProgram(shader_program);

    size_t cnt = 0;

    struct ShaderProgram *prg = &shader_program_pool[shader_program_pool_size++];
    prg->attrib_locations[cnt] = glGetAttribLocation(shader_program, "aVtxPos");
    prg->attrib_sizes[cnt] = 4;
    ++cnt;

    if (used_textures[0] || used_textures[1]) {
        prg->attrib_locations[cnt] = glGetAttribLocation(shader_program, "aTexCoord");
        prg->attrib_sizes[cnt] = 2;
        ++cnt;
    }

    if (opt_fog) {
        prg->attrib_locations[cnt] = glGetAttribLocation(shader_program, "aFog");
        prg->attrib_sizes[cnt] = 4;
        ++cnt;
    }

    for (int i = 0; i < num_inputs; i++) {
        char name[16];
        sprintf(name, "aInput%d", i + 1);
        prg->attrib_locations[cnt] = glGetAttribLocation(shader_program, name);
        prg->attrib_sizes[cnt] = opt_alpha ? 4 : 3;
        ++cnt;
    }

    prg->shader_id = shader_id;
    prg->opengl_program_id = shader_program;
    prg->num_inputs = num_inputs;
    prg->used_textures[0] = used_textures[0];
    prg->used_textures[1] = used_textures[1];
    prg->num_floats = num_floats;
    prg->num_attribs = cnt;

    gfx_opengl_load_shader(prg);

    if (used_textures[0]) {
        GLint sampler_location = glGetUniformLocation(shader_program, "uTex0");
        prg->uniform_locations[0] = glGetUniformLocation(shader_program, "uTex0Size");
        prg->uniform_locations[1] = glGetUniformLocation(shader_program, "uTex0Filter");
        glUniform1i(sampler_location, 0);
    }
    if (used_textures[1]) {
        GLint sampler_location = glGetUniformLocation(shader_program, "uTex1");
        prg->uniform_locations[2] = glGetUniformLocation(shader_program, "uTex1Size");
        prg->uniform_locations[3] = glGetUniformLocation(shader_program, "uTex1Filter");
        glUniform1i(sampler_location, 1);
    }

    if (opt_alpha && opt_noise) {
        prg->uniform_locations[4] = glGetUniformLocation(shader_program, "frame_count");
        prg->used_noise = true;
    } else {
        prg->used_noise = false;
    }

    return prg;
}

static struct ShaderProgram *gfx_opengl_lookup_shader(uint32_t shader_id) {
    for (size_t i = 0; i < shader_program_pool_size; i++) {
        if (shader_program_pool[i].shader_id == shader_id) {
            return &shader_program_pool[i];
        }
    }
    return NULL;
}

static void gfx_opengl_shader_get_info(struct ShaderProgram *prg, uint8_t *num_inputs, bool used_textures[2]) {
    *num_inputs = prg->num_inputs;
    used_textures[0] = prg->used_textures[0];
    used_textures[1] = prg->used_textures[1];
}

static GLuint gfx_opengl_new_texture(void) {
    if (num_textures >= tex_cache_size) {
        tex_cache_size += TEX_CACHE_STEP;
        tex_cache = realloc(tex_cache, sizeof(struct GLTexture) * tex_cache_size);
        if (!tex_cache) sys_fatal("out of memory allocating texture cache");
        // invalidate these because they might be pointing to garbage now
        opengl_tex[0] = NULL;
        opengl_tex[1] = NULL;
    }
    glGenTextures(1, &tex_cache[num_textures].gltex);
    return num_textures++;
}

static void gfx_opengl_select_texture(int tile, GLuint texture_id) {
     opengl_tex[tile] = tex_cache + texture_id;
     opengl_curtex = tile;
     if (!s_boundTexValid[tile] || s_boundTexId[tile] != texture_id) {
         glActiveTexture(GL_TEXTURE0 + tile);
         glBindTexture(GL_TEXTURE_2D, opengl_tex[tile]->gltex);
         s_boundTexId[tile] = texture_id;
         s_boundTexValid[tile] = 1;
     }
     gfx_opengl_set_texture_uniforms(opengl_prg, tile);
}
// Atlas 512x512 buat glyph font IA4 (dialog/HUD): semua karakter satu texture,
// jadi teks dialog tidak flush draw call per karakter.
static int s_atlasTexId = -1;
static uint32_t gfx_opengl_atlas_texture(void) {
    if (s_atlasTexId >= 0) return (uint32_t)s_atlasTexId;
    uint32_t id = gfx_opengl_new_texture();
    s_atlasTexId = (int)id;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tex_cache[id].gltex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    static uint8_t zero[512 * 512 * 4];
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 512, 512, 0, GL_RGBA, GL_UNSIGNED_BYTE, zero);
    tex_cache[id].size[0] = 512;
    tex_cache[id].size[1] = 512;
    s_boundTexValid[0] = 0;
    return id;
}
static void gfx_opengl_upload_texture_sub(const uint8_t *rgba32_buf, int x, int y, int width, int height) {
    if (s_atlasTexId < 0) return;
    glActiveTexture(GL_TEXTURE0 + opengl_curtex);
    glBindTexture(GL_TEXTURE_2D, tex_cache[s_atlasTexId].gltex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, rgba32_buf);
    s_boundTexValid[opengl_curtex] = 0;
}

static void gfx_opengl_upload_texture(const uint8_t *rgba32_buf, int width, int height) {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba32_buf);
    opengl_tex[opengl_curtex]->size[0] = width;
    opengl_tex[opengl_curtex]->size[1] = height;
}

static uint32_t gfx_cm_to_opengl(uint32_t val) {
    if (val & G_TX_CLAMP) {
        return GL_CLAMP_TO_EDGE;
    }
    return (val & G_TX_MIRROR) ? GL_MIRRORED_REPEAT : GL_REPEAT;
}

static void gfx_opengl_set_sampler_parameters(int tile, bool linear_filter, uint32_t cms, uint32_t cmt) {
    const GLenum filter = linear_filter ? GL_LINEAR : GL_LINEAR;
    glActiveTexture(GL_TEXTURE0 + tile);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, gfx_cm_to_opengl(cms));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, gfx_cm_to_opengl(cmt));
    opengl_curtex = tile;
    if (opengl_tex[tile]) {
        opengl_tex[tile]->filter = linear_filter;
        gfx_opengl_set_texture_uniforms(opengl_prg, tile);
    }
}

static void gfx_opengl_set_depth_test(bool depth_test) {
    if (depth_test) {
        glEnable(GL_DEPTH_TEST);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
}

static void gfx_opengl_set_depth_mask(bool z_upd) {
    glDepthMask(z_upd ? GL_TRUE : GL_FALSE);
}

static void gfx_opengl_set_zmode_decal(bool zmode_decal) {
    if (zmode_decal) {
        glPolygonOffset(-2, -2);
        glEnable(GL_POLYGON_OFFSET_FILL);
    } else {
        glPolygonOffset(0, 0);
        glDisable(GL_POLYGON_OFFSET_FILL);
    }
}

// Skala viewport/scissor ke target render aktif: 1.0 pas langsung ke
// layar (100%), rw/winW pas render ke FBO resolusi lebih rendah.
// Tanpa ini viewport game tetap ukuran native di dalam FBO kecil:
// gambar kepotong dan resolution scale tidak berdampak beneran.
static float s_vpScaleX = 1.0f, s_vpScaleY = 1.0f;
static void gfx_opengl_set_viewport(int x, int y, int width, int height) {
    glViewport((int)(x * s_vpScaleX), (int)(y * s_vpScaleY),
               (int)(width * s_vpScaleX), (int)(height * s_vpScaleY));
}


static void gfx_opengl_set_scissor(int x, int y, int width, int height) {
    glScissor((int)(x * s_vpScaleX), (int)(y * s_vpScaleY),
              (int)(width * s_vpScaleX), (int)(height * s_vpScaleY));
}


static void gfx_opengl_set_use_alpha(bool use_alpha) {
    if (use_alpha) {
        glEnable(GL_BLEND);
    } else {
        glDisable(GL_BLEND);
    }
}

static void gfx_opengl_draw_triangles(float buf_vbo[], size_t buf_vbo_len, size_t buf_vbo_num_tris) {
    //printf("flushing %d tris\n", buf_vbo_num_tris);
    glBufferData(GL_ARRAY_BUFFER, sizeof(float) * buf_vbo_len, buf_vbo, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 3 * buf_vbo_num_tris);
}

static inline bool gl_get_version(int *major, int *minor, bool *is_es) {
    const char *vstr = (const char *)glGetString(GL_VERSION);
    if (!vstr || !vstr[0]) return false;

    if (!strncmp(vstr, "OpenGL ES ", 10)) {
        vstr += 10;
        *is_es = true;
    } else if (!strncmp(vstr, "OpenGL ES-CM ", 13)) {
        vstr += 13;
        *is_es = true;
    }

    return (sscanf(vstr, "%d.%d", major, minor) == 2);
}

static void post_shader_load_once(void);
static void gfx_opengl_init(void) {
#if FOR_WINDOWS || defined(OSX_BUILD)
    GLenum err;
    if ((err = glewInit()) != GLEW_OK)
        sys_fatal("could not init GLEW:\n%s", glewGetErrorString(err));
#endif

    tex_cache_size = TEX_CACHE_STEP;
    tex_cache = calloc(tex_cache_size, sizeof(struct GLTexture));
    if (!tex_cache) sys_fatal("out of memory allocating texture cache");

    // check GL version
    int vmajor, vminor;
    bool is_es = false;
    gl_get_version(&vmajor, &vminor, &is_es);
    if (vmajor < 2 && vminor < 1 && !is_es)
        sys_fatal("OpenGL 2.1+ is required.\nReported version: %s%d.%d", is_es ? "ES" : "", vmajor, vminor);

#ifdef __ANDROID__
    { /* v4.1.1: record GPU in crash.log for untestable devices */
        const char *rend = (const char *)glGetString(GL_RENDERER);
        const char *vend = (const char *)glGetString(GL_VENDOR);
        const char *vers = (const char *)glGetString(GL_VERSION);
        printf("GL_RENDERER=%s GL_VENDOR=%s GL_VERSION=%s\n",
               rend ? rend : "?", vend ? vend : "?", vers ? vers : "?");
        FILE *cl = fopen("/storage/emulated/0/SuperMario64/crash.log", "a");
        if (cl) {
            fprintf(cl, "session start version=4.1.5 renderer=%s vendor=%s gl=%s\n",
                    rend ? rend : "?", vend ? vend : "?", vers ? vers : "?");
            fflush(cl);
            { extern int fsync(int); fsync(fileno(cl)); }
            fclose(cl);
        }
    }
#endif
    glGenBuffers(1, &opengl_vbo);
    
    glBindBuffer(GL_ARRAY_BUFFER, opengl_vbo);
    
    glDepthFunc(GL_LEQUAL);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    post_shader_load_once();
}

static void gfx_opengl_on_resize(void) {
}

int g_inResFBO = 0;
static GLuint s_resFBO = 0, s_resTex = 0, s_resDepth = 0;
static int s_resW = 0, s_resH = 0, s_resScaleLast = 100;
static unsigned int s_lowFBO = 0, s_lowTex = 0, s_lowProg = 0;
static unsigned int s_prevFBO = 0, s_prevTex = 0, s_prevProg = 0;
static unsigned int s_prevLowFBO = 0, s_prevLowTex = 0;
static unsigned int s_prevLowFBO1 = 0, s_prevLowTex1 = 0; static int s_prevW = 0, s_prevH = 0; static int s_lowW = 0, s_lowH = 0; static int s_lowWinW = 0, s_lowWinH = 0;
static int s_scalingFilterLast = 0;
static int s_winW = 1280, s_winH = 720;
static GLuint s_blitProg = 0, s_blitVBO = 0;
static char g_postFs[16384] = {0};
static int g_postFsReady = 0;
char g_shaderFs[32][16384] = {{0}};
static unsigned int g_shaderProg[32] = {0};
static unsigned int s_tmpFBO = 0, s_tmpTex = 0;
static unsigned int s_tmpFBO2 = 0, s_tmpTex2 = 0;
char g_shaderNames[32][64] = {{0}};
int g_shaderCount = 0;
int g_shaderEnabled[32] = {0};
int g_shaderActive = -1; // index shader yang aktif, -1 = off

// ===== Post shader optimasi (2026-12-27) =====
// - pass blur/prev cuma jalan kalo shader beneran make sampler-nya
// - uniform/attrib location di-cache (dulu glGetUniformLocation tiap pass tiap frame)
// - stack shader color-only (vignette/tonemap/HDR/bloom) di-fuse jadi 1 pass
// - blur = dual-Kawase beneran di 1/8 resolusi, history rotasi handle (tanpa copy pass)
// - tanpa shader + scale 100%: render langsung ke layar, tanpa FBO + blit
static int s_shaderGen = 0;
static int s_directScreen = 0;

enum {
    LOC_UTEX, LOC_ULOW, LOC_UBLUR, LOC_UPREV, LOC_UPREVLOW, LOC_UPREVLOW0, LOC_UPREVLOW1,
    LOC_UPREVBLUR0, LOC_UPREVBLUR1, LOC_URES, LOC_UTEXEL, LOC_ULOWRES, LOC_ULOWTEXEL,
    LOC_UBLURRES, LOC_UBLURTEXEL, LOC_UOFFSET, LOC_UBOOST, LOC_APOS, LOC_AUV, LOC_COUNT
};
static const char *s_locNames[LOC_COUNT] = {
    "uTex", "uLowTex", "uBlurTex", "uPrevTex", "uPrevLowTex", "uPrevLowTex0", "uPrevLowTex1",
    "uPrevBlurTex0", "uPrevBlurTex1", "uResolution", "uTexelSize", "uLowResolution", "uLowTexelSize",
    "uBlurResolution", "uBlurTexelSize", "uOffset", "uBoost", "aPos", "aUV"
};
struct PostLoc { GLuint prog; int idx; GLint loc; };
static struct PostLoc s_locCache[160];
static int s_locCacheN = 0;
static GLint post_loc(GLuint prog, int idx) {
    for (int i = 0; i < s_locCacheN; i++)
        if (s_locCache[i].prog == prog && s_locCache[i].idx == idx) return s_locCache[i].loc;
    GLint loc = (idx >= LOC_APOS) ? glGetAttribLocation(prog, s_locNames[idx])
                                  : glGetUniformLocation(prog, s_locNames[idx]);
    if (s_locCacheN < 160) {
        s_locCache[s_locCacheN].prog = prog;
        s_locCache[s_locCacheN].idx = idx;
        s_locCache[s_locCacheN].loc = loc;
        s_locCacheN++;
    }
    return loc;
}
static void post_loc_clear(void) { s_locCacheN = 0; }

static GLuint s_fusedProg = 0;
static int s_fusedGen = -1;
static unsigned int s_fusedMask = 0;
static int s_fusedOk = 0;
static void post_fused_invalidate(void) {
    if (s_fusedProg) { glDeleteProgram(s_fusedProg); s_fusedProg = 0; }
    s_fusedGen = -1; s_fusedOk = 0;
}

void post_shader_scan(void);
void post_shader_reload(void);
extern const char *sys_exe_path(void);
extern const char *fs_get_write_path(const char *vpath);
void post_shader_scan(void) {
    char want_list[32][64] = {{0}}; int want_n = 0;
    for (int i = 0; i < g_shaderCount && i < 32; i++) if (g_shaderEnabled[i]) { snprintf(want_list[want_n], 64, "%s", g_shaderNames[i]); want_n++; }
    // juga simpen active lama buat kompat, tapi multi yang dipake
    char want_save[64] = {0}; if (want_n > 0) snprintf(want_save, sizeof(want_save), "%s", want_list[0]);
    // PPSSPP-style: JANGAN rebuild dari nol, urutan Up/Down ilang kalo rebuild.
    // Pertahanin urutan lama, cuma hapus yg udah gak ada + append file baru di bawah.
    {
        char oldNames[32][64] = {{0}}; int oldN = g_shaderCount;
        for (int i = 0; i < oldN; i++) snprintf(oldNames[i], 64, "%s", g_shaderNames[i]);
        // nanti di bawah, g_shaderCount dibikin ulang tapi mulai dari oldNames yg masih ada
        // tandain: kita kosongin dulu tapi inget oldNames
        g_shaderCount = 0;
        for (int i = 0; i < oldN; i++) {
            // cek file masih ada di salah satu folder? cek nanti di scan, simpan dulu ke temp
            // cara simpel: masukin lagi oldNames, nanti file yg gak ada kehapus di pass kedua
            snprintf(g_shaderNames[g_shaderCount], 64, "%s", oldNames[i]);
            // enabled sementara 0, nanti dipulihin dari want_list di bawah
            g_shaderEnabled[g_shaderCount] = 0;
            g_shaderCount++;
        }
        // simpan oldNames ke static biar scan di bawah tau mana yg baru
        // (scan di bawah cuma nambah yg belum ada, jadi urutan lama aman)
    }
    // scan 1 folder doang: files/shaders (user/shaders udah gak kepake, jangan dibikin lagi)
    const char *dirs[1]; char d1[1024]; snprintf(d1, sizeof(d1), "%s/shaders", sys_exe_path()); dirs[0] = d1;
    for (int di = 0; di < 1; di++) {
        DIR *dir = opendir(dirs[di]); if (!dir) continue;
        struct dirent *e; while ((e = readdir(dir)) != NULL) {
            const char *n = e->d_name; size_t len = strlen(n); if (len < 6) continue; if (strcmp(n + len - 5, ".glsl") != 0) continue;
            int exists = 0; for (int i = 0; i < g_shaderCount; i++) if (strcmp(g_shaderNames[i], n) == 0) exists = 1;
            if (exists) continue; if (g_shaderCount >= 32) break;
            snprintf(g_shaderNames[g_shaderCount], 64, "%s", n); g_shaderEnabled[g_shaderCount] = 0; g_shaderCount++;
        }
        closedir(dir);
    }
    // hapus nama yg file-nya udah gak ada di kedua folder
    {
        for (int i = 0; i < g_shaderCount; ) {
            char pp1[1024]; snprintf(pp1, sizeof(pp1), "%s/shaders/%s", sys_exe_path(), g_shaderNames[i]);
            FILE *f1 = fopen(pp1, "r");
            int ada = (f1 != NULL);
            if (f1) fclose(f1);
            if (!ada) {
                for (int k = i; k + 1 < g_shaderCount; k++) {
                    snprintf(g_shaderNames[k], 64, "%s", g_shaderNames[k+1]);
                    g_shaderEnabled[k] = g_shaderEnabled[k+1];
                }
                g_shaderCount--;
            } else i++;
        }
    }
    // pertahanin MULTI toggle by nama (want_list), JANGAN baca active.txt di scan
    for (int k = 0; k < want_n; k++) { for (int j = 0; j < g_shaderCount; j++) if (strcmp(g_shaderNames[j], want_list[k]) == 0) g_shaderEnabled[j] = 1; }
    if (want_n > 0) { for (int j = 0; j < g_shaderCount; j++) if (strcmp(g_shaderNames[j], want_list[0]) == 0) g_shaderActive = j; }
    if (g_shaderActive >= g_shaderCount) g_shaderActive = g_shaderCount - 1;
}
void post_shader_reload(void) {
    s_shaderGen++; post_loc_clear(); post_fused_invalidate();
    g_postFsReady = 0; g_postFs[0] = 0;
    for (int i = 0; i < 32; i++) { g_shaderFs[i][0] = 0; if (g_shaderProg[i]) { glDeleteProgram(g_shaderProg[i]); g_shaderProg[i] = 0; } }
    post_shader_scan();
    { char ap[1024]; snprintf(ap, sizeof(ap), "%s/shaders/active.txt", sys_exe_path()); FILE *af = fopen(ap, "w"); if (af) { for (int i = 0; i < g_shaderCount; i++) if (g_shaderEnabled[i]) fprintf(af, "%s\n", g_shaderNames[i]); fclose(af); } }
    { char op[1024]; snprintf(op, sizeof(op), "%s/shaders/order.txt", sys_exe_path()); FILE *of = fopen(op, "w"); if (of) { for (int i = 0; i < g_shaderCount; i++) fprintf(of, "%s\n", g_shaderNames[i]); fclose(of); } }
    // load SEMUA shader yang enabled, urutan = urutan list (atas=belakang, bawah=depan)
    for (int si = 0; si < g_shaderCount; si++) if (g_shaderEnabled[si]) {
        char path1[1024]; snprintf(path1, sizeof(path1), "%s/shaders/%s", sys_exe_path(), g_shaderNames[si]);
        const char *tryP2[1]; tryP2[0] = path1;
        for (int ii = 0; ii < 1; ii++) { FILE *ff2 = fopen(tryP2[ii], "r"); if (!ff2) continue; size_t nn = fread(g_shaderFs[si], 1, sizeof(g_shaderFs[si])-1, ff2); fclose(ff2); g_shaderFs[si][nn] = 0; if (strstr(g_shaderFs[si], "void main") && strstr(g_shaderFs[si], "precision") && strstr(g_shaderFs[si], "vUV")) { printf("post shader reloaded multi: %s\n", tryP2[ii]); break; } else { g_shaderFs[si][0] = 0; } }
    }
    // kompat: g_postFs = shader pertama yang enabled (biar kode lama gak jebol), tapi res_blit pake g_shaderFs
    for (int si = 0; si < g_shaderCount; si++) if (g_shaderEnabled[si] && g_shaderFs[si][0]) { snprintf(g_postFs, sizeof(g_postFs), "%s", g_shaderFs[si]); break; }
    g_postFsReady = 1; for (int i = 0; i < 32; i++) if (g_shaderProg[i]) { glDeleteProgram(g_shaderProg[i]); g_shaderProg[i] = 0; } s_blitProg = 0; return;
}
static void post_shader_load_once(void) {
    if (g_postFsReady) return;
    g_postFsReady = 1;
    g_postFs[0] = 0;
    // cuma bikin folder, JANGAN bikin file shader default lagi - file baru cuma dari tombol Add di ImGui
    { char d1[1024]; snprintf(d1, sizeof(d1), "%s/shaders", sys_exe_path()); mkdir(d1, 0777); } // cuma files/shaders, JANGAN bikin user/shaders lagi
    post_shader_scan();
    // JANGAN bikin default.glsl otomatis - shader baru cuma dari tombol Add Main Shaders / Add, manual
    // restore URUTAN dari order.txt dulu (ON+OFF), baru restore toggle dari active.txt
    { char op[1024]; snprintf(op, sizeof(op), "%s/shaders/order.txt", sys_exe_path()); FILE *of = fopen(op, "r"); if (of) { char olines[32][64] = {{0}}; int on = 0; char oline[64]; while (on < 32 && fgets(oline, sizeof(oline), of)) { oline[strcspn(oline, "\r\n")] = 0; if (!oline[0]) continue; snprintf(olines[on], 64, "%s", oline); on++; } fclose(of); if (on > 0) { char nn[32][64] = {{0}}; int ne[32] = {0}; char nf[32][16384] = {{0}}; int nc = 0; int used[32] = {0}; for (int a = 0; a < on; a++) for (int k = 0; k < g_shaderCount; k++) if (!used[k] && strcmp(g_shaderNames[k], olines[a]) == 0) { snprintf(nn[nc], 64, "%s", g_shaderNames[k]); ne[nc] = g_shaderEnabled[k]; snprintf(nf[nc], sizeof(nf[nc]), "%s", g_shaderFs[k]); nc++; used[k] = 1; break; } for (int k = 0; k < g_shaderCount; k++) if (!used[k]) { snprintf(nn[nc], 64, "%s", g_shaderNames[k]); ne[nc] = g_shaderEnabled[k]; snprintf(nf[nc], sizeof(nf[nc]), "%s", g_shaderFs[k]); nc++; } for (int k = 0; k < nc; k++) { snprintf(g_shaderNames[k], 64, "%s", nn[k]); g_shaderEnabled[k] = ne[k]; snprintf(g_shaderFs[k], sizeof(g_shaderFs[k]), "%s", nf[k]); } g_shaderCount = nc; } } }
    // restore MULTI dari active.txt CUMA pas awal start (1 baris per shader, urutan = list)
    { char ap[1024]; snprintf(ap, sizeof(ap), "%s/shaders/active.txt", sys_exe_path()); FILE *af = fopen(ap, "r"); if (af) { char line[64]; for (int k = 0; k < g_shaderCount; k++) g_shaderEnabled[k] = 0; g_shaderActive = -1; while (fgets(line, sizeof(line), af)) { line[strcspn(line, "\r\n")] = 0; if (!line[0]) continue; for (int k = 0; k < g_shaderCount; k++) if (strcmp(g_shaderNames[k], line) == 0) { g_shaderEnabled[k] = 1; if (g_shaderActive < 0) g_shaderActive = k; } } fclose(af); } }
    // kalo gak ada yang aktif, biarin g_postFs kosong = passthrough texture-only, gak ada efek
    if (g_shaderActive < 0 || g_shaderActive >= g_shaderCount || !g_shaderEnabled[g_shaderActive]) return;
    // STARTUP: load SEMUA yang enabled ke g_shaderFs, bukan cuma pertama ke g_postFs
    // kalo cuma pertama, res_blit ngitung enN dari g_shaderFs -> shader 2+ ke-skip walau toggle nyala
    for (int si = 0; si < g_shaderCount; si++) if (g_shaderEnabled[si]) {
        char q1[1024]; snprintf(q1, sizeof(q1), "%s/shaders/%s", sys_exe_path(), g_shaderNames[si]);
        const char *tp[1]; tp[0] = q1;
        for (int i = 0; i < 1; i++) {
            FILE *ff = fopen(tp[i], "r");
            if (!ff) continue;
            size_t n = fread(g_shaderFs[si], 1, sizeof(g_shaderFs[si])-1, ff);
            fclose(ff);
            g_shaderFs[si][n] = 0;
            if (strstr(g_shaderFs[si], "void main") && strstr(g_shaderFs[si], "precision") && strstr(g_shaderFs[si], "vUV")) { printf("post shader loaded: %s\n", tp[i]); break; }
            printf("post shader invalid, skip: %s\n", tp[i]);
            g_shaderFs[si][0] = 0;
        }
    }
    for (int si = 0; si < g_shaderCount; si++) if (g_shaderEnabled[si] && g_shaderFs[si][0]) { snprintf(g_postFs, sizeof(g_postFs), "%s", g_shaderFs[si]); break; }
}
static void res_create_fbo(int w, int h) {
    if (s_resFBO) { glDeleteFramebuffers(1, &s_resFBO); glDeleteTextures(1, &s_resTex); glDeleteRenderbuffers(1, &s_resDepth); s_resFBO = 0; }
    s_resW = w; s_resH = h;
    glGenFramebuffers(1, &s_resFBO);
    glBindFramebuffer(GL_FRAMEBUFFER, s_resFBO); g_inResFBO = 1;
    glGenTextures(1, &s_resTex);
    glBindTexture(GL_TEXTURE_2D, s_resTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (configScalingFiltering == 1 ? GL_NEAREST : GL_LINEAR));
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (configScalingFiltering == 1 ? GL_NEAREST : GL_LINEAR)); // NEAREST biar kotak-kotak, kerasa burik-nya, bukan blur halus
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_resTex, 0);
    glGenRenderbuffers(1, &s_resDepth);
    glBindRenderbuffer(GL_RENDERBUFFER, s_resDepth);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT16, w, h);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, s_resDepth);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); g_inResFBO = 0;
}
// ===== Post pipeline baru =====
static GLuint s_passProg = 0;
static GLuint s_blurProg = 0;
static GLuint s_blurFBO[3] = {0, 0, 0}, s_blurTex[3] = {0, 0, 0};
static GLuint s_blurTmpFBO = 0, s_blurTmpTex = 0;
static int s_blurW = 0, s_blurH = 0, s_blurCur = 0;

static const char *post_vs_src(void) {
    return "attribute vec2 aPos; attribute vec2 aUV; varying vec2 vUV;"
           "void main(){ vUV = aUV; gl_Position = vec4(aPos, 0.0, 1.0); }";
}
static GLuint post_compile(const char *fs, const char *what) {
    const char *vs = post_vs_src();
    GLuint v = glCreateShader(GL_VERTEX_SHADER);
    glShaderSource(v, 1, &vs, NULL); glCompileShader(v);
    GLuint f = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(f, 1, &fs, NULL); glCompileShader(f);
    GLint ok = 0; glGetShaderiv(f, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetShaderInfoLog(f, sizeof(log), NULL, log);
        printf("post shader %s COMPILE FAIL: %s\n", what, log);
#ifdef __ANDROID__
        { FILE *cl = fopen("/storage/emulated/0/SuperMario64/crash.log", "a");
          if (cl) { fprintf(cl, "post shader %s compile fail version=4.1.5: %s\n", what, log); fflush(cl); fclose(cl); } }
#endif
        glDeleteShader(v); glDeleteShader(f);
        return 0;
    }
    GLuint prog = glCreateProgram();
    glAttachShader(prog, v); glAttachShader(prog, f); glLinkProgram(prog);
    glDeleteShader(v); glDeleteShader(f);
    glGetProgramiv(prog, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024]; glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        printf("post shader %s LINK FAIL: %s\n", what, log);
#ifdef __ANDROID__
        { FILE *cl = fopen("/storage/emulated/0/SuperMario64/crash.log", "a");
          if (cl) { fprintf(cl, "post shader %s link fail version=4.1.5: %s\n", what, log); fflush(cl); fclose(cl); } }
#endif
        glDeleteProgram(prog);
        return 0;
    }
    return prog;
}
static void post_ensure_quad(void) {
    if (!s_blitVBO) {
        float quad[] = { -1,-1, 0,0,  1,-1, 1,0,  -1,1, 0,1,  1,1, 1,1 };
        glGenBuffers(1, &s_blitVBO);
        glBindBuffer(GL_ARRAY_BUFFER, s_blitVBO);
        glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    }
}
static void post_draw_quad(GLuint prog) {
    post_ensure_quad();
    glBindBuffer(GL_ARRAY_BUFFER, s_blitVBO);
    GLint aP = post_loc(prog, LOC_APOS), aU = post_loc(prog, LOC_AUV);
    if (aP >= 0) { glEnableVertexAttribArray(aP); glVertexAttribPointer(aP, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)0); }
    if (aU >= 0) { glEnableVertexAttribArray(aU); glVertexAttribPointer(aU, 2, GL_FLOAT, GL_FALSE, 4*sizeof(float), (void*)(2*sizeof(float))); }
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    if (aP >= 0) glDisableVertexAttribArray(aP);
    if (aU >= 0) glDisableVertexAttribArray(aU);
}
static int post_enabled_count(void) {
    int n = 0;
    for (int i = 0; i < g_shaderCount; i++) if (g_shaderEnabled[i] && g_shaderFs[i][0]) n++;
    return n;
}
// kebutuhan sampler, di-cache per generasi + mask enabled (dulu scan O(n^2) tiap frame)
static int s_needsGen = -1;
static unsigned int s_needsMask = 0;
static int s_needsLow = 0, s_needsPrev = 0, s_needsPrevLow = 0;
static int line_has(const char *line, int len, const char *needle) {
    int nl = (int)strlen(needle);
    for (int i = 0; i + nl <= len; i++) if (strncmp(line + i, needle, nl) == 0) return 1;
    return 0;
}
static void post_compute_needs(unsigned int mask) {
    if (s_needsGen == s_shaderGen && s_needsMask == mask) return;
    s_needsGen = s_shaderGen; s_needsMask = mask;
    s_needsLow = s_needsPrev = s_needsPrevLow = 0;
    for (int i = 0; i < g_shaderCount; i++) if (g_shaderEnabled[i] && g_shaderFs[i][0]) {
        const char *pp = g_shaderFs[i];
        while (*pp) {
            const char *eol = strchr(pp, '\n');
            if (!eol) eol = pp + strlen(pp);
            int len = (int)(eol - pp);
            const char *q = pp; while (q < eol && (*q == ' ' || *q == '\t')) q++;
            int isDecl = (eol - q >= 7 && strncmp(q, "uniform", 7) == 0);
            if (!isDecl) {
                if (line_has(pp, len, "uLowTex") || line_has(pp, len, "uBlurTex")) s_needsLow = 1;
                if (line_has(pp, len, "uPrevLowTex") || line_has(pp, len, "uPrevBlurTex")) s_needsPrevLow = 1;
                // uPrevTex polos (bukan uPrevLowTex): cek kemunculan yg tidak diikuti "Low"/"Blur"
                for (int k = 0; k + 8 <= len; k++) {
                    if (strncmp(pp + k, "uPrevTex", 8) == 0) s_needsPrev = 1;
                }
            }
            if (*eol == '\0') break;
            pp = eol + 1;
        }
    }
    if (s_needsPrevLow) s_needsLow = 1; // history butuh blur frame ini juga
}
// blur Kawase: 1/8 resolusi, 5 iterasi, radius jauh (~110px di 1080p), alpha di-boost di pass akhir
static void post_blur_ensure(int w, int h) {
    if (s_blurFBO[0] && s_blurW == w && s_blurH == h) return;
    for (int i = 0; i < 3; i++) {
        if (s_blurFBO[i]) { glDeleteFramebuffers(1, &s_blurFBO[i]); glDeleteTextures(1, &s_blurTex[i]); s_blurFBO[i] = 0; s_blurTex[i] = 0; }
    }
    if (s_blurTmpFBO) { glDeleteFramebuffers(1, &s_blurTmpFBO); glDeleteTextures(1, &s_blurTmpTex); s_blurTmpFBO = 0; s_blurTmpTex = 0; }
    s_blurW = w; s_blurH = h; s_blurCur = 0;
    GLuint *fbos[4] = { &s_blurFBO[0], &s_blurFBO[1], &s_blurFBO[2], &s_blurTmpFBO };
    GLuint *texs[4] = { &s_blurTex[0], &s_blurTex[1], &s_blurTex[2], &s_blurTmpTex };
    for (int i = 0; i < 4; i++) {
        glGenFramebuffers(1, fbos[i]); glGenTextures(1, texs[i]);
        glBindTexture(GL_TEXTURE_2D, *texs[i]);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glBindFramebuffer(GL_FRAMEBUFFER, *fbos[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *texs[i], 0);
        glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }
}
static void post_blur_run(void) {
    int bw = s_resW / 8; if (bw < 1) bw = 1;
    int bh = s_resH / 8; if (bh < 1) bh = 1;
    post_blur_ensure(bw, bh);
    if (!s_blurProg) {
        s_blurProg = post_compile(
            "precision mediump float; varying vec2 vUV;"
            "uniform sampler2D uTex; uniform vec2 uOffset; uniform float uBoost;"
            "void main(){"
            " vec4 c = texture2D(uTex, vUV + uOffset);"
            " c += texture2D(uTex, vUV - uOffset);"
            " c += texture2D(uTex, vUV + vec2(uOffset.x, -uOffset.y));"
            " c += texture2D(uTex, vUV + vec2(-uOffset.x, uOffset.y));"
            " c *= 0.25;"
            " if (uBoost > 0.5) { c.rgb *= 1.12; c.a = sqrt(clamp(c.a, 0.0, 1.0)); }"
            " gl_FragColor = c; }", "blur");
        if (!s_blurProg) return;
    }
    // rotasi history: cur baru, prev = frame lalu, prev1 = 2 frame lalu (tanpa copy pass)
    s_blurCur = (s_blurCur + 1) % 3;
    s_lowTex = s_blurTex[s_blurCur];
    s_prevLowTex = s_blurTex[(s_blurCur + 2) % 3];
    s_prevLowTex1 = s_blurTex[(s_blurCur + 1) % 3];
    s_lowW = bw; s_lowH = bh;
    static const float offs[5] = { 0.5f, 1.5f, 2.5f, 3.5f, 5.5f };
    GLuint srcTex = s_resTex;
    glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);
    glUseProgram(s_blurProg);
    for (int i = 0; i < 5; i++) {
        int toTmp = ((4 - i) % 2 == 1); // iterasi terakhir selalu mendarat di FBO cur
        glBindFramebuffer(GL_FRAMEBUFFER, toTmp ? s_blurTmpFBO : s_blurFBO[s_blurCur]);
        glViewport(0, 0, bw, bh);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, srcTex);
        GLint l;
        if ((l = post_loc(s_blurProg, LOC_UTEX)) >= 0) glUniform1i(l, 0);
        if ((l = post_loc(s_blurProg, LOC_UOFFSET)) >= 0)
            glUniform2f(l, offs[i] / (float)bw, offs[i] / (float)bh);
        if ((l = post_loc(s_blurProg, LOC_UBOOST)) >= 0) glUniform1f(l, i == 4 ? 1.0f : 0.0f);
        post_draw_quad(s_blurProg);
        srcTex = toTmp ? s_blurTmpTex : s_blurTex[s_blurCur];
    }
}
static void post_bind_uniforms(GLuint prog, GLuint srcTex) {
    GLint l;
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, srcTex);
    if ((l = post_loc(prog, LOC_UTEX)) >= 0) glUniform1i(l, 0);
    if ((l = post_loc(prog, LOC_ULOW)) >= 0) { glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, s_lowTex); glUniform1i(l, 1); }
    if ((l = post_loc(prog, LOC_UBLUR)) >= 0) { glActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, s_lowTex); glUniform1i(l, 1); }
    if ((l = post_loc(prog, LOC_UPREV)) >= 0) { glActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, s_prevTex); glUniform1i(l, 2); }
    if ((l = post_loc(prog, LOC_UPREVLOW)) >= 0) { glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, s_prevLowTex); glUniform1i(l, 3); }
    if ((l = post_loc(prog, LOC_UPREVLOW0)) >= 0) { glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, s_prevLowTex); glUniform1i(l, 3); }
    if ((l = post_loc(prog, LOC_UPREVBLUR0)) >= 0) { glActiveTexture(GL_TEXTURE3); glBindTexture(GL_TEXTURE_2D, s_prevLowTex); glUniform1i(l, 3); }
    if ((l = post_loc(prog, LOC_UPREVLOW1)) >= 0) { glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, s_prevLowTex1); glUniform1i(l, 4); }
    if ((l = post_loc(prog, LOC_UPREVBLUR1)) >= 0) { glActiveTexture(GL_TEXTURE4); glBindTexture(GL_TEXTURE_2D, s_prevLowTex1); glUniform1i(l, 4); }
    if ((l = post_loc(prog, LOC_URES)) >= 0) glUniform2f(l, (float)s_resW, (float)s_resH);
    if ((l = post_loc(prog, LOC_UTEXEL)) >= 0) glUniform2f(l, s_resW ? 1.0f/(float)s_resW : 0.0f, s_resH ? 1.0f/(float)s_resH : 0.0f);
    if ((l = post_loc(prog, LOC_ULOWRES)) >= 0) glUniform2f(l, (float)s_lowW, (float)s_lowH);
    if ((l = post_loc(prog, LOC_ULOWTEXEL)) >= 0) glUniform2f(l, s_lowW ? 1.0f/(float)s_lowW : 0.0f, s_lowH ? 1.0f/(float)s_lowH : 0.0f);
    if ((l = post_loc(prog, LOC_UBLURRES)) >= 0) glUniform2f(l, (float)s_lowW, (float)s_lowH);
    if ((l = post_loc(prog, LOC_UBLURTEXEL)) >= 0) glUniform2f(l, s_lowW ? 1.0f/(float)s_lowW : 0.0f, s_lowH ? 1.0f/(float)s_lowH : 0.0f);
    glActiveTexture(GL_TEXTURE0);
}
// ===== Fusion shader stack color-only jadi 1 pass =====
static char *str_replace_all(const char *src, const char *from, const char *to) {
    int fl = (int)strlen(from), tl = (int)strlen(to), count = 0;
    const char *p = src;
    while ((p = strstr(p, from)) != NULL) { count++; p += fl; }
    char *out = malloc(strlen(src) + count * (tl - fl) + 1);
    if (!out) return NULL;
    char *w = out; p = src;
    const char *hit;
    while ((hit = strstr(p, from)) != NULL) {
        memcpy(w, p, hit - p); w += hit - p;
        memcpy(w, to, tl); w += tl;
        p = hit + fl;
    }
    strcpy(w, p);
    return out;
}
static int shader_fusable(const char *fs) {
    if (!strstr(fs, "void main")) return 0;
    if (strstr(fs, "return")) return 0; // early-out = tidak aman di-fuse
    // semua sample uTex harus tepat di vUV (color-only)
    const char *p = fs;
    while ((p = strstr(p, "texture2D(uTex")) != NULL) {
        const char *q = p + strlen("texture2D(uTex");
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ',') return 0;
        q++;
        while (*q == ' ' || *q == '\t') q++;
        if (strncmp(q, "vUV", 3) != 0) return 0;
        q += 3;
        while (*q == ' ' || *q == '\t') q++;
        if (*q != ')') return 0;
        p = q;
    }
    if (strstr(fs, "texture2D( uTex")) return 0;
    // fungsi helper lain = risiko tabrakan nama
    p = fs;
    while (*p) {
        const char *eol = strchr(p, '\n');
        if (!eol) eol = p + strlen(p);
        const char *q = p; while (q < eol && (*q == ' ' || *q == '\t')) q++;
        static const char *types[] = { "vec2 ", "vec3 ", "vec4 ", "float ", "bool ", "int ", "void " };
        for (int t = 0; t < 7; t++) {
            int tl = (int)strlen(types[t]);
            if (eol - q > tl && strncmp(q, types[t], tl) == 0) {
                // deklarasi fungsi: ada '(' sebelum ';' dan bukan main
                const char *paren = NULL, *semi = NULL, *eq = NULL, *brace = NULL;
                for (const char *r = q; r < eol; r++) {
                    if (*r == '(' && !paren) paren = r;
                    if (*r == ';' && !semi) semi = r;
                    if (*r == '=' && !eq) eq = r;
                    if (*r == '{' && !brace) brace = r;
                }
                // definisi fungsi: '(' sebelum ';', tanpa '=' (itu deklarasi variabel),
                // dan ada '{' di baris yg sama atau baris berakhir ')'
                if (paren && (!semi || paren < semi) && !eq && brace && !strstr(q, "main")) return 0;
            }
        }
        if (*eol == '\0') break;
        p = eol + 1;
    }
    return 1;
}
static GLuint post_fused_program(int *enIdx, int enN, unsigned int mask) {
    if (s_fusedGen == s_shaderGen && s_fusedMask == mask)
        return s_fusedOk ? s_fusedProg : 0;
    post_fused_invalidate();
    s_fusedGen = s_shaderGen; s_fusedMask = mask; s_fusedOk = 0;
    for (int i = 0; i < enN; i++)
        if (!shader_fusable(g_shaderFs[enIdx[i]])) return 0;
    size_t cap = 4096;
    for (int i = 0; i < enN; i++) cap += strlen(g_shaderFs[enIdx[i]]) + 512;
    char *out = malloc(cap);
    if (!out) return 0;
    out[0] = 0;
    strcat(out, "precision mediump float;\nvarying vec2 vUV;\n");
    // kumpulkan uniform unik
    char uniforms[64][128]; int un = 0;
    for (int i = 0; i < enN; i++) {
        const char *p = g_shaderFs[enIdx[i]];
        while (*p) {
            const char *eol = strchr(p, '\n');
            if (!eol) eol = p + strlen(p);
            const char *q = p; while (q < eol && (*q == ' ' || *q == '\t')) q++;
            if (eol - q > 8 && strncmp(q, "uniform ", 8) == 0 && un < 64) {
                char line[128]; int len = (int)(eol - q); if (len > 127) len = 127;
                memcpy(line, q, len); line[len] = 0;
                // nama uniform = token terakhir sebelum ';'
                char *semi = strchr(line, ';'); if (semi) *semi = 0;
                char *sp = strrchr(line, ' ');
                const char *name = sp ? sp + 1 : line;
                int dup = 0;
                for (int u = 0; u < un; u++) {
                    char *us = strrchr(uniforms[u], ' ');
                    if (us && strcmp(us + 1, name) == 0) dup = 1;
                }
                if (!dup) { snprintf(uniforms[un], 128, "%s", line); un++; }
            }
            if (*eol == '\0') break;
            p = eol + 1;
        }
    }
    for (int u = 0; u < un; u++) { strcat(out, uniforms[u]); strcat(out, ";\n"); }
    // badan tiap shader jadi fungsi
    for (int i = 0; i < enN; i++) {
        char *body = malloc(strlen(g_shaderFs[enIdx[i]]) + 1);
        if (!body) { free(out); return 0; }
        strcpy(body, g_shaderFs[enIdx[i]]);
        // buang baris precision/varying/uniform
        char *clean = malloc(strlen(body) + 1); clean[0] = 0;
        const char *p = body;
        while (*p) {
            const char *eol = strchr(p, '\n');
            if (!eol) eol = p + strlen(p);
            const char *q = p; while (q < eol && (*q == ' ' || *q == '\t')) q++;
            int skip = (strncmp(q, "precision ", 10) == 0) ||
                       (strncmp(q, "varying ", 8) == 0) ||
                       (strncmp(q, "uniform ", 8) == 0);
            if (!skip) { strncat(clean, p, eol - p); strcat(clean, "\n"); }
            if (*eol == '\0') break;
            p = eol + 1;
        }
        free(body); body = clean;
        // rename const global biar tidak tabrakan antar shader
        {
            const char *p2 = body;
            while ((p2 = strstr(p2, "const ")) != NULL) {
                const char *q = p2 + 6;
                while (*q == ' ') q++;
                const char *sp = strchr(q, ' ');
                if (!sp) break;
                q = sp + 1; while (*q == ' ') q++;
                const char *e = q;
                while ((*e >= 'a' && *e <= 'z') || (*e >= 'A' && *e <= 'Z') || (*e >= '0' && *e <= '9') || *e == '_') e++;
                if (e > q && e - q < 48) {
                    char name[64], renamed[80];
                    memcpy(name, q, e - q); name[e - q] = 0;
                    snprintf(renamed, sizeof(renamed), "%s_%d", name, i);
                    char *nb = str_replace_all(body, name, renamed);
                    if (nb) { free(body); body = nb; }
                }
                break; // satu const per shader cukup untuk shader bawaan; compile-fail akan fallback
            }
        }
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "vec4 shader_pass_%d(vec4 inColor) { vec4 outColor = inColor;", i);
        char *nb;
        nb = str_replace_all(body, "void main() {", hdr);
        if (nb) { free(body); body = nb; }
        if (!strstr(body, "shader_pass_")) {
            nb = str_replace_all(body, "void main(){", hdr);
            if (nb) { free(body); body = nb; }
        }
        if (!strstr(body, "shader_pass_")) {
            nb = str_replace_all(body, "void main()", hdr);
            if (nb) { free(body); body = nb; }
        }
        nb = str_replace_all(body, "texture2D(uTex, vUV)", "inColor");
        if (nb) { free(body); body = nb; }
        nb = str_replace_all(body, "texture2D(uTex,vUV)", "inColor");
        if (nb) { free(body); body = nb; }
        nb = str_replace_all(body, "gl_FragColor", "outColor");
        if (nb) { free(body); body = nb; }
        // return sebelum kurung tutup terakhir
        char *last = strrchr(body, '}');
        if (!last) { free(body); free(out); return 0; }
        *last = 0;
        strcat(out, body);
        strcat(out, "\nreturn outColor;\n}\n");
        free(body);
    }
    strcat(out, "void main(){ vec4 c = texture2D(uTex, vUV);");
    for (int i = 0; i < enN; i++) {
        char call[64]; snprintf(call, sizeof(call), " c = shader_pass_%d(c);", i);
        strcat(out, call);
    }
    strcat(out, " gl_FragColor = c; }\n");
    s_fusedProg = post_compile(out, "fused");
    free(out);
    s_fusedOk = s_fusedProg != 0;
    if (s_fusedOk) printf("post shader fused: %d shader jadi 1 pass\n", enN);
    return s_fusedOk ? s_fusedProg : 0;
}
static void res_blit(void) {
    GLint oldProg = 0, oldVBO = 0, oldTex = 0;
    GLboolean oldDepth = glIsEnabled(GL_DEPTH_TEST);
    GLboolean oldBlend = glIsEnabled(GL_BLEND);
    GLboolean oldScissor = glIsEnabled(GL_SCISSOR_TEST);
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProg);
    glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &oldVBO);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTex);
    glDisable(GL_DEPTH_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_BLEND);

    int enIdx[32]; int enN = 0; unsigned int mask = 0;
    for (int i = 0; i < g_shaderCount; i++)
        if (g_shaderEnabled[i] && g_shaderFs[i][0]) { enIdx[enN++] = i; mask |= (1u << i); }
    post_compute_needs(mask);

    if (enN > 0 && s_needsLow) post_blur_run();
    if (enN > 0 && s_needsPrev) {
        if (!s_prevFBO || s_prevW != s_resW || s_prevH != s_resH) {
            if (s_prevFBO) { glDeleteFramebuffers(1, &s_prevFBO); glDeleteTextures(1, &s_prevTex); }
            s_prevW = s_resW; s_prevH = s_resH;
            glGenFramebuffers(1, &s_prevFBO); glGenTextures(1, &s_prevTex);
            glBindTexture(GL_TEXTURE_2D, s_prevTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_prevW, s_prevH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
            glBindFramebuffer(GL_FRAMEBUFFER, s_prevFBO);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_prevTex, 0);
            glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            if (!s_prevProg)
                s_prevProg = post_compile("precision mediump float; varying vec2 vUV; uniform sampler2D uTex;"
                                          "void main(){ gl_FragColor = texture2D(uTex, vUV); }", "prev");
        }
    }

    if (enN == 0) {
        if (!s_passProg)
            s_passProg = post_compile("precision mediump float; varying vec2 vUV; uniform sampler2D uTex;"
                                      "void main(){ gl_FragColor = texture2D(uTex, vUV); }", "passthrough");
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, s_winW, s_winH);
        glUseProgram(s_passProg);
        post_bind_uniforms(s_passProg, s_resTex);
        post_draw_quad(s_passProg);
    } else {
        GLuint fused = (enN > 1) ? post_fused_program(enIdx, enN, mask) : 0;
        if (enN == 1 || fused) {
            GLuint prog = fused;
            if (!prog) {
                prog = g_shaderProg[enIdx[0]];
                if (!prog) {
                    prog = post_compile(g_shaderFs[enIdx[0]], g_shaderNames[enIdx[0]]);
                    if (!prog) prog = s_passProg ? s_passProg :
                        (s_passProg = post_compile("precision mediump float; varying vec2 vUV; uniform sampler2D uTex;"
                                                   "void main(){ gl_FragColor = texture2D(uTex, vUV); }", "passthrough"));
                    else g_shaderProg[enIdx[0]] = prog;
                }
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, s_winW, s_winH);
            glUseProgram(prog);
            post_bind_uniforms(prog, s_resTex);
            post_draw_quad(prog);
        } else {
            // fallback multi-pass ping-pong (shader sampling tetangga texel, mis. FXAA/CAS/CRT)
            static int tmpW = 0, tmpH = 0;
            if ((s_tmpFBO || s_tmpFBO2) && (tmpW != s_resW || tmpH != s_resH)) {
                if (s_tmpFBO) { glDeleteFramebuffers(1, &s_tmpFBO); glDeleteTextures(1, &s_tmpTex); s_tmpFBO = 0; s_tmpTex = 0; }
                if (s_tmpFBO2) { glDeleteFramebuffers(1, &s_tmpFBO2); glDeleteTextures(1, &s_tmpTex2); s_tmpFBO2 = 0; s_tmpTex2 = 0; }
            }
            tmpW = s_resW; tmpH = s_resH;
            unsigned int curTex = s_resTex;
            for (int pi = 0; pi < enN; pi++) {
                int isLast = (pi == enN - 1);
                GLuint prog = g_shaderProg[enIdx[pi]];
                if (!prog) {
                    prog = post_compile(g_shaderFs[enIdx[pi]], g_shaderNames[enIdx[pi]]);
                    if (prog) g_shaderProg[enIdx[pi]] = prog;
                    else continue;
                }
                if (isLast) { glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, s_winW, s_winH); }
                else if (pi % 2 == 0) {
                    if (!s_tmpFBO) {
                        glGenFramebuffers(1, &s_tmpFBO); glGenTextures(1, &s_tmpTex);
                        glBindTexture(GL_TEXTURE_2D, s_tmpTex);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_resW, s_resH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
                        glBindFramebuffer(GL_FRAMEBUFFER, s_tmpFBO);
                        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tmpTex, 0);
                    }
                    glBindFramebuffer(GL_FRAMEBUFFER, s_tmpFBO); glViewport(0, 0, s_resW, s_resH);
                } else {
                    if (!s_tmpFBO2) {
                        glGenFramebuffers(1, &s_tmpFBO2); glGenTextures(1, &s_tmpTex2);
                        glBindTexture(GL_TEXTURE_2D, s_tmpTex2);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, s_resW, s_resH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
                        glBindFramebuffer(GL_FRAMEBUFFER, s_tmpFBO2);
                        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tmpTex2, 0);
                    }
                    glBindFramebuffer(GL_FRAMEBUFFER, s_tmpFBO2); glViewport(0, 0, s_resW, s_resH);
                }
                glUseProgram(prog);
                post_bind_uniforms(prog, curTex);
                post_draw_quad(prog);
                if (!isLast) curTex = (pi % 2 == 0) ? s_tmpTex : s_tmpTex2;
            }
        }
    }
    // simpan frame ini buat uPrevTex frame berikutnya (cuma kalo ada yg make)
    if (enN > 0 && s_needsPrev && s_prevProg) {
        glBindFramebuffer(GL_FRAMEBUFFER, s_prevFBO);
        glViewport(0, 0, s_prevW, s_prevH);
        glUseProgram(s_prevProg);
        glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, s_resTex);
        GLint l = post_loc(s_prevProg, LOC_UTEX);
        if (l >= 0) glUniform1i(l, 0);
        post_draw_quad(s_prevProg);
    }
    glUseProgram(oldProg);
    glBindBuffer(GL_ARRAY_BUFFER, oldVBO);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, oldTex);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); g_inResFBO = 0;
    glViewport(0, 0, s_winW, s_winH);
    if (oldDepth) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST);
    if (oldBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
    if (oldScissor) glEnable(GL_SCISSOR_TEST); else glDisable(GL_SCISSOR_TEST);
    s_boundTexValid[0] = s_boundTexValid[1] = 0;
}
static void gfx_opengl_start_frame(void) {
    frame_count++;
    s_boundTexValid[0] = s_boundTexValid[1] = 0;
    extern unsigned int g_resolutionScale;
    extern int g_sdlWinW, g_sdlWinH;
    if (g_sdlWinW > 0 && g_sdlWinH > 0) { s_winW = g_sdlWinW; s_winH = g_sdlWinH; }
    int sc = (int)g_resolutionScale;
    if (sc < 10) sc = 10;
    if (sc > 100) sc = 100;
    // tanpa shader + scale 100%: langsung ke layar native device,
    // hemat 1 FBO resolve + 1 blit full-screen
    s_directScreen = (sc >= 100 && post_enabled_count() == 0);
    if (s_directScreen) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        g_inResFBO = 0;
        s_vpScaleX = 1.0f; s_vpScaleY = 1.0f;
        glViewport(0, 0, s_winW, s_winH);
    } else if (sc < 100) {
        // Scale LINEAR beneran: 90% = 90% tiap sisi native, 50% =
        // setengah. Kurva eksponensial lama (95%->74%, 50%->5%)
        // bikin setting-nya bohong dan gambar hancur.
        int rw = s_winW * sc / 100;
        int rh = s_winH * sc / 100;
        if (rw < 1) rw = 1;
        if (rh < 1) rh = 1;
        if (!s_resFBO || s_resW != rw || s_resH != rh || s_resScaleLast != sc ||
            s_scalingFilterLast != (int)configScalingFiltering) {
            res_create_fbo(rw, rh);
            s_resScaleLast = sc;
            s_scalingFilterLast = (int)configScalingFiltering;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, s_resFBO); g_inResFBO = 1;
        s_vpScaleX = (float)rw / (float)s_winW;
        s_vpScaleY = (float)rh / (float)s_winH;
        glViewport(0, 0, rw, rh);
    } else {
        int rw = s_winW, rh = s_winH;
        if (rw < 1) rw = 1;
        if (rh < 1) rh = 1;
        if (!s_resFBO || s_resW != rw || s_resH != rh || s_resScaleLast != 100 ||
            s_scalingFilterLast != (int)configScalingFiltering) {
            res_create_fbo(rw, rh);
            s_resScaleLast = 100;
            s_scalingFilterLast = (int)configScalingFiltering;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, s_resFBO); g_inResFBO = 1;
        s_vpScaleX = 1.0f; s_vpScaleY = 1.0f;
        glViewport(0, 0, rw, rh);
    }
    glDisable(GL_SCISSOR_TEST);
    glDepthMask(GL_TRUE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_SCISSOR_TEST);
}
static void gfx_opengl_end_frame(void) {
    if (!s_directScreen && s_resFBO) res_blit();
}

static void gfx_opengl_finish_render(void) {
}

static void gfx_opengl_shutdown(void) {
}

struct GfxRenderingAPI gfx_opengl_api = {
    gfx_opengl_z_is_from_0_to_1,
    gfx_opengl_unload_shader,
    gfx_opengl_load_shader,
    gfx_opengl_create_and_load_new_shader,
    gfx_opengl_lookup_shader,
    gfx_opengl_shader_get_info,
    gfx_opengl_new_texture,
    gfx_opengl_select_texture,
    gfx_opengl_upload_texture,
    gfx_opengl_set_sampler_parameters,
    gfx_opengl_set_depth_test,
    gfx_opengl_set_depth_mask,
    gfx_opengl_set_zmode_decal,
    gfx_opengl_set_viewport,
    gfx_opengl_set_scissor,
    gfx_opengl_set_use_alpha,
    gfx_opengl_draw_triangles,
    gfx_opengl_init,
    gfx_opengl_on_resize,
    gfx_opengl_start_frame,
    gfx_opengl_end_frame,
    gfx_opengl_finish_render,
    gfx_opengl_shutdown,
    gfx_opengl_atlas_texture,
    gfx_opengl_upload_texture_sub
};

#endif // RAPI_GL
