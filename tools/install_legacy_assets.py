"""Install only the optional presentation assets into a private ARLE package."""
import argparse
from pathlib import Path
import shutil


FILES = [
    *(f"localization/locales/{lang}.json" for lang in ("en", "ru", "de", "fr", "it", "es")),
    *(f"localization/fonts/{name}.ttf" for name in ("Exo2-SemiBold", "IBMPlexMono-Bold", "Jura-Bold")),
    *(f"localization/fonts/licenses/OFL-{name}.txt" for name in ("Exo2", "IBMPlexMono", "Jura")),
    "ui_design/atlas/ui_icons_atlas.png",
    *(f"ui_design/chrome/{name}.png" for name in (
        "hud_panel_9slice", "wheel_backdrop", "weapons_2k_atlas", "motion_tracker_bezel")),
    *(f"ui_design/screens_16x9/ready/{name}.png" for name in (
        "splash_dark", "calib_facehugger", "load_generic", "load_call", "load_ripley",
        "load_christie", "load_distephano")),
]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("package", type=Path)
    args = parser.parse_args()
    files = FILES.copy()
    rim = "ui_design/chrome/tracker_slim.png"
    if (args.source / rim).is_file():
        files.append(rim)
    for name in files:
        if not (args.source / name).is_file():
            raise SystemExit(f"Missing asset {name}")
        if (args.package / name).exists():
            raise SystemExit(f"Destination already contains {name}")
    for name in files:
        dest = args.package / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.source / name, dest)
    print(f"Installed {len(files)} local presentation files in {args.package}")


if __name__ == "__main__":
    main()
