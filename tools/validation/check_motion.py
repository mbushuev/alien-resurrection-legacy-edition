"""Private USA movement, pose, attack and leap checks. No installed saves are used."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import math
from pathlib import Path
import subprocess

# Each snapshot comes from an original-rate walk. Numbers denote level,
# section, refresh and object slot. Slots can be reused after a despawn.
CASES = (
    (7, 4, 2533, 9, 19, "animate"),
    (7, 8, 2400, 28, 15, "animate"),
    (7, 8, 2520, 29, 15, "animate"),
    (7, 8, 2520, 30, 12, "animate"),
    (7, 9, 2470, 7, 21, "animate"),
    (7, 9, 2602, 7, 21, "animate"),
    (7, 9, 2721, 7, 21, "animate"),
    (7, 9, 2721, 7, 21, "attack"),
    (7, 9, 2470, 7, 21, "pounce"),
    (7, 9, 2602, 7, 21, "pounce"),
    (7, 9, 2721, 7, 21, "pounce"),
    (7, 4, 2533, 9, 19, "leap"),
    (7, 9, 2622, 8, 19, "leap"),
    # An unimpeded leap. The 3100 snapshot freezes player damage
    # feedback mid-hit. Test that window on the live route instead.
    (8, 4, 3278, 13, 19, "hatch"),
)


def require(ok, why):
    if not ok:
        raise ValueError(why)


def records(lines, tag):
    return [tuple(map(int, line.split("] ")[1].split())) for line in lines if line.startswith(f"[I {tag:5}] ")]


def walk(args, route):
    level, section, mode = route
    name = f"L{level}S{section}-{mode}"
    work = args.out / name
    work.mkdir()
    dest = f"{section*256+level:x}:2"
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-actors", "--trace-av", "--trace-cd", "--show-fps",
           "--frames", "4600", "--press", "865:cross:8", "--poke", "874:a4612:"+dest,
           "--poke", "874:96bbe:"+dest, "--press", "1920:cross:6", "--stick", "2300:1000:128:0:128:128",
           "--press", "2890:r2:6", "--press", "3230:r2:6"]
    if mode == "stock":
        cmd += ["--original-rate"]
        for t in sorted({c[2] for c in CASES if c[:2] == route[:2]}):
            cmd += ["--dump-ram", f"{t}:{t}.bin"]
    if mode == "balance":
        cmd += ["--legacy-balance"]
    with (work / "run.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    lines = (work / "run.log").read_text(errors="replace").splitlines()
    game = records(lines, "game")
    av = records(lines, "av")
    actors = records(lines, "actor")
    require(len(av) == len(game) == 4600 and actors, name+" incomplete")
    require(all(0 <= f*566107-768*s <= 32*768 and not lost for f, _, s, _, lost in av), name+" audio")
    require(game[2209][6:8] == (level, section), name+" section")
    require((game[2209][1] == 32) == (mode == "stock"), name+" wrong timing")
    if mode != "stock":
        require(game[2599][4]-game[2399][4] >= 198, name+" update cadence")
    if mode == "stock":
        for lv, sec, t, i, kind, _ in CASES:
            if (lv, sec) == route[:2]:
                require(any(r[:3] == (t, i, kind) for r in actors), f"{name} missing slot {i} at {t}")
    distance = ""
    if (level, section) == (7, 9):
        warrior = [r for r in actors if r[1:3] == (7, 21) and r[0] >= 2400]
        require(len(warrior) > 72 and warrior[72][0]-warrior[0][0] == 72, name+" discontinuous path")
        distance = round((warrior[72][4]-warrior[0][4])/4096, 3)
        require(abs(distance-1034) < 6, name+" approach speed")
    if mode != "stock":
        ticks = {r[0]: r[5] for r in game if r[6:8] == (level, section) and r[8] == 0x10d4d8}
        if (level, section) == (7, 8):
            # Two independent DuckStation walks gave pose 6 targeting
            # 13 at tick 1096. Reject the old transition via 3/598.
            strike = next((r for r in actors if r[1:3] == (29, 15) and
                           1060 <= ticks.get(r[0], 0) <= 1110 and r[15] < 20), None)
            require(strike and (strike[15], strike[18]) == (6, 13)
                    and abs(ticks[strike[0]]-1096) <= 5, name+" soldier opening")
            follow = next((r for r in actors if r[1:3] == (29, 15) and
                           1198 <= ticks.get(r[0], 0) <= 1222 and r[15] < 10), None)
            require(follow and (follow[15], follow[18]) == (6, 13)
                    and abs(ticks[follow[0]]-1216) <= 5, name+" soldier follow-up")
        if (level, section) == (7, 9):
            require(any(r[0] in ticks and r[5] == 1100 and r[13] < 4100*4096 for r in game),
                    name+" player caught on the corner")
            require(any(1115 <= ticks.get(r[0], 0) <= 1130 and r[1:3] == (7, 21) and r[15] == 352
                        for r in actors), name+" opening warrior strike")
            follow = next((r for r in actors if r[1:3] == (7, 21) and
                           1188 <= ticks.get(r[0], 0) <= 1212 and (r[15] < 200 or r[15] >= 350)), None)
            require(follow and (follow[15], follow[18]) == (352, 426)
                    and abs(ticks[follow[0]]-1199) <= 4, name+" warrior second strike")
            actions = [(ticks[r[0]], r[3]) for r in records(lines, "mind")
                       if r[1:3] == (7, 21) and 1100 <= ticks.get(r[0], 0) <= 1300]
            starts = [(t, a) for (t, a), (_, prev) in zip(actions[1:], actions)
                      if a != prev and 9 <= a <= 15]
            require([a for _, a in starts[:3]] == [14, 14, 10]
                    and abs(starts[2][0]-1272) <= 10, name+" warrior sequence")
            runner = {ticks[r[0]]: r for r in actors if r[1:3] == (6, 21) and r[0] in ticks}
            for when, x, z in ((975, 2755, 3531), (1032, 2086, 3497), (1050, 1962, 3497)):
                pos = runner.get(when)
                require(pos and math.hypot(pos[4]/4096-x, pos[6]/4096-z) < 16,
                        name+f" second warrior approach at {when}")
            first = next(((ticks[r[0]], r[3]) for r in records(lines, "mind") if r[1:3] == (6, 21)
                          and ticks.get(r[0], 0) >= 1000 and 9 <= r[3] <= 15), None)
            require(first and first[1] == 15 and abs(first[0]-1085) <= 4, name+" second warrior opening")
            # DuckStation gave 32/168. At one decrement per refresh
            # the range check had almost expired (43/16).
            ai = next((r for r in records(lines, "mind") if r[1:3] == (7, 21)
                       and ticks.get(r[0]) == 1242), None)
            require(ai and abs((ai[9] >> 8)-32) <= 5 and abs((ai[10] & 255)-168) <= 5,
                    name+" warrior countdowns")
        if (level, section) == (8, 4):
            for slot in (12, 13):
                peak = max((r[5] for r in actors if r[1:3] == (slot, 19)
                            and 0 < ticks.get(r[0], 0) < 410), default=0)
                require(abs(peak/4096-651) < 3, name+f" egg launch {slot}")
            spawn = min(ticks[r[0]] for r in actors if r[0] in ticks and r[1:3] == (13, 19))
            require(abs(spawn-226) <= 2, name+" second egg timing")
            runner = [(ticks[r[0]], r[3]) for r in records(lines, "face")
                      if r[0] in ticks and r[11] == 12]
            leaps = [t for i, (t, state) in enumerate(runner)
                     if state == 6 and (not i or runner[i-1][1] != 6)]
            reference = (1435, 1615, 1815, 2015, 2215, 2415, 2596)
            require(len(leaps) >= len(reference) and all(abs(t-ref) <= 3 for t, ref in
                    zip(leaps, reference)), name+" attack sequence")
            high = max((r[5] for r in actors if r[1:3] == (12, 19)
                        and 1430 <= ticks.get(r[0], 0) <= 1500), default=0)
            require(abs(high/4096-351) < 3, name+" survivor leap")
            second = max((r[5] for r in actors if r[1:3] == (12, 19)
                          and 1610 <= ticks.get(r[0], 0) <= 1700), default=0)
            require(abs(second/4096-278) <= 16, name+" close contact leap")
            positions = [r for r in game if r[0] in ticks and r[5] > 500]
            moving = next((r[5] for r in positions if r[11:14:2] != positions[0][11:14:2]), 0)
            require(abs(moving-1066) <= 10, name+" scripted release")
    hits = [(y[0], x[9]-y[9]) for x, y in zip(game, game[1:]) if y[0] > 2200 and x[9] > y[9]]
    if mode == "legacy" and (level, section) == (7, 8):
        require(len(hits) >= 4 and abs(ticks[hits[0][0]]-1135) <= 4 and
                all(d == 36 and ticks[f]-ticks[hits[0][0]] == i*3
                    for i, (f, d) in enumerate(hits[:4])), name+" overheat cadence")
    if mode == "legacy" and (level, section) == (7, 9):
        require(len(hits) >= 4 and all(d == 983 and abs(ticks[f]-ref) <= 7
                for (f, d), ref in zip(hits, (1151, 1217, 1226, 1254))), name+" melee damage")
    if level == 8:
        if mode != "stock":
            reference = (1494, 1624, 1683, 1876, 2076, 2276, 2476, 2604)
            require(len(hits) >= len(reference) and all(abs(ticks.get(f, 0)-ref) <= 3
                    for (f, _), ref in zip(hits, reference)), name+" contact timing")
        require(hits and hits[0][1] == (410 if mode == "balance" else 491), name+" contact damage")
    return [name, distance, len(hits), *(hits[0] if hits else ("", "")), game[4209][9],
            game[2599][4]-game[2399][4], av[2599][1]-av[2399][1]]


def replay(args, case):
    level, section, t, slot, kind, mode = case
    source = args.out / f"L{level}S{section}-stock" / f"{t}.bin"
    name = f"L{level}S{section}-{t}-{slot}-{mode}"
    cmd = [args.guest, args.track, mode, source.resolve(), str(slot)]
    path = args.out / (name+".log")
    with path.open("xb") as log:
        subprocess.run(cmd, cwd=args.out, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=20)
    lines = path.read_text(errors="replace").splitlines()

    def data(tag):
        return [tuple(map(int, line.split()[1:])) for line in lines if line.startswith(tag+" ")]

    def by_step(tag, step):
        return [r[1:] for r in data(tag) if r[0] == step]

    def matching_events(tag):
        base, fast = (by_step(tag, step) for step in (2, 1))
        require(base and len(base) == len(fast), name+" event count")
        for (u, a), (v, b) in zip(base, fast):
            require(a == b and 0 <= u-v <= 1, name+" event order or timing")
        return base, fast

    if mode == "animate":
        base, fast = matching_events("event")
        joints, matched, moving, between = data("pose")[0]
        require(0 < moving <= matched and between == moving, name+" intermediate poses")
        require(joints >= 2 and matched == fast[-1][0]//2 and base[-1][1] == 0, name+" poses")
        return [name, kind, joints, matched, len(base), base[-1][0], fast[-1][0], "", "", "", "", moving, between]
    if mode == "attack":
        base, fast = matching_events("hit")
        require(base == fast == [(20, 5)], name+" melee timing")
        return [name, kind, "", "", len(base), base[0][0], fast[0][0], "", "", "", "", "", ""]

    def arc(step):
        a = by_step("actor", step)
        peak = max(a, key=lambda x: x[2])
        height = (peak[2]-a[0][2])/4096
        span = math.hypot(a[-1][1]-a[0][1], a[-1][3]-a[0][3])/4096
        # A low ceiling can hold the actor for several ticks. Compare
        # first arrival within 1/64 unit of the highest point.
        top = next(x[0] for x in a if peak[2]-x[2] <= 64)
        return a[-1][0], top, height, span

    if mode == "hatch":
        require([r[:7] for r in by_step("actor", 2)] == [r[:7] for r in by_step("actor", 1)],
                name+" single-tick launch position or velocity")
    end, top, height, span = arc(2)
    end60, top60, height60, span60 = arc(1)
    require(height > 75 and abs(height-height60) <= .25 and abs(top-top60) <= 1, name+" apex")
    require(abs(end-end60) <= 2 and abs(span-span60) <= max(5, span*.012), name+" landing")
    return [name, kind, "", "", "", end, end60, round(height, 3), round(height60, 3),
            round(span, 3), round(span60, 3), "", ""]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "guest", "cue", "track", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=1)
    args = parser.parse_args()
    for key in ("exe", "guest", "cue", "track"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    routes = [(lv, sec, mode) for lv, sec in sorted({c[:2] for c in CASES}) for mode in ("stock", "legacy")]
    routes.append((8, 4, "balance"))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool, (args.out / "routes.csv").open("x", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["case", "x_72", "hp_losses", "first_loss", "first_damage", "hp_4210", "updates_200", "flips_200"])
        live = {}
        for row in pool.map(lambda route: walk(args, route), routes):
            live[row[0]] = row[3]
            writer.writerow(row)
            out.flush()
            print(*row, flush=True)
    # Compare against a fresh original-rate walk. The actor can choose
    # a different attack, so check the observed HP loss separately from
    # the deterministic animation/contact tests below.
    for room in ("L7S8", "L7S9"):
        first, current = live[room+"-stock"], live[room+"-legacy"]
        require(first and current and abs(first-current) <= 20, room+" pursuit timing drift")
    with (args.out / "motion.csv").open("x", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["case", "type", "joints", "matched", "events", "ticks_reference", "ticks_60",
                         "height_reference", "height_60", "travel_reference", "travel_60", "moving", "between"])
        for case in CASES:
            row = replay(args, case)
            writer.writerow(row)
            print(*row, flush=True)


if __name__ == "__main__":
    main()
