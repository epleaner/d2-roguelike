"""Update only the running frozen launcher, never the selected game folder."""
from __future__ import annotations

from dataclasses import dataclass
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from standalone import releases

VERSION = 'v0.8.111'


def _digest(path: Path) -> str:
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def previous_selection() -> str:
    return os.environ.pop('ABYSS_RESTART_FOLDER', '')


def _cleanup(executable: Path) -> None:
    # The old one-file bootloader may still have its image mapped on Windows.
    digest = os.environ.pop('ABYSS_PREVIOUS_LAUNCHER', '')
    if len(digest) != 64 or any(c not in '0123456789abcdef' for c in digest):
        return
    backup = executable.with_suffix('.' + digest + '.previous')
    try:
        if _digest(backup) == digest:
            for _ in range(20):
                try:
                    backup.unlink()
                    return
                except PermissionError:
                    time.sleep(0.1)
    except OSError:
        pass  # A locked backup must not block Play or the next check.


def check() -> tuple[releases.Release, Update | None]:
    executable = Path(sys.executable)
    _cleanup(executable)
    digest = _digest(executable)
    mod, release = releases.available_updates(VERSION, digest)
    return mod, Update(release, executable, digest) if release else None


@dataclass(frozen=True)
class Update:
    release: releases.Release
    executable: Path
    digest: str

    def restart(self, folder: str) -> None:
        data = releases.download_launcher(self.release)
        target = self.executable
        backup = target.with_suffix('.' + self.digest + '.previous')
        with tempfile.TemporaryDirectory(dir=target.parent, prefix='.abyss-update-') as work:
            staged = Path(work) / target.name
            staged.write_bytes(data)
            if _digest(staged) != self.release.sha256:
                raise ValueError('The saved launcher failed verification.')
            if _digest(target) != self.digest or backup.exists():
                raise ValueError('The launcher changed or an update is in progress. Reopen the launcher.')
            # Windows permits renaming a running image, but not overwriting it.
            # rename (not replace) refuses an occupied destination on Windows.
            target.rename(backup)
            try:
                staged.rename(target)
                try:
                    subprocess.Popen([str(target)], env={**os.environ, 'PYINSTALLER_RESET_ENVIRONMENT': '1',
                                     'ABYSS_RESTART_FOLDER': folder, 'ABYSS_PREVIOUS_LAUNCHER': self.digest})
                except OSError:
                    target.rename(staged)
                    raise
            except OSError:
                backup.rename(target)
                raise
