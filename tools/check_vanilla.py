"""Run ARLE's interpreted USA smoke tests in a NEW, explicit scratch directory.

Keep the run folder until its results have been recorded. No UI, audio or host input.
"""
import argparse
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import sys


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def drive_start(log, lba, command="06"):
    for line in log.splitlines():
        if line.startswith("[I drive]"):
            frame, cmd, _, target, _ = line.split("] ")[1].split()
            if cmd == command and int(target) == lba:
                return int(frame)
    raise RuntimeError(f"Missing drive command {command} at LBA {lba}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("work", type=Path)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    cue = args.cue.resolve(strict=True)
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    report = work / "report.txt"

    def record(line):
        print(line, flush=True)
        with report.open("a", encoding="utf-8") as out:
            print(line, file=out)

    def run(name, *options, profile="data", status=0):
        dest = work / profile
        dest.mkdir(exist_ok=True)
        cmd = [str(exe), "--headless", "--save-dir", str(dest), "--disc", str(cue), *options]
        proc = subprocess.run(cmd, cwd=work, capture_output=True, timeout=120)
        output = (proc.stdout + proc.stderr).decode("utf-8", errors="replace").replace("\r\n", "\n")
        (work / (name + ".log")).write_text(output, encoding="utf-8")
        record(f"{name} exit {proc.returncode} (expected {status})")
        require(proc.returncode == status, output[-800:])
        return output

    version = run("version", "--version")
    record(version.splitlines()[0])
    require("Alien Resurrection: Legacy Edition v" in version, "missing build ID")

    reset = run("vanilla-preset", "--profile", "legacy", "--pgxp-depth", "--msaa", "4",
                "--extra-ammo", "--automap", "--cpu-speed", "300", "--sprint-speed", "200",
                "--enemy-damage", "75", "--aspect", "16:9", "--fov", "80",
                "--profile", "vanilla", "--frames", "10", profile="clean")
    require("Profile Vanilla, Extras 0, PGXP CPU 0 cull 0 cache 0 depth 0" in reset and
            "CPU 100%, aspect 1.333, scale 1x, PGXP 0, HD 0, extra ammo 0" in reset and
            "sprint 100%, flashlight lock 0, map 0" in reset, "preset leaked game or renderer changes")

    # Synthetic raw PS1 card with a header, empty directory and an unused test byte.
    data = bytearray(131072)
    data[:2] = b"MC"
    data[127] = ord("M") ^ ord("C")
    for pos in range(128, 16 * 128, 128):
        data[pos] = data[pos + 127] = 0xA0
        data[pos + 8:pos + 10] = b"\xff\xff"
    data[-1] = 123
    card = work / "source.mcd"
    dest = work / "data" / "memcard0.mcr"
    card.write_bytes(data)
    run("import", "--import-card", str(card))
    require(dest.read_bytes() == data == card.read_bytes(), "card copy mismatch")
    other = work / "other.mcr"
    other.write_bytes(data[:-1] + b"X")
    run("occupied", "--import-card", str(other), status=1)
    require(dest.read_bytes() == data, "existing slot changed")
    bad = work / "bad.mcd"
    bad.write_bytes(b"MC")
    run("short", "--import-card", str(bad), profile="invalid", status=1)
    data[127] ^= 1
    bad.write_bytes(data)
    run("checksum", "--import-card", str(bad), profile="invalid", status=1)
    corrupt = work / "invalid" / "memcard0.mcr"
    require(not corrupt.exists(), "bad import created a file")
    corrupt.write_bytes(b"MC")
    invalid = run("protect", "--frames", "600", profile="invalid", status=1)
    require("refusing to replace" in invalid and corrupt.read_bytes() == b"MC",
            "damaged card was not protected")

    def shots(prefix, frames):
        return [v for n in frames for v in ("--shot", f"{n}:{prefix}-{n}.png")]

    boot = run("boot", "--show-fps", "--trace-av", "--trace-cd", "--frames", "9700",
               *shots("boot", [300, 1200, 2400, 3500, 9400]), profile="boot")
    for marker in ("SLUS-00633", "4 tracks", "active module: SLUS_006.33",
                   "active module: ALIEN.BIN", "reached frame limit 9700",
                   "CPU 100%, aspect 1.333, scale 1x, PGXP 0, HD 0, extra ammo 0",
                   "sprint 100%, flashlight lock 0, map 0, quick save 0, flash limiter 0",
                   "direct sticks 0, mouse look 0, skip intro 0"):
        require(marker in boot, "boot missing " + marker)

    require("Profile Vanilla, Extras 0, PGXP CPU 0 cull 0 cache 0 depth 0" in boot, "default profile")
    require("SLUS_006.33 active 1" in boot and "ALIEN.BIN active 2" in boot,
            "nontechnical hooks active in the original profile")
    # Measure guest audio against video throughout the boot. The SPU
    # publishes 32 stereo frames at a time, at 768 CPU cycles per sample.
    trace = [list(map(int, line.split("] ")[1].split())) for line in boot.splitlines()
             if line.startswith("[I av ")]
    require(len(trace) == 9700 and all(frame == i and -1 <= frame * 566107 - mixed * 768 <= 32 * 768
                                       and queued == -1 and dropped == 0
                                       for i, (frame, _, mixed, queued, dropped) in enumerate(trace, 1)),
            "audio sample clock drift, missing vblank or unexpected live output")
    movie = drive_start(boot, 60685, "1B")
    end = drive_start(boot, 58044)
    require(abs(end - movie - 6673) <= 6, "film duration outside reference window")
    # Skip transitions and count one-refresh intervals between display swaps.
    changes = [f for f, flips, *_ in trace if movie + 60 < f < end - 120
               and flips != trace[f - 2][1]]
    singles = sum(b == a + 1 for a, b in zip(changes, changes[1:]))
    record(f"Film refreshes {end - movie}, interior swaps {len(changes)}, single-refresh gaps {singles}")
    require(3150 < len(changes) < 3300 and singles < 20, "unexpected film delivery cadence")

    # Wait through the BIOS card scan and the CD seeks before accepting New Game.
    level = run("level", "--trace-cd", "--skip-intro", "--press", "850:cross:6",
                "--stick", "3100:120:128:0:128:128", "--dump-ram", "2950:room.raw",
                "--show-fps", "--frames", "3600", *shots("level", [850, 1050, 2950, 3250, 3450]),
                profile="level")
    require("reached frame limit 3600" in level, "incomplete level run")
    # Sound bank transfers overlap a CD pause. Compare with the recorded
    # NTSC reference allowing one refresh for the phase of each pair.
    menu_gap = drive_start(boot, 33565) - drive_start(boot, 33560)
    bank_gap = drive_start(level, 16283) - drive_start(level, 16145)
    record(f"Menu read gap {menu_gap}, level sound bank gap {bank_gap} refreshes")
    require(abs(menu_gap - 10) <= 1 and abs(bank_gap - 65) <= 1, "unexpected CD restart timing")
    ram = (work / "room.raw").read_bytes()
    player = struct.unpack_from("<I", ram, 0xA49E8)[0] & 0x1FFFFF
    record(f"USA invert Y {ram[0x96BCA]}, player pointer {player:#x}")
    require(ram[0x96BCA] == 1 and 0x10000 < player < len(ram) - 0x148, "unexpected USA game state")
    for line in level.splitlines():
        if line.startswith("[I fps") and int(line.split("frame ")[1].split(":")[0]) >= 2950:
            record(line)
    for png in sorted(work.glob("*.png")):
        record(f"{png.name} {sha256(png.read_bytes()).hexdigest()}")

    # Explicit state commands work independently of the default F5/F9 toggle.
    saved = run("state-write", "--skip-intro", "--frames", "980", "--save-state",
                "755:test.state", "--save-state", "810:test.state", "--shot", "960:first.png")
    require(saved.count("saved test.state") == 2, "state creation/replacement failed")
    loaded = run("state-read", "--skip-intro", "--show-fps", "--frames", "980", "--load-state",
                 "690:test.state", "--shot", "960:second.png")
    require("loaded test.state" in loaded and
            (work / "first.png").read_bytes() == (work / "second.png").read_bytes(),
            "state playback mismatch")

    # Counter deltas must never span a quick load.
    after = loaded.split("loaded test.state", 1)[1]
    samples = [float(line.split("game ")[1].split()[0]) for line in after.splitlines()
               if line.startswith("[I fps")]
    require(samples and all(0 <= fps <= 60 for fps in samples), "stale FPS counters")

    flags = run("opt-in", "--skip-intro", "--frames", "120", "--automap",
                "--extra-ammo", "--limit-flashes", "--infinite-flashlight", "--cpu-speed", "300")
    require("ALIEN.BIN active 8" in flags, "missing opt-in hooks")
    require("CPU 300%" in flags and "extra ammo 1" in flags and
            "flashlight lock 1, map 1, quick save 0, flash limiter 1" in flags, "options missing")
    require("loaded " in flags and "memcard0.mcr" in flags, "import not read")
    require(card.read_bytes() == dest.read_bytes(), "source or slot changed during boot")
    record("PASS")


if __name__ == "__main__":
    try:
        main()
    except (RuntimeError, OSError, subprocess.TimeoutExpired) as exc:
        sys.exit(str(exc))
