"""Install only the optional presentation assets into a private Reborn package."""
import argparse
import json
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
    parser.add_argument("--weapon-atlas", type=Path)
    args = parser.parse_args()
    files = FILES.copy()
    rim = "ui_design/chrome/tracker_slim.png"
    if (args.source / rim).is_file():
        files.append(rim)
    splash = "ui_design/screens_16x9/ready/splash_dark.png"
    override = args.source / "ui_design/screens_16x9/ready/splash_reborn.png"
    sources = {name: args.source / name for name in files}
    if args.weapon_atlas:
        sources["ui_design/chrome/weapons_2k_atlas.png"] = args.weapon_atlas
    if override.is_file():
        sources[splash] = override
    for name in files:
        if not sources[name].is_file():
            raise SystemExit(f"Missing asset {name}")
        if (args.package / name).exists():
            raise SystemExit(f"Destination already contains {name}")
    for name in files:
        dest = args.package / name
        dest.parent.mkdir(parents=True, exist_ok=True)
        if name.startswith("localization/locales/"):
            data = json.loads((args.source / name).read_text(encoding="utf-8-sig"))
            ui = Path(__file__).resolve().parents[1] / "assets/localization/host_ui" / dest.name
            data["host_ui"] = json.loads(ui.read_text(encoding="utf-8"))["host_ui"]
            dest.write_text(json.dumps(data, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        else:
            shutil.copyfile(sources[name], dest)
    print(f"Installed {len(files)} local presentation files in {args.package}")


if __name__ == "__main__":
    main()
