/* Runtime baserom extractor (US). See rom_extract.h.
 *
 * Texture conversion follows tools/n64graphics.c, skybox/cake combine,
 * split and tile expansion follow tools/skyconv.c (but tile positions are
 * identity-mapped, not skyconv-deduped; see sky_write_tiles), MIO0
 * decoding follows tools/libmio0.c (with bounds checking added: the ROM
 * is untrusted input), and the sound
 * BE32 -> LE64 transform follows tools/assemble_sound.py's output layout
 * (verified byte-identical against a normal EXTERNAL_DATA build).
 *
 * This TU defines STB_IMAGE_WRITE_IMPLEMENTATION. Nothing else in src/
 * defines it (gfx_pc.c defines STB_IMAGE_IMPLEMENTATION for stb_image.h,
 * a different header); if that ever changes, move the define to its own TU.
 */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

#include "rom_extract.h"

/* ---- generated table types (must precede extract_table_us.h) ---- */
typedef enum {
    RE_FMT_RGBA16, RE_FMT_IA16, RE_FMT_IA8, RE_FMT_IA4, RE_FMT_IA1
} re_fmt_t;
typedef struct {
    const char *path; int w, h; uint32_t size;
    int32_t mio0; /* ROM offset of MIO0 block, or -1 for raw ROM data */
    uint32_t pos; /* offset within decompressed block (or ROM if raw) */
    re_fmt_t fmt;
} re_tex_entry_t;
typedef struct {
    const char *name; uint32_t size; int32_t mio0; uint32_t pos; int is_cake;
} re_sky_entry_t;
typedef struct { uint32_t offset, size; } re_seq_entry_t;

#include "extract_table_us.h"

/* ================= small utilities ================= */

typedef struct { uint8_t *data; size_t len, cap; } buf_t;

static int buf_reserve(buf_t *b, size_t extra) {
    if (b->len + extra < b->len) return RE_ERR_IO;
    if (b->len + extra > b->cap) {
        size_t cap = b->cap ? b->cap : 4096;
        while (cap < b->len + extra) {
            if (cap > SIZE_MAX / 2) return RE_ERR_IO;
            cap *= 2;
        }
        uint8_t *p = realloc(b->data, cap);
        if (!p) return RE_ERR_IO;
        b->data = p; b->cap = cap;
    }
    return RE_OK;
}
static int buf_put(buf_t *b, const void *src, size_t n) {
    int rc = buf_reserve(b, n);
    if (rc) return rc;
    if (n) memcpy(b->data + b->len, src, n);
    b->len += n;
    return RE_OK;
}
static int buf_zeros(buf_t *b, size_t n) {
    int rc = buf_reserve(b, n);
    if (rc) return rc;
    memset(b->data + b->len, 0, n);
    b->len += n;
    return RE_OK;
}
static int buf_pad(buf_t *b, size_t align) {
    size_t rem = b->len % align;
    return rem ? buf_zeros(b, align - rem) : RE_OK;
}
static int buf_u16le(buf_t *b, uint16_t v) {
    uint8_t t[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    return buf_put(b, t, 2);
}
static int buf_u32le(buf_t *b, uint32_t v) {
    uint8_t t[4] = { (uint8_t)v, (uint8_t)(v >> 8),
                     (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    return buf_put(b, t, 4);
}
static int buf_u64le(buf_t *b, uint64_t v) {
    uint8_t t[8];
    for (int i = 0; i < 8; i++) t[i] = (uint8_t)(v >> (8 * i));
    return buf_put(b, t, 8);
}
static void buf_free(buf_t *b) { free(b->data); b->data = NULL; b->len = b->cap = 0; }

static uint32_t rd_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static uint16_t rd_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}
/* Bounds-checked BE32 read at byte offset off in a len-byte buffer. */
static int get_be32(const uint8_t *buf, size_t len, uint32_t off, uint32_t *out) {
    if ((size_t)off + 4 > len || (size_t)off + 4 < off) return RE_ERR_BAD_ROM;
    *out = rd_be32(buf + off);
    return RE_OK;
}
static int range_ok(size_t len, uint32_t off, uint32_t n) {
    return (size_t)off <= len && (size_t)n <= len - off;
}

static int io_err(void) { return errno == ENOSPC ? RE_ERR_SPACE : RE_ERR_IO; }

/* mkdir -p for a directory path. */
static int mkdir_p(const char *path) {
    char tmp[PATH_MAX];
    size_t n = strlen(path);
    if (n == 0 || n >= sizeof(tmp)) return RE_ERR_IO;
    memcpy(tmp, path, n + 1);
    for (size_t i = 1; i <= n; i++) {
        if (tmp[i] == '/' || tmp[i] == '\0') {
            char save = tmp[i];
            tmp[i] = '\0';
            if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return io_err();
            tmp[i] = save;
        }
    }
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) return RE_ERR_IO;
    return RE_OK;
}
static int mkdir_parent(const char *file_path) {
    char tmp[PATH_MAX];
    const char *slash = strrchr(file_path, '/');
    if (!slash) return RE_OK;
    size_t n = (size_t)(slash - file_path);
    if (n == 0) return RE_OK;
    if (n >= sizeof(tmp)) return RE_ERR_IO;
    memcpy(tmp, file_path, n);
    tmp[n] = '\0';
    return mkdir_p(tmp);
}
static int join_path(char *dst, size_t dst_size, const char *a, const char *b) {
    int n = snprintf(dst, dst_size, "%s/%s", a, b);
    return (n < 0 || (size_t)n >= dst_size) ? RE_ERR_IO : RE_OK;
}
static int write_file(const char *path, const uint8_t *data, size_t len) {
    int rc = mkdir_parent(path);
    if (rc) return rc;
    FILE *f = fopen(path, "wb");
    if (!f) return io_err();
    if (len && fwrite(data, 1, len, f) != len) { int e = io_err(); fclose(f); return e; }
    if (fclose(f) != 0) return io_err();
    return RE_OK;
}
static int remove_tree(const char *path, int depth) {
    if (depth > 32) return RE_ERR_IO;
    struct stat st;
    if (lstat(path, &st) != 0) return errno == ENOENT ? RE_OK : RE_ERR_IO;
    if (!S_ISDIR(st.st_mode)) return unlink(path) == 0 ? RE_OK : RE_ERR_IO;
    DIR *d = opendir(path);
    if (!d) return RE_ERR_IO;
    int rc = RE_OK;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char child[PATH_MAX];
        if (join_path(child, sizeof(child), path, e->d_name) != RE_OK ||
            remove_tree(child, depth + 1) != RE_OK)
            rc = RE_ERR_IO;
    }
    closedir(d);
    if (rmdir(path) != 0) rc = RE_ERR_IO;
    return rc;
}

/* ================= SHA-1 (FIPS 180-1) ================= */

