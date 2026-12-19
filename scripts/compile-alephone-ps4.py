#!/usr/bin/env python3
"""Parallel OpenOrbis compiler driver for Aleph One PS4."""

import argparse
import concurrent.futures
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SDK = Path(os.environ.get("OO_PS4_TOOLCHAIN", "/opt/openorbis/OpenOrbis/PS4Toolchain"))
PACBREW = Path(os.environ.get("PACBREW_PS4", "/opt/pacbrew/ps4/openorbis/usr"))
OUT = ROOT / "out" / "ps4"
OBJ = OUT / "obj"
BOOST_INC = OUT / "deps" / "boost-inc"

EXCLUDE_EXACT = {
    "Source_Files/Misc/thread_priority_sdl_macosx.cpp",
    "Source_Files/Misc/thread_priority_sdl_win32.cpp",
    "Source_Files/Misc/thread_priority_sdl_dummy.cpp",
    "Source_Files/Misc/steamshim_child.cpp",
    "Source_Files/Network/StandaloneHub/standalone_hub_main.cpp",
    "Source_Files/Network/StandaloneHub/StandaloneHub.cpp",
    "Source_Files/Network/NetworkInterface.cpp",
    "Source_Files/Network/ConnectPool.cpp",
    "Source_Files/Network/Pinger.cpp",
    "Source_Files/Network/PortForward.cpp",
    "Source_Files/Network/HTTP.cpp",
    "Source_Files/Network/Update.cpp",
    "Source_Files/Network/SSLP_limited.cpp",
    "Source_Files/Network/StarGameProtocol.cpp",
    "Source_Files/Network/network.cpp",
    "Source_Files/Network/network_capabilities.cpp",
    "Source_Files/Network/network_dialogs.cpp",
    "Source_Files/Network/network_dialog_widgets_sdl.cpp",
    "Source_Files/Network/network_games.cpp",
    "Source_Files/Network/network_messages.cpp",
    "Source_Files/Network/network_star_hub.cpp",
    "Source_Files/Network/network_star_spoke.cpp",
    "Source_Files/Network/network_udp.cpp",
    "Source_Files/RenderMain/Rasterizer_Shader.cpp",
    "Source_Files/RenderMain/RenderRasterize_Shader.cpp",
    "Source_Files/Sound/SndfileDecoder.cpp",
    "Source_Files/Files/SDL_rwops_zzip.c",
    "Source_Files/CSeries/csalerts.mm",
    "Source_Files/CSeries/cspaths.mm",
}

EXCLUDE_PREFIXES = (
    "Source_Files/Network/Metaserver/",
    "Source_Files/TCPMess/",
)

INCLUDE_DIRS = [
    ROOT / "ps4",
    ROOT / "ps4" / "include",
    BOOST_INC,
    ROOT / "Source_Files",
    ROOT / "Source_Files" / "CSeries",
    ROOT / "Source_Files" / "Files",
    ROOT / "Source_Files" / "GameWorld",
    ROOT / "Source_Files" / "Input",
    ROOT / "Source_Files" / "Lua",
    ROOT / "Source_Files" / "Misc",
    ROOT / "Source_Files" / "ModelView",
    ROOT / "Source_Files" / "Network",
    ROOT / "Source_Files" / "Network" / "Metaserver",
    ROOT / "Source_Files" / "Network" / "StandaloneHub",
    ROOT / "Source_Files" / "RenderMain",
    ROOT / "Source_Files" / "RenderOther",
    ROOT / "Source_Files" / "Sound",
    ROOT / "Source_Files" / "TCPMess",
    ROOT / "Source_Files" / "Videos",
    ROOT / "Source_Files" / "XML",
    PACBREW / "include",
    PACBREW / "include" / "SDL2",
]

