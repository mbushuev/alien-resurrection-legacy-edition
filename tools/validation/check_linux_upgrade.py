"""Exercise an offline AppImage on an isolated copy of a pre-setup Linux build."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import time

GAME = "AlienResurrectionReborn"


def inventory(root):
    return {p.relative_to(root).as_posix(): [hashlib.sha256(p.read_bytes()).hexdigest(),
                                            oct(p.stat().st_mode & 0o777)]
            for p in root.rglob("*") if p.is_file() and ".reborn" not in p.relative_to(root).parts}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("old", type=Path, help="Pre-setup Linux executable")
    parser.add_argument("cue", type=Path)
    parser.add_argument("out", type=Path, help="New scratch directory on an executable volume")
    args = parser.parse_args()
    args.out.mkdir()
    target = args.out / "Reborn · предыдущая версия"
    target.mkdir()
    shutil.copy2(args.old, target/GAME)
    for folder in ("textures", "localization", "lib", "licenses"):
        if (args.old.parent/folder).is_dir():
            shutil.copytree(args.old.parent/folder, target/folder)
    (target/"config.ini").write_bytes(b"test profile\n")
    (target/"movies").mkdir()
    (target/"movies/user.dat").write_bytes(b"test file\n")
    (target/"README.txt").write_bytes(b"earlier release\n")
    before = inventory(target)
    state = target/".reborn/install.json"

    def run(name, *flags, valid=True):
        start = time.monotonic()
        result = subprocess.run([args.app.resolve(), "--target", target.resolve(), *flags],
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, timeout=600)
        (args.out/(name+".log")).write_text(result.stdout)
        print(name, f"{time.monotonic()-start:.3f}s", result.returncode, result.stdout.strip().splitlines()[-1], flush=True)
        if (result.returncode == 0) != valid:
            raise RuntimeError(result.stdout[-2000:])
        return result.stdout

    bad = args.out/"wrong.bin"
    bad.write_bytes(b"Invalid disc")
    run("invalid", "--disc", bad, valid=False)
    assert before == inventory(target) and not state.exists()
    run("upgrade", "--disc", args.cue.resolve())
    upgraded = inventory(target)
    assert upgraded[GAME][0] != before[GAME][0] and upgraded[GAME][1] == "0o755"
    assert all(upgraded[n] == before[n] for n in ("config.ini", "movies/user.dat"))
    assert (target/"ui_design/chrome/tracker_slim.png").is_file()
    assert (target/"localization/locales/ru.json").is_file()
    print(subprocess.check_output([target.resolve()/GAME, "--version"], text=True).strip())
    marker = state.read_bytes()
    assert "Reusing verified local objects" in run("repeat")
    assert marker == state.read_bytes() and upgraded == inventory(target)
    run("rollback", "--rollback")
    assert not state.exists() and before == inventory(target)
    assert not (target/".reborn/pending.json").exists()
    (args.out/"upgrade.json").write_text(json.dumps(dict(before=before, upgraded=upgraded,
                                        restored=inventory(target)), sort_keys=True, indent=2))
    print("Restored all", len(before), "previous files including modes. Unrelated files preserved.")


if __name__ == "__main__":
    main()