typedef struct {
    uint32_t h[5];
    uint64_t total;
    uint8_t block[64];
    size_t used;
} sha1_ctx;

static uint32_t rol32(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }
static void sha1_block(sha1_ctx *c, const uint8_t *p) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = rd_be32(p + 4 * i);
    for (int i = 16; i < 80; i++)
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = c->h[0], b = c->h[1], cc = c->h[2], d = c->h[3], e = c->h[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f = (b & cc) | (~b & d);          k = 0x5a827999u; }
        else if (i < 40) { f = b ^ cc ^ d;                   k = 0x6ed9eba1u; }
        else if (i < 60) { f = (b & cc) | (b & d) | (cc & d); k = 0x8f1bbcdcu; }
        else             { f = b ^ cc ^ d;                   k = 0xca62c1d6u; }
        uint32_t tmp = rol32(a, 5) + f + e + k + w[i];
        e = d; d = cc; cc = rol32(b, 30); b = a; a = tmp;
    }
    c->h[0] += a; c->h[1] += b; c->h[2] += cc; c->h[3] += d; c->h[4] += e;
}
static void sha1_hex(const uint8_t *data, size_t len, char out[41]) {
    sha1_ctx c = { { 0x67452301u, 0xefcdab89u, 0x98badcfeu,
                     0x10325476u, 0xc3d2e1f0u }, 0, { 0 }, 0 };
    c.total = len;
    while (len >= 64) { sha1_block(&c, data); data += 64; len -= 64; }
    memcpy(c.block, data, len);
    c.used = len;
    c.block[c.used++] = 0x80;
    if (c.used > 56) {
        memset(c.block + c.used, 0, 64 - c.used);
        sha1_block(&c, c.block);
        c.used = 0;
    }
    memset(c.block + c.used, 0, 56 - c.used);
    uint64_t bits = c.total * 8;
    for (int i = 0; i < 8; i++) c.block[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    sha1_block(&c, c.block);
    for (int i = 0; i < 5; i++)
        snprintf(out + 8 * i, 9, "%08x", c.h[i]);
    out[40] = '\0';
}

/* ================= extractor context ================= */

typedef struct {
    const uint8_t *rom;
    size_t rom_len;
    const char *out; /* staging dir */
    re_progress_fn progress;
    void *progress_user;
    /* one-block MIO0 cache (table is grouped by block) */
    int32_t cache_off;
    uint8_t *cache;
    size_t cache_len;
} ctx_t;

static void report(ctx_t *ctx, int percent, const char *stage) {
    if (ctx->progress) ctx->progress(ctx->progress_user, percent, stage);
}

/* Bounds-checked MIO0 decode (tools/libmio0.c algorithm). */
static int mio0_decode_safe(const uint8_t *in, size_t avail,
                            uint8_t **out, size_t *out_len) {
    if (avail < 16 || memcmp(in, "MIO0", 4) != 0) return RE_ERR_BAD_ROM;
    uint32_t dest_size = rd_be32(in + 4);
    uint32_t comp_off = rd_be32(in + 8);
    uint32_t uncomp_off = rd_be32(in + 12);
    if (dest_size == 0 || dest_size > 32u * 1024 * 1024) return RE_ERR_BAD_ROM;
    if (comp_off >= avail || uncomp_off >= avail) return RE_ERR_BAD_ROM;
    uint8_t *dst = malloc(dest_size);
    if (!dst) return RE_ERR_IO;
    size_t written = 0, bit_idx = 0, comp_idx = 0, uncomp_idx = 0;
    while (written < dest_size) {
        size_t bit_byte = 16 + bit_idx / 8;
        if (bit_byte >= avail) { free(dst); return RE_ERR_BAD_ROM; }
        int bit = (in[bit_byte] >> (7 - (bit_idx % 8))) & 1;
        bit_idx++;
        if (bit) {
            if (uncomp_off + uncomp_idx >= avail) { free(dst); return RE_ERR_BAD_ROM; }
            dst[written++] = in[uncomp_off + uncomp_idx++];
        } else {
            size_t p = (size_t)comp_off + comp_idx;
            if (p + 2 > avail) { free(dst); return RE_ERR_BAD_ROM; }
            comp_idx += 2;
            size_t length = ((in[p] & 0xF0) >> 4) + 3;
            size_t idx = (((size_t)in[p] & 0x0F) << 8) + in[p + 1] + 1;
            if (idx > written || length > dest_size - written) {
                free(dst);
                return RE_ERR_BAD_ROM;
            }
            for (size_t i = 0; i < length; i++) {
                dst[written] = dst[written - idx];
                written++;
            }
        }
    }
    *out = dst;
    *out_len = dest_size;
    return RE_OK;
}

/* Resolve a table slice to a pointer (raw ROM or cached MIO0 block). */
static int get_slice(ctx_t *ctx, int32_t mio0, uint32_t pos, uint32_t size,
                     const uint8_t **ptr) {
    if (mio0 < 0) {
        if (!range_ok(ctx->rom_len, pos, size)) return RE_ERR_BAD_ROM;
        *ptr = ctx->rom + pos;
        return RE_OK;
    }
    if (ctx->cache_off != mio0) {
        free(ctx->cache);
        ctx->cache = NULL;
        ctx->cache_len = 0;
        ctx->cache_off = -2;
        if ((size_t)mio0 >= ctx->rom_len) return RE_ERR_BAD_ROM;
        int rc = mio0_decode_safe(ctx->rom + mio0, ctx->rom_len - mio0,
                                  &ctx->cache, &ctx->cache_len);
        if (rc) return rc;
        ctx->cache_off = mio0;
    }
    if (!range_ok(ctx->cache_len, pos, size)) return RE_ERR_BAD_ROM;
    *ptr = ctx->cache + pos;
    return RE_OK;
}

/* ================= textures ================= */

#define SCALE_5_8(v) (((v) * 0xFF) / 0x1F)
#define SCALE_4_8(v) ((v) * 0x11)
#define SCALE_3_8(v) ((v) * 0x24)

/* Raw N64 texture -> PNG pixels (tools/n64graphics.c raw2rgba/raw2ia).
 * RGBA16: 4 channels. IA formats: 2 channels (intensity, alpha). */
static int convert_texture(const re_tex_entry_t *t, const uint8_t *raw,
                           uint8_t **pixels, int *channels) {
    if (t->w <= 0 || t->h <= 0 || t->w > 4096 || t->h > 4096)
        return RE_ERR_BAD_ROM;
    size_t npix = (size_t)t->w * t->h;
    size_t need;
    switch (t->fmt) {
        case RE_FMT_RGBA16: case RE_FMT_IA16: need = npix * 2; break;
        case RE_FMT_IA8:  need = npix; break;
        case RE_FMT_IA4:  need = (npix + 1) / 2; break;
        case RE_FMT_IA1:  need = (npix + 7) / 8; break;
        default: return RE_ERR_BAD_ROM;
    }
    if (t->size < need) return RE_ERR_BAD_ROM;
    *channels = (t->fmt == RE_FMT_RGBA16) ? 4 : 2;
    uint8_t *px = malloc(npix * (size_t)*channels);
    if (!px) return RE_ERR_IO;
    for (size_t i = 0; i < npix; i++) {
        uint8_t *d = px + i * (size_t)*channels;
        switch (t->fmt) {
            case RE_FMT_RGBA16:
                d[0] = SCALE_5_8((raw[2 * i] & 0xF8) >> 3);
                d[1] = SCALE_5_8(((raw[2 * i] & 0x07) << 2) |
                                 ((raw[2 * i + 1] & 0xC0) >> 6));
                d[2] = SCALE_5_8((raw[2 * i + 1] & 0x3E) >> 1);
                d[3] = (raw[2 * i + 1] & 0x01) ? 0xFF : 0x00;
                break;
            case RE_FMT_IA16:
                d[0] = raw[2 * i];
                d[1] = raw[2 * i + 1];
                break;
            case RE_FMT_IA8:
                d[0] = SCALE_4_8((raw[i] & 0xF0) >> 4);
                d[1] = SCALE_4_8(raw[i] & 0x0F);
                break;
            case RE_FMT_IA4: {
                uint8_t bits = raw[i / 2];
                bits = (i % 2) ? (bits & 0xF) : (bits >> 4);
                d[0] = SCALE_3_8((bits >> 1) & 0x07);
                d[1] = (bits & 0x01) ? 0xFF : 0x00;
                break;
            }
            case RE_FMT_IA1: {
                uint8_t bits = (raw[i / 8] & (1 << (7 - (i % 8)))) ? 0xFF : 0x00;
                d[0] = bits;
                d[1] = bits;
                break;
            }
        }
    }
    *pixels = px;
    return RE_OK;
}

static int write_png(const char *path, int w, int h, int channels,
                     const uint8_t *pixels) {
    int rc = mkdir_parent(path);
    if (rc) return rc;
    errno = 0;
    if (!stbi_write_png(path, w, h, channels, pixels, 0))
        return errno == ENOSPC ? RE_ERR_SPACE : RE_ERR_IO;
    return RE_OK;
}

static int extract_textures(ctx_t *ctx) {
    char path[PATH_MAX], rel[PATH_MAX];
    for (int i = 0; i < RE_US_TEXTURE_COUNT; i++) {
        const re_tex_entry_t *t = &re_us_textures[i];
        const uint8_t *raw;
        int rc = get_slice(ctx, t->mio0, t->pos, t->size, &raw);
        if (rc) return rc;
        uint8_t *pixels = NULL;
        int channels = 0;
        rc = convert_texture(t, raw, &pixels, &channels);
        if (rc) return rc;
        if (join_path(rel, sizeof(rel), "gfx", t->path) == RE_OK)
            rc = join_path(path, sizeof(path), ctx->out, rel);
        else
            rc = RE_ERR_IO;
        if (rc == RE_OK) rc = write_png(path, t->w, t->h, channels, pixels);
        free(pixels);
        if (rc) return rc;
        if ((i & 63) == 0)
            report(ctx, 5 + (80 * i) / RE_US_TEXTURE_COUNT, "Extracting textures");
    }
    return RE_OK;
}

/* Like get_slice, but clamps size to the decompressed block length.
 * Needed for bitfs: its assets.json size (102720) exceeds the MIO0 block's
 * decompressed size (100672); extract_assets.py slices the decompressed
 * data, silently truncating, and skyconv works from the actual length. */
static int get_slice_clamped(ctx_t *ctx, int32_t mio0, uint32_t pos,
                             uint32_t size, const uint8_t **ptr,
                             uint32_t *actual_size) {
    int rc = get_slice(ctx, mio0, pos, 1, ptr);
    if (rc) return rc;
    size_t avail = (mio0 < 0 ? ctx->rom_len : ctx->cache_len) - pos;
    *actual_size = size < avail ? size : (uint32_t)avail;
    return RE_OK;
}

/* ---- skyboxes + cake (tools/skyconv.c combine + split) ---- */

typedef struct {
    int img_w, img_h;       /* combined image (248x248 sky, 316x228 cake) */
    int tile_w, tile_h;     /* unique part of a tile (31x31 / 79x19) */
    int full_w, full_h;     /* expanded tile (32x32 / 80x20) */
    int cols, rows;
    int wrap_x;
} sky_props_t;

static const sky_props_t SKY_PROPS = { 248, 248, 31, 31, 32, 32, 8, 8, 1 };
static const sky_props_t CAKE_PROPS = { 316, 228, 79, 19, 80, 20, 4, 12, 0 };

static void rgba16_to_rgba(const uint8_t *raw, uint8_t *dst, size_t npix) {
    for (size_t i = 0; i < npix; i++) {
        dst[4 * i + 0] = SCALE_5_8((raw[2 * i] & 0xF8) >> 3);
        dst[4 * i + 1] = SCALE_5_8(((raw[2 * i] & 0x07) << 2) |
                                   ((raw[2 * i + 1] & 0xC0) >> 6));
        dst[4 * i + 2] = SCALE_5_8((raw[2 * i + 1] & 0x3E) >> 1);
        dst[4 * i + 3] = (raw[2 * i + 1] & 0x01) ? 0xFF : 0x00;
    }
}

/* Build the combined image from the ROM slice.
 * Sky: deduped 32x32 tiles followed by an 8x10 BE32 pointer table.
 * Cake: 4x12 sequential 80x20 tiles. */
static int sky_combine(const re_sky_entry_t *s, const uint8_t *raw,
                       uint32_t raw_size,
                       const sky_props_t *p, uint8_t **img_out) {
    uint8_t *img = calloc((size_t)p->img_w * p->img_h, 4);
    if (!img) return RE_ERR_IO;
    if (s->is_cake) {
        size_t tile_bytes = (size_t)p->full_w * p->full_h * 2;
        if (raw_size < tile_bytes * (size_t)(p->cols * p->rows)) {
            free(img);
            return RE_ERR_BAD_ROM;
        }
        uint8_t *tile = malloc((size_t)p->full_w * p->full_h * 4);
        if (!tile) { free(img); return RE_ERR_IO; }
        for (int r = 0; r < p->rows; r++) {
            for (int c = 0; c < p->cols; c++) {
                rgba16_to_rgba(raw + (size_t)(r * p->cols + c) * tile_bytes,
                               tile, (size_t)p->full_w * p->full_h);
                for (int y = 0; y < p->tile_h; y++)
                    memcpy(img + ((size_t)(r * p->tile_h + y) * p->img_w +
                                  (size_t)c * p->tile_w) * 4,
                           tile + (size_t)y * p->full_w * 4,
                           (size_t)p->tile_w * 4);
            }
        }
        free(tile);
    } else {
        const size_t table_bytes = 8 * 10 * 4;
        const size_t tile_bytes = 32 * 32 * 2;
        if (raw_size < table_bytes ||
            (raw_size - table_bytes) % tile_bytes != 0) {
            free(img);
            return RE_ERR_BAD_ROM;
        }
        size_t num_tiles = (raw_size - table_bytes) / tile_bytes;
        if (num_tiles == 0 || num_tiles > 64) { free(img); return RE_ERR_BAD_ROM; }
        const uint8_t *table = raw + raw_size - table_bytes;
        uint32_t base = rd_be32(table);
        uint8_t *tile = malloc(32 * 32 * 4);
        if (!tile) { free(img); return RE_ERR_IO; }
        for (int r = 0; r < p->rows; r++) {
            for (int c = 0; c < p->cols; c++) {
                uint32_t v = rd_be32(table + (r * 10 + c) * 4);
                if (v < base || (v - base) % 0x800 != 0 ||
                    (v - base) / 0x800 >= num_tiles) {
                    free(tile); free(img);
                    return RE_ERR_BAD_ROM;
                }
                rgba16_to_rgba(raw + (size_t)((v - base) / 0x800) * tile_bytes,
                               tile, 32 * 32);
                for (int y = 0; y < p->tile_h; y++)
                    memcpy(img + ((size_t)(r * p->tile_h + y) * p->img_w +
                                  (size_t)c * p->tile_w) * 4,
                           tile + (size_t)y * 32 * 4, (size_t)p->tile_w * 4);
            }
        }
        free(tile);
    }
    *img_out = img;
    return RE_OK;
}

/* Split combined image into expanded tiles and write every tile PNG.
 * Split/expand mirror skyconv split_tile/expand_tiles exactly, but tile
 * positions are IDENTITY: file index = grid index (row-major), duplicates
 * included, no dedup. The integration build generates the compiled skybox
 * tables identity-mapped because skyconv's pixel-content dedup cannot be
 * reproduced ROM-less at build time, so the extractor must write all
 * cols*rows tiles (64 per skybox, 48 for cake) under
 * gfx/textures/skybox_tiles/<name>.<grid index>.rgba16.png. A tile whose
 * content duplicates an earlier grid tile is written again under its own
 * index; rendering is identical to the deduped set. */
static int sky_write_tiles(ctx_t *ctx, const re_sky_entry_t *s,
                           const sky_props_t *p, const uint8_t *img) {
    int n = p->cols * p->rows;
    size_t tile_px = (size_t)p->full_w * p->full_h;
    uint8_t *tiles = calloc((size_t)n, tile_px * 4);
    if (!tiles) return RE_ERR_IO;
#define TILE(i) (tiles + (size_t)(i) * tile_px * 4)
#define TPX(i, x, y) (TILE(i) + ((size_t)(y) * p->full_w + (x)) * 4)
    for (int r = 0; r < p->rows; r++)
        for (int c = 0; c < p->cols; c++)
            for (int y = 0; y < p->tile_h; y++)
                memcpy(TPX(r * p->cols + c, 0, y),
                       img + ((size_t)(r * p->tile_h + y) * p->img_w +
                              (size_t)c * p->tile_w) * 4,
                       (size_t)p->tile_w * 4);
    /* expand X: left edge of next tile -> right edge of this one */
    for (int r = 0; r < p->rows; r++) {
        for (int c = 0; c < p->cols; c++) {
            int i = r * p->cols + c;
            if (p->wrap_x || c < p->cols - 1) {
                int next = r * p->cols + (c + 1) % p->cols;
                for (int y = 0; y < p->full_h - 1; y++)
                    memcpy(TPX(i, p->full_w - 1, y), TPX(next, 0, y), 4);
            } else {
                for (int y = 0; y < p->full_h - 1; y++)
                    memcpy(TPX(i, p->full_w - 1, y), TPX(i, p->full_w - 2, y), 4);
            }
        }
    }
    /* expand Y: top edge of next row -> bottom edge of this one */
    for (int r = 0; r < p->rows; r++) {
        for (int c = 0; c < p->cols; c++) {
            int i = r * p->cols + c;
            if (r < p->rows - 1) {
                int next = (r + 1) * p->cols + c;
                memcpy(TPX(i, 0, p->full_h - 1), TPX(next, 0, 0),
                       (size_t)p->full_w * 4);
            } else {
                memcpy(TPX(i, 0, p->full_h - 1), TPX(i, 0, p->full_h - 2),
                       (size_t)p->full_w * 4);
            }
        }
    }
    int rc = RE_OK;
    for (int i = 0; i < n && rc == RE_OK; i++) {
        char rel[PATH_MAX], path[PATH_MAX];
        int m = snprintf(rel, sizeof(rel),
                         "gfx/textures/skybox_tiles/%s.%d.rgba16.png",
                         s->name, i); /* identity: index = grid position */
        if (m < 0 || (size_t)m >= sizeof(rel) ||
            join_path(path, sizeof(path), ctx->out, rel) != RE_OK)
            rc = RE_ERR_IO;
        else
            rc = write_png(path, p->full_w, p->full_h, 4, TILE(i));
    }
#undef TILE
#undef TPX
    free(tiles);
    return rc;
}

static int extract_skyboxes(ctx_t *ctx) {
    for (int i = 0; i < RE_US_SKYBOX_COUNT; i++) {
        const re_sky_entry_t *s = &re_us_skyboxes[i];
        const sky_props_t *p = s->is_cake ? &CAKE_PROPS : &SKY_PROPS;
        const uint8_t *raw;
        uint32_t raw_size = 0;
        int rc = get_slice_clamped(ctx, s->mio0, s->pos, s->size, &raw,
                                   &raw_size);
        if (rc) return rc;
        uint8_t *img = NULL;
        rc = sky_combine(s, raw, raw_size, p, &img);
        if (rc) return rc;
        char rel[PATH_MAX], path[PATH_MAX];
        int m = s->is_cake
            ? snprintf(rel, sizeof(rel), "gfx/levels/ending/cake.png")
            : snprintf(rel, sizeof(rel), "gfx/textures/skyboxes/%s.png", s->name);
        if (m < 0 || (size_t)m >= sizeof(rel) ||
            join_path(path, sizeof(path), ctx->out, rel) != RE_OK)
            rc = RE_ERR_IO;
        else
            rc = write_png(path, p->img_w, p->img_h, 4, img);
        if (rc == RE_OK) rc = sky_write_tiles(ctx, s, p, img);
        free(img);
        if (rc) return rc;
        report(ctx, 85 + (5 * (i + 1)) / RE_US_SKYBOX_COUNT,
               "Extracting skyboxes");
    }
    return RE_OK;
}

/* ================= sound (BE32 ROM -> LE64) ================= */

typedef struct { uint32_t off, len; } seq_ent_t;

static int parse_seqfile(const uint8_t *data, size_t len, uint16_t magic,
                         seq_ent_t **ents_out, int *count_out) {
    if (len < 4 || rd_be16(data) != magic) return RE_ERR_BAD_ROM;
    int count = rd_be16(data + 2);
    if (count <= 0 || count > 1024 || 4 + (size_t)count * 8 > len)
        return RE_ERR_BAD_ROM;
    seq_ent_t *ents = malloc((size_t)count * sizeof(*ents));
    if (!ents) return RE_ERR_IO;
    for (int i = 0; i < count; i++) {
        ents[i].off = rd_be32(data + 4 + i * 8);
        ents[i].len = rd_be32(data + 8 + i * 8);
        if (!range_ok(len, ents[i].off, ents[i].len)) {
            free(ents);
            return RE_ERR_BAD_ROM;
        }
    }
    *ents_out = ents;
    *count_out = count;
    return RE_OK;
}

static int seqfile_header(buf_t *out, uint16_t magic, const seq_ent_t *ents,
                          int count) {
    int rc;
    if ((rc = buf_u16le(out, magic)) || (rc = buf_u16le(out, (uint16_t)count)) ||
        (rc = buf_u32le(out, 0)))
        return rc;
    for (int i = 0; i < count; i++) {
        if ((rc = buf_u64le(out, ents[i].off)) ||
            (rc = buf_u32le(out, ents[i].len)) || (rc = buf_u32le(out, 0)))
            return rc;
    }
    return buf_pad(out, 16);
}

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return (x > y) - (x < y);
}
/* Sort + dedup in place, dropping zeros. Returns new count. */
static int unique_nonzero(uint32_t *v, int n) {
    qsort(v, (size_t)n, sizeof(*v), cmp_u32);
    int m = 0;
    for (int i = 0; i < n; i++)
        if (v[i] && (m == 0 || v[i] != v[m - 1])) v[m++] = v[i];
    return m;
}

