"""Install a verified release of The Abyss into the player-selected PD2 folder."""
from __future__ import annotations

from contextlib import contextmanager
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import tempfile
import uuid
from urllib.error import URLError

from standalone import mod_data_plan, release_signature, releases
from standalone.releases import Package
from standalone.telemetry import Decisions
from standalone.runtime import is_wine


_IMAGES = {
    "Game.exe": "74fe9c092a521f7710392548c82f81544e531107db2358617e83818874db40a2",
    "D2Client.dll": "dd8bc6025de921216a97c17f97cd1a50fbb85926e838ec60e13451448836d906",
    "D2Common.dll": "59fa5928522f566f2bf99675571206ad70df889c89d3d07fa87edf5083e06e10",
    "D2Net.dll": "99af2f04a87fdbd91810be963df9c365cef529ae22e6a345193ba5018e9910c9",
    "D2Win.dll": "ae367dbe0f0c2cccd7c317ce84601bba9745c06a199767aa55caeab2d45dc442",
    "D2Launch.dll": "99cabc4751c95d035b5e77151b3605b809884fec2c10edf37d4c4e4e231e8479",
    "D2Gfx.dll": "50284647a28e8839028e8acb021a6ebe48c006e431139969ccd0fe126e6e8811",
    "D2Lang.dll": "206386a81f4046c693f2aca60b9ee19fffd05b1157bbb60992c0d4caad9b67ec",
    "ProjectDiablo.dll": "e7eec2564811c7b347bc62b9d738569329c4971055b8f79ce42a9a5a250e903b",
    "D2Game.dll": "24b293b86f95bea0228826c502ea04737ba21b91ca9832e52aac4b11fef14f53",
    "PD2_EXT.dll": "972753e89630a6371aba34464b789340b3d489f9d3544d758d9fb61cc7a70d14",
}
_OFFICIAL_BH = "4173b0c2146c0001ebecfb8b10be73915daf3b933f1fd6e05b71f11992692998"
_METADATA = ".roguelike-launcher"
_OWNER = "owner.json"
_RECEIPT = "installed.json"
_PENDING = "pending.json"
_REPARSE = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x400)
_ENGINE_AUXILIARY_BINS = frozenset({
    "global/excel/itemscode.bin", "global/excel/leveldefs.bin",
    "global/excel/misscode.bin", "global/excel/skilldesccode.bin",
    "global/excel/skillscode.bin",
})
_TARGETS = (
    ("ProjectD2/BH.dll", "new-BH.dll", False),
    ("ProjectD2/ProjectDiablo.json", "new-config.json", False),
    ("ProjectD2/AppData/launcherSettings.json", "new-settings.json", False),
    ("ProjectD2/data", "rendered/data", True),
    (f"{_METADATA}/{_RECEIPT}", "new-receipt.json", False),
)


