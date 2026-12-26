"""Summarize duck_encounters and check_motion logs and optional 4x visibility captures."""
import argparse
import csv
from pathlib import Path

from check_motion import records, require
from check_occlusion import POSES


def encounter(path, lv, sec, engine):
    lines = path.read_text(errors="replace").splitlines()
    game = [r for r in records(lines, "game") if r[8] == 0x10d4d8 and r[6:8] == (lv, sec)]
    require(game and game[-1][5] >= 1100, f"{path} missing encounter")
    ticks = {r[0]: r[5] for r in game}
    actors = [r for r in records(lines, "actor") if r[0] in ticks]
    hits = [(cur[5], prev[9]-cur[9]) for prev, cur in zip(game, game[1:])
            if cur[5] > 500 and cur[9] < prev[9]]

    def pose(slot, after, codes):
        return next(((ticks[r[0]], r[15]) for r in actors
                     if r[1] == slot and ticks[r[0]] > after and r[15] in codes), ("", ""))

    first = second = ("", "")
    move = x = z = h1 = h2 = ""
    if lv == 8:
        # A slot can be reused. Split the launches by their time windows.
        move = next((r[5] for r in game if r[5] > 500 and r[11:14:2] != game[10][11:14:2]), "")
        h1, h2 = [max(r[5] for r in actors if r[2] == 19 and lo <= ticks[r[0]] < hi)//4096
                  for lo, hi in ((90, 220), (220, 410))]
    elif sec == 9:
        point = min(game, key=lambda r: abs(r[5]-1100))
        require(abs(point[5]-1100) <= 5, "No sample at the corner")
        x, z = [round(c/4096, 3) for c in point[11:14:2]]
        first = pose(7, 1050, (137, 352))
        if first[0]:
            second = pose(7, first[0]+35, (260, 352) if first[1] == 137 else (260,))
    elif sec == 8:
        first = pose(28, 1015, (3, 6))
        second = pose(29, 1050, (3, 6))
    death = next((r[5] for r in game if r[5] > 500 and r[9] == 0), "")
    hits += [("", "")]*3
    return [f"L{lv}S{sec}", engine, h1, h2, move, x, z, *first, *second,
            *hits[0], hits[1][0], hits[2][0], death, game[-1][5]]


def views(args):
    import cv2
    import numpy as np
    from PIL import Image

    def decoded(path):
        with Image.open(path) as img:
            require(img.size == (1280, 960), f"{path} expected 4x")
            rgb = img.convert("RGB")
            scaled = rgb.resize((320, 240), Image.Resampling.BOX)
            return np.asarray(rgb, np.int16), np.asarray(scaled, np.float32)[16:195, 12:-12]

    def align(ref, candidate):
        a, b = [cv2.cvtColor(j, cv2.COLOR_RGB2GRAY) for j in (ref, candidate)]
        roi = np.s_[25:-25, 30:-30]
        score = cv2.matchTemplate(b, a[roi], cv2.TM_CCOEFF_NORMED)
        _, _, _, (u, v) = cv2.minMaxLoc(score)
        matrix = np.eye(2, 3, dtype=np.float32)
        matrix[:, 2] = (u-30, v-25)
        _, matrix = cv2.findTransformECC(a, b, matrix, cv2.MOTION_TRANSLATION, (3, 100, 1e-5), None, 5)
        shifted = cv2.warpAffine(candidate, matrix, (a.shape[1], a.shape[0]),
                                 flags=cv2.INTER_LINEAR | cv2.WARP_INVERSE_MAP)
        corr = np.corrcoef(ref[roi].flatten(), shifted[roi].flatten())[0][1]
        return [round(float(z), 3) for z in (*matrix[:, 2], corr, abs(ref[roi]-shifted[roi]).mean())]

    images = sorted(args.screens.glob("*.png"), key=lambda p: p.stat().st_mtime_ns)
    require(len(images) in (12, 19), "Use fresh screenshots with walls last")
    with (args.out/"views.csv").open("x", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow("index offset yaw raw_mae dx dy centered_correlation shifted_mae "
                        "depth_vs_off_px depth_vs_extended_px".split())
        for i, ds in enumerate(images[-12:]):
            _, ref = decoded(ds)
            raw, port = decoded(args.views/"world"/f"{i}.png")
            diff = []
            for mode in ("off", "extended"):
                other, _ = decoded(args.views/mode/f"{i}.png")
                diff.append(int((abs(raw-other).max(2) > 1).sum()))
            writer.writerow([i, *POSES[i], round(float(abs(ref-port).mean()), 3), *align(ref, port), *diff])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("duck", "motion", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--previous", type=Path, help="check_motion directory from an earlier build")
    parser.add_argument("--screens", type=Path, help="portable screenshots with the walls route last")
    parser.add_argument("--views", type=Path, help="check_occlusion output, requires Pillow, NumPy and OpenCV")
    args = parser.parse_args()
    require(bool(args.screens) == bool(args.views), "Supply both --screens and --views")
    args.out.mkdir()
    with (args.out/"combat.csv").open("x", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow("section engine egg1_y egg2_y player_moves player_x_1100 player_z_1100 "
                        "first_pose_tick first_pose next_pose_tick next_pose first_loss_tick first_loss_hp "
                        "second_loss_tick third_loss_tick zero_hp last_tick".split())
        for lv, sec in ((8, 4), (7, 4), (7, 9), (7, 8)):
            writer.writerow(encounter(args.duck/f"{lv}{sec}.log", lv, sec, "DuckStation"))
            for name, root in (("previous", args.previous), ("legacy", args.motion)):
                if root:
                    writer.writerow(encounter(root/f"L{lv}S{sec}-legacy"/"run.log", lv, sec, name))
    if args.views:
        views(args)


if __name__ == "__main__":
    main()