typedef struct { uint32_t addr, tuning; } sound_ref_t;
typedef struct {
    uint8_t loaded, lo, hi, rel;
    uint32_t env;
    sound_ref_t sounds[3];
} inst_t;
typedef struct {
    uint8_t rel, pan, loaded, pad;
    sound_ref_t sound;
    uint32_t env;
} drum_t;
typedef struct {
    uint32_t tbl_off, size, loop_ptr, book_ptr;
    int32_t order, npred;
    uint32_t loop[4];
} sample_t;

/* old-address -> new-offset map + pointer fixups for one bank. */
typedef struct {
    uint32_t *map_old;
    size_t *map_new;
    int map_n, map_cap;
    size_t *fix_pos;
    uint32_t *fix_old;
    int fix_n, fix_cap;
} bank_emit_t;

static int map_add(bank_emit_t *e, uint32_t old, size_t new_off) {
    if (e->map_n == e->map_cap) {
        int cap = e->map_cap ? e->map_cap * 2 : 64;
        uint32_t *o = realloc(e->map_old, (size_t)cap * sizeof(*o));
        size_t *n = realloc(e->map_new, (size_t)cap * sizeof(*n));
        if (!o || !n) return RE_ERR_IO;
        e->map_old = o; e->map_new = n; e->map_cap = cap;
    }
    e->map_old[e->map_n] = old;
    e->map_new[e->map_n] = new_off;
    e->map_n++;
    return RE_OK;
}
static int map_find(bank_emit_t *e, uint32_t old, size_t *out) {
    for (int i = e->map_n - 1; i >= 0; i--)
        if (e->map_old[i] == old) { *out = e->map_new[i]; return RE_OK; }
    return RE_ERR_BAD_ROM;
}
static void patch_u64le(buf_t *b, size_t pos, uint64_t v) {
    for (int i = 0; i < 8; i++) b->data[pos + i] = (uint8_t)(v >> (8 * i));
}
static int emit_ptr(bank_emit_t *e, buf_t *out, uint32_t old) {
    if (old == 0) return buf_zeros(out, 8);
    if (e->fix_n == e->fix_cap) {
        int cap = e->fix_cap ? e->fix_cap * 2 : 64;
        size_t *p = realloc(e->fix_pos, (size_t)cap * sizeof(*p));
        uint32_t *o = realloc(e->fix_old, (size_t)cap * sizeof(*o));
        if (!p || !o) return RE_ERR_IO;
        e->fix_pos = p; e->fix_old = o; e->fix_cap = cap;
    }
    e->fix_pos[e->fix_n] = out->len;
    e->fix_old[e->fix_n] = old;
    e->fix_n++;
    return buf_zeros(out, 8);
}
static int emit_sound(bank_emit_t *e, buf_t *out, sound_ref_t s) {
    int rc = emit_ptr(e, out, s.addr);
    if (rc) return rc;
    if ((rc = buf_u32le(out, s.tuning))) return rc;
    return buf_u32le(out, 0);
}

