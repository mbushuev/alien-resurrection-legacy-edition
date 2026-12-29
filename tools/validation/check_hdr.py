"""Audit AURIGA absolute FP16 captures and optional calibration wire code proofs.

Run check_auriga.py as well to verify the entire route. This tool can check
a subset of the proof files retained next to a copy of report.json.
"""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def read_plane(path, suffix, w, h):
    raw = np.fromfile(str(path) + "." + suffix, dtype="<f2")
    if raw.size != w*h*4:
        raise SystemExit(f"{path}.{suffix} has unexpected size")
    return raw.reshape(h, w, 4)[:, :, :3].astype(np.float32)


def check_chart(path, data, settings, unit):
    height, width = data.shape[:2]
    peak, white = settings["peak_nits"], settings["paper_white"]

    def patch(row, x):
        y = int(height*(.12 + .76*(row+.32)/7))
        col = int(width*(.10 + .8*x))
        return data[y, col]

    near = np.stack([patch(0, (i+.5)*.1) for i in range(10)])
    levels = np.array([0.] + [.005*2**j for j in range(9)]) * 2**(.05*settings["near_black"])
    np.testing.assert_allclose(near, np.repeat(levels[:, None], 3, axis=1), rtol=.001)
    for i, nits in enumerate([.18*white, white, settings["hud_nits"], 0]):
        np.testing.assert_allclose(patch(2, (i+.5)/4), nits, rtol=.001)
    for i in range(10):
        np.testing.assert_allclose(patch(4, (i+.5)/10), peak*min(1.,.60+.05*i), rtol=.001)
    if np.any(data[:height//10]):
        raise SystemExit("Nonzero black surround")
    # Verify every eighth pixel, including the sweeps and saturated RGB rows.
    # GPU transfer is evaluated before quantization to a ten-bit swapchain.
    rgb = data[::8, ::8].astype(np.float64)
    linear = read_plane(path, "scrgb16f", width, height)[::8, ::8]
    pq = read_plane(path, "pq16f", width, height)[::8, ::8]
    np.testing.assert_allclose(linear, rgb/unit, rtol=.0016, atol=2e-7)
    mat = np.array([[.627404, .329283, .043313], [.069097, .919540, .011363],
                    [.016391, .088013, .895596]])
    val = ((rgb @ mat.T) / 10000.) ** (2610/16384)
    expected = ((3424/4096 + 2413/128 * val)/(1 + 2392/128 * val)) ** (2523/32)
    errors = abs(pq-expected)*1023.
    if not np.isfinite(errors).all() or errors.max() > 1.:
        raise SystemExit(f"PQ error exceeds one 10-bit step ({errors.max()})")
    return dict(near_black_nits=near[:, 0].tolist(), max_pq_error_codes=float(errors.max()),
                max_scrgb_error=float(np.max(abs(linear-rgb/unit))))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--chart", action="store_true")
    parser.add_argument("--subset", action="store_true", help="Check a saved evidence subset")
    parser.add_argument("--json", type=Path)
    args = parser.parse_args()
    report = json.loads((args.run/"report.json").read_text(encoding="utf8"))
    settings = report["color"]
    paths = sorted(args.run.glob("*.png"))
    if not report["complete"] or report["mode"] != "capture" or not paths or (
            not args.subset and len(paths) != report["captures"]):
        raise SystemExit("Expected complete AURIGA capture folder")
    bins = [0., .005, .02, .1, .5, 1., 5., 20., 50., 80., 120., 200., 400., 800., 1600., 4001.]
    hist = np.zeros(len(bins)-1, np.int64)
    frames = []
    result = dict(color=settings, bins_nits=bins, frames=frames)
    for path in paths:
        with Image.open(path) as png:
            w, h = png.size
        rgb = read_plane(path, "rgba16f", w, h)
        invalid = ~np.isfinite(rgb) | (rgb < 0.) | (rgb > settings["peak_nits"]+.01)
        if np.any(invalid):
            raise SystemExit(f"{path} has {invalid.any(axis=2).sum()} invalid output pixels")
        if args.chart and Path(str(path)+".pq16f").is_file():
            unit = settings["paper_white"] if report["platform"] == "macOS" else 80
            result["chart"] = check_chart(path, rgb, settings, unit)
        y = rgb @ np.array([.2126,.7152,.0722], dtype=np.float32)
        hist += np.histogram(y, bins)[0]
        frames.append(dict(name=path.name, min_y=float(y.min()), max_y=float(y.max()),
                           max_channel=float(rgb.max()), mean_y=float(y.mean()),
                           black=int((y == 0.).sum()), above_paper=int((y > settings["paper_white"]).sum()),
                           at_peak=int((rgb >= settings["peak_nits"]).any(axis=2).sum())))
    if args.chart and "chart" not in result:
        raise SystemExit("Calibration code planes missing")
    result["histogram"] = hist.tolist()
    result["summary"] = dict(frames=len(frames), pixels=int(hist.sum()), invalid=0,
                             min_y=min(f["min_y"] for f in frames),
                             max_y=max(f["max_y"] for f in frames),
                             max_channel=max(f["max_channel"] for f in frames),
                             **{key:sum(f[key] for f in frames) for key in ("at_peak","above_paper","black")})
    print(result["summary"])
    if args.chart:
        print(result["chart"])
    if args.json:
        args.json.write_text(json.dumps(result, indent=2)+"\n", encoding="utf8")


if __name__ == "__main__":
    main()
