#!/usr/bin/env python3
"""Build the Windows one-file launcher for The Abyss using task-local build tools."""
from __future__ import annotations

import argparse
import hashlib
import importlib.metadata
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


ROOT = Path(__file__).resolve().parents[1]
LAUNCHER_NAME = "The-Abyss"
STORMLIB_SHA256 = "88eac929abe2c16503778f3fd44aa567670e9025349925ded8153682e0eb0167"
ARTWORK_SHA256 = {
    "red-portal.ico": "db6e3b87f6e9404e02bb1708f9634d21c867d08a340cefd59d5a1ea6220dd25f",
}
SOURCE_FILES = (
    "scripts/build_roguelike_launcher.py", "scripts/mod_archive.py", "scripts/mod_data.py",
    "scripts/prepare_roguelike_artwork.py", "scripts/portal_art/main.go", "scripts/portal_art/main_test.go",
    "scripts/portal_art/go.mod", "scripts/portal_art/go.sum", "scripts/portal_art/LICENSE",
    "scripts/mod_strings.py", "standalone/install.py", "standalone/launcher.py",
    "standalone/launcher_update.py", "standalone/telemetry.py",
    "standalone/runtime.py", "standalone/licenses/Truststore.txt",
    "standalone/mod_data_plan.py", "standalone/map_recipes.py", "standalone/ds1_reconstruct.py",
    "standalone/title_art.py", "standalone/tome_art.py", "standalone/releases.py",
    "standalone/release_signature.py", "standalone/requirements.txt", "standalone/licenses/Signature.txt",
    "standalone/assets/abyss-title.dc6", "standalone/assets/launcher-background.png",
    "standalone/licenses/Python.txt", "standalone/licenses/PyInstaller.txt",
    "standalone/licenses/DS1-Studio.txt",
    "standalone/licenses/OpenSSL.txt", "standalone/licenses/zlib.txt",
    "standalone/licenses/StormLib.txt", "standalone/licenses/StormLib-components.txt",
    "standalone/licenses/BH-AGPL.txt", "standalone/licenses/BH-Apache.txt",
    "standalone/licenses/Native-components.txt", "standalone/licenses/Portal-art.txt",
)


def source_hashes() -> dict[str, str]:
    result = {}
    for name in SOURCE_FILES:
        with (ROOT / name).open("rb") as stream:
            result[name] = hashlib.file_digest(stream, "sha256").hexdigest()
    return result


def artwork_hashes(directory: Path) -> dict[str, str]:
    result = {}
    for name in ARTWORK_SHA256:
        with (directory / name).open("rb") as stream:
            result[name] = hashlib.file_digest(stream, "sha256").hexdigest()
    if result != ARTWORK_SHA256:
        raise ValueError("Launcher artwork does not match the approved portal image")
    return result


def build(stormlib: Path, artwork: Path, output: Path) -> dict:
    if os.name != "nt" or struct.calcsize("P") != 8 or sys.version_info[:3] != (3, 12, 10):
        raise RuntimeError("Build with the verified Windows x64 Python 3.12.10 environment")
    if importlib.metadata.version("pyinstaller") != "6.16.0":
        raise RuntimeError("Build with PyInstaller 6.16.0")
    for pin in (ROOT / "standalone/requirements.txt").read_text().splitlines():
        name, version = pin.split("==")
        if importlib.metadata.version(name) != version:
            raise RuntimeError("Build with " + pin)
    import tkinter
    if tkinter.Tcl().eval("info patchlevel") != "8.6.15":
        raise RuntimeError("Build with the verified Tcl/Tk 8.6.15 runtime")
    stormlib = Path(stormlib).resolve(strict=True)
    if not stormlib.is_file():
        raise ValueError("StormLib must be the verified 9.40 amd64 Release ANSI DLL")
    with stormlib.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != STORMLIB_SHA256:
            raise ValueError("StormLib must be the verified 9.40 amd64 Release ANSI DLL")
    licenses = ROOT / "standalone/licenses"
    assets = Path(artwork).resolve(strict=True)
    artwork_digest = artwork_hashes(assets)
    sources = source_hashes()
    output = Path(output).absolute()
    output.mkdir(parents=False, exist_ok=False)
    try:
        with tempfile.TemporaryDirectory(prefix=".build-", dir=output) as temporary:
            temporary = Path(temporary)
            env = os.environ.copy()
            env["PYINSTALLER_CONFIG_DIR"] = str(temporary / "config")
            # PyInstaller places the entry-point module at the bundle root.
            command = [sys.executable, "-m", "PyInstaller", "--onefile", "--windowed", "--noupx",
                       "--name", LAUNCHER_NAME, "--icon", str(assets / "red-portal.ico"),
                       "--paths", str(ROOT), "--paths", str(ROOT / "scripts"),
                       "--add-binary", str(stormlib) + ";.",
                       "--add-data", str(licenses) + ";licenses",
                       "--add-data", str(ROOT / "standalone/assets/launcher-background.png") + ";assets",
                       "--add-data", str(assets / "red-portal.ico") + ";assets",
                       "--add-data", str(ROOT / "standalone/assets/abyss-title.dc6") + ";assets",
                       "--workpath", str(temporary / "build"), "--distpath", str(output),
                       "--specpath", str(temporary), str(ROOT / "standalone/launcher.py")]
            subprocess.run(command, env=env, check=True)
        executable = output / f"{LAUNCHER_NAME}.exe"
        with executable.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        if source_hashes() != sources:
            raise RuntimeError("Launcher sources changed during the build")
        artwork_hashes(assets)
        receipt = {"schema_version": 2, "bytes": executable.stat().st_size, "sha256": digest,
                   "python": "3.12.10-x64", "tcl": "8.6.15", "pyinstaller": "6.16.0",
                   "stormlib_sha256": STORMLIB_SHA256, "sources": sources, "artwork": artwork_digest}
        (output / "launcher-receipt.json").write_text(
            json.dumps(receipt, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        return {"path": str(executable), **receipt}
    except BaseException:
        if output.exists() and not any(output.iterdir()):
            output.rmdir()
        raise


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--stormlib", required=True, type=Path, help="Verified StormLib.dll")
    parser.add_argument("--output", required=True, type=Path, help="New output directory")
    parser.add_argument("--artwork", required=True, type=Path, help="Private directory containing the approved ICO")
    args = parser.parse_args()
    print(json.dumps(build(args.stormlib, args.artwork, args.output), indent=2))


if __name__ == "__main__":
    main()
