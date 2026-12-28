#!/bin/bash
# Rebuild vendored SDL2 2.0.12 + hidapi (arm64) with 16KB page alignment.
# The original prebuilts were 4KB-aligned (LOAD align 0x1000) and fail to
# load on 16KB-page devices (Android 15+, e.g. Dimensity 7025 / Poco M7
# Pro 5G): instant force-close on start. Rebuilt 2026-12-29 in Termux
# with clang (target aarch64-linux-android24), -Wl,-z,max-page-size=16384.
# Usage: download SDL2-2.0.12.tar.gz from libsdl.org, extract, run this
# inside the source tree; outputs out/libSDL2.so + out/libhidapi.so.
# Two source tweaks needed with modern headers:
#   ALooper_pollAll -> ALooper_pollOnce (sensor/android)
#   cast ANativeWindow* in ANativeWindow_setBuffersGeometry (video/SDL_egl.c)
set -e
mkdir -p out obj
CFLAGS="-O2 -fPIC -DGL_GLEXT_PROTOTYPES -Iinclude -Wno-unused-parameter -Wno-sign-compare -Wno-deprecated-declarations"
export CFLAGS
clang++ -O2 -fPIC -std=c++11 -Iinclude -c src/hidapi/android/hid.cpp -o obj/hid.o
clang++ -shared -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
  -Wl,-soname,libhidapi.so -o out/libhidapi.so obj/hid.o -L/system/lib64 -llog
SRCS=$(ls src/*.c src/audio/*.c src/audio/android/*.c src/audio/dummy/*.c \
  src/audio/openslES/*.c src/atomic/SDL_atomic.c src/atomic/SDL_spinlock.c \
  src/core/android/*.c src/cpuinfo/*.c src/dynapi/*.c src/events/*.c \
  src/file/*.c src/haptic/*.c src/haptic/android/*.c src/joystick/*.c \
  src/joystick/android/*.c src/joystick/hidapi/*.c src/loadso/dlopen/*.c \
  src/power/*.c src/power/android/*.c src/filesystem/android/*.c \
  src/sensor/*.c src/sensor/android/*.c src/render/*.c src/render/*/*.c \
  src/stdlib/*.c src/thread/*.c src/thread/pthread/*.c src/timer/*.c \
  src/timer/unix/*.c src/video/*.c src/video/android/*.c \
  src/video/yuv2rgb/*.c src/test/*.c)
echo "$SRCS" | tr ' ' '\n' | xargs -P 4 -I{} sh -c \
  'o="obj/$(echo {} | tr / _).o"; [ -f "$o" ] || clang $CFLAGS -c "{}" -o "$o"'
clang -shared -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
  -Wl,-soname,libSDL2.so -o out/libSDL2.so obj/*.o \
  -Lout -L/system/lib64 -lhidapi -ldl -lGLESv1_CM -lGLESv2 -lOpenSLES \
  -llog -landroid -lstdc++ -lm
echo "built out/libSDL2.so out/libhidapi.so (verify LOAD align 0x4000)"
