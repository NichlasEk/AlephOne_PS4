#!/usr/bin/env python3
"""Build and verify an OpenOrbis PS4 PKG for Aleph One (Marathon engine).

By default builds a runtime-only PKG bundling Aleph One's default theme and
scripts in /app0/data. Scenario data (Marathon / Marathon 2 / Marathon Infinity)
is loaded at runtime from /data/alephone/ or /mnt/usb0/alephone/.
Pass --with-data <dir> to bundle a scenario into /app0/data/.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SDK = Path(os.environ.get("OO_PS4_TOOLCHAIN", "/opt/openorbis/OpenOrbis/PS4Toolchain"))
TITLE_ID = "ALPH00001"
CONTENT_ID = "IV0000-ALPH00001_00-ALEPHONEPS400001"
APP_VER = "1.12"
DISPLAY_VER = "1.12b1"
TOOL = SDK / "bin/linux/PkgTool.Core"

ALLOWED_IMPORTS = {
    "libkernel.so",
    "libSceVideoOut.so",
    "libSceAudioOut.so",
    "libSceAudioIn.so",
    "libScePad.so",
    "libSceUserService.so",
    "libSceSysmodule.so",
    "libSceSystemService.so",
    "libSceNet.so",
    "libSceNetCtl.so",
    "libSceCommonDialog.so",
    "libSceImeDialog.so",
    "libSceMsgDialog.so",
    "libSceSaveData.so",
    "libSceRtc.so",
    "libSceRandom.so",
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def run(env, *args, cwd=None):
    subprocess.run([str(a) for a in args], cwd=cwd, env=env, check=True)


def sfo_fields(path: Path):
    data = path.read_bytes()
    magic, version, keys_off, vals_off, count = struct.unpack_from("<5I", data)
    if magic != 0x46535000:
        raise RuntimeError("Invalid param.sfo magic")
    out = {}
    for i in range(count):
        key_off, fmt, length, maxlen, val_off = struct.unpack_from("<HHIII", data, 20 + 16 * i)
        label = data[keys_off + key_off :].split(b"\0", 1)[0].decode()
        out[label] = (fmt, data[vals_off + val_off : vals_off + val_off + length])
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, default=ROOT / "dist")
    parser.add_argument("--with-data", type=Path, default=None,
                        help="Optional scenario data directory to bundle into /app0/data")
    parser.add_argument("--suffix", type=str, default=None,
                        help="Optional filename suffix (defaults to -runtime or -local)")
    args = parser.parse_args()

    elf = ROOT / "out/ps4/alephone.elf"
    if not elf.is_file():
        raise SystemExit(f"Missing {elf}. Run `bash scripts/build-ps4.sh` first.")

    needed_out = subprocess.check_output(["readelf", "-d", str(elf)], text=True)
    deps = set(re.findall(r"\(NEEDED\).*?\[(.*?)\]", needed_out))
    unexpected = deps - ALLOWED_IMPORTS
    if unexpected:
        raise RuntimeError(f"Unexpected PS4 dynamic imports: {sorted(unexpected)}")

    dist = args.output_dir.resolve()
    dist.mkdir(parents=True, exist_ok=True)
    cache_dir = ROOT / "out/ps4/pkgtool-cache"
    cache_dir.mkdir(parents=True, exist_ok=True)
    env = dict(
        os.environ,
        OO_PS4_TOOLCHAIN=str(SDK),
        DOTNET_BUNDLE_EXTRACT_BASE_DIR=str(cache_dir),
    )

    stage = Path(tempfile.mkdtemp(prefix="pkg-stage-", dir=ROOT / "out/ps4"))
    try:
        for d in ("sce_sys/about", "sce_module", "licenses", "data"):
            (stage / d).mkdir(parents=True, exist_ok=True)

        run(
            env,
            SDK / "bin/linux/create-fself",
            f"-in={elf}",
            f"-out={stage / 'alephone.oelf'}",
            "--eboot",
            stage / "eboot.bin",
            "--paid",
            "0x3800000000000011",
        )

        for prx in ("libc.prx", "libSceFios2.prx"):
            shutil.copyfile(SDK / "samples/graphics/sce_module" / prx, stage / "sce_module" / prx)

        right_sprx = SDK / "samples/piglet/sce_sys/about/right.sprx"
        if right_sprx.is_file():
            shutil.copyfile(right_sprx, stage / "sce_sys/about/right.sprx")

        shutil.copyfile(ROOT / "ps4/assets/icon0.png", stage / "sce_sys/icon0.png")
        pic1 = ROOT / "ps4/assets/pic1.png"
        if pic1.is_file():
            shutil.copyfile(pic1, stage / "sce_sys/pic1.png")
        shutil.copyfile(ROOT / "COPYING", stage / "licenses/AlephOne-GPLv3.txt")

        # Copy default Aleph One theme/assets into /app0/data
        app_data = ROOT / "out/ps4/app/data"
        if app_data.is_dir():
            shutil.copytree(app_data, stage / "data", dirs_exist_ok=True)

        data_included = args.with_data is not None
        if args.with_data is not None:
            if not args.with_data.is_dir():
                raise SystemExit(f"Scenario data dir does not exist: {args.with_data}")
            shutil.copytree(args.with_data, stage / "data", dirs_exist_ok=True)

        sfo = stage / "sce_sys/param.sfo"
        run(env, TOOL, "sfo_new", sfo)
        entries = {
            "APP_TYPE": ("Integer", 4, "1"),
            "ATTRIBUTE": ("Integer", 4, "0"),
            "DOWNLOAD_DATA_SIZE": ("Integer", 4, "0"),
            "SYSTEM_VER": ("Integer", 4, "0"),
            "APP_VER": ("Utf8", 8, APP_VER),
            "VERSION": ("Utf8", 8, APP_VER),
            "CATEGORY": ("Utf8", 4, "gd"),
            "CONTENT_ID": ("Utf8", 48, CONTENT_ID),
            "TITLE_ID": ("Utf8", 12, TITLE_ID),
            "TITLE": ("Utf8", 128, "Aleph One"),
        }
        for key, (kind, size, val) in entries.items():
            run(env, TOOL, "sfo_setentry", sfo, key, "--type", kind, "--maxsize", size, "--value", val)

        dirs_to_pack = ["sce_sys", "sce_module", "licenses", "data"]
        files = ["eboot.bin"] + [
            str(p.relative_to(stage))
            for d in dirs_to_pack
            for p in sorted((stage / d).rglob("*"))
            if p.is_file()
        ]

        # Build pkg.gp4 via create-gp4 for the header, then populate <rootdir> and <files>
        # directly so filenames containing spaces (e.g. font licenses) are preserved intact.
        run(
            env,
            SDK / "bin/linux/create-gp4",
            "-out",
            "pkg.gp4",
            f"--content-id={CONTENT_ID}",
            "--files",
            "eboot.bin",
            cwd=stage,
        )

        tree = ET.parse(stage / "pkg.gp4")
        root_el = tree.getroot()
        rootdir = root_el.find("rootdir")
        rootdir.clear()
        files_el = root_el.find("files")
        files_el.clear()
        for name in files:
            node = rootdir
            for part in Path(name).parts[:-1]:
                child = next((c for c in node if c.get("targ_name") == part), None)
                if child is None:
                    child = ET.SubElement(node, "dir", targ_name=part)
                node = child
            ET.SubElement(files_el, "file", targ_path=name, orig_path=name)
        tree.write(stage / "pkg.gp4", encoding="utf-8", xml_declaration=True)

        run(env, TOOL, "pkg_build", "pkg.gp4", ".", cwd=stage)
        built_pkg = stage / f"{CONTENT_ID}.pkg"

        run(env, TOOL, "pkg_validate", built_pkg)
        extracted = stage / "extracted"
        run(env, TOOL, "pkg_extract", built_pkg, extracted)
        listing = subprocess.check_output([str(TOOL), "pkg_listentries", str(built_pkg)], env=env, text=True)
        entries_to_extract = [("param.sfo", "PARAM_SFO"), ("icon0.png", "ICON0_PNG")]
        if pic1.is_file():
            entries_to_extract.append(("pic1.png", "PIC1_PNG"))
        for fname, entry in entries_to_extract:
            line = next((l for l in listing.splitlines() if l.split()[-1:] == [entry]), None)
            if line is None:
                continue
            idx = line.split()[3]
            (extracted / "uroot/sce_sys").mkdir(parents=True, exist_ok=True)
            run(env, TOOL, "pkg_extractentry", built_pkg, idx, extracted / "uroot/sce_sys" / fname)

        for name in files:
            cand = extracted / "uroot" / name
            if name == "sce_sys/param.sfo":
                orig = sfo_fields(stage / name)
                actual = sfo_fields(cand)
                if any(actual.get(k) != v for k, v in orig.items()) or (
                    set(actual) - set(orig) - {"PUBTOOLINFO", "PUBTOOLVER"}
                ):
                    raise RuntimeError("Packaged param.sfo fields mismatch")
                continue
            if not cand.is_file() or sha256_file(cand) != sha256_file(stage / name):
                raise RuntimeError(f"Extracted payload mismatch: {name}")

        if args.suffix is not None:
            suffix = args.suffix
        else:
            suffix = "-local" if data_included else "-runtime"
        final_pkg = dist / f"AlephOne-PS4-{DISPLAY_VER}{suffix}.pkg"
        shutil.copyfile(built_pkg, final_pkg)

        manifest = {
            "title_id": TITLE_ID,
            "content_id": CONTENT_ID,
            "app_ver": APP_VER,
            "display_version": DISPLAY_VER,
            "data_included": data_included,
            "payload_readback_verified": True,
            "imports": sorted(deps),
            "elf_sha256": sha256_file(elf),
            "pkg_sha256": sha256_file(final_pkg),
            "pkg_bytes": final_pkg.stat().st_size,
            "file_count": len(files),
        }
        (dist / f"manifest{suffix}.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"Verified PS4 PKG: {final_pkg} ({final_pkg.stat().st_size} bytes, {len(files)} files)")
    finally:
        shutil.rmtree(stage, ignore_errors=True)


if __name__ == "__main__":
    main()
