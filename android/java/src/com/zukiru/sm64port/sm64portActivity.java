package com.zukiru.sm64port;

import android.Manifest;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.Settings;
import android.system.ErrnoException;
import android.system.Os;
import android.util.Log;

import org.libsdl.app.SDLActivity;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.security.MessageDigest;
import java.util.HashMap;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/**
 * Gate in front of SDL main (prototype, 2026-12-28).
 *
 * State machine (evaluated in onCreate via shouldStartSDL, and again on every
 * onResume while gated, e.g. returning from the all-files-access settings):
 *
 * STRICT BOOT (2026-12-28): processed data stays in app-private storage,
 * but it can never boot the game by itself -- a valid baserom must be
 * present in /0/SuperMario64/ on EVERY launch (size + SHA-1 checked).
 *   permission OK + baserom valid + processed         -> start SDL, no popup
 *   permission OK + baserom missing/invalid           -> pick popup (refuse,
 *        even though processed private data exists)
 *   processed + permission missing                    -> grant popup only
 *        (deviation from "never show again": user data lives in
 *         /0/SuperMario64, running without access would lose saves/config)
 *   not processed + permission missing                -> grant popup [Grant][Exit]
 *        (baserom presence cannot be probed reliably without access, so the
 *         Run Game vs Pick decision is made after the grant returns)
 *   not processed + permission OK + baserom found     -> info popup [Run Game]
 *   not processed + permission OK + no baserom        -> info popup [Pick game file]
 *   pick/copy/SHA-1 -> processing popup -> marker -> start SDL, no more popups
 *
 * Fresh install = no marker (private dir wiped on uninstall, kept on update
 * with same package+signing cert). Permission pre-granted via App info simply
 * lands in the "permission OK" rows: no grant popup, processing info shown.
 */
public class sm64portActivity extends SDLActivity {
    private static final String TAG = "sm64gate";
    private static final int REQ_PICK_ROM = 1001;
    private static final int REQ_LEGACY_PERM = 1002;

    // Known baserom SHA-1s (from sm64.<region>.sha1 in the repo).
    private static final Map<String, String> KNOWN_SHA1 = new HashMap<>();
    static {
        KNOWN_SHA1.put("9bef1128717f958171a4afac3ed78ee2bb4e86ce", "us");
        KNOWN_SHA1.put("4ac5721683d0e0b6bbb561b58a71740845dceea9", "eu");
        KNOWN_SHA1.put("8a20a5c83d6ceb0f0506cfc9fa20d8f438cafe51", "jp");
        // "sh" sha1 file exists in repo but was not read during audit; add it
        // here only after verifying, do not guess.
    }
    // TODO(native): if the build is VERSION=us only, reject non-us regions
    // here with a clear message instead of letting extraction fail.

    private AlertDialog gateDialog;
    private ProgressDialog progressDialog;
    private boolean processing;

    // ---- paths -------------------------------------------------------------
    /** Public user dir: baserom, user/ (saves+config), shaders/. */
    private File publicDir() {
        return new File(Environment.getExternalStorageDirectory(), "SuperMario64");
    }
    private File baseromFile() { return new File(publicDir(), "baserom.z64"); }
    /** Processed data: app-private internal storage, survives updates. */
    private File processedDir() { return new File(getFilesDir(), "res"); }
    private File markerFile() { return new File(getFilesDir(), ".processed_v1"); }
    /** Legacy location written by the old targetSdk26 build. */
    private File legacyExternalFiles() { return getExternalFilesDir(null); }

    // Cached per-process baserom validation (size + SHA-1; 8MB is fast).
    private String baseromSha1Cache;
    private boolean baseromChecked;

    /** Strict boot check: valid US baserom present in SuperMario64/. */
    private boolean baseromValid() {
        if (baseromChecked) return baseromSha1Cache != null;
        baseromChecked = true;
        File rom = baseromFile();
        if (!rom.isFile() || rom.length() != 8L * 1024 * 1024) return false;
        try (InputStream in = new FileInputStream(rom)) {
            String sha1 = hashOnly(in);
            if ("us".equals(KNOWN_SHA1.get(sha1))) baseromSha1Cache = sha1;
        } catch (Exception e) {
            Log.w(TAG, "baserom validate", e);
        }
        return baseromSha1Cache != null;
    }

