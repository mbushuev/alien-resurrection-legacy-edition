# Intro F · native-rate detail transfer · 2026-12-29

PC, base a795771, US 2.STR only. The desired behavior is the persistence
of [E](2026-12-28-intro-focus.md) with stronger surface and facial detail
like [Rhea](2026-12-29-intro-topaz.md), no overlay and no interpolation.
No clean Rhea master among local exports. Only the previously installed
legacy Topaz app and trial files were found. No new Topaz session,
subscription, change to trial files, upload, Deck, game or profile changes.
Use the trial solely as a quantitative contrast reference. All picture
content is generated from E and the user's MDEC source. This is a hybrid
by local response, not a composited Topaz render.

## Inputs and setup

Windows PC, GeForce RTX 5070 Ti Laptop, 621.40. FFmpeg 8.1.2, Python 3.10,
OpenCV 5.0.0, NumPy 2.2.6. For GPU stages use the existing ComfyUI
environment with PyTorch 2.10.0+cu130 and Spandrel. Local weights only.
The first restricted model listing could not access G. Read-only host
check and GPU stages used approved host access. No package installation.

| Input | SHA-256 |
| --- | --- |
| 2.STR | 9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13 |
| E-Motion-Focus.mkv | db01f7b92894395e8e624e72ec4c5f1b342ccd6c77cef251755fe2db2d790686 |
| Intro-Rhea.mkv | 896527e317c9babe8cb15305a4040ce773e77613102c254d6d0a1364f8b763cd |
| RealESRGAN_x4plus.pth | 4fa0d38905f75ac06eb49a7951b426670021be3018265fd191d2125df9d682f1 |

Free C/D/E/F/G at start, bytes 21887909888 / 174218764288 /
30537199616 / 583493713920 / 1389836107776. Scratch build-intro-fusion33
under the repo. Private outputs outside Git in ../Reborn-Intro-F-private.

## Method and reproduction

1. Estimate DIS flow in both directions on E, preserving D as the default
   for the previous scripts. Use half-size luma and the existing cut
   sentinel. 27.6 s, 1366016000 bytes of motion data.
2. Downsample E and Rhea to the MDEC grid in TV range. Normalize the MDEC
   source exactly once. The initial extraction failed in FFmpeg because
   extractplanes did not negotiate the format after scale. Explicit planar
   4:2:0 solved it. Calibrate a local nonnegative slope for the component
   of Rhea detail correlated with missing MDEC signal. Smooth within shots,
   store an 80×40 scalar coefficient field per picture. Only those scalar
   gains depend on Rhea. A feature absent from the source has zero
   covariance and cannot be introduced through that path. Median slope
   .02459, p75 .11943 and p95 .40258. Align the residual on the native
   grid with forward / backward checks and up to four neighbours on each
   side on faces, two elsewhere. Calibration and temporal integration 25.5 s.
3. Restore only three source windows with RealESRGAN x4plus. Start from
   E colour with aligned MDEC residuals, stretch the tank shot before the
   network and reverse this normalization on output. Keep luma only.
   Local inference took 30.3 s. No face generator, no reference colour.
4. For the face behind glass, register 38 matching pictures 847–884 to
   source index 876. Six iterations project a common estimate back to the
   individual low-resolution camera grids and accumulate bounded corrections.
   Use only the central face and reject high-contrast boundaries with
   parallax. Use a separate focus reference on 1211–1242 from this same
   take's 1243, feathered with the lens transition. Indices exclude holds.
5. Apply motion consensus to E and the bounded proposals on the GPU. Use
   local limits on strong edges and smooth only low-level fluctuations in
   quiet areas. Preserve E chroma with gated noise reduction. Reuse the
   intro encoder and XA sample verification. H.264 CRF 13 fast, yuv420p,
   1280×640, PCM 37800 Hz stereo. No interpolation or FPS conversion.

Use fresh $i and $o directories. Run from repository root with stock
FFmpeg as $ff. Environment settings below apply only to the test process.
Use --pilot with a new PNG output instead of the MKV for a six-frame
proof. The comparisons use identical 75-frame sections at native scale.

```powershell
$py = 'G:/AI/ComfyUI/venv/Scripts/python.exe'
$weights = 'G:/AI/ComfyUI/models/upscale_models/RealESRGAN_x4plus.pth'
$src = '../fmv_raw/raw_str/2.STR'
$e = '../Reborn-Intro-focus-private/E-Motion-Focus.mkv'
$rh = '../Reborn-Intro-Topaz-private/Intro-Rhea.mkv'
$env:TMP=$env:TEMP=$env:TORCH_HOME=$env:CUDA_CACHE_PATH=(Resolve-Path $i).Path
python -B -c "import sys;from pathlib import Path;sys.path.append('tools');from fmv_intro_flow import estimate;from fmv_intro_external import E_SHA;estimate(sys.argv[1],Path(sys.argv[2]),Path(sys.argv[3]),expected=E_SHA)" $ff $e "$i/E.flow"
python -B tools/fmv_intro_calibrate.py $src $e $rh "$i/E.flow" "$i/guide.npz" --ffmpeg $ff
& $py -B tools/fmv_intro_face_detail.py $e "$i/guide.npz" $weights "$i/face.npz" --ffmpeg $ff
$mix = "$o/F-Detail.mkv"
& $py -B tools/fmv_intro_fusion.py $src $e "$i/E.flow" "$i/guide.npz" "$i/face.npz" $mix --ffmpeg $ff
python -B tools/validation/test_intro_fusion.py
python -B tools/validation/check_intro_trial.py $e $mix --native-only --report "$o/stability.json" --ffmpeg $ff
python -B tools/validation/check_intro_motion.py $e $mix --report "$o/motion.json" --ffmpeg $ff
python -B tools/validation/check_intro_trial.py $e $rh $mix --native-only --trial-overlay --report "$o/stability-all.json" --ffmpeg $ff
python -B tools/validation/compare_intro_detail.py $e $mix --ffmpeg $ff --fusion --output $o --font C:/Windows/Fonts/segoeui.ttf
```

