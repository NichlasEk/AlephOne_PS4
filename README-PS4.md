# Aleph One PS4

Native PlayStation 4 (OpenOrbis) port of **Aleph One 1.12b1** — the open-source engine for Bungie's *Marathon*, *Marathon 2: Durandal*, and *Marathon Infinity* — verified at a locked **60 FPS** (`~1.4 ms` blit) on real PS4 hardware.

![Aleph One PS4 Hero Artwork](docs/screenshots/hero.jpg)

## Screenshots

![Aleph One PS4 Scenario Launcher](docs/screenshots/launcher.png)

![Classic Marathon running on PS4](docs/screenshots/marathon-title.png)

<p align="center">
  <img src="ps4/assets/icon0.png" alt="PS4 Home Screen Icon" width="220" />
  <img src="ps4/assets/pic1.png" alt="PS4 Home Screen Background" width="520" />
</p>

## Current Status

- **Build:** Compiles all 191 source files for `x86_64-pc-freebsd12-elf` (C++17, LLVM/Clang, OpenOrbis `libc++`, `-march=btver2 -O3 -DNDEBUG -fomit-frame-pointer`).
- **Video & Performance:** Direct Piglet-free `sceVideoOut` presentation (`ps4/ps4_video_sce.c`) bypassing `SDL_UpdateTexture` / `SDL_RenderCopy` with sub-frame flip coalescing (`sceVideoOutGetFlipStatus`), fast integer scalers (`640×360 → 1280×720` via `uint64_t` 2× pixel-doubling, `640×480 → 960×720` pillarboxed 3:2), native FreeBSD/PS4 `CLOCK_MONOTONIC` (`4`) + `sceKernelGetProcessTime()` timing, and `fps_target = 60` default.
- **Scenario Launcher:** Built-in DualShock 4 menu (`ps4/launcher.cpp`) when 2+ scenarios are installed under `/data/alephone/` or `/mnt/usb0/alephone/`.
- **Audio:** Static **OpenAL Soft 1.23.1** (`out/ps4/deps/openal-build/libopenal.a`) at native **48 kHz** stereo (matching PS4 `sceAudioOut` 1:1 with zero resampling overhead), plus a custom PS4 `SndfileDecoder` (`ps4/SndfileDecoder_ps4.cpp`) supporting **OGG Vorbis** (via PacBrew `libvorbisfile`) and **PCM/float WAV**.
- **Filesystem:** Lightweight POSIX-backed `boost::filesystem` shim (`ps4/include/boost/filesystem.hpp`) and offline `DISABLE_NETWORKING` stubs (`ps4/network_stubs.cpp`, `ps4/include/asio.hpp`).
- **Packaging:** Verified OpenOrbis PKGs with Title ID **`ALPH00001`**, Content ID **`IV0000-ALPH00001_00-ALEPHONEPS400001`**, official 512×512 `icon0.png`, 1920×1080 `pic1.png`, `param.sfo`, **zero `libScePigletv2VSH.so` import** (enforced by `package-ps4.py`), and full readback SHA-256 verification:
  - `dist/AlephOne-PS4-1.12b1-runtime.pkg` (24 MB, 141 files — loads scenarios from `/data/alephone/` or `/mnt/usb0/alephone/`)
  - `dist/AlephOne-PS4-1.12b1-marathon-local.pkg` (66 MB, 297 files — all-in-one Classic Marathon bundled in `/app0/data/`)
- **Runtime smoke test (`shadPS4`):** **Passes with exit code 0!** Zero Piglet imports, triple-buffered 1280×720 BGRA8888 `sceVideoOut` with `sceKernelWaitEqueue` vsync pacing (zero flip-queue errors), 48 kHz stereo `sceAudioOut` via OpenAL Soft 1.23.1, DualShock 4 detected (`joysticks count: 1`), and official Classic Marathon data loaded cleanly.
- **Marathon 2 & Marathon Infinity:** Official freeware data archives downloaded to `out/ps4/data/` (`Marathon2-20260930-Data.zip`, `MarathonInfinity-20260930-Data.zip`) and ready to copy to `/data/alephone/` or bundle with `--with-data`.
- **DualShock 4 controls:** Aleph One 1.12b1 provides built-in `SDL_GameController` bindings out of the box (Left Stick move/strafe, Right Stick aim/look, R2 fire, L2 secondary fire, L1/R1 prev/next weapon, Cross/Square/Triangle actions, D-pad, L3/R3).

