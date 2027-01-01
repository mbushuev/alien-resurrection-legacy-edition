"""Validate embedded binaries and the SDL graphics binding conventions."""
import json
import re
import struct
import subprocess
from pathlib import Path


def bindings(code):
    # OpDecorate Binding and DescriptorSet. Avoid temporary output files.
    words = struct.unpack("<%dI" % (len(code) // 4), code)
    slots, sets = {}, {}
    i = 5
    while i < len(words):
        count = words[i] >> 16
        if not count:
            raise ValueError("Invalid instruction length")
        if words[i] & 0xffff == 71 and count == 4:
            target, decoration, value = words[i + 1:i + 4]
            if decoration == 33:
                slots[target] = value
            if decoration == 34:
                sets[target] = value
        i += count
    return sorted((sets[target], n) for target, n in slots.items())


def main():
    header = Path(__file__).resolve().parents[2] / "src/render/shaders_gen.h"
    blobs = header.read_text(encoding="utf-8").split("static const unsigned char k_")[1:]
    if not blobs:
        raise ValueError("No shader blobs")
    # Extra Vulkan-only reflection variants use the base four textures
    # and uniforms, plus three exact-history samplers on the read path.
    panel_samplers = {"panel_split_store_frag": 5, "panel_split_load_frag": 8,
                      "panel_store_frag": 4, "panel_load_frag": 7,
                      "panel_bounded_frag": 5, "panel_split_frag": 5, "panel_min_frag": 1}
    crossed = 0
    for blob in blobs:
        name, _, body = blob.partition("_spirv[] = {")
        data, _, text = body.partition("};")
        code = bytes.fromhex("".join(re.findall(r"0x([0-9a-fA-F]{2})", data)))
        env = "vulkan1.2" if name.startswith("rq_") else "vulkan1.0"
        subprocess.run(["spirv-val", "--target-env", env, "-"], input=code, check=True)
        if name == "reflection_frag" or (name in panel_samplers and name != "panel_min_frag"):
            # SDL Vulkan 3.4.18 exposes only 4096 bytes per uniform slot.
            # A valid SPIR-V module can still read past that range on Deck.
            layout = json.loads(subprocess.check_output(["spirv-cross", "-", "--reflect"], input=code))
            sizes = sorted((u["set"], u["binding"], u["block_size"]) for u in layout["ubos"])
            if sizes != [(3, 0, 448), (3, 1, 4096), (3, 2, 4096)]:
                raise ValueError((name, "panel uniform layout", sizes))
        if name in panel_samplers:
            expected = [(2, n) for n in range(panel_samplers.pop(name))]
            if name != "panel_min_frag":
                # Read-only fixture storage directly follows the samplers.
                expected.extend([(2, len(expected)), (3, 0), (3, 1), (3, 2)])
            if bindings(code) != expected:
                raise ValueError((name, expected, bindings(code)))
            continue
        if name.startswith("rq_") or name == "lighting_reflect_frag":
            continue  # Vulkan-only variants
        crossed += 1
        hlsl = re.findall(r"register\(([bst])(\d+), space(\d+)\)", text)
        metal = re.findall(r"\[\[(texture|buffer|sampler)\((\d+)\)\]\]", text)
        space = 2 if name.endswith("_frag") else 0
        for kind, slot, group in hlsl:
            if int(group) != space + (kind == "b"):
                raise ValueError((name, kind, slot, group))
        expected = sorted((int(g), int(n)) for k, n, g in hlsl if k != "s")
        if expected != bindings(code):
            raise ValueError((name, expected, bindings(code)))
        samplers = sorted(int(n) for k, n, _ in hlsl if k == "s")
        buffers = len(expected) - len(samplers)
        expected_msl = sorted([(k, n) for k in ("sampler", "texture") for n in samplers]
                              + [("buffer", n) for n in range(buffers)])
        actual = sorted((k, int(n)) for k, n in metal)
        if expected_msl != actual:
            raise ValueError((name, expected_msl, actual))
    if panel_samplers:
        raise ValueError(("Missing panel variants", sorted(panel_samplers)))
    print(f"{len(blobs)} valid SPIR-V modules, {crossed} HLSL and Metal binding tables matched")


if __name__ == "__main__":
    main()
