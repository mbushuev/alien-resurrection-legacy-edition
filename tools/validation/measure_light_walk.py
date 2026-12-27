"""Measure check_light_walk.py captures for the private NTSC-U fixtures.

Use --scale 5 for rails/depth and --scale 3 for all other cases.
"""
import argparse
import csv
from pathlib import Path

import cv2
import numpy as np

from check_contact_shadows import turn_metrics


def rows(folder, key):
    with (folder / "run.log").open(encoding="utf-8", errors="replace") as stream:
        return [line.split("] ", 1)[1].split() for line in stream if line.startswith("[I " + key)]


def image(path):
    frame = cv2.imread(str(path))
    if frame is None:
        raise ValueError(path)
    return frame


def seams(folder):
    with Path(__file__).with_name("ladder_turn.csv").open(newline="") as stream:
        corners = {int(k): np.float32(xy).reshape(3, 4, 2)
                   for k, *xy in list(csv.reader(stream))[1:]}
    dst = np.float32([[0, 0], [16, 0], [0, 180], [16, 180]])
    readings = []
    for start in (17, 113, 223):
        series = []
        for tick in range(start, start+21):
            frame = image(folder / f"{tick}.png")
            assert frame.shape == (1200, 2133, 3)
            values = []
            for src in corners[tick][1:]:
                patch = cv2.warpPerspective(frame, cv2.getPerspectiveTransform(src, dst), (16, 180))
                values.append(patch[138:170, 4:12].mean())
            series.append(values)
        readings.append(series)
    return np.array(readings)


def ladder(before, after, out):
    off = rows(after / "railoff", "light")[-234:]
    assert len(off) == 234 and all(int(row[1]) == 0 for row in off), "lamp was still on"
    for name, folder in (("before", before), ("after", after)):
        with (out / f"{name}-chroma.csv").open("x", newline="") as stream:
            result = turn_metrics(folder / "rails", csv.writer(stream))
        if name == "after":
            assert all(y >= 500 and max(f, s) <= 0.03 for y, f, s in result)
        a, b = [seams(folder / case) for case in ("rails", "depth")]
        for label, series in (("beam", a), ("control", b), ("difference", a-b)):
            # High-pass in time to discount smooth sweep through the beam.
            peak = np.abs(np.diff(series, n=2, axis=1)).max(axis=1)
            print(name, label, peak.round(2).tolist())
        np.savetxt(out / f"{name}-seams.csv", np.hstack((a.reshape(-1, 2), b.reshape(-1, 2))),
                   fmt="%.5f", header="front,side,front_no_shadow,side_no_shadow", delimiter=",")


def walk(before, after, out):
    old, new = before / "steps", after / "steps"
    assert rows(old, "game")[-440:] == rows(new, "game")[-440:]
    assert rows(old, "arms")[-440:] == rows(new, "arms")[-440:]
    raw = np.array(rows(new, "eye")[-440:], float)
    smooth = np.array(rows(new, "ground"), float)
    assert np.all(np.diff(smooth[:, 0]) == 1) and len(smooth) > 400
    for name, seq in (("raw", raw[:, 2:5] / 4096), ("filtered", smooth[:, 2:5])):
        velocity = np.diff(seq, axis=0)[40:388]
        print(name, "Y/Z min, max and peak velocity change",
              [a[1:].round(3).tolist() for a in (velocity.min(0), velocity.max(0),
                                                np.abs(np.diff(velocity, axis=0)).max(0))])
        if name == "filtered":
            assert velocity[:, 2].max() < 0 and np.abs(np.diff(velocity[:, 1:], axis=0)).max() < 10
    np.savetxt(out / "guest.csv", raw, fmt="%d", delimiter=",")
    np.savetxt(out / "view.csv", smooth, fmt="%.3f", delimiter=",")
    # Independent image check. Track corners in the central environment,
    # leaving out the HUD, weapon and the crosshair. Exclude lost tracks.
    peaks = []
    for folder in (old, new):
        trace = []
        for start in (274, 302, 345):
            prev = None
            for k in range(start, start+16):
                frame = cv2.cvtColor(image(folder / f"{k}.png"), cv2.COLOR_BGR2GRAY)
                assert frame.shape == (720, 1280)
                if prev is not None:
                    mask = np.zeros_like(frame)
                    mask[145:490, 60:-60] = 255
                    mask[320:400, 610:730] = 0
                    pts = cv2.goodFeaturesToTrack(prev, 600, .003, 8, mask=mask)
                    dst, ok, _ = cv2.calcOpticalFlowPyrLK(prev, frame, pts, None)
                    back, valid, _ = cv2.calcOpticalFlowPyrLK(frame, prev, dst, None)
                    use = (ok & valid).ravel().astype(bool) & (np.linalg.norm(back-pts, axis=2).ravel() < 1)
                    delta = (dst-pts)[use, 0]
                    assert len(delta) > 20
                    med = np.median(np.linalg.norm(delta, axis=1))
                    trace.append((k, len(delta), med, np.median(delta[:, 1])))
                prev = frame
        travel = np.array(trace)[:, 2].reshape(3, 15).max(1)
        # The third window includes a large sliding door. Its horizontal
        # motion is independent of the vertical eye jolt at the threshold.
        vertical = np.abs(np.diff(np.array(trace)[-15:, 3])).max()
        print(folder, "peak median travel (px)", travel.round(2), "door vertical step", round(vertical, 2))
        peaks.append(np.r_[travel[:2], vertical])
        np.savetxt(out / ("flow-old.csv" if folder == old else "flow-new.csv"), trace,
                   fmt="%.4f", header="offset,tracks,travel,vertical", delimiter=",")
    assert np.all(peaks[1] < peaks[0] * 0.7), peaks