/* Transform one BE32 ctl bank into LE64. Layout/order matches
 * assemble_sound.py: samples, envelope block (verbatim BE chunks, which
 * preserves unused envelopes), instruments, drums, drum table. */
static int transform_bank(const uint8_t *entry, size_t entry_len, buf_t *result) {
    int rc = RE_ERR_BAD_ROM;
    uint32_t *inst_list = NULL, *inst_addrs = NULL, *drum_addrs = NULL;
    uint32_t *sample_addrs = NULL, *env_addrs = NULL;
    inst_t *insts = NULL;
    drum_t *drums = NULL;
    sample_t *samples = NULL;
    size_t *drum_new = NULL;
    buf_t out = { 0 };
    bank_emit_t emit = { 0 };

    if (entry_len < 16) return RE_ERR_BAD_ROM;
    uint32_t num_inst = rd_be32(entry), num_drums = rd_be32(entry + 4);
    uint32_t shared = rd_be32(entry + 8), date = rd_be32(entry + 12);
    if (num_inst > 256 || num_drums > 256) return RE_ERR_BAD_ROM;
    const uint8_t *body = entry + 16;
    size_t blen = entry_len - 16;
    if (blen < 4) return RE_ERR_BAD_ROM;
    uint32_t drum_table_addr = rd_be32(body);

    inst_list = calloc(num_inst ? num_inst : 1, sizeof(uint32_t));
    drum_addrs = calloc(num_drums ? num_drums : 1, sizeof(uint32_t));
    if (!inst_list || !drum_addrs) { rc = RE_ERR_IO; goto done; }
    for (uint32_t i = 0; i < num_inst; i++) {
        if (get_be32(body, blen, 4 + 4 * i, &inst_list[i])) goto done;
    }
    if (num_drums) {
        if (!range_ok(blen, drum_table_addr, 4 * num_drums)) goto done;
        for (uint32_t i = 0; i < num_drums; i++)
            drum_addrs[i] = rd_be32(body + drum_table_addr + 4 * i);
    }

    inst_addrs = malloc((num_inst ? num_inst : 1) * sizeof(uint32_t));
    if (!inst_addrs) { rc = RE_ERR_IO; goto done; }
    memcpy(inst_addrs, inst_list, num_inst * sizeof(uint32_t));
    int n_inst_addrs = unique_nonzero(inst_addrs, (int)num_inst);
    insts = calloc(n_inst_addrs ? n_inst_addrs : 1, sizeof(inst_t));
    if (!insts) { rc = RE_ERR_IO; goto done; }
    for (int i = 0; i < n_inst_addrs; i++) {
        uint32_t a = inst_addrs[i];
        if (!range_ok(blen, a, 32)) goto done;
        insts[i].loaded = body[a];
        insts[i].lo = body[a + 1];
        insts[i].hi = body[a + 2];
        insts[i].rel = body[a + 3];
        insts[i].env = rd_be32(body + a + 4);
        for (int k = 0; k < 3; k++) {
            insts[i].sounds[k].addr = rd_be32(body + a + 8 + 8 * k);
            insts[i].sounds[k].tuning = rd_be32(body + a + 12 + 8 * k);
        }
    }
    drums = calloc(num_drums ? num_drums : 1, sizeof(drum_t));
    if (!drums) { rc = RE_ERR_IO; goto done; }
    for (uint32_t i = 0; i < num_drums; i++) {
        uint32_t a = drum_addrs[i];
        if (!range_ok(blen, a, 16)) goto done;
        drums[i].rel = body[a];
        drums[i].pan = body[a + 1];
        drums[i].loaded = body[a + 2];
        drums[i].pad = body[a + 3];
        drums[i].sound.addr = rd_be32(body + a + 4);
        drums[i].sound.tuning = rd_be32(body + a + 8);
        drums[i].env = rd_be32(body + a + 12);
    }

    /* sample + envelope address sets */
    int cap = n_inst_addrs * 3 + (int)num_drums + 1;
    sample_addrs = malloc((size_t)cap * sizeof(uint32_t));
    env_addrs = malloc((size_t)(n_inst_addrs + num_drums + 1) * sizeof(uint32_t));
    if (!sample_addrs || !env_addrs) { rc = RE_ERR_IO; goto done; }
    int n_s = 0, n_e = 0;
    for (int i = 0; i < n_inst_addrs; i++) {
        for (int k = 0; k < 3; k++) sample_addrs[n_s++] = insts[i].sounds[k].addr;
        env_addrs[n_e++] = insts[i].env;
    }
    for (uint32_t i = 0; i < num_drums; i++) {
        sample_addrs[n_s++] = drums[i].sound.addr;
        env_addrs[n_e++] = drums[i].env;
    }
    int n_samples = unique_nonzero(sample_addrs, n_s);
    int n_envs = unique_nonzero(env_addrs, n_e);

    samples = calloc(n_samples ? n_samples : 1, sizeof(sample_t));
    if (!samples) { rc = RE_ERR_IO; goto done; }
    for (int i = 0; i < n_samples; i++) {
        uint32_t a = sample_addrs[i];
        if (!range_ok(blen, a, 20)) goto done;
        if (rd_be32(body + a) != 0) goto done;
        samples[i].tbl_off = rd_be32(body + a + 4);
        samples[i].loop_ptr = rd_be32(body + a + 8);
        samples[i].book_ptr = rd_be32(body + a + 12);
        samples[i].size = rd_be32(body + a + 16);
        if (!range_ok(blen, samples[i].book_ptr, 8) ||
            !range_ok(blen, samples[i].loop_ptr, 16))
            goto done;
        samples[i].order = (int32_t)rd_be32(body + samples[i].book_ptr);
        samples[i].npred = (int32_t)rd_be32(body + samples[i].book_ptr + 4);
        if (samples[i].order < 0 || samples[i].order > 16 ||
            samples[i].npred < 0 || samples[i].npred > 16 ||
            !range_ok(blen, samples[i].book_ptr + 8,
                      16u * (uint32_t)samples[i].order *
                          (uint32_t)samples[i].npred))
            goto done;
        for (int k = 0; k < 4; k++)
            samples[i].loop[k] = rd_be32(body + samples[i].loop_ptr + 4 * k);
        if ((int32_t)samples[i].loop[2] != 0 &&
            !range_ok(blen, samples[i].loop_ptr + 16, 32))
            goto done;
    }
    /* validate envelopes terminate inside the bank */
    for (int i = 0; i < n_envs; i++) {
        uint32_t o = env_addrs[i];
        int terminated = 0;
        for (int steps = 0; steps < 100000 && range_ok(blen, o, 4); steps++) {
            uint16_t delay = rd_be16(body + o);
            o += 4;
            if (delay == 0 || delay >= 0xFFFD) { terminated = 1; break; }
        }
        if (!terminated) goto done;
    }

    /* ---- emit LE64 body ---- */
    rc = RE_ERR_IO;
    size_t drum_table_fix = 0;
    int have_drum_table = num_drums > 0;
    if (buf_zeros(&out, 8)) goto done; /* drum table ptr placeholder */
    size_t inst_list_pos = out.len;
    if (buf_zeros(&out, 8 * (size_t)num_inst) || buf_pad(&out, 16)) goto done;

    for (int i = 0; i < n_samples; i++) {
        sample_t *s = &samples[i];
        if (map_add(&emit, sample_addrs[i], out.len)) goto done;
        if (buf_u64le(&out, 0) || buf_u64le(&out, s->tbl_off)) goto done;
        size_t loop_fix = out.len;
        if (buf_zeros(&out, 8)) goto done;
        size_t book_fix = out.len;
        if (buf_zeros(&out, 8) || buf_u32le(&out, s->size) ||
            buf_pad(&out, 16))
            goto done;
        patch_u64le(&out, book_fix, out.len);
        if (buf_u32le(&out, (uint32_t)s->order) ||
            buf_u32le(&out, (uint32_t)s->npred))
            goto done;
        const uint8_t *book = body + s->book_ptr + 8;
        for (int32_t k = 0; k < 16 * s->order * s->npred; k += 2)
            if (buf_u16le(&out, rd_be16(book + k))) goto done;
        if (buf_pad(&out, 16)) goto done;
        patch_u64le(&out, loop_fix, out.len);
        for (int k = 0; k < 4; k++)
            if (buf_u32le(&out, s->loop[k])) goto done;
        if ((int32_t)s->loop[2] != 0) {
            const uint8_t *state = body + s->loop_ptr + 16;
            for (int k = 0; k < 32; k += 2)
                if (buf_u16le(&out, rd_be16(state + k))) goto done;
        }
        if (buf_pad(&out, 16)) goto done;
    }

    if (n_envs) {
        uint32_t block_end;
        if (n_inst_addrs) block_end = inst_addrs[0];
        else if (num_drums) {
            block_end = drum_addrs[0];
            for (uint32_t i = 1; i < num_drums; i++)
                if (drum_addrs[i] < block_end) block_end = drum_addrs[i];
        } else goto bad;
        for (int i = 0; i < n_envs; i++) {
            uint32_t a = env_addrs[i];
            uint32_t end = (i + 1 < n_envs) ? env_addrs[i + 1] : block_end;
            if (a >= end || end > blen) goto bad;
            if (map_add(&emit, a, out.len)) goto done;
            if (buf_put(&out, body + a, end - a) || buf_pad(&out, 16))
                goto done;
        }
    }

    for (int i = 0; i < n_inst_addrs; i++) {
        if (map_add(&emit, inst_addrs[i], out.len)) goto done;
        uint8_t hdr[4] = { insts[i].loaded, insts[i].lo, insts[i].hi, insts[i].rel };
        if (buf_put(&out, hdr, 4) || buf_u32le(&out, 0) ||
            emit_ptr(&emit, &out, insts[i].env))
            goto done;
        for (int k = 0; k < 3; k++)
            if (emit_sound(&emit, &out, insts[i].sounds[k])) goto done;
    }
    if (buf_pad(&out, 16)) goto done;

    drum_new = malloc((num_drums ? num_drums : 1) * sizeof(size_t));
    if (!drum_new) goto done;
    for (uint32_t i = 0; i < num_drums; i++) {
        if (map_add(&emit, drum_addrs[i], out.len)) goto done;
        drum_new[i] = out.len;
        uint8_t hdr[4] = { drums[i].rel, drums[i].pan, drums[i].loaded, drums[i].pad };
        if (buf_put(&out, hdr, 4) || buf_u32le(&out, 0) ||
            emit_sound(&emit, &out, drums[i].sound) ||
            emit_ptr(&emit, &out, drums[i].env))
            goto done;
    }
    if (num_drums) {
        if (buf_pad(&out, 16)) goto done;
        drum_table_fix = out.len;
        for (uint32_t i = 0; i < num_drums; i++)
            if (buf_u64le(&out, drum_new[i])) goto done;
        if (buf_pad(&out, 16)) goto done;
    }
    (void)have_drum_table;
    if (num_drums) patch_u64le(&out, 0, drum_table_fix);

    for (uint32_t i = 0; i < num_inst; i++) {
        if (!inst_list[i]) continue;
        size_t v;
        if (map_find(&emit, inst_list[i], &v)) goto bad;
        patch_u64le(&out, inst_list_pos + 8 * (size_t)i, v);
    }
    for (int i = 0; i < emit.fix_n; i++) {
        size_t v;
        if (map_find(&emit, emit.fix_old[i], &v)) goto bad;
        patch_u64le(&out, emit.fix_pos[i], v);
    }

    if (buf_u32le(result, num_inst) || buf_u32le(result, num_drums) ||
        buf_u32le(result, shared) || buf_u32le(result, date) ||
        buf_put(result, out.data, out.len))
        goto done;
    rc = RE_OK;
    goto done;
bad:
    rc = RE_ERR_BAD_ROM;
done:
    free(inst_list); free(inst_addrs); free(drum_addrs);
    free(sample_addrs); free(env_addrs);
    free(insts); free(drums); free(samples); free(drum_new);
    free(emit.map_old); free(emit.map_new);
    free(emit.fix_pos); free(emit.fix_old);
    buf_free(&out);
    return rc;
}