COMMON_FLAGS = [
    "--target=x86_64-pc-freebsd12-elf",
    f"--sysroot={SDK}",
    "-march=btver2",
    "-fPIC",
    "-O3",
    "-DNDEBUG",
    "-fomit-frame-pointer",
    "-DHAVE_CONFIG_H",
    "-D__PS4__",
    "-D__ORBIS__",
    "-D_BSD_SOURCE",
    "-D__BSD_VISIBLE=1",
    "-Wno-deprecated-declarations",
    "-Wno-unused-parameter",
    "-Wno-missing-field-initializers",
    "-Wno-register",
    "-Wno-narrowing",
]

INC_FLAGS = [f"-I{d}" for d in INCLUDE_DIRS] + [f"-isystem", str(SDK / "include")]


def collect_sources():
    sources = []
    for path in sorted((ROOT / "Source_Files").rglob("*")):
        if not path.is_file():
            continue
        if path.suffix not in (".c", ".cpp"):
            continue
        rel = path.relative_to(ROOT).as_posix()
        if rel in EXCLUDE_EXACT:
            continue
        if any(rel.startswith(p) for p in EXCLUDE_PREFIXES):
            continue
        sources.append(path)

    sources.extend([
        ROOT / "ps4" / "startup.cpp",
        ROOT / "ps4" / "launcher.cpp",
        ROOT / "ps4" / "SndfileDecoder_ps4.cpp",
        ROOT / "ps4" / "network_stubs.cpp",
        ROOT / "ps4" / "ps4_video_sce.c",
    ])
    return sources


def obj_path_for(src: Path) -> Path:
    rel = src.relative_to(ROOT).with_suffix(".o")
    return OBJ / rel


def needs_rebuild(src: Path, obj: Path) -> bool:
    if not obj.exists():
        return True
    return src.stat().st_mtime > obj.stat().st_mtime


def compile_one(src: Path, force: bool = False):
    obj = obj_path_for(src)
    if not force and not needs_rebuild(src, obj):
        return (src, 0, "")
    obj.parent.mkdir(parents=True, exist_ok=True)
    if src.suffix == ".c":
        cmd = [
            "clang",
            "-std=gnu11",
            *COMMON_FLAGS,
            *INC_FLAGS,
            "-c", str(src),
            "-o", str(obj),
        ]
    else:
        cmd = [
            "clang++",
            "-std=c++17",
            "-nostdinc++",
            "-isystem", str(SDK / "include" / "c++" / "v1"),
            "-D_LIBCPP_HAS_NO_LOCALE",
            *COMMON_FLAGS,
            *INC_FLAGS,
            "-c", str(src),
            "-o", str(obj),
        ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    return (src, res.returncode, res.stderr)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--jobs", type=int, default=os.cpu_count() or 4)
    parser.add_argument("--force", action="store_true")
    parser.add_argument("--max-errors", type=int, default=15)
    args = parser.parse_args()

    sources = collect_sources()
    print(f"==> Compiling {len(sources)} source files with {args.jobs} jobs...")

    failed = []
    done = 0
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as ex:
        futs = [ex.submit(compile_one, s, args.force) for s in sources]
        for fut in concurrent.futures.as_completed(futs):
            src, rc, err = fut.result()
            done += 1
            if rc != 0:
                failed.append((src.relative_to(ROOT).as_posix(), err))
                print(f"[{done}/{len(sources)}] FAIL {src.relative_to(ROOT)}", file=sys.stderr)
            elif done % 25 == 0 or done == len(sources):
                print(f"[{done}/{len(sources)}] ok")

    if failed:
        print(f"\n=== {len(failed)} file(s) failed ===", file=sys.stderr)
        for rel, err in failed[: args.max_errors]:
            print(f"\n--- {rel} ---", file=sys.stderr)
            lines = err.splitlines()
            print("\n".join(lines[:30]), file=sys.stderr)
        return 1

    print(f"==> All {len(sources)} source files compiled successfully!")
    return 0


if __name__ == "__main__":
    sys.exit(main())
