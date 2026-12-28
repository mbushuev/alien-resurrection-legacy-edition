# Reborn launcher, independent shadows and local FMV · 2026-12-28

## Scope and builds

Started from c0e7038 on vanilla-restoration. Runtime revision 230d62a3eaaa.
Same native setup pipeline and US disc as [the Linux setup run](2026-12-28-linux-setup.md).
Windows x64, Python 3.10.11, CMake/Ninja, w64devkit 2.8.0 with GCC 16.1,
SDL 3.4.18, Radeon 880M Vulkan 26.11.2. Steam Deck on AC, SteamOS 3.9.8,
Python 3.14.6, native x86_64, Wayland, RADV VANGOGH Mesa 26.2.0-devel
794b26a23d. Initial free bytes C/D/E 23702294528 / 174218764288 /
34303172608 and Deck home/tmp 26765381632 / 7684321280.

Used the repo's build-shadow-menu28 and ~/Downloads/Reborn-Linux/qa-shadows-28
on Deck. Private assets via the existing setup packager. Windows setup built
47 host objects and 25 presentation files. Clean offline CLI install from the
USA CUE built 1767 + 302 functions with 29 + 2 existing warnings. Linux
AppImage built natively on Deck with 45 objects and 25 presentation files.
Ran the new AppImage with `--target "$PWD/Play" --disc "$cue"` on an isolated
copy of the 985ed32 installation. Verified local objects were reused and the
native binary relinked in 21.688 seconds. No deployment into the installed
Game or user profile. Original binary and installation manifest checksums
match before and after the test. No Steam library edit or system package
installation. All runtime checks use private working directories, --save-dir .
and private cache/config/data directories on Deck. No physical input injection.
No throughput claims, silent output tests, no changes to system audio settings.

- Windows folder RebornSetup-230d62a-windows-x64. RebornSetup.exe SHA-256
  2305b4268f01e10cbc172bc0212670d5b2878d30881af585fed802f72c580612.
- Linux folder RebornSetup-230d62a-linux-x86_64. AppImage SHA-256
  abeda049c9a23bdbb7ecce245922718984c7b4af150cde4acb231aaf5767c461.
  On Deck the file is ~/Downloads/Reborn-Linux/RebornSetup-230d62a-x86_64.AppImage.
  Retained the original AppImage, ISO and game. Launch Game/AlienResurrectionReborn
  natively, or add this executable to Steam without Proton. Close the game,
  choose the update action and point the new AppImage at Game and the USA
  CUE to opt into this revision.

## Menu and rendering

The original 413-entry JSON files had eight missing display keys per
language and six obsolete ones. This affected lights, tracing, help and
fullscreen hotkeys. The compiled Russian fallback had 415 keys. A locale
file containing an older merged host table also took precedence. The first
enforced comparison with the Russian fallback failed. Standalone host_ui
now wins over a merged stale table. The six catalogs share 417 keys, with
technical terms such as Path Tracing and Lanczos intentionally retained.
Run `python -B tools/validation/check_host_ui.py` for fallback parity,
source coverage (265 required keys), nonempty translations and format checks.
Early probes used a wrong source path, a missing dictionary key and a Windows
console encoding that rejected accented text. Correct paths, explicit UTF-8
and catalog set differences fixed those diagnostics.

The earlier UI exposed the method only inside PT even though Shadow Maps
worked outside PT. Dynamic shadows under Modern lighting now controls the
flashlight, room and panel passes. It defaults on in older configs. With
Path Tracing, Traced shadows can switch direct visibility back to maps
independently of indirect light or reflection selection. PT uses maps during
section warmup. Disabling the master preserves the beam, room connectivity
and original baked shading. See [settings](../LEGACY_FEATURES.md).

- Build test_settings.c and settings.c with the platform, runtime, hw,
  generated CMake and SDL include paths and link SDL3. A first direct
  compile missed identity.h, corrected by using the configured build path.
  All 128 combinations passed save/load and preset checks.