static int build_ctl(const uint8_t *ctl, size_t len, buf_t *result) {
    seq_ent_t *ents = NULL;
    int count = 0;
    int rc = parse_seqfile(ctl, len, 1, &ents, &count);
    if (rc) return rc;
    buf_t *banks = calloc((size_t)count, sizeof(buf_t));
    seq_ent_t *new_ents = malloc((size_t)count * sizeof(seq_ent_t));
    if (!banks || !new_ents) rc = RE_ERR_IO;
    size_t pos = (8 + 16 * (size_t)count + 15) & ~(size_t)15;
    for (int i = 0; rc == RE_OK && i < count; i++) {
        rc = transform_bank(ctl + ents[i].off, ents[i].len, &banks[i]);
        if (rc == RE_OK) {
            new_ents[i].off = (uint32_t)pos;
            new_ents[i].len = (uint32_t)banks[i].len;
            pos += banks[i].len;
        }
    }
    if (rc == RE_OK) rc = seqfile_header(result, 1, new_ents, count);
    for (int i = 0; rc == RE_OK && i < count; i++)
        rc = buf_put(result, banks[i].data, banks[i].len);
    if (rc == RE_OK) rc = buf_zeros(result, 1); /* assemble_sound extra pad */
    if (rc == RE_OK) rc = buf_pad(result, 64);
    if (banks) for (int i = 0; i < count; i++) buf_free(&banks[i]);
    free(banks); free(new_ents); free(ents);
    return rc;
}

