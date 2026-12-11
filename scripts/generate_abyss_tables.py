#!/usr/bin/env python3
"""Generate abyss-tables.json from a trusted Roguelike native source archive."""
import argparse
import io
import json
import os
from pathlib import Path
import subprocess
import tempfile
import zipfile


def generate(source: Path | io.BytesIO, version: str) -> bytes:
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        with zipfile.ZipFile(source) as archive:
            for header in ("RoguelikeProgression.h", "RoguelikeMonsterScaling.h",
                           "RoguelikeLoot.h", "MerchantQuality.h"):
                (root / header).write_bytes(archive.read("BH/" + header))
        executable = root / "abyss-tables.exe"
        compiler = os.environ.get("CXX", "c++")
        subprocess.run([compiler, "-std=c++17", "-Werror=switch", "-I", root,
                        Path(__file__).with_name("abyss_tables.cpp"), "-o", executable], check=True)
        tables = json.loads(subprocess.check_output([executable]))
    return (json.dumps({"version": version, **tables}, allow_nan=False, separators=(",", ":")) + "\n").encode()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--output", type=Path, default=Path("abyss-tables.json"))
    args = parser.parse_args()
    args.output.write_bytes(generate(args.source, args.version))
