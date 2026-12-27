"""NTSC-U Modern front end and pause checks. All writes go under a new folder."""
import argparse
import json
from pathlib import Path
from statistics import mean

from PIL import Image

from check_title_pacing import capture


PAGES = ("850:down:6 880:down:6 911:menu_enter:6 993:down:6 1023:menu_enter:6 "
         "1110:down:6 1140:left:6 1180:menu_esc:6 1260:down:6 1290:menu_enter:6 "
         "1370:menu_enter:6 1480:menu_esc:6 1560:menu_esc:6 1650:down:6 "
         "1690:menu_enter:6 1900:menu_esc:6 2080:menu_esc:6")
RETURN = ("850:down:6 880:down:6 911:menu_enter:6 1020:menu_enter:6 "
          "1130:menu_esc:6 1220:menu_esc:6")
PAUSE = ("83560:menu_esc:14 83650:menu_esc:16 83740:menu_esc:18 83830:menu_esc:14 "
         "83920:cross:24 83985:menu_esc:5 84080:menu_esc:6")
NESTED = ("83605:menu_esc:17 83675:down:6 83710:down:6 83750:menu_enter:6 "
          "83850:menu_esc:12 83950:menu_esc:12")


def run(args, name, frames, keys, shots, state=None):
    command = ["--trace-loc"]
    if state:
        command += ["--load-state", f"800:{state.resolve(strict=True)}"]
    for key in keys.split():
        command += ["--press", key]
    folder = args.out / name
    capture(argparse.Namespace(exe=args.exe, cue=args.cue, driver="vulkan", scale=2,
                               profile="modern", frames=frames, window=False, fixture=True,
                               out=folder, shots=shots, extra=command))
    return (folder / "run.log").read_text(encoding="utf-8", errors="replace")


def check_pages(log, strings, pages):
    labels = {}
    for line in log.splitlines():
        if line.startswith("[I label] "):
            parts = line.split(" ", 8)
            if len(parts) == 9:
                labels.setdefault(int(parts[2]), set()).add(parts[-1])
    for frame, index in pages.items():
        assert strings[index] in labels.get(frame, set()), (frame, index, labels.get(frame))


def controls(log):
    return {int(f): (int(mask, 16), int(live), int(stance))
            for line in log.splitlines() if line.startswith("[I input]")
            for f, mask, live, stance in [line.split("] ")[1].split()] if int(f) >= 83554}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--state", type=Path, help="optional standing test save at 83554")
    args = parser.parse_args()
    args.out.mkdir()
    locale = args.exe.parent / "localization/locales/ru.json"
    strings = json.loads(locale.read_text(encoding="utf-8-sig"))["banks"]["TEXTUK.TUK"]
    pages = {810: 111, 973: 113, 1100: 115, 1350: 116, 1448: 145,
             1537: 116, 1634: 113, 1990: 113, 2150: 111}
    for name, keys in [("keys", PAGES), ("pad", PAGES.replace("menu_enter", "cross")
                                                   .replace("menu_esc", "circle"))]:
        log = run(args, name, 2170, keys, [*pages, 1165, 1800])
        check_pages(log, strings, pages)
        assert "screen active: ui_design/screens_16x9/ready/calib_facehugger.png" in log
        print(name, "sound, controls, diagram, display, title OK")
    shots = range(1226, 1266, 2)
    log = run(args, "logo", 1320, RETURN, [1100, *shots])
    check_pages(log, strings, {1100: 114, 1310: 111})
    green = []
    for frame in shots:
        with Image.open(args.out / "logo" / f"{frame}.png") as im:
            assert im.size == (853, 480)
            green.append(mean(im.getchannel("G").crop((234, 105, 660, 116)).tobytes()))
    assert max(green[:4]) < 65 and green[-1] > 110 and max(
        a-b for a, b in zip(green, green[1:])) < 8, green
    print("logo fade OK", [round(v, 1) for v in green])

    if args.state:
        log = run(args, "pause", 84180, PAUSE, [83615, 83695, 83905, 84040, 84145], args.state)
        inputs = controls(log)
        assert sorted(inputs) == list(range(83554, 84180))
        assert [f for f, (b, _, _) in inputs.items() if b & 0x4000] == list(range(83920, 83944))
        assert all(v[2] == 0 for f, v in inputs.items() if f < 83920)
        assert all(v[2] == 1 for f, v in inputs.items() if f >= 83985)
        assert [inputs[f][1] for f in (83615, 83695, 83805, 83905, 84040, 84145)] == [0, 1]*3
        log = run(args, "nested", 84080, NESTED, [83651, 83740, 83823, 83920, 84020], args.state)
        check_pages(log, strings, {83651: 18, 83823: 116, 83920: 18})
        inputs = controls(log)
        assert inputs[83850][0] == 0x1000 and inputs[84020][1] == 1
        assert all(v[2] == 0 for v in inputs.values())
        print("standing, crouched and nested pause OK")


if __name__ == "__main__":
    main()