def _hash(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def _is_link(path: Path) -> bool:
    info = path.lstat()
    return stat.S_ISLNK(info.st_mode) or bool(getattr(info, "st_file_attributes", 0) & _REPARSE)


def _no_link_ancestors(path: Path) -> None:
    for item in (path, *path.parents):
        if (item.exists() or item.is_symlink()) and _is_link(item):
            raise ValueError(f"Linked or redirected paths are not supported: {item}")


def _walk(root: Path):
    def fail(error):
        raise error
    for directory, names, files in os.walk(root, followlinks=False, onerror=fail):
        for name in names + files:
            yield Path(directory) / name


def _filter_target(link: Path) -> Path | None:
    try:
        raw = os.readlink(link)
    except OSError:
        return None
    # Windows may return a local drive target in NT substitution form.
    # Do not normalize UNC or device namespaces into accepted destinations.
    if (raw.startswith("\\\\?\\") and len(raw) > 6 and raw[4].isascii()
            and raw[4].isalpha() and raw[5] == ":" and raw[6] in "\\/"):
        raw = raw[4:]
    destination = Path(raw)
    if ".." in destination.parts or (destination.drive and not destination.is_absolute()):
        return None
    return destination if destination.is_absolute() else link.parent / destination


def _local_filter_link(link: Path, root: Path) -> bool:
    """Admit one file symlink under the canonical, link-free selected copy.

    Its immediate destination must be a regular, unshared file below this copy's
    filters directory; every intervening component must be link-free. Neither
    loot.filter nor filters is a managed transaction target, so validation does
    not grant permission to open, copy, replace, or modify either one.
    """
    if link != root / "ProjectD2" / "loot.filter":
        return False
    info = link.lstat()
    if not stat.S_ISLNK(info.st_mode) or info.st_nlink != 1:
        return False  # Windows junctions and other reparse points are not file symlinks.
    target = _filter_target(link)
    if target is None:
        return False
    filters = root / "ProjectD2" / "filters"
    if not target.is_relative_to(filters) or target == filters:
        return False
    # Check each component without opening the filter. A chained link, junction,
    # dangling target or inaccessible destination is never accepted.
    try:
        _no_link_ancestors(target)
        target_info = target.stat()
    except (OSError, ValueError):
        return False
    return stat.S_ISREG(target_info.st_mode) and target_info.st_nlink == 1


def _no_links_in_copy(root: Path) -> None:
    for item in _walk(root):
        if _is_link(item):
            if _local_filter_link(item, root):
                continue
            raise ValueError(f"The selected game folder contains a link or junction: {item}")
        if item.is_file() and item.stat().st_nlink != 1:
            raise ValueError(f"The selected game folder contains a hard-linked file: {item}")


def _load_json(path: Path) -> dict:
    _no_link_ancestors(path)
    try:
        value = json.loads(path.read_text(encoding="utf-8-sig"))
    except (json.JSONDecodeError, UnicodeDecodeError) as error:
        raise ValueError(f"Invalid JSON in {path}: {error}") from error
    if not isinstance(value, dict):
        raise ValueError(f"Expected a JSON object: {path.name}")
    return value


def _configured_path(config: dict, key: str) -> str:
    try:
        value = config["classic_game_settings"]["other"][key]
    except (KeyError, TypeError) as error:
        raise ValueError("PD2 configuration does not contain the expected game paths") from error
    if not isinstance(value, str):
        raise ValueError("PD2 configuration contains an invalid game path")
    return value


def _same_path(left: str | Path, right: str | Path) -> bool:
    return os.path.normcase(os.path.normpath(str(left))) == os.path.normcase(os.path.normpath(str(right)))


def _verify_native_path(copy: Path) -> None:
    # The current native route snapshot uses ANSI paths and MAX_PATH, including
    # a 15-character hero name and its temporary-file suffix.
    longest = str(copy / "ProjectD2" / ("roguelike-route-" + "A" * 15 + ".json.tmp"))
    if not longest.isascii() or len(longest) >= 260:
        raise ValueError("Use a shorter installation path containing only ASCII characters")


def _selected_root(folder: Path) -> Path:
    folder = Path(folder).absolute()
    _no_link_ancestors(folder)
    if not folder.is_dir():
        raise ValueError("Folder not found. Browse to the copied Diablo II folder that contains ProjectD2.")
    folder = folder.resolve(strict=True)
    _verify_native_path(folder)
    project = folder / "ProjectD2"
    if not project.is_dir():
        if folder.name.casefold() == "projectd2":
            raise ValueError(f"Go up one folder. Select {folder.parent}, not ProjectD2. "
                             "The-Abyss.exe belongs next to ProjectD2, not inside it.")
        raise ValueError("ProjectD2 is missing. Select the copied Diablo II folder that contains ProjectD2.")
    if not (project / "Game.exe").is_file():
        raise ValueError("ProjectD2/Game.exe is missing. Copy the entire Diablo II folder "
                         "after installing PD2 Season 14 Patch #2.")
    return folder


def _verify_images(project: Path) -> None:
    for name, expected in _IMAGES.items():
        path = project / name
        _no_link_ancestors(path)
        if not path.is_file():
            raise ValueError(f"ProjectD2/{name} is missing. Make a complete copy of Diablo II with PD2 Season 14 Patch #2.")
        if _hash(path) != expected:
            raise ValueError(f"ProjectD2/{name} does not match PD2 Season 14 Patch #2. "
                             "Use a separate copy of an unmodified installation of that patch.")


def _game_process_paths() -> list[str]:
    if os.name != "nt":
        raise RuntimeError("The Abyss launcher requires Windows")
    # Wine's powershell.exe can return success without running any command.
    # Toolhelp lists both 32- and 64-bit processes without loading their modules.
    import ctypes as ct
    from ctypes.wintypes import BOOL, DWORD, HANDLE, LONG, LPWSTR, MAX_PATH, WCHAR

    class ProcessEntry(ct.Structure):
        _fields_ = [
            ("dwSize", DWORD), ("cntUsage", DWORD), ("th32ProcessID", DWORD),
            ("th32DefaultHeapID", ct.c_size_t), ("th32ModuleID", DWORD),
            ("cntThreads", DWORD), ("th32ParentProcessID", DWORD),
            ("pcPriClassBase", LONG), ("dwFlags", DWORD), ("szExeFile", WCHAR * MAX_PATH),
        ]

    kernel = ct.WinDLL("kernel32", use_last_error=True)
    snapshot = kernel.CreateToolhelp32Snapshot
    snapshot.argtypes = (DWORD, DWORD)
    snapshot.restype = HANDLE
    first, advance = kernel.Process32FirstW, kernel.Process32NextW
    for step in (first, advance):
        step.argtypes = (HANDLE, ct.POINTER(ProcessEntry))
        step.restype = BOOL
    open_process = kernel.OpenProcess
    open_process.argtypes = (DWORD, BOOL, DWORD)
    open_process.restype = HANDLE
    query = kernel.QueryFullProcessImageNameW
    query.argtypes = (HANDLE, DWORD, LPWSTR, ct.POINTER(DWORD))
    query.restype = BOOL
    close = kernel.CloseHandle
    close.argtypes = (HANDLE,)
    close.restype = BOOL

    paths = []
    processes = snapshot(0x2, 0)  # TH32CS_SNAPPROCESS
    if processes == HANDLE(-1).value:
        raise ct.WinError(ct.get_last_error())
    try:
        entry = ProcessEntry()
        entry.dwSize = ct.sizeof(entry)
        more = first(processes, ct.byref(entry))
        while more:
            if entry.szExeFile.casefold() == "game.exe":
                process = open_process(0x1000, False, entry.th32ProcessID)  # PROCESS_QUERY_LIMITED_INFORMATION
                if not process:
                    error = ct.get_last_error()
                    if error == 5:  # PD2 can restrict access after startup under Wine.
                        raise RuntimeError("Close all running copies of Game.exe and try again. "
                                           "The launcher cannot identify one of them.")
                    raise ct.WinError(error)
                try:
                    buffer = ct.create_unicode_buffer(32768)
                    size = DWORD(len(buffer))
                    if not query(process, 0, buffer, ct.byref(size)):
                        raise ct.WinError(ct.get_last_error())
                    if not buffer.value:
                        raise RuntimeError("Could not identify a running Game.exe")
                    paths.append(buffer.value)
                finally:
                    close(process)
            more = advance(processes, ct.byref(entry))
        error = ct.get_last_error()
        if error != 18:  # ERROR_NO_MORE_FILES
            raise ct.WinError(error)
    finally:
        close(processes)
    return paths


def _require_stopped(project: Path) -> None:
    executable = project / "Game.exe"
    # Different drive mappings in one Wine prefix can refer to the same file.
    if any(_same_path(path, executable) or executable.samefile(path) for path in _game_process_paths()):
        raise ValueError("Close The Abyss normally before installing or updating")


def _check_data(root: Path, records: list[dict]) -> None:
    expected = {}
    for record in records:
        path = record["path"]
        if not isinstance(path, str) or not path.startswith("data/"):
            raise ValueError("Installed data inventory is invalid")
        relative = path[5:]
        target = root / relative
        if target.resolve(strict=False).is_relative_to(root.resolve(strict=True)) is False:
            raise ValueError("Installed data inventory escapes the selected game folder")
        if relative.casefold() in expected:
            raise ValueError("Installed data inventory contains duplicate paths")
        expected[relative.casefold()] = record
    actual = {}
    for path in _walk(root):
        if _is_link(path):
            raise ValueError("Installed mod data contains a link or junction")
        if not path.is_file():
            continue
        relative = path.relative_to(root).as_posix()
        if relative.casefold() in actual:
            raise ValueError("Installed mod data has case-colliding files")
        actual[relative.casefold()] = path
    for relative, record in expected.items():
        path = actual.pop(relative, None)
        if path is None or path.stat().st_size != record["bytes"] or _hash(path) != record["sha256"]:
            raise ValueError("Installed mod data was changed outside the launcher")
    compiled = {name[:-4] + ".bin" for name in expected
                if name.startswith("global/excel/") and name.endswith(".txt")}
    compiled.update(_ENGINE_AUXILIARY_BINS)
    if any(name not in compiled for name in actual):
        raise ValueError("Installed mod data contains unowned files; preserve and inspect them before updating")


def _check_owner(meta: Path, folder: Path) -> None:
    owner = _load_json(meta / _OWNER)
    if (owner.get("schema_version") != 1 or not isinstance(owner.get("copy"), str)
            or not _same_path(owner["copy"], folder)):
        raise ValueError("Launcher metadata belongs to a different game folder")


def _receipt(folder: Path) -> dict | None:
    meta = folder / _METADATA
    receipt = meta / _RECEIPT
    if (meta / _PENDING).exists():
        raise RuntimeError("A previous update needs recovery before continuing")
    if meta.exists():
        _check_owner(meta, folder)
    if receipt.is_file():
        state = _load_json(receipt)
        if (state.get("schema_version") != 1 or not isinstance(state.get("copy"), str)
                or not _same_path(state["copy"], folder)):
            raise ValueError("Installed launcher state does not match this game folder")
        return state
    return None


def installed_version(folder: Path) -> str | None:
    """Read only the local receipt for display. Play still validates the whole installation."""
    folder = _selected_root(folder)
    state = _receipt(folder)
    if state is None:
        return None
    version = state.get("version")
    release_signature.version_number(version)
    return version


def inspect(folder: Path) -> dict:
    """Validate the selected game folder and return its installed state."""
    folder = _selected_root(folder)
    _no_links_in_copy(folder)
    project = folder / "ProjectD2"
    _verify_images(project)
    config = _load_json(project / "ProjectDiablo.json")
    state = _receipt(folder)
    if state is not None:
        if not _same_path(_configured_path(config, "installpath"), folder):
            raise ValueError("Selected PD2 install path changed; inspect before continuing")
        if not _same_path(_configured_path(config, "save_path"), folder / "Save"):
            raise ValueError("The selected PD2 save path is not isolated; inspect before continuing")
        if not (project / "BH.dll").is_file() or _hash(project / "BH.dll") != state.get("dll_sha256"):
            raise ValueError("Installed native mod was changed outside the launcher")
        _check_data(project / "data", state["files"])
        return state
    _configured_path(config, "installpath")
    _configured_path(config, "save_path")
    if (project / "data").exists() or (project / "data").is_symlink():
        raise ValueError(f"The Abyss won't overwrite existing mod files in:\n{project / 'data'}\n\n"
                         "Use a clean copy of Diablo II with PD2, or back up and rename the data folder "
                         "in the copy only. Then select the same Diablo II folder and click Play.")
    if not (project / "BH.dll").is_file() or _hash(project / "BH.dll") != _OFFICIAL_BH:
        raise ValueError("ProjectD2/BH.dll is missing or modified. Use a separate copy of PD2 "
                         "Season 14 Patch #2 with the original BH.dll.")
    return {"schema_version": 1, "installed": False, "copy": str(folder)}


def _atomic_json(path: Path, value: dict) -> None:
    data = json.dumps(value, ensure_ascii=False, sort_keys=True, indent=2).encode("utf-8") + b"\n"
    fd, temporary = tempfile.mkstemp(prefix=".launcher-", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


def _tree_hash(path: Path) -> str | None:
    if not path.exists():
        return None
    if not path.is_dir():
        raise ValueError("Expected an owned data directory")
    entries = []
    for item in sorted(_walk(path)):
        if _is_link(item):
            raise ValueError("Transaction directory contains a link or junction")
        if item.is_file():
            entries.append((item.relative_to(path).as_posix(), item.stat().st_size, _hash(item)))
    return hashlib.sha256(json.dumps(entries, separators=(",", ":")).encode()).hexdigest()


def _identity(path: Path, directory: bool) -> str | None:
    if directory:
        return _tree_hash(path)
    if not path.exists():
        return None
    if not path.is_file() or _is_link(path):
        raise ValueError("Transaction target is not a regular file")
    return _hash(path)


def _remove_transaction(transaction: Path) -> None:
    def clear_readonly(function, path, error):
        if os.name != "nt" or not isinstance(error[1], PermissionError):
            raise error[1].with_traceback(error[2])
        os.chmod(path, stat.S_IREAD | stat.S_IWRITE)
        function(path)

    shutil.rmtree(transaction, onerror=clear_readonly)


def _restore(copy: Path, transaction: Path, entries: list[dict]) -> None:
    # Validate all targets and required backups before restoring any component.
    for entry in entries:
        target, backup = copy / entry["target"], transaction / entry["backup"]
        _no_link_ancestors(target)
        _no_link_ancestors(backup)
        current = _identity(target, entry["directory"])
        if current not in (entry["before"], entry["after"], None):
            raise RuntimeError("A pending transaction target changed; inspect it before recovery")
        if (current != entry["before"] and entry["before"] is not None and
                _identity(backup, entry["directory"]) != entry["before"]):
            raise RuntimeError("A pending transaction backup changed; inspect it before recovery")
    for index, entry in reversed(list(enumerate(entries))):
        target, backup = copy / entry["target"], transaction / entry["backup"]
        current = _identity(target, entry["directory"])
        if current == entry["before"]:
            continue
        _require_stopped(copy / "ProjectD2")
        if current is not None:
            os.replace(target, transaction / f"discard-{index}-{uuid.uuid4().hex}")
        if entry["before"] is not None:
            os.replace(backup, target)
    for entry in entries:
        if _identity(copy / entry["target"], entry["directory"]) != entry["before"]:
            raise RuntimeError("Pending update recovery was not confirmed")


@contextmanager
def _lock(meta: Path):
    path = meta / ".lock"
    _no_link_ancestors(path)
    with path.open("a+b") as stream:
        opened = os.fstat(stream.fileno())
        _no_link_ancestors(path)
        if (not stat.S_ISREG(opened.st_mode) or opened.st_nlink != 1 or
                not os.path.samestat(opened, path.stat(follow_symlinks=False))):
            raise ValueError("The launcher lock is linked or changed; inspect the copied installation")
        if os.name == "nt":
            import msvcrt
            if stream.tell() == 0:
                stream.write(b"\0")
                stream.flush()
            stream.seek(0)
            try:
                msvcrt.locking(stream.fileno(), msvcrt.LK_NBLCK, 1)
            except OSError as error:
                raise RuntimeError("Another launcher is updating this folder") from error
        else:
            import fcntl
            try:
                fcntl.flock(stream, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError as error:
                raise RuntimeError("Another launcher is updating this folder") from error
        try:
            yield
        finally:
            if os.name == "nt":
                stream.seek(0)
                msvcrt.locking(stream.fileno(), msvcrt.LK_UNLCK, 1)
            else:
                fcntl.flock(stream, fcntl.LOCK_UN)


decisions = Decisions(lock=_lock, game_paths=lambda: _game_process_paths())


def _journal(meta: Path) -> tuple[Path, list[dict]]:
    pending = _load_json(meta / _PENDING)
    if (set(pending) != {"schema_version", "transaction", "entries"} or
            type(pending["schema_version"]) is not int or pending["schema_version"] != 1 or
            not isinstance(pending["transaction"], str) or
            not re.fullmatch(r"transaction-[0-9a-f]{32}", pending["transaction"]) or
            not isinstance(pending["entries"], list) or len(pending["entries"]) != len(_TARGETS)):
        raise RuntimeError("Pending update journal is invalid")
    transaction = meta / pending["transaction"]
    _no_link_ancestors(transaction)
    if not transaction.is_dir():
        raise RuntimeError("Pending update recovery directory is missing")
    for index, (entry, (target, staged, directory)) in enumerate(zip(pending["entries"], _TARGETS)):
        if (not isinstance(entry, dict) or
                set(entry) != {"target", "staged", "backup", "directory", "before", "after"} or
                entry["target"] != target or entry["staged"] != staged or
                entry["backup"] != f"backup-{index}" or entry["directory"] is not directory or
                any(value is not None and
                    (not isinstance(value, str) or not re.fullmatch(r"[0-9a-f]{64}", value))
                    for value in (entry["before"], entry["after"])) or
                entry["after"] is None):
            raise RuntimeError("Pending update journal contains unsafe targets")
    return transaction, pending["entries"]


def recover(folder: Path) -> bool:
    """Roll back a recognized interrupted update without changing saves."""
    folder = _selected_root(folder)
    meta, project = folder / _METADATA, folder / "ProjectD2"
    if not (meta / _PENDING).exists():
        return False
    _no_links_in_copy(folder)
    _verify_images(project)
    _check_owner(meta, folder)
    with _lock(meta):
        _require_stopped(project)
        transaction, entries = _journal(meta)
        _restore(folder, transaction, entries)
        (meta / _PENDING).unlink()
        _remove_transaction(transaction)
    return True


def _verify_x86_dll(data: bytes) -> None:
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError("Release native module is not a Windows DLL")
    offset = int.from_bytes(data[60:64], "little")
    if (offset + 24 > len(data) or data[offset:offset + 4] != b"PE\0\0" or
            data[offset + 4:offset + 6] != b"L\x01" or
            not int.from_bytes(data[offset + 22:offset + 24], "little") & 0x2000):
        raise ValueError("Release native module must be a Windows x86 DLL")


def _prepared_configs(project: Path, copy: Path) -> tuple[dict, dict]:
    config = _load_json(project / "ProjectDiablo.json")
    _configured_path(config, "installpath")
    _configured_path(config, "save_path")
    config["classic_game_settings"]["other"]["installpath"] = str(copy) + os.sep
    config["classic_game_settings"]["other"]["save_path"] = str(copy / "Save") + os.sep
    settings = _load_json(project / "AppData/launcherSettings.json")
    args = settings.get("LauncherArgs")
    if not isinstance(args, dict):
        raise ValueError("PD2 launcher settings are incompatible")
    args["disableAutoUpdate"] = True
    args["skiptobnet"] = False
    return config, settings


def _stage_release(folder: Path, transaction: Path, package: Package) -> tuple[dict, list[dict]]:
    project = folder / "ProjectD2"
    config, settings = _prepared_configs(project, folder)
    result = mod_data_plan.render_plan(
        package.plan, project / "pd2data.mpq", folder / "d2data.mpq", transaction / "rendered",
        expansion_archive=folder / "d2exp.mpq", patch_archive=folder / "patch_d2.mpq",
        maps_archive=project / "pd2maps.mpq", assets_archive=project / "pd2assets.mpq")
    if result["revision"] != package.revision:
        raise ValueError("Rendered revision differs from the downloaded release")
    (transaction / "new-BH.dll").write_bytes(package.dll)
    _atomic_json(transaction / "new-config.json", config)
    _atomic_json(transaction / "new-settings.json", settings)
    state = {"schema_version": 1, "installed": True, "copy": str(folder),
             "version": package.version, "revision": package.revision,
             "dll_sha256": hashlib.sha256(package.dll).hexdigest(), "files": result["files"],
             "proof": package.proof}
    _atomic_json(transaction / "new-receipt.json", state)
    entries = []
    for index, (name, staged, directory) in enumerate(_TARGETS):
        target, backup = folder / name, transaction / f"backup-{index}"
        previous = _identity(target, directory)
        if previous is not None:
            if directory:
                shutil.copytree(target, backup)
            else:
                shutil.copy2(target, backup)
            if _identity(backup, directory) != previous:
                raise RuntimeError("Update backup did not match its source")
        entries.append({"target": name, "staged": staged, "backup": f"backup-{index}",
                        "directory": directory, "before": previous,
                        "after": _identity(transaction / staged, directory)})
    return state, entries


def _commit_release(copy: Path, transaction: Path, entries: list[dict]) -> None:
    pending, project = copy / _METADATA / _PENDING, copy / "ProjectD2"
    _atomic_json(pending, {"schema_version": 1, "transaction": transaction.name, "entries": entries})
    try:
        for index, entry in enumerate(entries):
            _require_stopped(project)
            target = copy / entry["target"]
            if _identity(target, entry["directory"]) != entry["before"]:
                raise RuntimeError("Game folder changed during the update")
            if target.exists():
                os.replace(target, transaction / f"old-{index}")
            os.replace(transaction / entry["staged"], target)
    except BaseException:
        # A concurrently started game makes rollback unsafe too. Keep the
        # journal and backups for explicit recovery after normal game exit.
        _require_stopped(project)
        _restore(copy, transaction, entries)
        pending.unlink()
        raise
    pending.unlink()


def install(folder: Path, package: Package) -> dict:
    """Render and transact a release into the selected folder, preserving saves."""
    folder = _selected_root(folder)
    before = inspect(folder)
    project, meta = folder / "ProjectD2", folder / _METADATA
    _require_stopped(project)
    if package.plan.get("revision", {}).get("revision") != package.revision:
        raise ValueError("Package revision does not match its data plan")
    _verify_x86_dll(package.dll)
    digest = hashlib.sha256(package.dll).hexdigest()
    release_signature.verify_install(package.proof, package.version, package.revision, digest)
    if (before.get("installed") and release_signature.version_number(package.version) <
            release_signature.version_number(before["version"])):
        raise ValueError("Refusing to downgrade The Abyss to an older release")
    if (before.get("installed") and before.get("version") == package.version and
            before.get("revision") == package.revision and before.get("proof") == package.proof and
            before.get("dll_sha256") == digest):
        return before
    created_meta = not meta.exists()
    if created_meta:
        meta.mkdir()
        try:
            _atomic_json(meta / _OWNER, {"schema_version": 1, "copy": str(folder)})
        except BaseException:
            if not any(meta.iterdir()):
                meta.rmdir()
            raise
    try:
        with _lock(meta):
            if inspect(folder) != before:
                raise RuntimeError("Game folder changed before the update")
            if created_meta and {entry.name for entry in meta.iterdir()} != {".lock", _OWNER}:
                raise RuntimeError("New launcher metadata contains unexpected files")
            transaction = meta / ("transaction-" + uuid.uuid4().hex)
            transaction.mkdir()
            try:
                state, entries = _stage_release(folder, transaction, package)
                _require_stopped(project)
                if inspect(folder) != before:
                    raise RuntimeError("Game folder changed while the update was prepared")
                (folder / "Save").mkdir(exist_ok=True)
                _commit_release(folder, transaction, entries)
            except BaseException:
                if not (meta / _PENDING).exists() and transaction.exists():
                    _remove_transaction(transaction)
                raise
            _remove_transaction(transaction)
            return state
    finally:
        if created_meta and meta.exists() and {entry.name for entry in meta.iterdir()} == {".lock", _OWNER}:
            (meta / ".lock").unlink()
            (meta / _OWNER).unlink()
            meta.rmdir()


def _display_config(project: Path) -> dict:
    path = project / "d2gl.json"
    try:
        config = _load_json(path)
    except FileNotFoundError:
        config = {}
    screen = config.setdefault("screen", {})
    if not isinstance(screen, dict) or not isinstance(screen.get("window_fullscreen", False), bool):
        raise ValueError("Invalid fullscreen setting in ProjectD2/d2gl.json")
    return config


def fullscreen_enabled(folder: Path) -> bool:
    return _display_config(_selected_root(folder) / "ProjectD2")["screen"].get("window_fullscreen", False)


def _prepare_client_configs(project: Path) -> None:
    # PD2 adds resolution defaults on startup and replaces BH.json when
    # settings change. Copied read-only files prevent both writes on Windows.
    for name in ("SGD2FreeResolution.json", "BH.json"):
        config = project / name
        if not config.exists():
            continue
        if not config.is_file():
            raise ValueError(f"The copied {name} is not a regular file")
        mode = config.stat().st_mode
        if not mode & stat.S_IWRITE:
            try:
                config.chmod(mode | stat.S_IWRITE)
            except OSError as error:
                raise ValueError(f"Cannot make the copied {name} writable") from error


_WINE_GAME_KEY = r"Software\Wine\AppDefaults\Game.exe"


def wine_game_is_win7() -> bool:
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, _WINE_GAME_KEY) as key:
            return winreg.QueryValueEx(key, "Version")[0] == "win7"
    except FileNotFoundError:
        return False


def _prepare_wine_game() -> None:
    if not is_wine():
        raise RuntimeError("Wine mode requires running the launcher under Wine.")
    if not wine_game_is_win7():
        import winreg
        # Wine applies this setting by executable name, not by installation path.
        with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, _WINE_GAME_KEY, 0, winreg.KEY_SET_VALUE) as key:
            winreg.SetValueEx(key, "Version", 0, winreg.REG_SZ, "win7")


def _maximize_wine_game(process: subprocess.Popen) -> None:
    """Let the game scale its own mouse coordinates after the intro."""
    import ctypes
    from ctypes import wintypes
    import time

    user = ctypes.windll.user32
    owner = wintypes.DWORD()
    client = wintypes.RECT()
    deadline = time.monotonic() + 30
    while process.poll() is None and time.monotonic() < deadline:
        window = user.FindWindowW("Diablo II", "Diablo II")
        if window:
            user.GetWindowThreadProcessId(window, ctypes.byref(owner))
            # The 640x480 intro resets the window when it switches to the menu.
            if (owner.value == process.pid and user.IsWindowVisible(window)
                    and user.GetClientRect(window, ctypes.byref(client))
                    and client.right >= 800 and client.bottom >= 600):
                if not user.IsIconic(window) and not user.IsZoomed(window):
                    user.PostMessageW(window, 0x0112, 0xF030, 0)  # WM_SYSCOMMAND, SC_MAXIMIZE
                return
        time.sleep(0.2)


def launch(folder: Path, *, wine: bool = False, share: bool = False,
           fullscreen: bool | None = None) -> int:
    """Start the installed game; the player chooses Single Player."""
    folder = _selected_root(folder)
    if not (folder / _METADATA / _RECEIPT).is_file():
        raise ValueError("Install The Abyss before launching")
    with _lock(folder / _METADATA):
        state = inspect(folder)
        if not state.get("installed"):
            raise ValueError("Install The Abyss before launching")
        release_signature.verify_install(state.get("proof"), state["version"],
                                         state["revision"], state["dll_sha256"])
        project = folder / "ProjectD2"
        _require_stopped(project)
        if not (folder / "Save").is_dir():
            raise ValueError("The isolated Save directory for The Abyss is missing")
        _prepare_client_configs(project)
        if wine:
            _prepare_wine_game()
        elif fullscreen is not None:
            config = _display_config(project)
            if config["screen"].get("window_fullscreen") != fullscreen:
                config["screen"]["window_fullscreen"] = fullscreen
                _atomic_json(project / "d2gl.json", config)
        display = "-w" if wine else "-3dfx"
        with decisions.launching(state["version"], share=share) as options:
            process = subprocess.Popen([str(project / "Game.exe"), display, "-direct", "-txt"],
                                       cwd=project, close_fds=True, **options)
        if share and decisions.enabled():
            decisions.after_exit(process)
    if wine:
        _maximize_wine_game(process)
    return process.pid


def play(folder: Path, *, wine: bool = False, share: bool = False,
         fullscreen: bool | None = None) -> tuple[int, bool]:
    """Recover, update and launch; preserve offline play for an existing install."""
    recover(folder)
    state = inspect(folder)
    try:
        package = releases.download(releases.latest())
    except (URLError, TimeoutError, ConnectionError):
        if not state.get("installed"):
            raise
        return launch(folder, wine=wine, share=share, fullscreen=fullscreen), False
    install(folder, package)
    return launch(folder, wine=wine, share=share, fullscreen=fullscreen), True
