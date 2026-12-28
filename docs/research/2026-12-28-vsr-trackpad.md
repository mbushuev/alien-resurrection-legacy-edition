# Compressed movie restoration and native Deck trackpad · 2026-12-28

Base 8b29329 on vanilla-restoration. See [the prior experiment](2026-12-28-deck-input-neural.md)
for the personal SLUS-00633 sources, field clock, hashes of RealESRGAN x4plus,
Practical-RIFE 4.25 Lite and IFNet, and test environment. New runtime 1647479192d9.
No Steam layout, NVIDIA, ComfyUI, system configuration, disc or save edits.

## Reproducing the picture defect

The same broken-up texture was reported on Deck. The RTX VSR indicator on
the PC screenshots alone cannot explain this. The earlier MKVs already
show the multicolour speckle around the white logo, facial shadows, star
field, metal and dark background when decoded directly with FFmpeg.
How much the desktop player adds remains unknown. Match the six supplied
screens in order to the older 60 Hz encodes. Downsample to 96×48 grey
(96×72 for ID 0), ignore the upper right 8×8 comparison area, and choose
minimum mean squared error over the candidate clips. These are approximate
visual matches. The cropped side-by-side PNGs use those exact video frames.

| User example | Old and new MKV | Frame | Direct crop w:h:x:y | Installed Deck field |
|---|---:|---:|---|---:|
| Hangar | 2 | 3670 | 628:466:270:66 | 4874 |
| FOX | 0 | 332 | 574:614:350:144 | 554 |
| Argonaut | 1 | 84 | 634:458:0:44 | 848 |
| Title | 2 | 285 | 636:440:120:170 | 1499 |
| Ship | 2 | 648 | 628:500:124:92 | 1861 |
| Laboratory | 2 | 2489 | 620:484:70:0 | 3696 |

### Model choice

