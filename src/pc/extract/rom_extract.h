/* Runtime baserom extractor: ROM -> loose EXTERNAL_DATA resources.
 *
 * Produces, under out_dir:
 *   gfx/..png                  (textures, skyboxes, cake, skybox tiles;
 *                                tiles are identity-mapped: all 64 grid
 *                                tiles per skybox + cake 0..47 under
 *                                gfx/textures/skybox_tiles/, duplicates
 *                                included, index = grid position)
 *   sound/..le.64               (bank_sets, sequences.bin, sound_data.ctl,
 *                                sound_data.tbl; arm64 LE64 variants only)
 * which the VFS can mount as the game dir. Custom (non-ROM) textures such as
 * textures/touchcontrols/..png are NOT produced; ship those separately.
 *
 * US ROM only for now. The ROM is treated as untrusted input: size and SHA-1
 * are verified and every offset/pointer read from it is bounds-checked.
 *
 * Output is written to a staging sibling directory ("<out_dir>.extract-tmp")
 * and renamed into place only on success, so a failed extraction never leaves
 * a half-written out_dir (and never destroys a previous good one).
 */
#ifndef ROM_EXTRACT_H
#define ROM_EXTRACT_H

#ifdef __cplusplus
extern "C" {
#endif

/* percent: 0..100, or -1 for indeterminate. stage: short human label. */
typedef void (*re_progress_fn)(void *user, int percent, const char *stage);

/* Return values (match the Java NativeExtractor contract):
 *   0  success
 *  -1  bad ROM (missing/unreadable, wrong size, wrong SHA-1, corrupt data)
 *  -2  I/O error writing output
 *  -3  unsupported region (only "us" is implemented)
 *  -4  out of space
 */
#define RE_OK            0
#define RE_ERR_BAD_ROM  (-1)
#define RE_ERR_IO       (-2)
#define RE_ERR_REGION   (-3)
#define RE_ERR_SPACE    (-4)

int rom_extract(const char *rom_path, const char *out_dir, const char *region,
                re_progress_fn progress, void *progress_user);

#ifdef __cplusplus
}
#endif

#endif /* ROM_EXTRACT_H */
