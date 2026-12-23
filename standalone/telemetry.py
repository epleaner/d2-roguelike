"""Optional gameplay decisions. Only the launcher sends JSON, after game exit."""
from __future__ import annotations

from contextlib import ExitStack, contextmanager
import hashlib
import http.client
import json
import os
from pathlib import Path
import re
import secrets
import stat
import struct
import threading
import time

HOST = 'telemetry.abyss.elipleaner.com'
ENV = 'ABYSS_DECISIONS'
RECORD = struct.Struct('<15I')
TYPES = ('start', 'resume', 'offer', 'restore', 'reroll', 'choose', 'decline',
         'clear', 'death', 'exit', 'boss', 'buy', 'tome', 'ready')
# Preview builds reserved plain .bin names. Never decode them for upload,
# even if an older launcher is still installed or cleanup was interrupted.
_STEM = r'(v[0-9]{1,9}(?:\.[0-9]{1,9}){0,2})-([0-9a-f]{32})'
NAME = re.compile(_STEM + r'\.1\.bin')
_PREVIEW = re.compile(_STEM + r'\.bin')
BATCH = 32
MAX_FILES = 8
MAX_BYTES = 4096 * RECORD.size
TTL = 7 * 86400


def _regular(path):
    info = path.lstat()
    return (stat.S_ISREG(info.st_mode) and info.st_nlink == 1 and
            not getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def decode(path):
    """Allowlist all fields; never send file contents or game strings verbatim."""
    match = NAME.fullmatch(path.name)
    if not match or not _regular(path) or path.stat().st_size > MAX_BYTES:
        return []
    version, nonce = match.groups()
    with path.open('rb') as stream:
        data = stream.read(MAX_BYTES)
    events = []
    for row in RECORD.iter_unpack(data[:len(data) // RECORD.size * RECORD.size]):
        segment, seq, cls, kind, detail, depth, pos, area, zone, reward, quality, monster, *mods = row
        if not (1 <= segment <= 4096 and 1 <= seq <= 4096 and cls <= 6 and kind < len(TYPES)
                and 1 <= depth <= 2147483647 and pos <= 3 and 13 <= area <= 254
                and zone <= 10 and reward <= 5 and quality <= 2 and monster <= 4096
                and all(m <= 131072 for m in mods)):
            continue
        event = TYPES[kind]
        lo, hi = {'reroll': (1, 11), 'buy': (0, 5), 'tome': (1, 20)}.get(event, (0, 0))
        if not lo <= detail <= hi or (not pos and event in ('offer', 'restore', 'reroll', 'choose', 'decline')):
            continue
        # Random per launch, domain-separated per segment, stable on retries.
        run = hashlib.sha256(f'{nonce}:{segment}'.encode('ascii')).hexdigest()[:32]
        events.append(dict(run=run, seq=seq, version=version, cls=cls, event=event,
                           detail=detail, depth=depth, pos=pos, area=area, zone=zone,
                           reward=reward, quality=quality, monster=monster, mods=mods))
    return events


def payload(events):
    return json.dumps({'schema': 1, 'events': events}, separators=(',', ':')).encode('ascii')


def _send(body, allowed):
    connection = http.client.HTTPSConnection(HOST, timeout=3)
    try:
        connection.connect()
        # DNS/TLS can outlast a Play click or a consent change. Never hold
        # the launcher lock across network activity, even during connection.
        if not allowed():
            return False
        connection.request('POST', '/v1/events', body, {'Content-Type': 'application/json'})
        return connection.getresponse().status == 204
    finally:
        connection.close()


class Decisions:
    def __init__(self, root=None, *, lock, game_paths):
        self.lock = lock
        self.game_paths = game_paths
        self.generation = 0
        local = os.getenv('LOCALAPPDATA')
        self.root = root or (Path(local) / 'AbyssDecisions' if local else None)
        self.uploading = threading.Lock()
        self.disabled = False

    def _safe(self):
        return self.root and self.root.is_dir() and not self.root.is_symlink() and not (
            getattr(self.root.lstat(), 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)

    def _matches(self, value):
        marker = self.root / 'consent'
        return (_regular(marker) and marker.stat().st_size == len(value)
                and marker.read_bytes() == value)

    def enabled(self):
        try:
            return bool(not self.disabled and self._safe() and self._matches(HOST.encode('ascii')))
        except OSError:
            return False

    def initialize(self):
        """Apply the default only when displaying the launcher switch."""
        if not self.root:
            return False
        try:
            try:
                self.root.mkdir(mode=0o700)
                fresh = True
            except FileExistsError:
                fresh = False
            if not self._safe():
                return False
            with self.lock(self.root):
                # A pre-existing directory without consent is a legacy opt-out.
                # A preview opt-in starts with an empty queue on upgrade.
                if fresh:
                    with (self.root / 'consent').open('xb') as stream:
                        stream.write(HOST.encode('ascii'))
                elif self._matches(b'preview'):
                    self._configure(True)
                return self.enabled()
        except (OSError, RuntimeError, ValueError):
            return False

    def _files(self):
        if not self._safe():
            return []
        return [p for p in self.root.iterdir() if NAME.fullmatch(p.name)]

    def configure(self, enabled):
        self.generation += 1
        self.disabled = True
        if not self.root:
            raise OSError('Local application data is unavailable.')
        self.root.mkdir(mode=0o700, exist_ok=True)
        if not self._safe():
            raise OSError('Telemetry storage must be a local directory, not a link.')
        with self.lock(self.root):
            self._configure(enabled)
        self.disabled = not enabled

    def _configure(self, enabled):
        marker = self.root / 'consent'
        # Absence is also off. Revoke before cleanup; never re-enable if
        # deleting a previous session failed.
        marker.unlink(missing_ok=True)
        for path in self.root.iterdir():
            if NAME.fullmatch(path.name) or _PREVIEW.fullmatch(path.name):
                path.unlink(missing_ok=True)
        with marker.open('xb') as stream:
            stream.write(HOST.encode('ascii') if enabled else b'off')

    def _closed_files(self):
        # Hold the per-account queue lock across process enumeration and
        # pruning. A new spool is reserved under that same lock until Popen
        # returns. Completed launch filenames are never reused.
        if self.game_paths():
            return None
        files = []
        cutoff = time.time() - TTL
        for path in self._files():
            if not _regular(path):
                continue
            info = path.stat()
            if not info.st_size or info.st_mtime < cutoff:
                path.unlink(missing_ok=True)
            else:
                files.append(path)
        return files

    def preview(self, *, share=True):
        if share and self.enabled():
            with self.lock(self.root):
                files = self._closed_files()
                if files is None:
                    return 'Preview unavailable', b'Close the game to preview queued decisions.'
                for path in files:
                    events = decode(path)
                    if events and self.enabled():
                        return 'Queued batch', payload(events[:BATCH])
        example = dict(run='0123456789abcdef0123456789abcdef', seq=2, version='v1', cls=1,
                       event='offer', detail=0, depth=2, pos=1, area=42, zone=0, reward=0,
                       quality=1, monster=6, mods=[1, 0, 0])
        return 'Example only', payload([example])

    @contextmanager
    def launching(self, version, *, share=True):
        # Invalidate an earlier exit worker even if this launch is unrecorded.
        self.generation += 1
        options = {}
        if ENV in os.environ:
            env = os.environ.copy()
            del env[ENV]
            options = {'env': env}
        with ExitStack() as stack:
            if share and self.enabled():
                try:
                    stack.enter_context(self.lock(self.root))
                    files = self._closed_files()
                    name = f'{version}-{secrets.token_hex(16)}.1.bin'
                    if files is not None and len(files) < MAX_FILES and NAME.fullmatch(name):
                        path = self.root / name
                        path.touch(mode=0o600, exist_ok=False)
                        if self.enabled():
                            options = {'env': {**os.environ, ENV: path.stem}}
                        else:
                            path.unlink(missing_ok=True)
                except (OSError, RuntimeError, ValueError):
                    pass  # Busy, unreadable or full storage must not block Play.
            yield options

    def after_exit(self, process):
        generation = self.generation

        def finished():
            try:
                process.wait()
                if generation == self.generation:
                    self.flush()
            except (OSError, RuntimeError, ValueError, http.client.HTTPException):
                pass  # Retry the same event IDs only after a later game exit.
        try:
            threading.Thread(target=finished, daemon=True).start()
        except RuntimeError:
            pass

    def flush(self):
        generation = self.generation
        if not self.enabled() or not self.uploading.acquire(blocking=False):
            return
        try:
            with self.lock(self.root):
                files = self._closed_files()
            if not files:
                return
            for path in files:
                def allowed():
                    return (not self.game_paths() and self.generation == generation
                            and self.enabled() and path.exists())

                if not allowed():
                    return
                events = decode(path)
                for offset in range(0, len(events), BATCH):
                    if not allowed() or not _send(payload(events[offset:offset + BATCH]), allowed):
                        return
                path.unlink(missing_ok=True)
        finally:
            self.uploading.release()
