"""Verify the independently packaged host menus without private game strings."""
from pathlib import Path
import json
import re
from check_russian_ui import strings, main as check_source

check_source()

root = Path(__file__).resolve().parents[2] / "assets/localization/host_ui"
formats = re.compile(r"%(?:%|[-+0]*\d*(?:\.\d+)?[diufs])")
for language in ("en", "ru", "de", "fr", "it", "es"):
    doc = json.loads((root / (language + ".json")).read_text(encoding="utf-8"))
    assert set(doc) == {"host_ui", "meta"} and doc["meta"]["code"] == language
    ui = doc["host_ui"]
    if language == "en":
        keys = set(ui)
    if language == "ru":
        fallback = (root.parents[2] / "src/platform/launcher_ru.h").read_text(encoding="utf-8")
        table = list(strings(fallback.split("entries[] = {")[1].split("};")[0]))
        assert dict(zip(table[::2], table[1::2])) == ui, "Russian fallback is stale"
    assert keys == set(ui), (language, keys ^ set(ui))
    assert "@mbushuev" in ui["Reborn created and maintained by @mbushuev."], language
    for key, translation in ui.items():
        assert translation.strip() and formats.findall(key) == formats.findall(translation), (language, key, translation)
    print(language, len(ui))