- Run `python -B tools/validation/check_dynamic_shadows.py EXE STATE OUT --menus`
  with a private quicksave (field 47635), then repeat on PC with slots 03 and
  09 into fresh folders. Vulkan hardware 2x, Reborn, PGXP depth, forced
  lamp. Each of seven cases produced 62 pass samples on Deck and PC.
  Last 20 samples matched in every case. Maps with tracing off, RT, PT
  maps and soft lighting. Direct traces with PT and traced shadows on.
  No direct shadow passes in the two master-off cases. Slot 09 also
  exercised a room cube. Pairwise captures differed for maps vs off,
  PT maps vs off, and traced vs PT maps. Launcher shots in six languages
  on both systems. These checks cover host settings, not all campaign text.
- On PC the first F2 sequence stayed on the pause screen. The second
  used the launcher index and hit audio and flares in the test profile.
  Corrected window-test with --skip-intro --profile reborn --renderer hw
  --gpu-driver vulkan --save-dir . --frames 835 --loc ru --path-tracing
  --path-shadows --scale 2 --trace-lighting --overlay-shot overlay.
  At 730 use F2, WAIT6, three Down, Return, WAIT5, fourteen Down, WAIT4,
  SHOT, Left, WAIT6, SHOT, seven Up, WAIT6, SHOT, Left, WAIT6, SHOT,
  Escape, WAIT3, Escape. Captured both switches in Russian, both false
  in isolated config.ini, then resumed. Only changed fields were persisted
  from the CLI override session. No silent settings or shortcut changes to Game.

## Movie timing and processing

Use `python -B tools/prepare_fmv.py ../fmv_raw/raw_str OUT --ffmpeg PATH --compare`
with FFmpeg 8.1.2 and a fresh output directory. Supports STRs from
tools/extract_movies.py. See [media](../REBORN_MEDIA.md). The optional
private pack is Reborn-FMV-4x-230d62a-private beside the repo, on Deck
the seven movies and instructions are under Reborn-Linux/FMV-4x. All
seven hashes verified after transfer. Only scripts and notes go in Git.

- First trial encoded the supplied FFV1 masters and compared frame PTS
  and PCM. Stopped at 3.mkv. Audit found one missing picture each for
  IDs 3, 20, 30 and 40 versus the STR (2733/2734, 345/346, 285/286,
  630/631). PCM matched STR, MKV and WAV for all seven. Initial logo
  1 returned to disc after 448 audio/video packets on both platforms.
- STR demux reported 15 fps. Manifest-derived 14.8964 fps for ID 2
  divided 3336 images by 223.947 s including a silent tail. Last nonzero
  stereo data ended at 112.7852 s. Disc trace instead shows a new image
  every two NTSC fields across 3334 observed flips. Matches the approximate
  111.81 s read-to-read interval in the [DuckStation baseline](2026-12-26-timing.csv).
  Logo 0 is about four fields per image. Logo 1 changes every two, then holds.
  The external decoder uses paired 60 Hz and 48 kHz packets. It does not
  interpolate motion. Use 33868800/566107 fields per second. Normalize
  MDEC full range to TV YUV, light deblock and hqdn3d for cinematic shots,
  Spline36 at 4x and luma CAS 0.30. Preserve original aspect ratios and
  stereo 37800 Hz PCM. No generative restoration or new soundtrack.
- With rate only, seven moving intro samples all matched the original
  eight frames earlier than the replacement. Account for delay to first
  MDEC flip with holds of 2/2/8 frames on 0/1/2. Logo 1 is mostly static.
  A trial extending the final black picture to 123 s hid the loading
  artwork because RGB24 stayed active until field 8503. The final version
  ends this clip at 6781 output packets and returns to disc on purpose,
  retaining 113 s of XA and verifying all discarded samples are zero.
