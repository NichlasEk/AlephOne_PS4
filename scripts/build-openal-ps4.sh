#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
build_dir="$root/out/ps4/deps"
archive="$build_dir/openal-soft-1.23.1.tar.gz"
source_dir="$build_dir/openal-soft-1.23.1"
obj_dir="$build_dir/openal-build"

mkdir -p "$build_dir"

if [[ -f "$obj_dir/libopenal.a" ]]; then
  echo "==> libopenal.a already built at $obj_dir/libopenal.a"
  exit 0
fi

if [[ ! -f "$archive" ]]; then
  echo "==> Downloading openal-soft 1.23.1..."
  curl -fL --retry 2 https://codeload.github.com/kcat/openal-soft/tar.gz/refs/tags/1.23.1 -o "$archive.partial"
  mv "$archive.partial" "$archive"
fi

printf '%s  %s\n' dfddf3a1f61059853c625b7bb03de8433b455f2f79f89548cbcbd5edca3d4a4a "$archive" | sha256sum -c -

if [[ ! -d "$source_dir" ]]; then
  tar -xzf "$archive" -C "$build_dir"
fi

if ! patch -d "$source_dir" -p1 -R --dry-run < "$root/ps4/patches/003-openal-ps4.patch" >/dev/null 2>&1; then
  patch -d "$source_dir" -p1 --forward < "$root/ps4/patches/003-openal-ps4.patch"
fi

echo "==> Configuring openal-soft for PS4 OpenOrbis..."
cmake -S "$source_dir" -B "$obj_dir" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$root/ps4/openorbis.cmake" \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=TRUE \
  -DALSOFT_RTKIT=OFF \
  -DLIBTYPE=STATIC \
  -DALSOFT_UTILS=OFF \
  -DALSOFT_EXAMPLES=OFF \
  -DALSOFT_TESTS=OFF \
  -DALSOFT_INSTALL=OFF \
  -DALSOFT_EMBED_HRTF_DATA=OFF \
  -DALSOFT_BACKEND_PIPEWIRE=OFF \
  -DALSOFT_BACKEND_PULSEAUDIO=OFF \
  -DALSOFT_BACKEND_OSS=OFF \
  -DALSOFT_BACKEND_SNDIO=OFF \
  -DALSOFT_BACKEND_SOLARIS=OFF \
  -DALSOFT_BACKEND_JACK=OFF \
  -DALSOFT_BACKEND_SDL2=ON \
  -DALSOFT_BACKEND_WAVE=OFF \
  -DSDL2_INCLUDE_DIR=/opt/pacbrew/ps4/openorbis/usr/include/SDL2 \
  -DSDL2_LIBRARY=/opt/pacbrew/ps4/openorbis/usr/lib/libSDL2.a

echo "==> Building openal-soft..."
cmake --build "$obj_dir" -j"${BUILD_JOBS:-8}"
echo "==> Done: $obj_dir/libopenal.a"
