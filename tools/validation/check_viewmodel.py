"""Private USA mouse-turn regression for all eight first-person weapon slots."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess

from check_combat import START, equip, require
from weapon_routes import LOADOUT


def walk(args, slot):
    work = args.out / f"slot{slot}"
    work.mkdir()
    # WADs only load a subset of the eight models. Select a room where
    # the tested slot has a mesh and the player has control.
    section = f"{LOADOUT[slot][0]:x}"
    startup = [a.replace(":807:", ":"+section+":") for a in START]
    # L06S07 begins with the pulse rifle. The inventory fixture
    # already selects the launcher there, so omit the extra cycle.
    selection = equip(slot)
    if slot == 5:
        selection = selection[:-2]
    cmd = [args.exe, "--disc", args.cue, "--headless", "--profile", "legacy", "--save-dir", ".",
           "--renderer", "hw", "--gpu-driver", "vulkan", "--skip-intro", "--trace-game", "--trace-pgxp", "--aspect", "16:9",
           "--frames", "2350", *startup, *selection, "--mouse", "2180:45:4:0",
           "--mouse", "2225:45:0:3", "--press", "2280:r1:6"]
    path = work / "run.log"
    with path.open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    lines = path.read_text(errors="replace").splitlines()

    def records(tag):
        return [tuple(map(int, l.split("] ")[1].split())) for l in lines if l.startswith(f"[I {tag:5}] ")]

    poses = records("pose")
    steady = [r for r in poses if 2180 <= r[0] < 2270]
    arms = [r for r in records("arms") if 2180 <= r[0] < 2270]
    raw = len({r[1:4] for r in steady})
    local = len({r[4:] for r in steady})
    shot = len({r[4:] for r in poses if 2280 <= r[0] <= 2340})
    mesh = [r for r in records("mesh") if 2180 <= r[0] < 2270]
    require([r[0] for r in mesh] == list(range(2180, 2270)), f"slot {slot} missing weapon pass")
    require(min(r[1] for r in mesh) > 0, f"slot {slot} empty mesh")
    require(len({r[1:4] for r in mesh}) == 1, f"slot {slot} mesh changed during turn")
    views = len({r[4] for r in mesh})
    print(slot, len(arms), len(steady), raw, local, shot, *mesh[0][1:3], views, flush=True)
    require(views == 1, f"slot {slot} weapon vertices moved during turn")
    require(len(arms) == 90 and all(r[1] == 48+slot for r in arms), f"slot {slot} not equipped")
    require(len({r[0] for r in steady}) == 90 and raw > 1, f"slot {slot} missing transform or turn")
    require(local == 1, f"slot {slot} idle root moved")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("out", type=Path, help="new directory for private logs")
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=1)
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(), args.cue.resolve()
    args.out.mkdir()
    print("slot frames matrices original_roots corrected_roots firing_roots vertices child_vertices idle_meshes")
    with ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(lambda slot: walk(args, slot), range(8)))


if __name__ == "__main__":
    main()