static int build_tbl(const uint8_t *tbl, size_t len, buf_t *result) {
    seq_ent_t *ents = NULL;
    int count = 0;
    int rc = parse_seqfile(tbl, len, 2, &ents, &count);
    if (rc) return rc;
    uint32_t start_old = UINT32_MAX, end_old = 0;
    for (int i = 0; i < count; i++) {
        if (ents[i].off < start_old) start_old = ents[i].off;
        if (ents[i].off + ents[i].len > end_old) end_old = ents[i].off + ents[i].len;
    }
    size_t data_start = (8 + 16 * (size_t)count + 15) & ~(size_t)15;
    for (int i = 0; i < count; i++)
        ents[i].off = (uint32_t)(ents[i].off - start_old + data_start);
    rc = seqfile_header(result, 2, ents, count);
    if (rc == RE_OK) rc = buf_put(result, tbl + start_old, end_old - start_old);
    if (rc == RE_OK) rc = buf_zeros(result, 1);
    if (rc == RE_OK) rc = buf_pad(result, 64);
    free(ents);
    return rc;
}

static int build_sequences(ctx_t *ctx, buf_t *result) {
    /* Sequences are contiguous in the ROM, each padded to 16 bytes; the ROM
     * padding bytes are exactly assemble_sound's garbage padding for this
     * SHA-1-pinned ROM (verified byte-identical), so copy the padded span. */
    buf_t payload = { 0 };
    seq_ent_t ents[RE_US_SEQUENCE_COUNT];
    size_t pos = (8 + 16 * (size_t)RE_US_SEQUENCE_COUNT + 15) & ~(size_t)15;
    int rc = RE_OK;
    for (int i = 0; i < RE_US_SEQUENCE_COUNT; i++) {
        uint32_t padded = (re_us_sequences[i].size + 15u) & ~15u;
        if (!range_ok(ctx->rom_len, re_us_sequences[i].offset, padded)) {
            rc = RE_ERR_BAD_ROM;
            break;
        }
        ents[i].off = (uint32_t)pos;
        ents[i].len = padded;
        pos += padded;
        rc = buf_put(&payload, ctx->rom + re_us_sequences[i].offset, padded);
        if (rc) break;
    }
    if (rc == RE_OK) rc = seqfile_header(result, 3, ents, RE_US_SEQUENCE_COUNT);
    if (rc == RE_OK) rc = buf_put(result, payload.data, payload.len);
    if (rc == RE_OK) rc = buf_pad(result, 64);
    buf_free(&payload);
    return rc;
}

