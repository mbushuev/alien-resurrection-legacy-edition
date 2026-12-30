"""Check headless US --hdr-proof --trace-lighting --shot captures of Ripley's intro.

Use the modern profile, --skip-intro --press 865:cross:8, with grading on
and default display levels. The PNG is a preview. Read absolute scene data
from its FP16 sidecar. See docs/research/2026-12-30-hdr-smoke.md.
"""
import argparse
from pathlib import Path
import re

import numpy as np
from PIL import Image


def verify(folder, log):
    # Also accept sparse diagnostic runs, but require both display pages.
    display = None
    pages = set()
    peaks = []
    for line in log.read_text(errors="replace").splitlines():
        if line.startswith("[I colour]"):
            display = dict(re.findall(r"(\w+)=(\w+)", line))
            continue
        shot = re.search(r"frame (\d+): wrote (.+\.png)$", line)
        if not shot:
            continue
        tick = int(shot[1])
        flags, display = display, None
        if not 1572 <= tick <= 1624:
            continue
        if not flags or any(flags.get(k) != v for k, v in
                            dict(level="0401", live="0", movie="0", hd="0",
                                 hdr="1", scene="1").items()):
            raise ValueError(f"Unexpected scene flags at {tick}: {flags}")
        pages.add(flags["page"])
        path = folder / shot[2]
        with Image.open(path) as image:
            width, height = image.size
        data = np.fromfile(str(path) + ".rgba16f", dtype="<f2")
        rgb = data.reshape(height, width, 4)[::5, ::5, :3].astype(np.float32)
        if not np.isfinite(rgb).all() or rgb.min() < 0 or rgb.max() > 800.5:
            raise ValueError(f"Invalid HDR values at {tick}")
        if rgb[:height // 80].any():
            raise ValueError(f"Light in upper matte at {tick}")
        peak = float((rgb @ np.array([.2126, .7152, .0722], dtype="f")).max())
        if peak <= 120:
            raise ValueError(f"Missing HDR highlight at {tick}")
        peaks.append(peak)
    if pages != {"0", "384"}:
        raise ValueError(f"Need captures from both pages, got {pages}")
    print(f"Ripley, {len(peaks)} captures on both pages, peak range "
          f"{min(peaks):.2f} to {max(peaks):.2f} nits, upper matte black")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder", type=Path)
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    verify(args.folder, args.log)
