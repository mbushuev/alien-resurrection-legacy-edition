"""Private USA 47635. All writes, including the deliberately bad copy, stay in fresh test folders."""
from pathlib import Path
import argparse
import hashlib
import shutil
import struct
import subprocess


def run(args, folder, keys):
    cmd = [args.exe, "--disc", args.cue, "--save-dir", ".", "--profile", "modern", "--loc", "ru",
           "--renderer", "hw", "--gpu-driver", args.driver, "--window-test", "--skip-intro",
           "--load-state", f"800:{args.state}", "--frames", "48000", "--trace-controls",
           "--overlay-keys", "47665:" + keys]
    with (folder/"run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=folder, check=True, timeout=180)
    report = (folder/"run.log").read_text(encoding="utf-8", errors="replace")
    assert "GPU device: "+args.driver in report and "frame 47635: Quick loaded" in report
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "state", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    args = parser.parse_args()
    for key in ("exe", "cue", "state"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    digest = hashlib.sha256(args.state.read_bytes()).hexdigest()
    if digest != "5db7575f0cfb5a31cec8df6f131c77747d09ef7870a12a81edfa4670c586f24d":
        parser.error("Use a private copy of the 47635 fixture")
    root = args.out
    root.mkdir()
    shutil.copyfile(args.state, root/"quicksave.state")
    save, load = "F2,Down,Return,", "F2,Down,Down,Return,"
    # Fill all nine slots, replace 01, then replace the old F5 twice.
    keys = (load+"SHOT,Escape,Escape,WAIT5," + (save+"Return,WAIT8,")*9 +
            save+"SHOT,Return,SHOT,Return,WAIT8," + (save+"Up,Return,Return,WAIT8,")*2 +
            load+"Right,SHOT,Return,Return,WAIT8," + load+"Down,Right,SHOT,Return,Return")
    assert len(keys.split(",")) <= 128
    report = run(args, root, keys)
    for i in range(10):
        count = 2 if i in (0, 1) else 1
        assert report.count(f"write {i} backup=0 success=1") == count, i
        filename = f"slot-{i:02}.state" if i else "quicksave.state"
        for ext in (["", ".bak"] if count == 2 else [""]):
            snap = root/(filename+ext)
            assert snap.read_bytes()[:8] == b"AR-STATE"
            raw = (root/(snap.name+".preview")).read_bytes()
            assert len(raw) == 24+320*180*4 and struct.unpack_from("<4I", raw)[2:] == (2,1)
            assert len(set(raw[24::4])) > 30
        if count == 2:
            assert f"read {i} backup=1 success=1" in report
            assert snap.read_bytes() != (root/filename).read_bytes()
    assert not list(root.glob("*.tmp"))
    print("All 10 slots, 12 previews and two backup loads passed.")
    # Exercise an unreadable primary, stale preview and an older state without an image.
    bad = root/"fault"
    bad.mkdir()
    for name in ("slot-01.state.bak", "slot-01.state.bak.preview", "slot-01.state.preview"):
        shutil.copyfile(root/name, bad/name)
    (bad/"slot-01.state").write_bytes(b"broken")
    shutil.copyfile(args.state, bad/"slot-02.state")
    shutil.copyfile(root/"slot-01.state.preview", bad/"slot-02.state.preview")
    report = run(args, bad, load+"Down,SHOT,Return,Down,SHOT,Up,Right,SHOT,Return,Return")
    assert "read 1 backup=1 success=1" in report and "read 1 backup=0" not in report
    assert (bad/"slot-01.state").read_bytes() == b"broken"
    assert hashlib.sha256(args.state.read_bytes()).hexdigest() == digest
    print("Invalid primary blocked, backup recovery passed.")


if __name__ == "__main__":
    main()