static int extract_sound(ctx_t *ctx) {
    static const char *names[4] = {
        "sound/bank_sets.le.64", "sound/sequences.bin.le.64",
        "sound/sound_data.ctl.le.64", "sound/sound_data.tbl.le.64"
    };
    if (!range_ok(ctx->rom_len, RE_US_CTL_OFFSET, RE_US_CTL_SIZE) ||
        !range_ok(ctx->rom_len, RE_US_TBL_OFFSET, RE_US_TBL_SIZE))
        return RE_ERR_BAD_ROM;
    buf_t outs[4] = { { 0 }, { 0 }, { 0 }, { 0 } };
    int rc = buf_put(&outs[0], re_us_bank_sets, RE_US_BANK_SETS_SIZE);
    if (rc == RE_OK) rc = build_sequences(ctx, &outs[1]);
    if (rc == RE_OK)
        rc = build_ctl(ctx->rom + RE_US_CTL_OFFSET, RE_US_CTL_SIZE, &outs[2]);
    if (rc == RE_OK)
        rc = build_tbl(ctx->rom + RE_US_TBL_OFFSET, RE_US_TBL_SIZE, &outs[3]);
    for (int i = 0; rc == RE_OK && i < 4; i++) {
        char path[PATH_MAX];
        rc = join_path(path, sizeof(path), ctx->out, names[i]);
        if (rc == RE_OK) rc = write_file(path, outs[i].data, outs[i].len);
        report(ctx, 90 + (9 * (i + 1)) / 4, "Extracting sound");
    }
    for (int i = 0; i < 4; i++) buf_free(&outs[i]);
    return rc;
}


