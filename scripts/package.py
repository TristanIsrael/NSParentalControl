#!/usr/bin/env python3
"""
NS Parental Control - release package builder

Builds the install tree and the release ZIP from the compiled sysmodule and
overlay. The ZIP entry names always use "/" as separator, including when this
script runs on Windows: a release archive with backslashes is rejected by some
unzip tools and by the Home Assistant / Switch installers.

Usage:
    python3 scripts/package.py [options]

Options:
    --version VERSION       Override the APP_VERSION read from the Makefiles
    --exefs FILE            Path to the built exefs.nsp
    --overlay FILE          Path to the built parental_control.ovl
    --toolbox FILE          Path to sysmodule/toolbox.json
    --bridge-example FILE   Path to the bridge.json template
    --install-template FILE Path to scripts/INSTALL.txt.in
    --staging DIR           Directory of the install tree (default: dist)
    --output FILE           ZIP to create (default: dist/NSParentalControl-<version>-HA.zip)
    --help                  Show this help message and exit
"""

import argparse
import json
import re
import shutil
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TITLE_ID = "4200000000003103"
ZIP_PREFIX = "NSParentalControl"


def read_app_version(makefile):
    """Return APP_VERSION from a devkitPro Makefile."""
    text = makefile.read_text(encoding="utf-8")
    match = re.search(r"^\s*APP_VERSION\s*:=\s*(\S+)\s*$", text, re.MULTILINE)
    if match is None:
        raise SystemExit(f"Error: APP_VERSION not found in {makefile}")
    return match.group(1)


def require_file(path, description):
    """Fail with a clear message when a build artefact is missing."""
    if not path.is_file():
        raise SystemExit(f"Error: {description} not found: {path}")
    return path


def add_to_zip(archive, source, arcname):
    """Add a file with an explicit POSIX arcname."""
    arcname = arcname.replace("\\", "/")
    if arcname.startswith("/") or ".." in arcname.split("/"):
        raise SystemExit(f"Error: invalid ZIP entry: {arcname}")
    archive.write(source, arcname)


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Build the NS Parental Control release package.")
    parser.add_argument("--version", help="override the version from the Makefiles")
    parser.add_argument("--exefs", type=Path,
                        default=ROOT / "sysmodule" / "out.nosync" / "exefs.nsp")
    parser.add_argument("--overlay", type=Path,
                        default=ROOT / "overlay" / "parental_control.ovl")
    parser.add_argument("--toolbox", type=Path,
                        default=ROOT / "sysmodule" / "toolbox.json")
    parser.add_argument("--bridge-example", type=Path,
                        default=ROOT / "ha" / "bridge.json.example")
    parser.add_argument("--install-template", type=Path,
                        default=ROOT / "scripts" / "INSTALL.txt.in")
    parser.add_argument("--staging", type=Path, default=ROOT / "dist")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args(argv)

    sysmodule_version = read_app_version(ROOT / "sysmodule" / "Makefile")
    overlay_version = read_app_version(ROOT / "overlay" / "Makefile")
    if args.version:
        version = args.version
    elif sysmodule_version == overlay_version:
        version = sysmodule_version
    else:
        raise SystemExit(
            "Error: sysmodule and overlay APP_VERSION differ "
            f"({sysmodule_version} != {overlay_version})")

    require_file(args.exefs, "sysmodule binary (build sysmodule first)")
    require_file(args.overlay, "overlay binary (build overlay first)")
    require_file(args.toolbox, "toolbox.json")
    require_file(args.bridge_example, "bridge.json example")
    require_file(args.install_template, "INSTALL.txt template")

    toolbox_version = json.loads(args.toolbox.read_text(encoding="utf-8")).get("version")
    if toolbox_version != version:
        raise SystemExit(
            "Error: toolbox.json version differs from APP_VERSION "
            f"({toolbox_version} != {version})")

    staging = args.staging
    output = args.output or staging / f"{ZIP_PREFIX}-{version}-HA.zip"

    app_dir = staging / "atmosphere" / "contents" / TITLE_ID
    flags_dir = app_dir / "flags"
    config_dir = staging / "config" / "parental_control"
    overlays_dir = staging / "switch" / ".overlays"
    for directory in (app_dir, flags_dir, config_dir, overlays_dir):
        directory.mkdir(parents=True, exist_ok=True)

    staged_exefs = app_dir / "exefs.nsp"
    staged_toolbox = app_dir / "toolbox.json"
    staged_flag = flags_dir / "boot2.flag"
    staged_bridge = config_dir / "bridge.json.example"
    staged_overlay = overlays_dir / "parental_control.ovl"
    staged_install = staging / "INSTALL.txt"

    shutil.copyfile(args.exefs, staged_exefs)
    shutil.copyfile(args.toolbox, staged_toolbox)
    shutil.copyfile(args.bridge_example, staged_bridge)
    shutil.copyfile(args.overlay, staged_overlay)
    staged_flag.write_bytes(b"")

    install_text = args.install_template.read_text(encoding="utf-8").format(version=version)
    staged_install.write_text(install_text, encoding="utf-8", newline="\n")

    entries = [
        (staged_exefs, f"atmosphere/contents/{TITLE_ID}/exefs.nsp"),
        (staged_toolbox, f"atmosphere/contents/{TITLE_ID}/toolbox.json"),
        (staged_flag, f"atmosphere/contents/{TITLE_ID}/flags/boot2.flag"),
        (staged_bridge, "config/parental_control/bridge.json.example"),
        (staged_overlay, "switch/.overlays/parental_control.ovl"),
        (staged_install, "INSTALL.txt"),
    ]

    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for source, arcname in entries:
            add_to_zip(archive, source, arcname)

    # Verify the artefact that will be published, not only the inputs.
    with zipfile.ZipFile(output, "r") as archive:
        names = archive.namelist()
        bad = [name for name in names if "\\" in name]
        if bad:
            raise SystemExit("Error: ZIP contains backslash paths: " + ", ".join(bad))
        expected = {arcname for _, arcname in entries}
        missing = expected.difference(names)
        if missing:
            raise SystemExit("Error: ZIP is missing entries: " + ", ".join(sorted(missing)))

    print(f"Package: {output}")
    print(f"Version: {version}")
    for name in names:
        print(f"  {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
