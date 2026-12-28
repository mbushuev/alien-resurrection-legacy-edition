"""Crash-recoverable replacement of explicit Reborn files on a single volume."""
import contextlib
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import uuid

EXE = "AlienResurrectionReborn.exe" if os.name == "nt" else "AlienResurrectionReborn"
STATE = ".reborn/install.json"
PENDING = ".reborn/pending.json"


def sha(path):
    with path.open("rb") as f:
        digest = hashlib.sha256()
        while data := f.read(1024 * 1024):
            digest.update(data)
        return digest.hexdigest()


def safe_path(root, name):
    rel = Path(name)
    if not rel.parts or rel.anchor or ".." in rel.parts or ":" in name:
        raise ValueError(f"Invalid managed path: {name}")
    p = root
    for part in rel.parts:
        p = p / part
        try:
            attrs = p.lstat()
        except FileNotFoundError:
            continue
        if stat.S_ISLNK(attrs.st_mode) or getattr(attrs, "st_file_attributes", 0) & 0x400:
            raise ValueError(f"Refusing a linked path: {p}")
    return p


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def publish(dest, src=None, data=None):
    dest.parent.mkdir(parents=True, exist_ok=True)
    tmp = dest.with_name(".reborn-" + uuid.uuid4().hex + ".tmp")
    try:
        with tmp.open("xb") as f:
            if src:
                with src.open("rb") as inp:
                    shutil.copyfileobj(inp, f, 1024*1024)
                # Atomic replacements must retain executable bits, including
                # when copying an existing game to or from a rollback point.
                if os.name == "posix":
                    os.fchmod(f.fileno(), stat.S_IMODE(src.stat().st_mode) & 0o777)
            else:
                f.write(json.dumps(data, indent=2).encode("utf-8"))
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, dest)
    finally:
        tmp.unlink(missing_ok=True)


@contextlib.contextmanager
def lock(root):
    if not root.is_absolute() or root == root.parent:
        raise ValueError("Choose a dedicated Reborn folder")
    safe_path(Path(root.anchor), str(root.relative_to(root.anchor)))
    root.mkdir(exist_ok=True, parents=True)
    entry = safe_path(root, EXE)
    if not entry.is_file() and not safe_path(root, PENDING).exists():
        if any(f.name != ".reborn" for f in root.iterdir()):
            raise ValueError("Choose an empty directory or an existing Reborn installation")
    folder = safe_path(root, ".reborn")
    folder.mkdir(exist_ok=True)
    with safe_path(root, ".reborn/lock").open("a+b") as f:
        f.seek(0)
        if os.name == "nt":
            import msvcrt
            msvcrt.locking(f.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(f.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
            # Linux permits renaming a running ELF. A writable open catches
            # ETXTBSY before recovery, rollback or installation.
            if entry.is_file():
                try:
                    with entry.open("r+b"):
                        pass
                except OSError as exc:
                    import errno
                    if exc.errno == errno.ETXTBSY:
                        raise ValueError("Close Reborn before updating or restoring") from exc
                    raise
        yield


def history(root, ident):
    if not isinstance(ident, str) or len(ident) != 32 or uuid.UUID(hex=ident).hex != ident:
        raise ValueError("Invalid update record")
    return safe_path(root, ".reborn/history/" + ident)


def restore(root, ident, allowed, start=False):
    old = history(root, ident)
    records = read_json(safe_path(old, "changes.json"))
    # Validate the whole restore before touching any destination. In
    # particular never overwrite mods added after a successful update.
    todo = []
    for name, (before, after) in reversed(list(records.items())):
        if name not in allowed:
            raise ValueError(f"Unknown rollback file: {name}")
        dst = safe_path(root, name)
        actual = sha(dst) if dst.exists() else None
        if actual == before:
            continue
        if actual != after:
            raise ValueError(f"Changed after update: {name}")
        backup = safe_path(old, "before/" + name)
        if before and sha(backup) != before:
            raise ValueError(f"Damaged backup: {name}")
        todo.append((dst, backup if before else None))
    pending = safe_path(root, PENDING)
    if start:
        publish(pending, data=ident)
    for dst, src in todo:
        if src:
            publish(dst, src)
        else:
            dst.unlink()
    pending.unlink()


def recover(root, allowed):
    pending = safe_path(root, PENDING)
    if pending.exists():
        restore(root, read_json(pending), allowed)
        return True
    return False


def rollback(root, allowed):
    state = read_json(safe_path(root, STATE))
    if not state.get("upgrade"):
        raise ValueError("No previous installation")
    restore(root, state["transaction"], allowed, start=True)


def install(root, files, state, allowed):
    """Call only under lock. A commit clears the pending marker last."""
    if not set(files) <= allowed or STATE in files or EXE not in files:
        raise ValueError("Invalid install inventory")
    # Repeating the same installer should not bury the last real
    # rollback behind a new transaction with identical files.
    previous = safe_path(root, STATE)
    if previous.is_file():
        last = read_json(previous)
        if all(last.get(k) == v for k, v in state.items()) and all(
                (dst := safe_path(root, k)).is_file() and sha(dst) == sha(src)
                for k, src in files.items()):
            return
    ident = uuid.uuid4().hex
    old = history(root, ident)
    old.mkdir(parents=True)
    state.update(transaction=ident, upgrade=safe_path(root, EXE).is_file())
    staged = old / "next.json"
    publish(staged, data=state)
    # Replace the executable last among runtime files. Leave all unknown
    # files alone, including videos, mods, saves and optional local tools.
    files = {**{k: v for k, v in files.items() if k != EXE}, EXE: files[EXE], STATE: staged}
    changes = {}
    for name, src in files.items():
        dest = safe_path(root, name)
        before, after = sha(dest) if dest.exists() else None, sha(src)
        if before == after:
            continue
        if before:
            backup = safe_path(old, "before/" + name)
            publish(backup, dest)
            if sha(backup) != before:
                raise RuntimeError(f"Backup failed: {name}")
        changes[name] = [before, after]
    publish(old / "changes.json", data=changes)
    pending = safe_path(root, PENDING)
    publish(pending, data=ident)
    try:
        for name, (before, after) in changes.items():
            dest = safe_path(root, name)
            if (sha(dest) if dest.exists() else None) != before:
                raise RuntimeError(f"File changed while installing: {name}")
            publish(dest, files[name])
            if sha(dest) != after:
                raise RuntimeError(f"Write failed: {name}")
        pending.unlink()
    except Exception:
        recover(root, allowed)
        raise