## Iterations

The initial six-frame test showed insufficient separation of the brows.
The second added the common estimate and rack reference. A broad region
caused a second edge at the cheek. Shrinking it, gating on the local
gradient and reducing high-band amplification fixed that visible artifact
in the checked encoded frame. The first complete encode (69.33 s) gave
9.13% more median edge contrast than E and quieter mean luma fluctuations
(.42280 to .41160), but slightly higher chroma fluctuation (.11998 to
.12085) and a small rise in absolute change on the tank and focus shots.
First full encode SHA-256 c5ae5e647c188ec1369e5455cbb375bec2e3809d59690b58dcac8663db1d566f.
Second pass adds bounded mid-band contrast in dim light and on the
eyelids and lips, with more selective chroma smoothing. Four calibration
tests pass, covering the source-only constraint, contrast polarity,
scene cuts and invalid motion.

## Selected render and evidence

Kept the second pass (54.45 s encode and checks). 3336 real pictures,
8 + 37 holds, 3381 displayed, 16934400/566107 Hz. All timestamps equal
to E, maximum rounding 0.499882 ms. Identical 4271400 stereo PCM samples
per channel with SHA-256 d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75.
The 20 largest changes in 128×64 luma occurred on the same frames in
both clips. The largest mean thumbnail difference was 1.616/255 on
frame 2282. Inspected that frame and 2211, corresponding to the peak
edge change, for displaced lights or afterimages. All 600 timestamps in
the short 1:1 split-screen comparison were checked. It is silent. The
full MKV has original sound. The six previous restoration tests and
four prior detail tests passed in addition to the four new tests.

| Local file | SHA-256 |
| --- | --- |
| F-Detail.mkv | 2a898f179bef518482fa6aee35bd2ad7aa6d8e03bf28c101ad463a283ddef3c6 |
| Compare-EF.mp4 | 73efebb388ff0394a3610ab83b8bb1b796b5d7ea5a9e4a45e9516da406d6e9c7 |

Full image, E vs F. The shared low-motion selection includes 3154
neighbouring picture pairs and 1865 edge pairs. Measurements are luma
and chroma changes in high-frequency content, in 8-bit code units.
Their masks depend on both clips. Use the paired baseline in each run.

| Measure | E | F |
| --- | ---: | ---: |
| Mean quiet luma change | .41947 | .40063 |
| Mean quiet chroma change | .11978 | .11386 |
| p95 quiet luma change | .76282 | .75209 |
| Median paired edge ratio | 1 | 1.110 |
| p95 relative edge magnitude change | .04490 | .03934 |
| p95 absolute edge magnitude change | .48017 | .50368 |

A separate comparison with the same central rectangle excluded from
all three numerical scores gave mean quiet luma changes .41438 / .86540 /
.39605 for E / Rhea / F, with p95 .75315 / 2.12435 / .73872 respectively.
No exclusion is used in the full E vs F or Farneback measurements.

| Area | Pairs | Fine luma level E / F | Registered change E / F | Relative change E / F |
| --- | ---: | ---: | ---: | ---: |
| Grating | 39 | 13.734 / 15.028 | 3.912 / 3.350 | .2936 / .2321 |
| Steam | 67 | 5.026 / 6.028 | 1.132 / 1.095 | .2007 / .1669 |
| Tank | 35 | 5.440 / 6.159 | .673 / .686 | .1237 / .1131 |
| Table | 87 | 7.297 / 8.219 | 2.148 / 1.935 | .2941 / .2438 |
| Focus change | 32 | 2.900 / 3.538 | .573 / .593 | .1880 / .1650 |
| Backlight | 61 | 16.403 / 17.986 | 2.354 / 2.319 | .1453 / .1296 |

These regions include some background. More contrast is not proof of
recovered anatomical detail. Absolute temporal change rose slightly at
the tank and focus change, and the p95 absolute edge change rose 4.9%.
Relative change fell in all six areas. The brows, nose and lips read a
little more clearly. The eyes behind glass remain soft. Severe clipping
and intentional lens blur are still visible. No claim of uncompressed
master fidelity or complete absence of shimmer. Review 00:28–00:42 at
native size before tuning anything else. No changes to other clips.

## Storage

Private folder includes faces-F.png (E left, F right), comparison,
standalone clip and qa. Run python -B "$o/qa/check.py" $ff $o for an
independent audio, timing and cut check. Reports and eight labeled stills
in qa. Earlier metrics, pilots and patches in qa/early. Apply each patch
separately on a disposable copy to repeat the relevant version. All
three passed git apply --check. Confirmed private file hashes, PNGs
and reports readable outside scratch. Preserved total 93887904 bytes.
The 72 files, 2178909741 bytes in build-intro-fusion33 are session-owned
flow, gain and candidate arrays, CUDA caches, temporary proofs, first
encode and exact copies of final evidence. No linked files or reparse
points. No simulated controls or persistent settings changes.

After verifying all names, sizes, paths, links and both deliverable
hashes, removed the 72 scratch files. The directory is absent. No test
Python or FFmpeg process remains. No access to Steam Deck this session.
Final C/D/E/F/G free bytes 21860683776 / 174218764288 / 30414786560 /
583493713920 / 1389836107776.
