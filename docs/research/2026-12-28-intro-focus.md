# Intro E · Face detail and motion stability · 2026-12-28

PC only, based on 363988e. The [D trial](2026-12-28-intro-detail.md)
still looked too soft, particularly faces. Use only the US 2.STR and the
verified D derivative from the user's own source. No 60 Hz render,
interpolation, other movies, Steam Deck access, game or installer changes.

## Research and choice of approach

- [Satsuki, FFVII SYW, reply 293](https://forums.qhimm.com/index.php?topic=20434.275)
  describes extracting the PSX movies, using AviSynth before and after
  ESRGAN and tuning shots per movie. Kept the idea of local treatment.
  Skipped their DAIN step to keep the original cadence.
- [Wing Commander IV remaster](https://wcrespace.com/remastering-a-masterpiece/)
  uses DVD masters and AviSynth/FFmpeg prep before Topaz Video Enhance AI.
  The available 320×160 progressive MDEC material here does not call for
  deinterlacing. Preserved the compressed source's cadence and black level.
- [Shang et al.](https://arxiv.org/abs/2309.07054) describe using sharper
  nearby images as guides. Used a separate, shot-specific ECC registration
  for the rack focus. No transformer from that paper was run.
- Also reviewed [KEEP](https://github.com/jnjaby/KEEP) as a video portrait
  alternative. Tested [GFPGAN v1.4](https://github.com/TencentARC/GFPGAN)
  locally. Even aligning eyes by hand and disabling random noise produced
  open eyes on closed lids, new mouths, changed gaze and skin detail.
  This route was rejected. No portrait model pixels enter E.
- A [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN) x4plus pass on
  downsampled D, with and without 42% source, recovered line structure
  but also clipped light, noise and incorrect facial contours. Use only a
  confidence-weighted luminance residual with temporal checks.

## Reproduction and evidence

Windows PC, GeForce RTX 5070 Ti Laptop driver 621.40. ComfyUI's existing
Python environment, PyTorch 2.10.0+cu130 and Spandrel 0.4.2. CPU analysis
Python 3.10.11, NumPy 2.2.6, OpenCV 5.0.0. FFmpeg 8.1.2. The initial
restricted model directory listing failed, then succeeded with permission.
No packages or services installed. Model states loaded with weights_only.

| Input | SHA-256 |
| --- | --- |
| 2.STR | 9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13 |
| D-Temporal-Nomos.mkv | 46eda2dc9b98b033dc5aac3810a716d2126748e135528e0eccb28ab9dc5c11c7 |
| RealESRGAN_x4plus.pth from local ComfyUI | 4fa0d38905f75ac06eb49a7951b426670021be3018265fd191d2125df9d682f1 |
| [GFPGANv1.4.pth](https://github.com/TencentARC/GFPGAN/releases/download/v1.3.0/GFPGANv1.4.pth), pilot only | e2cd4703ab14f4d01fd1383a8a8b266f9a5833dacee8e6a79d3bf21a1b6be5ad |

Reproduce from the repo root. Set $ff to FFmpeg, $i and $o to separate
fresh directories. Set TORCH_HOME, CUDA_CACHE_PATH, TMP and TEMP only in
the test process to the absolute scratch path. Allow 5 GB of scratch space.

```powershell
$python = "G:/AI/ComfyUI/venv/Scripts/python.exe"
$weights = "G:/AI/ComfyUI/models/upscale_models/RealESRGAN_x4plus.pth"
$src = "../fmv_raw/raw_str/2.STR"
$d = "../Reborn-Intro-detail-private/D-Temporal-Nomos.mkv"
$e = "$o/E-Motion-Focus.mkv"
& $python -B tools/fmv_intro_predict.py $src $d "$i/rrdb.y" --weights $weights --ffmpeg $ff
python -B tools/fmv_intro_flow.py $d "$i/pair.flow" --ffmpeg $ff
& $python -B tools/fmv_intro_restore.py $src $d "$i/rrdb.y" "$i/pair.flow" $e --ffmpeg $ff
& $python -B tools/validation/test_intro_restore.py
& $python -B tools/validation/test_intro_detail.py
python -B tools/validation/check_intro_trial.py $d $e --native-only --report "$o/stability.json" --ffmpeg $ff
python -B tools/validation/check_intro_motion.py $d $e --report "$o/motion.json" --ffmpeg $ff
python -B tools/validation/compare_intro_detail.py $d $e --font C:/Windows/Fonts/segoeui.ttf --ffmpeg $ff --output $o
```

Private output folder ../Reborn-Intro-focus-private. QA scripts, earlier
settings as patches, logs, first-pass metrics and cropped evidence inside
qa. Run scratch copies of portrait_pilot.py and finish_pilot.py from the
repo root via the venv Python with $ff as first argument. Place the GFPGAN
checkpoint next to the first, the two predicted fields next to the second
and pass a fresh tag as second argument to the latter. Use pilot.patch
on a disposable copy for the first coefficients. In face-test.png the top
row is the aligned input, bottom the GFPGAN guess. A non-contiguous view
initially failed in GFPGAN's linear layer. Passing a contiguous tensor fixed
it. sr-test.png columns are bicubic source, D, direct RRDB on D reduced 4×
and the 42% input mix. test-v1.png shows D, temporal result, refocused
result and unguarded neural luma. Full-strength edges around the nose
looked painted during defocus, so reduce neural detail in the face mask
there and limit the sharper frame's high-frequency boost.

## What E changes

1. Check both source hashes. Recover 3336 images by skipping D's eight
   head holds and 37 tail holds. Average D into the original pixel grid.
   Add 12% of the RGB difference and 18% of the luminance difference from
   MDEC. Run FP16 RRDB channels-last in batches of six. Keep only predicted
   luma. This took 340.35 s. Independent two-way DIS flow on 640×320 D
   images took 20.37 s on CPU, five workers, finest scale 1. Quantize at
   1/64 of a half-resolution pixel at 320×160. Use a sentinel across cuts.
2. Remove low frequencies from the neural difference. Bound it softly by
   local source contrast. Sample up to four adjacent frames by composing
   motion vectors in each direction and resampling once. Reject occlusions
   by reverse-flow, boundary and luma checks. Stabilize the baseline and
   the proposed detail separately. The same context spans batch edges.
3. Three soft tracks cover tank, operating table and rack focus. They only
   adjust strength. For source frames 1211–1242 register frame 1243 of the
   same shot with a six-parameter ECC transform, limiting blend and spatial
   coverage. The 1258 donor was rejected because cropping the eyes produced
   implausible scale changes. Alignment with 1243 passed the .985 score
   and .9–1.3 determinant checks. This is specific to the verified clip.
4. First RGB pass took 66.24 s. Against D the quiet Y/chroma changes rose
   from .49867/.11884 to .52874/.15595. See qa/first-*.json and rgb.patch.
   The final pass works on D's YUV420 planes, limits quiet-region residuals
   and slightly stabilizes small chroma differences on aligned neighbours
   without importing neural colour. No global sharpening filter. Same
   libx264 fast CRF 13. Final pass 78.31 s including validation. Times
   overlap some CPU tests and are indicative only.
5. All six motion tests and four earlier detail tests passed. These include
   batch edges, flat regions, a transient detail, cut isolation, inconsistent
   flow and chroma gating. Validate the movie independently on decode.

## Measurements and limitations

Full 1280×640 E SHA-256 db01f7b92894395e8e624e72ec4c5f1b342ccd6c77cef251755fe2db2d790686.
All 3381 timestamps at 16934400/566107 Hz within 0.499882 ms. The same
3336 pictures plus 8/37 holds. Stereo s16le at 37800 Hz, 4271400 samples
per channel, verified unchanged from the intro excluding silent padding
after 113 s. PCM d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75.
Muted D/E comparison SHA-256 323e84350cb320b1c4b8d246fefca83acd83765a958120adbe63a742854325dc.
Eight 75-frame windows cropped 1:1, all 600 decoded timestamps verified
at the exact field-derived rate. PNGs precede comparison compression.

Shared masks recalculated per comparison, so D varies slightly across
runs. Final 3154 quiet and 1800 strong-edge pairs. High-pass change in
8-bit codes. Median paired contrast ratio 1.09455. p95 relative edge
change decreased from .05463 to .04529. Worst absolute changes at the
existing logo fade and red flash. Quiet Y .49427 to .42004, p95 .90037
to .78723. Quiet chroma .11856 to .11923, p95 .39420 to .40777. The
small chroma regression remains. Brightness stability improved.

The independent Farneback test registers the mean of both renders at
640×320, with a different motion estimator and shared validity mask.
Numbers are medians, ordered D then E. Each row covers a region including
some surrounding background. These measure signal and flicker proxies,
not an accuracy score against an uncompressed reference.

| Region | Pairs | Fine luma contrast D / E | Aligned absolute change D / E |
| --- | --- | --- | --- |
| Floor bars | 39 | 11.014 / 13.418 | 4.858 / 3.926 |
| Steam | 67 | 4.552 / 5.181 | 1.488 / 1.185 |
| Tank face | 35 | 4.924 / 5.902 | .933 / .704 |
| Operating table | 87 | 7.047 / 7.434 | 2.987 / 2.167 |
| Rack focus | 32 | 1.980 / 2.929 | .652 / .599 |
| Backlit grating | 61 | 13.392 / 16.569 | 2.667 / 2.361 |

Fine bars, mouth and closed eyelids separate more clearly in crops.
The clone behind glass is still vague and the focus pull remains soft.
Heavy compression, clipped light and very small faces limit inference.
Some hard diagonal lines can shimmer. Review E in motion before further
changes. A higher-quality source or manual reconstruction would be needed
to establish details missing from all frames. Other movies remain out of scope.

## Storage

PC only. Free C/D/E/F/G in bytes at start 23708147712 / 174218764288 /
31379361792 / 583493713920 / 1389836107776. Scratch directory
build-intro-portrait31 contains only the local GPU cache, pilot download,
model predictions, flow, logs, diagnostic frames and staged final outputs.
No simulated controls or system setting changes.

Confirmed the notes, video hashes, pilot evidence and final metrics readable
outside scratch before removal. One temporary MKV was briefly locked.
Rechecked its full hash against the saved copy, verified the remaining 23
files and retried. The 84-file 4803723766-byte scratch tree is gone.
No test processes running or outstanding cleanup. PC free bytes after
C/D/E/F/G 23746719744 / 174218764288 / 31253991424 / 583493713920 /
1389836107776.