Consulted [Chan et al.](https://arxiv.org/abs/2111.12704) and the
[MMagic configuration](https://github.com/open-mmlab/mmagic/tree/main/configs/real_basicvsr).
The paper describes degradation propagation and cleaning before temporal propagation.
SCUNet and animation-oriented single-frame models did not provide the
temporal path we wanted. We did not benchmark those. Downloaded only local
weights from original release sites. Loaded tensors with weights_only=True.
No model sources executed from downloads. New CUDA inference adapter
tools/fmv_vsr.py uses the generator_ema branch of the pinned checkpoint.

| Checkpoint | SHA-256 |
|---|---|
| [RealBasicVSR 300k wogan](https://download.openmmlab.com/mmediting/restorers/real_basicvsr/realbasicvsr_wogan_c64b20_2x30x8_lr1e-4_300k_reds_20211027-0e2ff207.pth) | 0e2ff2070a160bf19b26c194f82a0ee2ca8c6c4395a2bf927c768de048f156c1 |
| [General x4v3](https://github.com/xinntao/Real-ESRGAN/releases/download/v0.2.5.0/realesr-general-x4v3.pth) | 8dc7edb9ac80ccdc30c3a5dca6616509367f05fbc184ad95b731f05bece96292 |
| [RealESRNet x4plus](https://github.com/xinntao/Real-ESRGAN/releases/download/v0.1.1/RealESRNet_x4plus.pth) | a820b9bde89a874d7599d545567308ce6c128fc8754a53208eda016d40aa81df |

Compare frames 1155, 945, 630, 2415, 1680 and 2835 of 2.STR before motion
interpolation. The five columns in qa/row.png are bicubic, previous x4plus,
General, ESRNet, and the video network with six neighbours each way. Run the
private qa/eval.py with FFmpeg and the old x4plus path from the repo in a
new scratch folder containing wogan.pth, general.pth and esrnet.pth. Each
raw file contains six RGB24 frames at 1280×640. Inspect a 304×204 central
crop per frame. Use qa/match.py with FFmpeg then the six original JPEGs.
Copy diagnostic scripts to scratch before use. The earlier 88% x4plus
recipe restores low-frequency source colour and enhances frame-local
compression artefacts. General alone is cleaner. ESRNet and pure temporal
reconstruction softened fine facial features. The pilot hybrid on ID 2
[1880,2480) produced 600 frames, 565 interpolated, 47.28 s. Reduced speckle
and some lost detail. An initial probe at 5 s in ID 1 hit a black hold.
Use frame 84. The PC NVIDIA playback path was not required for comparisons.

### Full render and validation

Windows RTX 5070 Ti Laptop GPU 12227 MiB, driver 621.40, ComfyUI venv
PyTorch 2.10.0+cu130, FFmpeg 8.1.2. Follow [the command](../REBORN_MEDIA.md)
with --batch 4 --ids 0 1 20 30 40 2 3. Use a single clean pass, bidirectional
SPyNet / feature propagation in FP16 with float sampling grids. Restore
32 anchors at a time with up to 8 extra on each side inside detected shots.
Blend 65% video with 35% General x4v3, then use the same RIFE flow, hold
logic, original PCM and H.264 CRF 14. Tuning is a visual compromise. No
per-frame GPU inference on Deck. Unit test with python -B tools/validation/test_fmv_batches.py
in the same environment passed CPU synthetic anchor order, tails, previews,
cuts, singleton shots, holds and overlap for both paths and four batch sizes.

Output ../Reborn-VSR-60-private next to ../Reborn-Neural-60-private.
582.72 s across seven encodes with verification. 537980137 bytes vs
1024568339. Rechecked every SHA, size in pixels, count, 60 Hz PTS (max
error 0.334 ms), 15981 frames including 13109 interpolations. All seven PCM
hashes matched the previous checked renders. Native output sizes unchanged
(1280×960, 1280×640, 768×640). checks.json holds individual digests.
From the repository run these in a fresh output location with Python
3.10.11, OpenCV 5.0.0, NumPy 2.2.6. Use the same ffmpeg executable.

```sh
python tools/validation/check_fmv_noise.py OLD NEW REPORT --ffmpeg FFMPEG
python tools/validation/compare_fmv.py OLD NEW comparison.mp4 FFMPEG
```

The first tool streams both complete clips, compares decoded Y and
average U/V high-pass frame differences on the half-size grid. The common
5×5 smoothed luma has to stay in [21,228] with 9×9 local spread ≤12 in
both frames, local mean absolute movement ≤2 and at least 0.5% usable
pixels. Only a proxy for temporal speckle. It confounds fine movement,
loss of texture, encoding and noise. The second creates a muted side-by-side
review covering all seven clips. Decoded all 1440 frames, 24 s, 60 Hz.
Here OLD means the earlier folder, NEW is the new folder, REPORT is
a fresh output stem. This run split IDs (0 1 20 30 40), (2), (3) and
combined their JSON results in qa/noise.json. Means weighted by pixels.

| ID | Qualifying pairs | Y before → after | Chroma before → after | p95 Y before → after |
|---|---:|---:|---:|---:|
| 0 | 440 | 1.238 → 0.431 | 0.651 → 0.249 | 3.451 → 1.270 |
| 1 | 163 | 0.808 → 0.394 | 1.021 → 0.291 | 2.679 → 1.295 |
| 2 | 5832 | 2.200 → 0.792 | 0.475 → 0.159 | 5.207 → 1.888 |
| 3 | 4770 | 1.726 → 0.520 | 0.469 → 0.150 | 3.955 → 1.280 |
| 20 | 613 | 1.986 → 0.580 | 1.024 → 0.260 | 4.283 → 1.208 |
| 30 | 485 | 2.348 → 0.506 | 0.759 → 0.168 | 3.916 → 0.852 |
| 40 | 1091 | 2.485 → 0.534 | 0.516 → 0.154 | 5.684 → 0.999 |

Across 13394 pairs Y 2.008884 → 0.600479 (−70.1%), chroma 0.496183 →
0.155803 (−68.6%). 230 Y and 59 chroma pairs increased by >0.10.
Two large local Y regressions, ID 3 at 143 and ID 2 at 3547, involve a
fast fine grille and a flashing sign. See qa/peak3.png and qa/peak2.png.
One slow extraction initially exceeded the process poll interval, then
completed successfully. Some stars, small lettering and facial details
are softer or distorted. This is not a guarantee of no residual noise.
Next compare moving linework and titles against raw anchors, and watch
for RIFE disocclusion and the long-shot chunk boundaries.

## Steam Deck

Galileo, SteamOS 3.9.8, Wayland, SDL 3.4.18, RADV VANGOGH. Desktop Mode,
direct game executable. Old profile Reborn, mouse look enabled. The native
gamepad path ignored trackpad positions. Mouse look required desktop capture
and the existing filter discarded mirrored mouse input during stick motion
or button presses. The verified SDL 3.4.18 source SDL_hidapi_steamdeck.c
reports one finger on each pad, left 0 and right 1, Y positive downward.
The driver also manages desktop emulation. The physical controller
reported VID 28de PID 1205 and two surfaces with one finger on the right.
The public raw source URL was unavailable, so checked the release tarball
by the pinned SHA from the Linux guide.

In a focused live view read pad 1 finger 0 directly. Use relative motion,
1024 mouse counts across the surface (~108° at sensitivity 6), ignore the
desktop duplicate, and seed a fresh origin on touch, lift, loss of focus,
Alt, overlay, disconnect or change of wheel ownership. Up/down follows
the mouse. Keep the existing left stick, trigger mappings and menu input.
An Xbox-only Steam Input layout can hide the trackpads. No physical finger
gesture performed by a human during this run.

Windows installer configuration built 54 steps via CMake 4.3.2 and Ninja.
Compiled tools/validation/test_reborn_pad.c and settings.c with GCC, then on
the Deck with Zig 0.14.1 cc -O1 -UNDEBUG, include output/host, src/platform,
src/hw, src/runtime, sdk/include, link -Lsdk/lib -lSDL3 and run with
LD_LIBRARY_PATH pointing at Play/lib. Test with a private copy of config.ini.
SDL virtual touch plus walk, RT, rejection of duplicate mouse button, both
wheels, re-touch, disabled look, pause, 16 bindings and Vanilla passed.
test_settings with a blank destination passed on Deck. Initial direct
-l:libSDL3.so.0 lookup failed. Retried with the SDK link and runtime library.
Zig warns that native test glibc is capped at 2.41. Release targets 2.31.

Rebuild using [the Linux guide](../LINUX_SETUP.md) on Deck with the
tool hashes in [the first run](2026-12-28-linux-setup.md), CMake 3.31.6,
Ninja 1.11.1.4, five jobs. Archive revision 1647479192d992dd5426912b14d0b32bb3e03c06
and export it as GITHUB_SHA. The first selective source archive omitted
docs/REBORN_MEDIA.md, fixed by including it from this revision. Build with
tools/installer/build_linux_setup.py --out output --sdk sdk --zig zig.tar.xz
--runtime runtime --media-source ../Game --sdl-license ../Game/licenses/SDL3.txt
--iconv-license ../Game/licenses/libiconv.txt. 45 host objects and 25 media
files. The first Windows comparison ran before the expected digest was
available. Verified the saved PC and Deck AppImage against the full hash.
PC sibling RebornSetup-1647479-linux-x86_64. SHA-256
8155fee37d36c1feb4deee7d6d4cd58b127fc894cef4fe9445668d844830b30d.

Timed test of the new files with the previous player on a copy, flags
--disc CUE --headless --pace-test --profile reborn --renderer hw --gpu-driver
vulkan --save-dir . --frames 9690 --loc ru, isolated XDG dirs. 543 / 451 /
6780 external frames in 8959 / 7421 / 113038 ms. Audio padding on 1 at
packet 448 as before. Intro handed back to disc and reached menu. The
first shot timings missed scenes. Used actual start fields 222, 764 and
1214 and corrected for cadence on a second untimed 4930-field run on the
installed new binary. See qa/deck/aligned and qa/deck/menu.png. IDs 3, 20,
30, 40 verified on disk and decoded on PC, not played in the Deck campaign.
Silent tests. Still need physical feel in Desktop Mode and Gaming Mode.

With approval and no running game, first updated a scratch copy from
96dc215 using verified local objects. Booted new build and verified that
--rollback restored a byte-identical old executable. Then updated
~/Downloads/Reborn-Linux/Game-Reborn-60 using the same AppImage. SHA-256
2974f221048bd5806ab780cfc8a41ca0dffe5ae7832d5b942336071cbb35d864 matched
the test. Original c845f82b0708b404adadd5aa79b3f6236f7a488e3133223a49c8f6700d48821a
in .reborn history. Checked all seven old and new movie hashes before
and after the same-filesystem directory switch. Old movies retained at
Game-Reborn-60/movies-backup-96dc215. Restore the build with the versioned
AppImage --target GAME --rollback. With the game closed, rename movies to
a free name and rename movies-backup-96dc215 to movies to undo the separate
media update. Config hash unchanged through testing and deployment.

## Storage

PC before C/D/E/F 23711727616 / 174218764288 / 32567554048 / 583493713920 B.
G initially inaccessible under normal permissions, later measured
1389836107776 B. Before cleanup C/D/E/F 23717146624 / 174218764288 /
31287525376 / 583493713920 B. PC scratch build-fmv-clean28 under the repo,
about 499 MB, no reparse points. Deck home/tmp before 25046065152 /
7684300800 B, before cleanup 22957719552 / 7684300800 B. Deck scratch
~/Downloads/Reborn-Linux/qa-fmv-clean28 about 1.4 GB with four SDK links.
Preserve private old and new packs, A/B evidence and versioned installers.

Cleanup confirmed. Deck scratch removed after verifying safety and both
sets of hashes. Free home / tmp 24381652992 / 7684300800 B. PC removed
197 scratch files (499114255 bytes) and six early mistimed shots, kept
the aligned captures. C/D/E/F/G 23712428032 / 174218764288 / 31791964160 /
583493713920 / 1389836107776 B. No owned test processes or settings pending.
The user rejected this preset for persistent noise and intermittent
oversharpening after deployment. Treat it as a comparison baseline only.
Next step is an isolated source-rate test of clip 2 with other models.
