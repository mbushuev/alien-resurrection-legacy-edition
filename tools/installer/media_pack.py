"""Reviewed Reborn presentation inputs. Only the listed data files enter setup."""
import hashlib
import json
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from install_legacy_assets import FILES

MEDIA = (*FILES, "ui_design/chrome/tracker_slim.png")
LOCK = Path(__file__).with_name("media.sha256.json")


def collect(source):
    """Fingerprint game translations separately from the evolving host UI."""
    assets, inventory = {}, {}
    for name in MEDIA:
        path = source / name
        if name.endswith("/splash_dark.png"):
            replacement = path.with_name("splash_reborn.png")
            if replacement.is_file():
                path = replacement
        if not path.is_file() or not path.resolve().is_relative_to(source.resolve()):
            raise ValueError(f"Missing presentation file or external link: {path}")
        data = path.read_bytes()
        if not data:
            raise ValueError(f"Empty presentation file: {path}")
        if name.startswith("localization/locales/"):
            locale = json.loads(data.decode("utf-8-sig"))
            if (locale["meta"]["code"] != path.stem or not locale["banks"] or not locale["legacy_ui"]):
                raise ValueError(f"Invalid translation: {path}")
            locale.pop("host_ui", None)
            original = json.dumps(locale, sort_keys=True, ensure_ascii=False).encode("utf-8")
            host = ROOT / "assets/localization/host_ui" / path.name
            locale["host_ui"] = json.loads(host.read_text(encoding="utf-8"))["host_ui"]
            data = (json.dumps(locale, ensure_ascii=False, indent=2) + "\n").replace("\n", "\r\n").encode("utf-8")
        else:
            original = data
        inventory[name] = hashlib.sha256(original).hexdigest()
        assets[name] = data
    return assets, inventory


def reviewed_media(source):
    assets, inventory = collect(source)
    lock = json.loads(LOCK.read_text(encoding="utf-8"))
    changed = [name for name in sorted(set(inventory) | set(lock))
               if inventory.get(name) != lock.get(name)]
    if changed:
        raise ValueError("Unreviewed Reborn media: " + ", ".join(changed))
    return assets


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description="Print candidate media hashes for review")
    parser.add_argument("source", type=Path)
    args = parser.parse_args()
    print(json.dumps(collect(args.source)[1], sort_keys=True, indent=2))