## Layout

- `ps4/`
  - `config.h`, `confpaths.h` — OpenOrbis build configuration (`DISABLE_NETWORKING`, software rendering, `HAVE_OPENAL`, `HAVE_SDL`, `HAVE_SDL_TTF`, `HAVE_SDL_IMAGE`, `HAVE_ZLIB`, `HAVE_PNG`, `HAVE_SNDFILE`).
  - `openorbis.cmake` — CMake toolchain file for building PS4 static deps (OpenAL Soft).
  - `startup.cpp` — PS4 bootstrap, `/data/alephone/` directory creation, logging (`/data/alephone/alephone_ps4.log`), `stat()`-backed `__wrap_access`, and scenario data path discovery.
  - `ps4_video_sce.c` — Piglet-free triple-buffered 1280×720 BGRA8888 `sceVideoOut` presentation backend (`--wrap=SDL_CreateRenderer`, `SDL_RenderPresent`, `SDL_GetWindowSurface`, `SDL_UpdateWindowSurface`) + `PS4_PigletInit` stub.
  - `SndfileDecoder_ps4.cpp` — WAV & OGG Vorbis decoder replacing `libsndfile`.
  - `network_stubs.cpp` — Offline single-player stubs for `DISABLE_NETWORKING` + `__cxa_thread_atexit_impl`.
  - `include/boost/filesystem.hpp` — Minimal POSIX `boost::filesystem` shim.
  - `include/asio.hpp` — Minimal header stub for transitive `NetworkInterface.h` includes.
  - `include/sndfile.h` — Minimal `SF_INFO` / `SNDFILE` types.
  - `include/AL/` — OpenAL Soft headers.
  - `patches/003-openal-ps4.patch` — OpenOrbis TLS & pthread semaphore patch for OpenAL Soft 1.23.1.
  - `assets/icon0.png` — 512×512 PS4 home screen icon.
- `scripts/`
  - `build-openal-ps4.sh` — Downloads, patches, and builds static `libopenal.a` for PS4.
  - `compile-alephone-ps4.py` — Parallel OpenOrbis compiler driver for Aleph One.
  - `build-ps4.sh` — End-to-end build producing `out/ps4/alephone.elf` and `out/ps4/app/eboot.bin`.
  - `package-ps4.py` — Builds and SHA-256-verifies `dist/AlephOne-PS4-1.12b1-runtime.pkg` + `dist/manifest-runtime.json`.
  - `run-shadps4.sh` — Launches `out/ps4/app/eboot.bin` in `shadPS4`.

## Build & Package

```bash
bash scripts/build-ps4.sh
python3 scripts/package-ps4.py
```

To bundle a scenario directory into `/app0/data/` locally:

```bash
python3 scripts/package-ps4.py --with-data /path/to/Marathon
```

## Game Data Paths (Runtime Edition)

Place *Marathon*, *Marathon 2: Durandal*, or *Marathon Infinity* scenario files in any of:

| Storage | Path |
| --- | --- |
| Internal | `/data/alephone/Marathon/` (or `Marathon 2/`, `Marathon Infinity/`, `data/`, or directly in `/data/alephone/`) |
| USB | `/mnt/usb0/alephone/Marathon/` (or `Marathon 2/`, `Marathon Infinity/`, `data/`, or directly in `/mnt/usb0/alephone/`) |

Saves, preferences, screenshots, quick saves, and logs are stored under `/data/alephone/`.

## Local Verification

```bash
bash scripts/run-shadps4.sh
```