    private boolean isProcessed() {
        File out = processedDir();
        return markerFile().isFile() && out.isDirectory()
                && out.list() != null && out.list().length > 0;
    }

    // ---- permission ----------------------------------------------------------
    private boolean hasStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            return Environment.isExternalStorageManager();
        }
        return checkSelfPermission(Manifest.permission.WRITE_EXTERNAL_STORAGE)
                    == PackageManager.PERMISSION_GRANTED
            && checkSelfPermission(Manifest.permission.READ_EXTERNAL_STORAGE)
                    == PackageManager.PERMISSION_GRANTED;
    }

    private void requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= 30) {
            // MANAGE_EXTERNAL_STORAGE is not a runtime permission; it is
            // granted on this settings screen (RanggaCasper-style ports).
            try {
                Intent i = new Intent(
                        Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(i);
            } catch (Exception e) {
                startActivity(new Intent(
                        Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
            }
        } else {
            requestPermissions(new String[]{
                    Manifest.permission.WRITE_EXTERNAL_STORAGE,
                    Manifest.permission.READ_EXTERNAL_STORAGE}, REQ_LEGACY_PERM);
        }
    }

    // ---- SDL gate ------------------------------------------------------------
    @Override
    protected String getMainFunction() {
        return "main_func"; // as in the shipped dex (only override it had)
    }

    @Override
    protected boolean shouldStartSDL() {
        // Fast path: permission + valid baserom present (strict, every
        // launch) + processed -> no popup, run directly.
        if (hasStorageAccess() && baseromValid() && isProcessed()) {
            migrateLegacyData();
            installCustomAssets();
            prepareNativePaths();
                return true;
        }
        return false;
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        // v4.1.5: earliest possible. Fast path (shouldStartSDL) bypasses
        // startGame(), where the handler used to be installed, so Java
        // crashes on the normal launch path wrote nothing.
        installCrashLogHandler();
        writeBreadcrumb("activity-onCreate");
        super.onCreate(savedInstanceState);
    }

    private void writeBreadcrumb(String stage) {
        String line = "breadcrumb version=4.1.5 stage=" + stage
            + " device=" + Build.MANUFACTURER + " " + Build.MODEL
            + " android=" + Build.VERSION.RELEASE + " sdk=" + Build.VERSION.SDK_INT
            + " time=" + System.currentTimeMillis() + "\n";
        for (File dir : new File[]{publicDir(), getFilesDir()}) {
            try {
                if (!dir.isDirectory()) dir.mkdirs();
                try (FileOutputStream out = new FileOutputStream(new File(dir, "crash.log"), true)) {
                    out.write(line.getBytes("UTF-8"));
                    out.flush();
                    out.getFD().sync();
                }
            } catch (Exception ignored) { }
        }
        try { Os.setenv("SM64_CRASHLOG",
                new File(getFilesDir(), "crash.log").getAbsolutePath(), true); }
        catch (Exception ignored) { }
    }

    @Override
    protected void onGateClosed(Bundle savedInstanceState) {
        evaluateGate();
    }

    @Override
    protected void onResume() {
        super.onResume(); // gated: SDLActivity returns early while mSurface==null
        if (!isSDLCreated() && !processing) {
            evaluateGate(); // e.g. back from all-files settings / SAF picker
        }
    }

    private void evaluateGate() {
        if (isSDLCreated() || processing) return;
        dismissGate();
        if (!hasStorageAccess()) {
            showGrantPopup();
        } else if (!baseromValid()) {
            // Strict: processed private data alone cannot boot the game.
            showPickPopup();
        } else if (isProcessed()) {
            startGame();
        } else {
            showRunGamePopup();
        }
    }

    // ---- popups ---------------------------------------------------------------
    private void showGrantPopup() {
        gateDialog = new AlertDialog.Builder(this)
                .setTitle("Storage permission required")
                .setMessage("Super Mario 64 needs read and write access to "
                        + "storage (\"Allow access to manage all files\").\n\n"
                        + "Your game file, saves, config and shaders are kept in "
                        + "/storage/emulated/0/SuperMario64/ so they survive "
                        + "updates and uninstalls. The game cannot run without "
                        + "this permission.")
                .setCancelable(false)
                .setPositiveButton("Grant permission",
                        (d, w) -> requestStorageAccess())
                .setNegativeButton("Exit", (d, w) -> finish())
                .show();
    }

    private void showRunGamePopup() {
        // Baserom already in /0/SuperMario64 (e.g. fresh install, or data
        // cleared): button is Run Game, not Pick.
        gateDialog = new AlertDialog.Builder(this)
                .setTitle("Game file found")
                .setMessage("Found baserom.z64 in SuperMario64/.\n\n"
                        + "On first run the game data is processed once and "
                        + "stored inside the app; after that the game starts "
                        + "directly -- but the baserom must stay in "
                        + "SuperMario64/, it is checked on every launch. "
                        + "Saves, config and shaders stay in SuperMario64/.")
                .setCancelable(false)
                .setPositiveButton("Run Game",
                        (d, w) -> processBaserom(baseromFile()))
                .setNeutralButton("Choose another file", (d, w) -> pickRom())
                .setNegativeButton("Exit", (d, w) -> finish())
                .show();
    }

    private void showPickPopup() {
        gateDialog = new AlertDialog.Builder(this)
                .setTitle("Select your game file")
                .setMessage("A valid baserom must be in SuperMario64/ "
                        + "for the game to boot (checked on every launch; "
                        + "processed data inside the app cannot boot it "
                        + "alone).\n\nSelect your legally obtained Super "
                        + "Mario 64 ROM "
                        + "(.z64, or a .zip containing it; US version). It is "
                        + "copied to SuperMario64/baserom.z64, "
                        + "verified, and processed once; the processed data is "
                        + "stored inside the app so updates do not reprocess. "
                        + "Saves, config and shaders stay in SuperMario64/.")
                .setCancelable(false)
                .setPositiveButton("Pick game file", (d, w) -> pickRom())
                .setNegativeButton("Exit", (d, w) -> finish())
                .show();
    }

    private void showError(String msg, boolean offerPick) {
        AlertDialog.Builder b = new AlertDialog.Builder(this)
                .setTitle("Could not start")
                .setMessage(msg)
                .setCancelable(false)
                .setNegativeButton("Exit", (d, w) -> finish());
        if (offerPick) {
            b.setPositiveButton("Pick game file", (d, w) -> pickRom());
        } else {
            b.setPositiveButton("Retry", (d, w) -> evaluateGate());
        }
        gateDialog = b.show();
    }

    private void dismissGate() {
        if (gateDialog != null) { gateDialog.dismiss(); gateDialog = null; }
    }

    // ---- SAF pick ---------------------------------------------------------------
    private void pickRom() {
        Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        i.addCategory(Intent.CATEGORY_OPENABLE);
        i.setType("*/*"); // .z64 has no reliable MIME type
        i.putExtra(Intent.EXTRA_MIME_TYPES, new String[]{
                "application/octet-stream", "*/*"});
        startActivityForResult(i, REQ_PICK_ROM);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (requestCode != REQ_PICK_ROM) return;
        if (resultCode != RESULT_OK || data == null || data.getData() == null) {
            evaluateGate(); // user backed out: show the popup again
            return;
        }
        copyPickedRom(data.getData());
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] perms,
                                           int[] results) {
        super.onRequestPermissionsResult(requestCode, perms, results);
        // Only the legacy-storage request re-evaluates the gate.
        if (requestCode == REQ_LEGACY_PERM && !isSDLCreated()) evaluateGate();
    }

    // ---- copy + verify + process (background) -----------------------------------
    private void copyPickedRom(Uri uri) {
        processing = true;
        showProgress("Copying game file...");
        new Thread(() -> {
            try {
                publicDir().mkdirs();
                File tmp = new File(publicDir(), "baserom.z64.tmp");
                String sha1;
                try (OutputStream out = new FileOutputStream(tmp)) {
                    sha1 = copyPickedTo(uri, out);
                }
                String region = KNOWN_SHA1.get(sha1);
                if (region == null || !"us".equals(region)) {
                    tmp.delete();
                    final String msg = region == null
                        ? "That file is not a recognized Super Mario 64 "
                          + "ROM (SHA-1 " + sha1 + "). Pick the original "
                          + "US .z64 file (or a .zip containing it)."
                        : "That is the " + region.toUpperCase()
                          + " version. This build needs the US version "
                          + "(.z64, or a .zip containing it).";
                    runOnUiThread(() -> {
                        processing = false; hideProgress();
                        showError(msg, true);
                    });
                    return;
                }
                File dst = baseromFile();
                if (dst.exists()) dst.delete();
                if (!tmp.renameTo(dst)) throw new IOException("cannot move baserom");
                baseromChecked = false;
                baseromSha1Cache = null;
                runOnUiThread(() -> processBaserom(dst));
            } catch (Exception e) {
                Log.e(TAG, "copy picked rom", e);
                runOnUiThread(() -> {
                    processing = false; hideProgress();
                    showError("Failed to copy the game file: " + e.getMessage(), true);
                });
            }
        }, "rom-copy").start();
    }


    // Copy the picked file to out, hashing what lands there. Accepts a raw
    // .z64 or a .zip containing one (entry ending .z64 preferred, else an
    // entry of exactly ROM size). Returns SHA-1 of the extracted ROM.
    private String copyPickedTo(Uri uri, OutputStream out) throws Exception {
        InputStream raw = getContentResolver().openInputStream(uri);
        if (raw == null) throw new IOException("cannot open picked file");
        try (BufferedInputStream in = new BufferedInputStream(raw)) {
            in.mark(4);
            byte[] magic = new byte[4];
            int got = 0;
            while (got < 4) {
                int n = in.read(magic, got, 4 - got);
                if (n < 0) break;
                got += n;
            }
            in.reset();
            boolean isZip = got == 4 && magic[0] == 'P' && magic[1] == 'K'
                    && magic[2] == 3 && magic[3] == 4;
            if (!isZip) return copyAndHash(in, out);
        }
        // Zip: pass 1 chooses the entry, pass 2 extracts it.
        String chosen = null, sizeMatch = null;
        try (ZipInputStream zin = new ZipInputStream(
                getContentResolver().openInputStream(uri))) {
            ZipEntry e;
            byte[] buf = new byte[64 * 1024];
            while ((e = zin.getNextEntry()) != null) {
                if (e.isDirectory()) continue;
                long len = 0; int n;
                while ((n = zin.read(buf)) > 0) len += n;
                String name = e.getName();
                if (name.toLowerCase().endsWith(".z64")) { chosen = name; break; }
                if (len == 8L * 1024 * 1024 && sizeMatch == null) sizeMatch = name;
            }
        }
        if (chosen == null) chosen = sizeMatch;
        if (chosen == null)
            throw new IOException("no .z64 ROM found inside that .zip");
        try (ZipInputStream zin = new ZipInputStream(
                getContentResolver().openInputStream(uri))) {
            ZipEntry e;
            while ((e = zin.getNextEntry()) != null) {
                if (chosen.equals(e.getName()))
                    return copyAndHash(zin, out);
            }
        }
        throw new IOException("ROM entry vanished from .zip");
    }

    private void processBaserom(File rom) {
        processing = true;
        showProgress("Processing game data...");
        new Thread(() -> {
            try {
                String sha1;
                try (InputStream in = new FileInputStream(rom)) {
                    sha1 = hashOnly(in);
                }
                String region = KNOWN_SHA1.get(sha1);
                if (region == null || !"us".equals(region)) {
                    final String msg = region == null
                        ? "baserom.z64 is not a recognized Super Mario 64 "
                          + "ROM (SHA-1 " + sha1 + ")."
                        : "baserom.z64 is the " + region.toUpperCase()
                          + " version. This build needs the US version.";
                    runOnUiThread(() -> {
                        processing = false; hideProgress();
                        showError(msg, true);
                    });
                    return;
                }
                migrateLegacyData();
                processedDir().mkdirs();
                // Extractor lives in libmain.so; load SDL2 first for its deps.
                System.loadLibrary("SDL2");
                System.loadLibrary("main");
                int rc = NativeExtractor.extract(
                        rom.getAbsolutePath(),
                        processedDir().getAbsolutePath(),
                        region,
                        (percent, stage) -> runOnUiThread(() -> {
                            if (progressDialog != null) {
                                progressDialog.setMessage(stage);
                                if (percent >= 0) {
                                    progressDialog.setIndeterminate(false);
                                    progressDialog.setProgress(percent);
                                }
                            }
                        }));
                if (rc != 0) throw new IOException("extractor failed, code " + rc);
                writeMarker(sha1, region);
                runOnUiThread(() -> {
                    processing = false; hideProgress();
                    startGame();
                });
            } catch (Exception e) {
                Log.e(TAG, "process baserom", e);
                // No marker on failure: next launch retries from the popup.
                runOnUiThread(() -> {
                    processing = false; hideProgress();
                    showError("Processing failed: " + e.getMessage(), false);
                });
            }
        }, "rom-process").start();
    }

    private void writeMarker(String sha1, String region) throws IOException {
        File tmp = new File(getFilesDir(), ".processed_v1.tmp");
        try (FileOutputStream out = new FileOutputStream(tmp)) {
            out.write(("sha1=" + sha1 + "\nregion=" + region + "\n"
                    + "time=" + System.currentTimeMillis() + "\n").getBytes("UTF-8"));
            out.getFD().sync();
        }
        if (!tmp.renameTo(markerFile())) throw new IOException("marker rename");
    }

    // ---- migration: Android/data/.../files -> /0/SuperMario64 -------------------
    // Old layout (SDL_AndroidGetExternalStoragePath = getExternalFilesDir):
    //   files/user/    saves, btn_pos.txt (config lives in SuperMario64/sm64config.txt)
    //   files/shaders/ user shaders
    //   files/res/     old processed/base data (superseded by private res/)
    // Copy only what is missing at the destination, never overwrite newer
    // public data, and leave the legacy copy in place as a backup.
    private void migrateLegacyData() {
        File legacy = legacyExternalFiles();
        if (legacy == null || !legacy.isDirectory()) return;
        copyTreeIfMissing(new File(legacy, "user"),
                          new File(publicDir(), "user"));
        copyTreeIfMissing(new File(legacy, "shaders"),
                          new File(publicDir(), "shaders"));
    }

    private void copyTreeIfMissing(File src, File dst) {
        if (!src.isDirectory()) return;
        dst.mkdirs();
        File[] kids = src.listFiles();
        if (kids == null) return;
        for (File k : kids) {
            if (k.getName().equals("sm64config.txt")) continue; // config: SuperMario64/sm64config.txt only, never user/
            File d = new File(dst, k.getName());
            if (k.isDirectory()) {
                copyTreeIfMissing(k, d);
            } else if (!d.exists()) {
                try (InputStream in = new FileInputStream(k);
                     OutputStream out = new FileOutputStream(d)) {
                    copyAndHash(in, out);
                } catch (Exception e) {
                    Log.w(TAG, "migrate " + k, e);
                }
            }
        }
    }

    // ---- start -------------------------------------------------------------------
    private void prepareNativePaths() {
        // Env vars are read by native code via getenv() before fs_init.
        // Os.setenv must run before SDL loads libmain / starts SDLThread;
        // the gate guarantees that. Native changes required (see README):
        //   pc_main.c  gamedir   = getenv("SM64_GAMEDIR")  or old external res
        //   platform.c user path = getenv("SM64_USERPATH") or old external/user
        //   platform.c exe path  = getenv("SM64_EXEPATH")  or old external
        //              (shaders scan uses sys_exe_path()/shaders)
        //   hardcoded /sdcard/Android/data/.../btn_pos.txt (2 places)
        //              -> SM64_USERPATH/btn_pos.txt
        setenv("SM64_GAMEDIR", processedDir().getAbsolutePath());
        setenv("SM64_USERPATH", new File(publicDir(), "user").getAbsolutePath());
        setenv("SM64_EXEPATH", publicDir().getAbsolutePath());
        setenv("SM64_BASEROM", baseromFile().getAbsolutePath());
        new File(publicDir(), "user").mkdirs();
        new File(publicDir(), "shaders").mkdirs();
    }

    private void setenv(String k, String v) {
        try { Os.setenv(k, v, true); }
        catch (ErrnoException e) { Log.w(TAG, "setenv " + k, e); }
    }

    // Custom (non-ROM) textures shipped in the APK under assets/gfx/...:
    // verified the only base.zip entries not derived from the ROM
    // (touchcontrols). Native code loads them by name from the processed
    // res dir, so copy them in after extraction and on every start if
    // missing (e.g. processed by an older build). Overwrite is fine:
    // they are app assets, not user data.
    private static final String[] CUSTOM_ASSETS = {
        "gfx/textures/touchcontrols/touch_button.rgba16.png",
        "gfx/textures/touchcontrols/touch_button_dark.rgba16.png",
    };

    private void installCustomAssets() {
        for (String rel : CUSTOM_ASSETS) {
            File dst = new File(processedDir(), rel);
            if (dst.isFile() && dst.length() > 0) continue;
            try {
                dst.getParentFile().mkdirs();
                try (InputStream in = getAssets().open(rel);
                     OutputStream out = new FileOutputStream(dst)) {
                    copyAndHash(in, out);
                }
            } catch (Exception e) {
                Log.w(TAG, "custom asset " + rel, e);
            }
        }
    }


    // v4.1.1: write Java crashes to SuperMario64/crash.log so users on
    // devices we cannot test (e.g. PowerVR) can send us the log.
    private boolean crashHandlerInstalled;
    private void installCrashLogHandler() {
        if (crashHandlerInstalled) return;
        crashHandlerInstalled = true;
        final Thread.UncaughtExceptionHandler prev =
                Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((thread, err) -> {
            for (File dir : new File[]{publicDir(), getFilesDir()}) {
              try {
                if (!dir.isDirectory()) dir.mkdirs();
                File log = new File(dir, "crash.log");
                try (FileOutputStream out = new FileOutputStream(log, true)) {
                    String head = "\n=== Java crash " + new java.util.Date()
                        + " device=" + Build.MANUFACTURER + " " + Build.MODEL
                        + " android=" + Build.VERSION.RELEASE
                        + " sdk=" + Build.VERSION.SDK_INT
                        + " abi=" + java.util.Arrays.toString(Build.SUPPORTED_ABIS)
                        + " ===\n";
                    out.write(head.getBytes("UTF-8"));
                    java.io.PrintWriter pw = new java.io.PrintWriter(out);
                    err.printStackTrace(pw);
                    pw.flush();
                    out.flush();
                    out.getFD().sync();
                }
              } catch (Exception ignored) { }
            }
            if (prev != null) prev.uncaughtException(thread, err);
        });
    }

    private void startGame() {
        installCrashLogHandler();
        dismissGate();
        migrateLegacyData();
        installCustomAssets();
        prepareNativePaths();
        startSDL(); // patched SDLActivity: createSDL + resumeNativeThread
    }

    // ---- progress + hashing helpers ----------------------------------------------
    private void showProgress(String msg) {
        hideProgress();
        progressDialog = new ProgressDialog(this);
        progressDialog.setTitle("Super Mario 64");
        progressDialog.setMessage(msg);
        progressDialog.setCancelable(false);
        progressDialog.setMax(100);
        progressDialog.show();
    }

    private void hideProgress() {
        if (progressDialog != null) { progressDialog.dismiss(); progressDialog = null; }
    }

    private String copyAndHash(InputStream in, OutputStream out) throws Exception {
        MessageDigest md = MessageDigest.getInstance("SHA-1");
        byte[] buf = new byte[64 * 1024];
        int n;
        while ((n = in.read(buf)) > 0) {
            md.update(buf, 0, n);
            if (out != null) out.write(buf, 0, n);
        }
        if (out != null) out.flush();
        return hex(md.digest());
    }

    private String hashOnly(InputStream in) throws Exception {
        return copyAndHash(in, null);
    }

    private static String hex(byte[] b) {
        StringBuilder sb = new StringBuilder(b.length * 2);
        for (byte x : b) sb.append(String.format("%02x", x));
        return sb.toString();
    }

    @Override
    public void onBackPressed() {
        if (!isSDLCreated()) { finish(); return; } // gated: back = exit
        super.onBackPressed();
    }
}