- Validation decoded 7608 source pictures plus holds of 6, 88, 45, 24,
  8, 18 and 32 in ID order 0/1/2/3/20/30/40. All PCM comparisons passed.
  Largest timestamp rounding error vs selected field cadence under 0.5 ms.
  This measures encoding precision only. Seven MKVs total 310588660 bytes.
  Comparison is silent, 120 frames, centered Lanczos vs final encoded crop.
- Windows Vulkan replays from boot, --headless --profile reborn --renderer hw
  --gpu-driver vulkan --save-dir . --frames 9120 --trace-av --trace-controls.
  Reference with no configured FFmpeg exercised explicit fallback to disc.
  Compare with REBORN_FFMPEG set and 0,1,2 installed in test movies. All
  9120 av rows and 9120 HUD rows matched exactly. Captures at fields
  314,495,660,850,940,1020,1630,2600,3550,4550,5170,6420,7030,7600,7984,8390.
  Match normalized greyscale crops against +/- nearby video frames.
  Seven moving samples 1630..7030 now have zero best-index offset.
  Both loading pictures 7984 and 8390 match disc SHA-256
  d5baefa1837dc35c43c4620c83fd68975b6eaa070358d89563717349cf5e6ddc.
- Deck used REBORN_FFMPEG=/usr/bin/ffmpeg. Timed Vulkan --pace-test with
  silent device verified the two logos, the start of the film, and a full
  run of the long-hold candidate. Final headless run through 8920 confirmed
  543, 451 and 6781 external frames, including a restored loading picture
  at 7984. At 8850 the picture was still black during the transition.
  IDs 0/1 from the preceding mux have identical decoded video/audio hashes
  to the final PC pack. No real-time listening or full campaigns tested.
  IDs 3/20/30/40 passed offline verification only. Their two-field cadence
  is inferred from sector spacing. Check them against live scene changes,
  skips and the Autodoc inset before treating those timings as final.

A follow-up --loc ru replay to field 9690 produced the expected Russian
title menu at 9650. Captured title-9650.png on Deck. The settings menu
and this boot test used synthetic or no input. Gaming Mode and a physical
controller were not tested.

## Preservation and cleanup

Reborn-shadow-menu-checks-20261228 beside the repo holds 52 evidence files.
The SHA256SUMS.txt digest is
c3750439f929542d48fc4f6c8882377a5b5b7ddc4286e799a98819890cbcca79.
Includes build, update, transition and matrix excerpts, representative images
and the Python checks. Use audit_masters.py FFMPEG from the repo,
match_frames.py DISC_SHOTS MOVIES and compare_runs.py BASE (with disc
and verified subfolders). Also verified both setup inventories (11/3 files)
and the final video checks.json digest
97c0556d2e9a13da79f70fd27b6e33c33b5f2385307a510375feb73c9b56791a.
No media, game binaries, test saves or user profiles in the Git changes.

Pre-cleanup free C/D/E 21880336384 / 174218764288 / 32211173376.
Deck home/tmp 25510248448 / 7684321280 before the last menu check.
Disposable paths limited to build-shadow-menu28, the three personal pilot
output directories Reborn-FMV-4x-private, Reborn-STR-4x-private and
Reborn-Video-4x-private, and qa-shadows-28 on Deck. Preserve fmv_raw,
the final versioned video directory, two new setup folders, evidence,
Deck Game and all old deliverables. No matching session leftovers found
in the Windows user temp root. A separate user's game outside scratch
was left untouched. Checked path resolution, ownership, active process
paths, links and mounts before cleanup.

Final verification. All four disposable PC directories are gone. Final
free C/D/E 21880500224 / 174218764288 / 33710772224 bytes. Deck scratch
removed with the symlink-safe, descriptor-relative implementation. Remaining
home/tmp 26345467904 / 7684321280 bytes. The two Game hashes still match.
No outstanding test processes or input, mount, settings or cleanup work.
The versioned installer, checksum and optional FMV-4x folder are the only
additions beside the existing installation.
