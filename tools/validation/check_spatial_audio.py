"""Private NTSC-U acoustic regression. Uses an empty output tree and the user's disc."""
import argparse
import array
import math
from pathlib import Path
import subprocess
import wave


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def capture(exe, cue, folder, args):
    folder.mkdir()
    cmd = [exe, "--disc", cue, "--no-launcher", "--save-dir", ".", "--renderer", "hw",
           "--gpu-driver", "vulkan", "--headless", "--profile", "reborn", "--skip-intro", "--scale", "1"]
    with (folder / "run.log").open("wb") as log:
        subprocess.run(cmd + args.split(), cwd=folder, stdout=log, stderr=subprocess.STDOUT,
                       timeout=180, check=True)


def measure(folder, mode, start, end):
    lines = (folder / "run.log").read_text(errors="replace").splitlines()

    def rows(tag):
        return [s[10:].split() for s in lines if s.startswith(f"[I {tag:5}] ")]

    game, av = rows("game"), rows("av")
    require(game and av and av[-1][0] == "3010" and not any(int(r[4]) for r in av),
            f"{folder} trace incomplete or audio drops")
    with wave.open(str(folder / "audio.wav")) as audio:
        require(audio.getparams()[:4] == (2, 2, 44100, int(av[-1][2])), "SPU sample count")
        pcm = array.array("h", audio.readframes(audio.getnframes()))
    peak = max(map(abs, pcm))
    levels = [list(map(float, r[-4:])) for r in rows("space") if start <= int(r[0]) < end]
    require(len(levels) >= 45, f"Insufficient level measurements in {folder}")
    dry, early, late, wet = [sum(x*x for x in col) for col in zip(*levels)]
    db = 10*math.log10(wet/dry)
    walls = rows("walls")
    if mode:
        require(0 < peak < 32767 and -14 < db < -5, f"Check room level in {folder}")
        require(early/dry > .004 and late/dry > .01, "Missing first reflections or late decay")
        require(len(walls) > 200 and len({tuple(r[1:7]) for r in walls}) > 15, "Frozen room")
    else:
        require(not early and not walls, "Unexpected host reflections in Classic")
    positions = rows("hrtf")
    require(bool(positions) == (mode == 2), f"Incorrect HRTF routing in {folder}")
    alive = {r[0]: int(r[8]) for r in game if int(r[9]) > 0}
    directions = {}
    for r in positions:
        if r[14] not in alive:
            continue
        require(int(r[-3], 16) != alive[r[14]], "Player is spatialized against own head")
        x, y, z = map(float, r[7:10])
        az = math.degrees(math.atan2(x, z))
        el = math.degrees(math.atan2(-y, math.hypot(x, z)))
        directions.setdefault(int(r[-1]), []).append((az, el))
    print(folder.name, "peak", peak, "room/dry %.2f dB" % db, "probes", len(walls),
          "frames", len(av), "samples", av[-1][2], flush=True)
    return (game, av, rows("actor"), rows("arms"), rows("eye")), directions


def check_paths(folder, label, mode):
    lines = (folder / "run.log").read_text(errors="replace").splitlines()

    def rows(tag):
        return [s[10:].split() for s in lines if s.startswith(f"[I {tag:5}] ")]

    paths, keys = rows("path"), rows("emit")
    if mode == 0:
        require(not paths and not keys, "Host propagation active in Classic")
        return
    require(paths and keys, "Missing sound path or key-on diagnostics")
    if label.startswith("907-"):
        alien = [r for r in paths if r[4] == "21" and 2400 < int(r[0]) < 2848]
        require(any(float(r[8]) == 1 and float(r[9]) > 0 for r in alien), "Missing closed hatch")
        require(any(0 < float(r[8]) < 1 for r in alien), "Missing moving hatch")
        require(any(r[6] == r[7] != "-1" and float(r[8]) == float(r[9]) == 0 for r in alien),
                "Alien never reached a clear path")
        require(any(r[4] == "19" for r in paths), "Missing facehugger")
    if label.startswith("retreat"):
        # Follow a single stationary world emitter while the listener approaches,
        # backs off and approaches again. The fast path must not treat a moving
        # door as fully open on the first frame of the animation.
        events = []
        for r in paths:
            if r[3] != "10e88c" or int(r[0]) < 2201:
                continue
            door = float(r[8])
            state = "closed" if door == 1 else "open" if door == 0 else "moving"
            if not events or state != events[-1]:
                events.append(state)
        require(events == ["closed", "moving", "open", "moving", "closed", "moving", "open"],
                f"Unexpected door sequence {events}")
        motor = [r for r in paths if r[4] == "245"]
        require(motor and all(float(r[8]) == 0 for r in motor), "Motor blocked by own panel")
    if label.startswith("pistol"):
        shots = [r for r in keys if r[2] == "537e" and r[6:8] == ["1", "1"]]
        ammo = {r[0]: r[2] for r in rows("arms")}
        require(len(shots) == 3 and ammo["2305"] == "12" and ammo["2650"] == "9",
                "Pistol shot, reverb send or ammunition mismatch")
        require(any(r[4] == "240" for r in paths), "Missing secondary sounds")
    if label.startswith("marine"):
        require(any(r[2] == "63b2" and r[4] == "15" and r[6] == "1" for r in keys),
                "Missing marine gunfire")
        require(any(r[4] == "15" and 0 < float(r[9]) < .8 for r in paths), "Missing corner route")


