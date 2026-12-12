"""Verified, atomic local backup storage for consistent gallery snapshots."""
from dataclasses import asdict, dataclass
from datetime import datetime, timedelta, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import tempfile


class BackupError(RuntimeError):
    pass


@dataclass(frozen=True)
class Snapshot:
    generation: int
    model_fingerprint: str
    bytes: int
    sha256: str
    data: bytes | None


@dataclass(frozen=True)
class BackupRecord:
    outcome: str
    path: str | None
    metadata_path: str
    generation: int
    model_fingerprint: str
    bytes: int
    sha256: str


_CONTRACT = re.compile(
    r"^gallery-(\d{8}T\d{6}Z)-([A-Za-z0-9_.-]+)-g(\d+)-([0-9a-f]{64})\.bin$")
_INVALID_WINDOWS = re.compile(r'[<>:"/\\|?*\x00-\x1f\x7f\s]')
_RESERVED = {
    "CON", "PRN", "AUX", "NUL", *(f"COM{i}" for i in range(1, 10)),
    *(f"LPT{i}" for i in range(1, 10))}


def sanitize_serial(serial: str) -> str:
    value = _INVALID_WINDOWS.sub("_", str(serial)).rstrip(". ")
    if not value or not value.strip("._"):
        return "device"
    if value.split(".", 1)[0].upper() in _RESERVED:
        value = "_" + value
    return value[:80]


def _atomic_write(path: Path, data: bytes):
    fd, temporary = tempfile.mkstemp(prefix=".gallery-backup-", suffix=".tmp", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    except Exception:
        try:
            os.unlink(temporary)
        except FileNotFoundError:
            pass
        raise


def _validate_snapshot(snapshot: Snapshot):
    if snapshot.generation < 0 or snapshot.bytes < 0 or len(snapshot.sha256) != 64:
        raise BackupError("invalid snapshot metadata")
    payload = snapshot.data if snapshot.data is not None else b""
    if len(payload) != snapshot.bytes or hashlib.sha256(payload).hexdigest() != snapshot.sha256:
        raise BackupError("snapshot bytes/hash mismatch")


def backup_snapshot(snapshot: Snapshot, directory, serial, now=None) -> BackupRecord:
    _validate_snapshot(snapshot)
    now = now or datetime.now(timezone.utc)
    root = Path(directory)
    root.mkdir(parents=True, exist_ok=True)
    safe_serial = sanitize_serial(serial)
    stamp = now.astimezone(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    name = f"gallery-{stamp}-{safe_serial}-g{snapshot.generation}-{snapshot.sha256}.bin"
    target = root / name
    outcome = "NO_PREVIOUS_GALLERY" if snapshot.data is None else "OK"
    record = BackupRecord(
        outcome, None if snapshot.data is None else str(target),
        str(root / (name + ".json")), snapshot.generation,
        snapshot.model_fingerprint, snapshot.bytes, snapshot.sha256)
    try:
        if snapshot.data is not None:
            _atomic_write(target, snapshot.data)
            if (target.stat().st_size != snapshot.bytes or
                    hashlib.sha256(target.read_bytes()).hexdigest() != snapshot.sha256):
                target.unlink(missing_ok=True)
                raise BackupError("backup readback verification failed")
        metadata = json.dumps(asdict(record), sort_keys=True, indent=2).encode("utf-8") + b"\n"
        _atomic_write(Path(record.metadata_path), metadata)
    except BackupError:
        raise
    except OSError as exc:
        target.unlink(missing_ok=True)
        Path(record.metadata_path).unlink(missing_ok=True)
        raise BackupError(f"local backup write failed: {exc}") from exc
    return record


def prune_backups(directory, now=None, days=30):
    now = now or datetime.now(timezone.utc)
    root = Path(directory).resolve()
    removed = []
    if not root.is_dir():
        return removed
    for path in root.iterdir():
        # A backup is <name>.bin plus <name>.bin.json (NO_PREVIOUS_GALLERY writes only the .json).
        # Match both by the same contract so they expire together and no metadata is left behind.
        name = path.name[:-len(".json")] if path.name.endswith(".bin.json") else path.name
        match = _CONTRACT.fullmatch(name)
        if not match or path.is_symlink():
            continue
        try:
            mode = path.stat(follow_symlinks=False).st_mode
            resolved_parent = path.resolve(strict=True).parent
        except OSError:
            continue
        if resolved_parent != root or not stat.S_ISREG(mode):
            continue
        timestamp = datetime.strptime(match.group(1), "%Y%m%dT%H%M%SZ").replace(tzinfo=timezone.utc)
        if now - timestamp > timedelta(days=days):
            path.unlink()
            removed.append(str(path))
    return removed