/* Attract-demo inputs: plain ROM spans (assets.json us offsets/sizes).
 * demo_data_load_external() loads demos/<name>.bin from processed res. */
static int extract_demos(ctx_t *ctx) {
    static const struct { const char *name; uint32_t off, size; } demos[8] = {
        { "demos/bbh.bin",    5741664, 988  },
        { "demos/bitdw.bin",  5747100, 1412 },
        { "demos/ccm.bin",    5742652, 1320 },
        { "demos/hmc.bin",    5743972, 980  },
        { "demos/jrb.bin",    5744952, 620  },
        { "demos/pss.bin",    5746244, 748  },
        { "demos/unused.bin", 5746992, 108  },
        { "demos/wf.bin",     5745572, 672  },
    };
    for (int i = 0; i < 8; i++) {
        if (!range_ok(ctx->rom_len, demos[i].off, demos[i].size))
            return RE_ERR_BAD_ROM;
        char path[PATH_MAX];
        int rc = join_path(path, sizeof(path), ctx->out, demos[i].name);
        if (rc == RE_OK)
            rc = write_file(path, ctx->rom + demos[i].off, demos[i].size);
        if (rc != RE_OK) return rc;
    }
    report(ctx, 99, "Extracting demos");
    return RE_OK;
}

/* ================= top level ================= */

int rom_extract(const char *rom_path, const char *out_dir, const char *region,
                re_progress_fn progress, void *progress_user) {
    if (!region || strcmp(region, "us") != 0) return RE_ERR_REGION;
    if (!rom_path || !out_dir || !out_dir[0]) return RE_ERR_IO;

    /* normalize out_dir (strip trailing slashes) */
    char out[PATH_MAX], staging[PATH_MAX], old[PATH_MAX];
    size_t olen = strlen(out_dir);
    if (olen >= sizeof(out) - 32) return RE_ERR_IO;
    memcpy(out, out_dir, olen + 1);
    while (olen > 1 && out[olen - 1] == '/') out[--olen] = '\0';
    snprintf(staging, sizeof(staging), "%s.extract-tmp", out);
    snprintf(old, sizeof(old), "%s.extract-old", out);

    ctx_t ctx = { 0 };
    ctx.out = staging;
    ctx.progress = progress;
    ctx.progress_user = progress_user;
    ctx.cache_off = -2;
    report(&ctx, 0, "Verifying game file");

    /* load + verify ROM */
    FILE *f = fopen(rom_path, "rb");
    if (!f) return RE_ERR_BAD_ROM;
    int rc = RE_ERR_BAD_ROM;
    uint8_t *rom = NULL;
    if (fseek(f, 0, SEEK_END) != 0) goto rom_done;
    long fsize = ftell(f);
    if (fsize != (long)RE_US_ROM_SIZE) goto rom_done;
    if (fseek(f, 0, SEEK_SET) != 0) goto rom_done;
    rom = malloc(RE_US_ROM_SIZE);
    if (!rom) { rc = RE_ERR_IO; goto rom_done; }
    if (fread(rom, 1, RE_US_ROM_SIZE, f) != RE_US_ROM_SIZE) goto rom_done;
    {
        char hex[41];
        sha1_hex(rom, RE_US_ROM_SIZE, hex);
        if (strcmp(hex, RE_US_ROM_SHA1) != 0) goto rom_done;
    }
    rc = RE_OK;
rom_done:
    fclose(f);
    if (rc != RE_OK) { free(rom); return rc; }
    ctx.rom = rom;
    ctx.rom_len = RE_US_ROM_SIZE;

    rc = remove_tree(staging, 0);
    if (rc == RE_OK) rc = mkdir_p(staging);
    if (rc == RE_OK) rc = extract_textures(&ctx);
    if (rc == RE_OK) rc = extract_skyboxes(&ctx);
    if (rc == RE_OK) rc = extract_sound(&ctx);
    if (rc == RE_OK) rc = extract_demos(&ctx);
    free(ctx.cache);
    free(rom);
    if (rc != RE_OK) {
        remove_tree(staging, 0);
        return rc;
    }

    /* swap staging into place, preserving any previous output until the
     * new one is ready */
    report(&ctx, 99, "Finishing");
    rc = remove_tree(old, 0);
    if (rc == RE_OK && access(out, F_OK) == 0 && rename(out, old) != 0)
        rc = io_err();
    if (rc == RE_OK && rename(staging, out) != 0) {
        rc = io_err();
        if (access(old, F_OK) == 0) rename(old, out); /* restore */
    }
    if (rc == RE_OK) rc = remove_tree(old, 0);
    if (rc != RE_OK) remove_tree(staging, 0);
    if (rc == RE_OK) report(&ctx, 100, "Done");
    return rc;
}