def check_listener(exe, cue, root):
    # A persistent room source in 3.1 changes gains as the camera turns.
    # Compare only the section with that loop and no point emitters.
    def turn(label, section, mode, action):
        folder = root / label
        capture(exe, cue, folder,
                f"--trace-spatial --trace-av --trace-actors --audio-mode {mode} --wav audio.wav "
                f"--frames 2760 --press 865:cross:8 --poke 874:a4612:{section}:2 "
                f"--poke 874:96bbe:{section}:2 --press 1920:cross:6 {action}")
        log = (folder/"run.log").read_text(errors="replace").splitlines()
        return {key: [r[10:].split() for r in log if r.startswith(f"[I {key:5}] ")]
                for key in ("av", "walls", "hrtf", "bed")}

    fight = turn("fight", "907", 2, "--no-pgxp --stick 2300:650:128:0:128:128")
    warriors = [r for r in fight["hrtf"] if r[-1] == "21"]
    az = [abs(math.degrees(math.atan2(float(r[7]), float(r[9])))) for r in warriors]
    require(len(fight["walls"]) > 200 and az and min(az) < 70 and max(az) > 120,
            "Missing listener or directional enemy tracking with PGXP off")
    action = "--mouse 2240:60:42:0 --mouse 2440:60:-42:0"
    stereo = turn("bed1", "103", 1, action)
    ears = turn("bed3", "103", 2, action)
    require(ears["bed"] == stereo["bed"] and len({tuple(r[-2:]) for r in ears["bed"]}) > 15,
            "Missing dynamic game stereo gains in 3.1")
    require(not ears["hrtf"], "A room loop received a point-source ear filter")
    for run in (fight, stereo, ears):
        require(run["av"] and run["av"][-1][0] == "2760" and not any(int(r[4]) for r in run["av"]),
                "Camera replay incomplete or dropped samples")
    require(stereo["av"] == ears["av"] and
            (root/"bed1/audio.wav").read_bytes() == (root/"bed3/audio.wav").read_bytes(),
            "Binaural changed the isolated stereo bed")
    print("Room loop retained, enemy tracking without PGXP OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "cue", "output"):
        parser.add_argument(name, type=Path)
    opt = parser.parse_args()
    exe, cue = opt.exe.resolve(strict=True), opt.cue.resolve(strict=True)
    root = opt.output.resolve()
    root.mkdir()

    def replay(section, label, mode, extra='', steps=None):
        folder = root / label
        if steps is None:
            steps = 302 if section == "101" else 650
        capture(exe, cue, folder, f"--audio-mode {mode} --trace-av --trace-actors --trace-spatial "
                f"--wav audio.wav --frames 3010 --load-state 800:../{section}/entry.state "
                f"--stick 2300:{steps}:128:0:128:128 {extra}")
        check_paths(folder, label, mode)
        return measure(folder, mode, 2300, 2602 if section == "101" else 2850)

    for section in ("907", "101", "807"):
        capture(exe, cue, root / section, f"--audio-mode 2 --frames 2220 --press 865:cross:8 "
                f"--poke 874:a4612:{section}:2 --poke 874:96bbe:{section}:2 "
                "--press 1920:cross:6 --save-state 2200:entry.state")
        if section == "807":
            for mode in (1, 2):
                _, dirs = replay(section, f"marine-{mode}", mode, "--press 2530:r1:40")
                if mode == 2:
                    require(15 in dirs, "Missing marine")
            continue
        reference = None
        for mode in range(3):
            trace, dirs = replay(section, f"{section}-{mode}", mode)
            if reference is None:
                reference = trace
            require(trace == reference, "Mixer changed gameplay, damage or A/V trace")
            if section == "907" and mode == 2:
                require(any(abs(az) > 165 for az, _ in dirs[21]), "Missing rear attack")
                require(any(abs(az) < 70 for az, _ in dirs[21]), "Missing frontal approach")
                require(any(0 < int(r[9]) < 4096 for r in trace[0]), "No damage in live fight")

    for label, section, extra, steps in (
        ("retreat", "101", "--stick 2400:185:128:255:128:128 --stick 2680:160:128:0:128:128", 88),
        ("pistol", "907", "--press 2370:r1:6 --press 2425:r1:6 --press 2630:r1:6", 650),
    ):
        a, _ = replay(section, label + "-1", 1, extra, steps)
        b, _ = replay(section, label + "-2", 2, extra, steps)
        require(a == b, f"Mixer affected {label} replay")

    _, dirs = replay("907", "turn", 2, "--mouse 2570:18:27:0 --press 2630:r1:6")
    require(max(el for _, el in dirs[19]) > 60, "Missing elevated facehugger")
    # Controlled height only. Move slot 7 in the disposable replay while its AI runs.
    # Start just after the first voice key-on so the sound keeps playing.
    height = " ".join(f"--poke {2483+i}:{0x10dc9c+4*k:x}:{value << 12:x}:4"
                      for i in range(10) for k, value in enumerate((1930, 330, 4561-i*3)))
    _, dirs = replay("907", "height", 2, height)
    require(sum(el > 60 for _, el in dirs[21]) >= 3, "Missing overhead warrior")
    check_listener(exe, cue, root)
    print("Acoustic checks passed")


if __name__ == "__main__":
    main()
