# HD sight default · 27 December 2026

Request was to use the cross with a central dot by default. In 99424c2 the default was Aperture (1). The existing Fine cross shader (4) combines four short arms and a white dot. c250c62 uses a shared default in settings initialization and runtime startup. The launcher, F2 and CLI still expose the existing options. A saved preference wins, including after preset changes. Vanilla still uses the original HUD. The active profile already contained `crosshair = 4`, so it required no edit.

Windows x64, GCC 16.1, CMake 3.31.6, Ninja 1.12.1, SDL 3.4.18, AMD Radeon 880M Vulkan 26.11.2. Generated from the private USA Track 1 (1,767 + 302 functions, 29 + 2 generator warnings), Release via tools/build_windows.ps1 with the 99424c2 private assets. No changes to shaders or aiming. Settings test compiled with GCC -std=gnu11 -O2 -Wall -Wextra using src/platform, the generated identity.h directory and SDL3 headers and library. Linked tools/validation/test_settings.c and src/platform/settings.c with -lSDL3. Passed with an unused INI path, including no-key fallback, explicit 3 through save/load, preset switching and native HUD selection.

To reproduce use the options below with absolute executable, CUE and state paths and an empty working directory per test. The tests use the standing slot 4 fixture at 83554. Compare the old package without an override, the new package with --crosshair 1, the new default, and the new package with --crosshair 4.

```text
--disc CUE --save-dir . --no-launcher --headless --profile modern --skip-intro --loc ru --renderer hw --gpu-driver vulkan --scale 3 --msaa 4 --texture-filter mmpx4 --mipmaps --anisotropy 16 --scaler lanczos --hd-textures --pgxp-depth --pgxp-cpu --pgxp-cull --texture-cache --true-color --aspect 16:9 --trace-hud-layout --trace-game --trace-av --trace-perf --frames 83610 --shot 83590:83590.png --load-state 800:STATE
```

All four sessions completed at 83610 with 52 sight traces each. Trace IDs in the order above were 1, 1, 4, 4 throughout. For each PNG, SHA-256 of Pillow Image.open(path).tobytes() at 1280×720 was identical within its pair.

| Pair | SHA-256 |
| --- | --- |
| Old default and explicit aperture | `6bf8d1304e1327b24ee2fd9b4b55e13d867a9413104717d6f6f680b0be5c1c4e` |
| New default and explicit fine cross | `543af54eb67cb464f98ea93abfb35551d70dd7ab9a50881e48a5231cb8676077` |

Pillow ImageChops.difference(old, new).getbbox() gave (654,346,678,370). All changed pixels were within the 24×24 sight. This is a fixed-view regression test. Aim tracking and different guns were outside this change. Repeat with the same fixture if the shader or style ordering changes. The 46-file private Windows package c250c62 has executable SHA-256 `84500DE6E0D8669F33796EB0C6F6301E224142C3BA68E0FABA13FCDB3ABECC08`. All pre-existing profile and save hashes matched after the runs. No Steam Deck work or system-wide input. Initial PC free bytes C/D/E were 24,137,916,416 / 174,218,764,288 / 35,641,896,960.

Removed only the verified build-sight scratch tree (226 files, 287,724,800 logical bytes) after reviewing the evidence. Verified its absence and the separate package hash. Final PC free bytes C/D/E were 24,131,678,208 / 174,218,764,288 / 35,442,216,960.
