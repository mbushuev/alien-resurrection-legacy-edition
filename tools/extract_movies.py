"""Copy the US disc's seven STR streams with intact raw sectors."""
import argparse
import json
from pathlib import Path
from extract_iso import Disc, SECTOR, parse_dir


def extract(track, out):
    disc = Disc(track)
    with disc.f as f:
        pvd = disc.data(16)
        files = []
        if pvd[1:6] != b"CD001":
            raise ValueError("Expected MODE2/2352 track 1")
        parse_dir(disc, int.from_bytes(pvd[158:162], "little"),
                  int.from_bytes(pvd[166:170], "little"), "", files)
        listing = {p.split(";")[0].upper(): (l, s) for p, l, s in files}
        if "/SLUS_006.33" not in listing:
            raise ValueError("Expected SLUS-00633")
        manifest = []
        for mid in (0, 1, 2, 3, 20, 30, 40):
            path = f"MOVIE/{mid}.STR"
            start, size = listing["/" + path]
            count = (size + 2047) // 2048
            if count == 0 or start + count > disc.nsectors:
                raise ValueError("Invalid extent for " + path)
            manifest.append(dict(id=mid, path=path, start=start, sectors=count))
        out.mkdir(parents=True, exist_ok=False)
        for movie in manifest:
            print(movie)
            f.seek(movie["start"] * SECTOR)
            with (out / Path(movie["path"]).name).open("xb") as dest:
                for _ in range(movie["sectors"]):
                    dest.write(f.read(SECTOR))
        (out / "manifest.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("track", type=Path)
    parser.add_argument("output", type=Path, help="New directory for personal use")
    args = parser.parse_args()
    extract(args.track, args.output)