def sight(folder, out):
    a, b = folder / "assist0", folder / "assist1"
    assert [r[:4] for r in rows(a, "aim")] == [r[:4] for r in rows(b, "aim")]
    points = []
    for k in range(20, 32):
        centers = []
        for case in (a, b):
            frame = image(case / f"{k}.png")
            assert frame.shape == (720, 1280, 3)
            y, x = np.where(frame[270:390, 630:827].min(axis=-1) > 155)
            assert x.size
            centers.extend((x.mean()+630, y.mean()+270))
        points.append([k, *centers])
    pts = np.array(points)
    diff = np.abs(pts[:, 1:3] - pts[:, 3:5])
    print("reticle centre max per axis (px)", diff.max(0).round(2))
    assert diff.max() < 2 and np.ptp(pts[:, 1]) > 90
    np.savetxt(out / "aim.csv", pts, header="offset,psx_x,psx_y,hd_x,hd_y", fmt="%.3f", delimiter=",")
    for case, mag in (("ammo", "4"), ("fired", "3")):
        counts = {tuple(r) for r in rows(folder / case, "ammo")}
        assert counts == {("49", mag, "/", "12"), ("48", "12", "/", "INF"), ("54", "40", "/", "47")}
        assert any(r[1:4] == ["49", mag, "12"] for r in rows(folder / case, "arms"))
        print(case, sorted(counts))
    for i in range(6):
        actual = rows(folder / f"style{i}", "sight")
        assert {int(r[0]) for r in actual} == ({i} if 1 <= i <= 4 else set())


def lights(before, after, out):
    with (out / "lights.csv").open("x", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["slot", "ps1", "previous", "new", "mean_abs_delta", "fraction_delta_gt_3"])
        for i in range(5):
            data = [image(folder / f"{mode}{i}/27.png").astype(float)
                    for folder, mode in ((after, "stock"), (before, "room"), (after, "room"))]
            mask = np.zeros((720, 1280), bool)
            mask[145:490, :] = True
            mask[320:400, 610:730] = False
            stock, original, new = [a[mask] for a in data]
            change = np.abs(original-new)
            row = [i, stock.mean(), original.mean(), new.mean(), change.mean(), (change.max(axis=1)>3).mean()]
            print("light", np.round(row, 3))
            writer.writerow([round(x, 6) for x in row])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("old_rails", "new_rails", "old_steps", "old_rooms", "release", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    cv2.setNumThreads(1)
    ladder(args.old_rails, args.new_rails, args.out)
    walk(args.old_steps, args.release, args.out)
    sight(args.release, args.out)
    lights(args.old_rooms, args.release, args.out)
