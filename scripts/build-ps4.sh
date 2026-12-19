#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/.." && pwd)
sdk=${OO_PS4_TOOLCHAIN:-/opt/openorbis/OpenOrbis/PS4Toolchain}
pacbrew=${PACBREW_PS4:-/opt/pacbrew/ps4/openorbis/usr}
export OO_PS4_TOOLCHAIN="$sdk"

if [[ ! -d "$sdk" ]]; then
  echo "Missing OpenOrbis PS4 Toolchain at: $sdk" >&2
  exit 1
fi
if [[ ! -d "$pacbrew" ]]; then
  echo "Missing PacBrew PS4 portlibs at: $pacbrew" >&2
  exit 1
fi

out="$root/out/ps4"
obj="$out/obj"
app="$out/app"
deps="$out/deps"
openal_lib="$deps/openal-build/libopenal.a"
mkdir -p "$obj" "$app/sce_module" "$deps"

if [[ ! -f "$openal_lib" ]]; then
  bash "$root/scripts/build-openal-ps4.sh"
fi

# Create an isolated Boost include dir containing only symlinks to /usr/include/boost/*
# (except filesystem/filesystem.hpp so our POSIX shim in ps4/include/boost/filesystem.hpp is used).
boost_inc="$deps/boost-inc"
if [[ ! -d "$boost_inc/boost" ]]; then
  mkdir -p "$boost_inc/boost"
  for entry in /usr/include/boost/*; do
    base=$(basename "$entry")
    if [[ "$base" == "filesystem.hpp" || "$base" == "filesystem" ]]; then
      continue
    fi
    ln -sfn "$entry" "$boost_inc/boost/$base"
  done
fi

jobs=${BUILD_JOBS:-$(nproc)}
python3 "$root/scripts/compile-alephone-ps4.py" --jobs "$jobs"

echo "==> Linking Aleph One PS4 ELF..."
mapfile -t objs < <(find "$obj" -name '*.o' | sort)

ld.lld -m elf_x86_64 -pie --script="$sdk/link.x" --eh-frame-hdr -z max-page-size=0x4000 \
  --wrap=SDL_CreateRenderer \
  --wrap=SDL_RenderPresent \
  --wrap=SDL_GetWindowSurface \
  --wrap=SDL_UpdateWindowSurface \
  --wrap=SDL_PollEvent \
  --wrap=SDL_PumpEvents \
  --wrap=SDL_EGL_LoadLibrary \
  --wrap=SDL_EGL_UnloadLibrary \
  --wrap=SDL_EGL_CreateSurface \
  --wrap=SDL_EGL_DeleteSurface \
  --wrap=SDL_EGL_DestroySurface \
  --wrap=SDL_EGL_DeleteContext \
  --wrap=SDL_EGL_ChooseConfig \
  --wrap=clock_gettime \
  --wrap=access \
  -L"$pacbrew/lib" -L"$sdk/lib" \
  "$sdk/lib/crt1.o" \
  "${objs[@]}" \
  "$openal_lib" \
  "$pacbrew/lib/libSDL2_image.a" "$pacbrew/lib/libSDL2_ttf.a" "$pacbrew/lib/libSDL2.a" \
  -lsamplerate \
  -lvorbisfile -lvorbis -logg \
  -lpng16 -ljpeg -lwebp -lwebpdemux -lwebpmux \
  -lfreetype -lbz2 -lz \
  -lc++ -lc++abi -lunwind -lc -lm \
  -lSceVideoOut -lSceAudioOut -lScePad -lSceUserService \
  -lSceSysmodule -lSceSystemService -lSceNet -lSceNetCtl \
  -lSceCommonDialog -lSceImeDialog -lSceMsgDialog -lSceSaveData \
  -lSceAudioIn -lSceRtc -lSceRandom \
  -lkernel \
  -o "$out/alephone.elf"

echo "==> Creating eboot.bin via create-fself..."
"$sdk/bin/linux/create-fself" \
  -in "$out/alephone.elf" \
  -out "$out/alephone.oelf" \
  --eboot "$app/eboot.bin" \
  --paid 0x3800000000000011

cp "$sdk/samples/graphics/sce_module/"{libc,libSceFios2}.prx "$app/sce_module/"

if [[ -d "$root/data" ]]; then
  rm -rf "$app/data"
  mkdir -p "$app/data"
  cp -r "$root/data/default_theme" "$app/data/" 2>/dev/null || true
  cp -r "$root/data/icons" "$app/data/" 2>/dev/null || true
  cp "$root/data/"*.mml "$app/data/" 2>/dev/null || true
  cp "$root/data/"*.txt "$app/data/" 2>/dev/null || true
fi

echo "==> Done! Output: $app/eboot.bin"
