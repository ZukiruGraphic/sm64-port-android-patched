#!/bin/sh
# Build the ROM-less Android APK: Java gate activity + SDL 2.0.12 Java
# sources, compiled with the phone (Termux) toolchain -- no Gradle.
#
# Usage: ARCH_APK=arm64-v8a PREFIX=$PREFIX tools/build_apk.sh <libmain.so> <out.apk>
# Env overrides: ANDROID_SDK (default ~/android-sdk), BUILD_TOOLS (34.0.0),
#                JAVAC, AAPT2, D8, ZIPALIGN, APKSIGNER, ZIP
#
# The APK contains: binary AndroidManifest.xml (targetSdk 34), resources,
# classes.dex (gate + SDL), lib/<abi>/{libmain,libSDL2,libhidapi,
# libc++_shared}.so and assets/gfx/textures/touchcontrols/*.png (custom,
# non-ROM). It must NEVER contain base.zip, a baserom, or extracted game
# assets; that is asserted before signing.
set -eu

LIBMAIN=${1:?usage: build_apk.sh <libmain.so> <out.apk>}
OUT=${2:?usage: build_apk.sh <libmain.so> <out.apk>}
ARCH_APK=${ARCH_APK:-arm64-v8a}
ANDROID_SDK=${ANDROID_SDK:-$HOME/android-sdk}
# d8 from build-tools 34 crashes (NPE) on JDK 21; default to the newest
# installed build-tools unless BUILD_TOOLS is set explicitly.
if [ -z "${BUILD_TOOLS:-}" ]; then
    BUILD_TOOLS=$(ls "$ANDROID_SDK/build-tools" 2>/dev/null | sort -V | tail -n 1)
    BUILD_TOOLS=${BUILD_TOOLS:-34.0.0}
fi
ANDROID_JAR=${ANDROID_JAR:-$ANDROID_SDK/platforms/android-34/android.jar}
BT=$ANDROID_SDK/build-tools/$BUILD_TOOLS
JAVAC=${JAVAC:-javac}
AAPT2=${AAPT2:-aapt2}
D8=${D8:-$BT/d8}
ZIPALIGN=${ZIPALIGN:-zipalign}
APKSIGNER=${APKSIGNER:-apksigner}
ZIP=${ZIP:-zip}
PREFIX=${PREFIX:-/data/data/com.termux/files/usr}

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

for f in "$LIBMAIN" "$ANDROID_JAR" android/java/AndroidManifest.xml \
         certificate.pem key.pk8 \
         "android/lib/$ARCH_APK/libSDL2.so" \
         "android/lib/$ARCH_APK/libhidapi.so" \
         "$PREFIX/lib/libc++_shared.so"; do
    [ -f "$f" ] || { echo "build_apk: missing $f" >&2; exit 1; }
done
# d8 may be a shell wrapper in build-tools; fall back to PATH.
[ -x "$D8" ] || D8=d8

WORK=$(mktemp -d "${TMPDIR:-/tmp}/sm64-apk.XXXXXX")
trap 'rm -rf "$WORK"' EXIT INT TERM
mkdir -p "$WORK/classes" "$WORK/dex" "$WORK/stage/lib/$ARCH_APK" "$WORK/stage/assets"

# 1. Resources + binary manifest (targetSdk 34, exported launcher).
"$AAPT2" compile --dir android/java/res -o "$WORK/res.zip"
"$AAPT2" link -o "$WORK/base.apk" -I "$ANDROID_JAR" \
    --manifest android/java/AndroidManifest.xml \
    -A android/java/assets \
    "$WORK/res.zip"

# 2. Java: SDL 2.0.12 vendored sources + gate activity + extractor JNI.
find android/java/src -name '*.java' > "$WORK/sources.txt"
"$JAVAC" -source 8 -target 8 -cp "$ANDROID_JAR" \
    -d "$WORK/classes" @"$WORK/sources.txt"

# 3. Dex (minSdk 24).
"$D8" --release --lib "$ANDROID_JAR" --min-api 24 \
    --output "$WORK/dex" $(find "$WORK/classes" -name '*.class')

# 4. Assemble: aapt2 output (manifest+resources+assets) + dex + libs.
cd "$WORK/stage"
python3 -c 'import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' \
    "$WORK/base.apk" .
cp "$WORK/dex/classes.dex" classes.dex
cp "$ROOT/$LIBMAIN" "lib/$ARCH_APK/libmain.so" 2>/dev/null || \
    cp "$LIBMAIN" "lib/$ARCH_APK/libmain.so"
cp "$ROOT/android/lib/$ARCH_APK/libSDL2.so" "lib/$ARCH_APK/"
cp "$ROOT/android/lib/$ARCH_APK/libhidapi.so" "lib/$ARCH_APK/"
cp "$PREFIX/lib/libc++_shared.so" "lib/$ARCH_APK/"

# Hard assert: no game assets in the APK, ever.
if find . -iname 'base.zip' -o -iname 'baserom*' -o -iname '*.z64' \
        -o -path './assets/gfx/actors/*' -o -path './assets/gfx/levels/*' \
        -o -path './assets/sound/*' | grep -q .; then
    echo "build_apk: REFUSING to package game assets:" >&2
    find . -iname 'base.zip' -o -iname 'baserom*' -o -iname '*.z64' >&2
    exit 1
fi
# Only the two custom touchcontrols PNGs may ride in assets/.
unexpected=$(find assets -type f \
    ! -path 'assets/gfx/textures/touchcontrols/touch_button.rgba16.png' \
    ! -path 'assets/gfx/textures/touchcontrols/touch_button_dark.rgba16.png')
if [ -n "$unexpected" ]; then
    echo "build_apk: unexpected assets in APK:" >&2
    echo "$unexpected" >&2
    exit 1
fi

# resources.arsc MUST be stored uncompressed: with targetSdk >= 30
# Android 11+ rejects the APK at parse time
# (INSTALL_PARSE_FAILED_RESOURCES_ARSC_COMPRESSED, shown as
# "There was a problem parsing the package").
"$ZIP" -q -0 "$WORK/unsigned.apk" resources.arsc
"$ZIP" -q -r "$WORK/unsigned.apk" . -x resources.arsc
cd "$ROOT"

# 5. Align, then sign with the same cert/key as shipped builds so the
#    APK installs as an update (private processed data is preserved).
"$ZIPALIGN" -f -P 16 4 "$WORK/unsigned.apk" "$WORK/aligned.apk" 2>/dev/null || "$ZIPALIGN" -f -p 4 "$WORK/unsigned.apk" "$WORK/aligned.apk"
mkdir -p "$(dirname "$OUT")"
cp "$WORK/aligned.apk" "$OUT"
"$APKSIGNER" sign --cert certificate.pem --key key.pk8 "$OUT"
echo "build_apk: wrote $OUT (arch=$ARCH_APK, no game assets)"
