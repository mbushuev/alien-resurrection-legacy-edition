"""Check host translations without compiling, loading the game, or reading a profile."""
import ast
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2] / "src/platform"
QUOTED = r'"(?:\\.|[^"\\])*"'


def strings(text):
    """Treat adjacent C string literals as a single display key."""
    for match in re.finditer(QUOTED + r"(?:\s*" + QUOTED + r")*", text):
        raw = ast.literal_eval("(" + match[0] + ")")
        if r"\x" in match[0]:
            raw = raw.encode("latin-1").decode("utf-8")
        yield raw


def main():
    source = (ROOT / "launcher.cpp").read_text(encoding="utf-8")
    settings = (ROOT / "settings.c").read_text(encoding="utf-8")
    table = (ROOT / "launcher_ru.h").read_text(encoding="utf-8")
    pairs = list(strings(table.split("entries[] = {")[1].split("};")[0]))
    assert len(pairs) % 2 == 0
    keys = pairs[::2]
    assert keys == sorted(set(keys)), "binary search requires sorted unique keys"
    formats = re.compile(r"%(?:%|\.?\d*[dfs])")
    technical = {
        "3D Binaural (HRTF)", "Adaptive Lanczos", "Anisotropy", "Bicubic",
        "Auto (RT)", "Auto · RT", "Auto · Software", "Software",
        "Bilinear", "Box", "CPU tracking", "Classic PS1",
        "Downsampling", "Enhanced", "Extended depth", "Graphics API",
        "Lanczos", "MSAA", "Mipmaps", "Modern HD HUD",
        "Nearest", "PS1 dithering", "Path Tracing", "Path tracing",
        "Precise culling", "Precision geometry (PGXP)", "Ray Tracing", "Ray tracing and global illumination",
        "Shadow Maps", "True colour", "VSync", "Vertex cache",
        "World occlusion",
    }
    for key, value in zip(keys, pairs[1::2]):
        assert formats.findall(key) == formats.findall(value), (key, value)
        assert re.search("[А-Яа-яЁё]", value) or key in technical or key in {"PLAYSTATION", "Return", "PS1", "Alien Resurrection: Reborn", "REBORN", "Reborn", "VANILLA", "Vanilla"}, key
    pages = source[source.index("void draw_settings("):source.index("bool capture_event(")]
    required = set(strings(pages))
    tuner = source[source.index("static void draw_tuning("):source.index("void draw_modes(")]
    required.update(ast.literal_eval(k) for k in re.findall(r'\btr\((' + QUOTED + r')\)', tuner))
    # Configuration IDs, toolkit identifiers, technical names and units.
    keep = set("rows cell en ru de fr es it auto vulkan direct3d12 Xbox PlayStation Switch "
               "Vanilla Vulkan JINC2".split())
    keep.update({"Reborn", "REBORN", "Direct3D 12", "MMPX 2x", "MMPX 4x",
                 "%s", "%.1f", "%.0f%%", "%%.0f°", "%d_%d"})
    required = {key for key in required if re.search("[a-zA-Z]", key)
                and not re.fullmatch(r"\d+x( \(\d+p\))?", key) and key not in keep}
    for _, label, pad in re.findall(r'\[ACT_\w+\] = \{"(\w+)", "([^"]+)", "([^"]*)"', settings):
        required.add(label)
        if pad and pad not in {"Start", "Select", "L1", "L2", "L3", "R1", "R2", "R3"}:
            required.add(pad)
    for label, desc in re.findall(r'\[DMG_\w+\] = \{"\w+", "([^"]+)",\s*"([^"]+)"', settings):
        required.update((label, desc))
    required.update(("Linear", "Smooth", "Precise", "APPLIES ON NEXT START",
                     "NEEDS HARDWARE RENDERER", "ON", "OFF"))
    assert not required.difference(keys), sorted(required.difference(keys))
    print(len(keys), "sorted translations,", len(required), "required menu keys, formats OK")


if __name__ == "__main__":
    main()
