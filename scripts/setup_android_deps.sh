#!/usr/bin/env bash
# Build SDL2 and FreeType for Android (arm64-v8a) with the NDK, into build-android-deps/.
# Sources come from the projects' official release archives.
set -euo pipefail

SDL2_VERSION="${SDL2_VERSION:-2.32.10}"          # must match android/app/src/main/java/org/libsdl/app
FREETYPE_VERSION="${FREETYPE_VERSION:-2.13.3}"
ANDROID_ABI="arm64-v8a"
ANDROID_PLATFORM="${ANDROID_PLATFORM:-28}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NDK_VERSION="$(grep -E '^ewj3d\.ndkVersion=' "$ROOT/android/gradle.properties" | cut -d= -f2)"
: "${ANDROID_HOME:=$HOME/Library/Android/sdk}"
: "${ANDROID_NDK_HOME:=$ANDROID_HOME/ndk/$NDK_VERSION}"
PREFIX_ROOT="${ANDROID_PREFIX_ROOT:-$ROOT/build-android-deps}"
WORK_DIR="$PREFIX_ROOT/work"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 4)}"
CMAKE_BIN="${CMAKE_BIN:-$ANDROID_HOME/cmake/3.31.6/bin/cmake}"
[[ -x "$CMAKE_BIN" ]] || CMAKE_BIN="$(command -v cmake)"
TOOLCHAIN="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake"
[[ -f "$TOOLCHAIN" ]] || { echo "NDK toolchain not found: $TOOLCHAIN" >&2; exit 1; }

SDL2_PREFIX="$PREFIX_ROOT/SDL2-$SDL2_VERSION-android-arm64"
FREETYPE_PREFIX="$PREFIX_ROOT/freetype-$FREETYPE_VERSION-android-arm64"
mkdir -p "$WORK_DIR"; cd "$WORK_DIR"

fetch() { [[ -f "$2" ]] || curl -fsSL --retry 3 --retry-delay 5 -o "$2" "$1"; }
common=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" -DANDROID_ABI="$ANDROID_ABI"
        -DANDROID_PLATFORM="android-$ANDROID_PLATFORM" -DCMAKE_BUILD_TYPE=Release
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5)

if [[ ! -f "$SDL2_PREFIX/lib/libSDL2.so" ]]; then
  fetch "https://github.com/libsdl-org/SDL/releases/download/release-$SDL2_VERSION/SDL2-$SDL2_VERSION.tar.gz" "SDL2-$SDL2_VERSION.tar.gz"
  rm -rf "SDL2-$SDL2_VERSION" build-sdl2; tar -xzf "SDL2-$SDL2_VERSION.tar.gz"
  "$CMAKE_BIN" -S "SDL2-$SDL2_VERSION" -B build-sdl2 "${common[@]}" -DCMAKE_INSTALL_PREFIX="$SDL2_PREFIX" \
      -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF
  "$CMAKE_BIN" --build build-sdl2 --parallel "$JOBS"
  "$CMAKE_BIN" --install build-sdl2
fi

if [[ ! -f "$FREETYPE_PREFIX/lib/libfreetype.a" ]]; then
  fetch "https://download.savannah.gnu.org/releases/freetype/freetype-$FREETYPE_VERSION.tar.xz" "freetype-$FREETYPE_VERSION.tar.xz"
  rm -rf "freetype-$FREETYPE_VERSION" build-freetype; tar -xJf "freetype-$FREETYPE_VERSION.tar.xz"
  "$CMAKE_BIN" -S "freetype-$FREETYPE_VERSION" -B build-freetype "${common[@]}" -DCMAKE_INSTALL_PREFIX="$FREETYPE_PREFIX" \
      -DBUILD_SHARED_LIBS=OFF -DFT_DISABLE_ZLIB=TRUE -DFT_DISABLE_BZIP2=TRUE -DFT_DISABLE_PNG=TRUE \
      -DFT_DISABLE_HARFBUZZ=TRUE -DFT_DISABLE_BROTLI=TRUE
  "$CMAKE_BIN" --build build-freetype --parallel "$JOBS"
  "$CMAKE_BIN" --install build-freetype
fi

echo "SDL2 prefix:     $SDL2_PREFIX"
echo "FreeType prefix: $FREETYPE_PREFIX"
(cd "$WORK_DIR" && shasum -a 256 "SDL2-$SDL2_VERSION.tar.gz" "freetype-$FREETYPE_VERSION.tar.xz")
