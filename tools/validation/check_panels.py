"""Check all 50 USA lift panels on a local playable build with scripted inputs."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
import subprocess

from check_waves import scan
from check_motion import records, require


def templates(track):
    panels = []

    def collect(name, room, buf, pos):
        obj = struct.unpack_from('<H', buf, pos+36)[0]
        if obj not in (138, 139):
            return
        x, y, z = struct.unpack_from('<iii', buf, pos+4)
        direction = struct.unpack_from('<h', buf, pos+18)[0]
        link, sec, other = struct.unpack_from('<hhh', buf, pos+42)
        panels.append((int(name[1:3]), int(name[4:6]), room, obj, link, sec, other, direction, x, y, z))

    with track.open('rb') as f:
        count, _ = scan(f, collect)
    require(count == 111 and len(panels) == 50 and len({p[:3] for p in panels}) == 50, "USA panel layout")
    return panels


def name(panel):
    return '%02d%02d-%02d' % panel[:3]


def run(args, panel):
    lv, sec, room, obj, link, other, dest, direction, x, y, z = panel
    tag = name(panel)
    work = args.out / tag
    work.mkdir()
    # The lower switch is despawned on direct entry. Ride down first.
    returning = tag == '0804-12'
    if returning:
        _, _, room, _, _, _, _, direction, x, y, z = args.upper
    face = (direction + 2048) % 4096
    dx, dz = [(0, 1), (1, 0), (0, -1), (-1, 0)][direction//1024]
    level = '%x:2' % (256*sec+lv)
    at = 2740 if lv == 8 and sec == 4 else (1850 if (lv, sec) == (3, 4) else 2110)
    use = at + (160 if at == 1850 else 80)
    if returning:
        use += 450
    # A facehugger can grab the player immediately after the L11 ride.
    end = use + (1920 if tag == '1109-04' else 820)
    cmd = [args.exe, '--disc', args.cue, '--headless', '--save-dir', '.', '--profile', 'legacy',
           '--skip-intro', '--trace-actors', '--trace-av', '--show-fps', '--frames', str(end),
           '--press', '865:cross:8', '--poke', '874:a4612:'+level, '--poke', '874:96bbe:'+level,
           '--press', '1920:cross:6', '--press', f'{use}:r2:8', '--press', f'{use+142}:r2:6',
           '--stick', f'{end-200}:65:128:255:128:128', '--stick', f'{end-110}:70:255:128:128:128']
    if tag == '1109-04':
        cmd += ['--stick', f'{end-350}:90:128:0:128:128', '--stick', f'{end-255}:48:0:128:128:128']
    if returning:
        cmd += ['--press', f'{at+80}:r2:8']
    if args.restore:
        # Capture after the call to move starts. Rewind from the far
        # side, including the second R2 press and any section load.
        cmd += ['--save-state', f'{use+40}:trip.state', '--load-state', f'{use+365}:trip.state']
    if args.stock:
        cmd.append('--original-rate')
    # Some direct entrances put the player in front of live enemies.
    # Isolate access to the panel without modifying the enemy code.
    extra_hp = tag in ('0304-16', '0304-15', '0304-14', '0706-19', '0305-04', '0604-08',
                       '0303-22', '0608-03', '0804-12', '0804-05', '0709-16')
    if extra_hp:
        cmd += ['--poke', '1770:10d620:7fff:2']
    for addr, value, size in [(0x10d508, x+(dx*89 << 12), 4), (0x10d50c, y+(36 << 12), 4),
                              (0x10d510, z+(dz*89 << 12), 4), (0x10d516, face, 2), (0x10d61e, room, 2)]:
        cmd += ['--poke', f'{at}:{addr:x}:{value & 0xffffffff:x}:{size}']
    with (work/'run.log').open('xb') as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, timeout=300, check=True)
    return measure(work, panel, use, end, extra_hp, args.restore)


def measure(work, panel, use, end, extra_hp, restore=False):
    tag = name(panel)
    lv, sec, room, obj, link, other, dest = panel[:7]
    dst_sec = other if obj == 138 and link >= 0 else sec
    dst_room = room if link < 0 else (dest if obj == 138 else link)
    lines = (work/'run.log').read_text(errors='replace').splitlines()
    replay = []
    if restore:
        loads = [i for i, line in enumerate(lines) if '[I state] loaded ' in line]
        require(len(loads) == 1, tag+' missing restore')
        split = loads[0]
        before, after = lines[:split], lines[split:]
        first, second = records(before, 'game'), records(after, 'game')
        require(first and second, tag+' missing timeline')
        start, stop = second[0][0], first[-1][0]
        require(use < start <= use+100 and stop >= use+315, tag+' missed trip')
        # A restore repeats the same refresh numbers. Compare both
        # copies, then pass the restored timeline to the arrival checks.
        fields = []
        for label in ('game', 'lift', 'arms'):
            a = [r for r in records(before, label) if r[0] >= start]
            b = [r for r in records(after, label) if r[0] <= stop]
            fields.append(int(bool(a) and a == b))
        replay = [start-use-1, stop-start+1, *fields]
        game = first[:start-1] + second
        lift_rows = [r for r in records(before, 'lift') if r[0] < start] + records(after, 'lift')
    else:
        game, lift_rows = records(lines, 'game'), records(lines, 'lift')
    require([r[0] for r in game] == list(range(1, end+1)), tag+' missing frame')
    lifts = [r for r in lift_rows if r[0] >= use and r[3] == r[7]]
    origin = [r for r in lifts if r[3] == room and r[2] == obj and r[0] < use+260]
    travel = [r[0] for r in origin if r[5] == 4 and r[8]]
    landed = [r[0] for r in lifts if r[3] == dst_room and r[5] == 0 and r[8:10] == (0, 0)
              and game[r[0]-1][6:8] == (lv, dst_sec)]
    arrived = min(landed, default=0)
    moved = len({r[11:14:2] for r in game[-350 if tag == '1109-04' else -200:]})
    if restore and link >= 0:
        # The destination panel can take over while the screen is black.
        require(any(r[0] == start-1 and r[8] for r in lifts), tag+' save outside travel')
    status = (all(replay[2:]) and origin and arrived and game[-1][6:8] == (lv, dst_sec)
              and ((link < 0 and not travel) or (travel and max(travel) < arrived))
              and game[-1][9] > 0 and moved > 10 and lifts[-1][8:10] == (0, 0))
    return [tag, obj, dst_sec, dst_room, int(extra_hp), min(travel)-use if travel else '',
            arrived-use if arrived else '', moved, game[-1][9], *replay, 'pass' if status else 'review']


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ('exe', 'cue', 'track', 'out'):
        parser.add_argument(key, type=Path)
    parser.add_argument('cases', nargs='*', help="e.g. 0804-12")
    parser.add_argument('--restore', action='store_true', help='rewind and compare the entire transfer')
    parser.add_argument('--stock', action='store_true')
    parser.add_argument('--jobs', type=int, choices=range(1, 5), default=2)
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    panels = templates(args.track)
    args.upper = next(p for p in panels if name(p) == '0804-05')
    if args.cases:
        panels = [p for p in panels if name(p) in args.cases]
        require(len(panels) == len(args.cases), "Unknown or duplicate panel")
    args.out.mkdir()
    failed = []
    with ThreadPoolExecutor(args.jobs) as pool, (args.out/'panels.csv').open('x', newline='') as out:
        writer = csv.writer(out, lineterminator='\n')
        extra = ['saved_at', 'replayed', 'same_game', 'same_lift', 'same_arms'] if args.restore else []
        writer.writerow(['panel', 'type', 'expected_section', 'expected_room', 'extra_hp', 'trip_start',
                         'arrival', 'distinct_xz', 'end_hp', *extra, 'status'])
        for row in pool.map(lambda p: run(args, p), panels):
            if row[-1] != 'pass':
                failed.append(row[0])
            writer.writerow(row)
            out.flush()
            print(*row, flush=True)
    require(not failed, "Review " + ', '.join(failed))


if __name__ == '__main__':
    main()
