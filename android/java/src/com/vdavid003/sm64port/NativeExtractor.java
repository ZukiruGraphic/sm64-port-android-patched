package com.vdavid003.sm64port;

/**
 * JNI contract for the baserom extractor (to be implemented in libmain.so).
 *
 * Native side:
 *   JNIEXPORT jint JNICALL
 *   Java_com_vdavid003_sm64port_NativeExtractor_extract(
 *       JNIEnv *env, jclass clazz, jstring romPath, jstring outDir,
 *       jstring region, jobject callback);
 *
 * - romPath: absolute path of the verified baserom copy
 *            (/storage/emulated/0/SuperMario64/baserom.z64).
 * - outDir:  app-private output dir (getFilesDir()/res). Native must write to
 *            a temp subdir and rename into place, or clean up on failure;
 *            Java only writes the processed marker after return 0.
 * - region:  "us" | "eu" | "jp" | "sh" (from SHA-1 match in Java).
 * - callback: may be called from the extractor thread; Java marshals to UI.
 *             Method: onProgress(int percent, String stage),
 *             signature (ILjava/lang/String;)V. percent -1 = indeterminate.
 * - Returns 0 on success, negative on error:
 *     -1 bad rom, -2 io error, -3 unsupported region, -4 out of space.
 *   Must NOT start SDL/game main; extraction only.
 *
 * Output layout under outDir (= SM64_GAMEDIR, mounted as fs root):
 *   gfx/<texture path>.png     every assets.json PNG for the region,
 *                              e.g. gfx/actors/amp/amp_body.rgba16.png
 *   gfx/textures/skybox_tiles/<skybox>.<0..63>.rgba16.png
 *                              ALL 64 expanded 32x32 tiles per skybox
 *                              (bbh bidw bitfs bits ccm cloud_floor
 *                              clouds ssl water wdw), identity mapping:
 *                              tile index = row*8+col. Do NOT replicate
 *                              skyconv's pixel-content deduplication --
 *                              the ROM-less compiled table is identity.
 *   gfx/textures/skybox_tiles/cake.<0..47>.rgba16.png (eu: cake_eu.<0..34>)
 *   sound/{bank_sets,sequences.bin,sound_data.ctl,sound_data.tbl}
 *         .{be,le}.{32,64}     assembled sound binaries (16 files)
 *   demos/<name>.bin           attract-demo inputs (bbh bitdw ccm hmc
 *                              jrb pss unused wf), loaded by
 *                              demo_data_load_external(); optional but
 *                              expected for a faithful attract mode.
 * Java additionally copies the custom touchcontrols PNGs from APK
 * assets into gfx/textures/touchcontrols/ (not ROM data).
 *
 * libmain.so is loaded by the gate before SDL starts (System.loadLibrary is
 * idempotent, SDLActivity.loadLibraries() later is a no-op for it). If static
 * constructors in libmain ever become unsafe to run early, move this class's
 * native into a separate libsm64extract.so and load that instead; the Java
 * signature stays identical.
 */
public final class NativeExtractor {
    public interface ProgressCallback {
        void onProgress(int percent, String stage);
    }

    private NativeExtractor() { }

    public static native int extract(String romPath, String outDir,
                                     String region, ProgressCallback callback);
}
