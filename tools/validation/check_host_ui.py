"""Verify the independently packaged host menus without private game strings."""
from pathlib import Path
import json
import re

root = Path(__file__).resolve().parents[2] / "assets/localization/host_ui"
formats = re.compile(r"%(?:%|[-+0]*\d*(?:\.\d+)?[diufs])")
for language in ("en", "ru", "de", "fr", "it", "es"):
    doc = json.loads((root / (language + ".json")).read_text(encoding="utf-8"))
    assert set(doc) == {"host_ui", "meta"} and doc["meta"]["code"] == language
    ui = doc["host_ui"]
    if language == "en":
        keys = set(ui)
    assert keys == set(ui), (language, keys ^ set(ui))
    for key, translation in ui.items():
        assert translation.strip() and formats.findall(key) == formats.findall(translation), (language, key, translation)
    print(language, len(ui))
