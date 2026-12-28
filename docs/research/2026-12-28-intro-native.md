# Intro model selection at native cadence · 2026-12-28

The previous [multi-frame test](2026-12-28-vsr-trackpad.md) was rejected
for intermittent sharpening and persistent noise. New experiment from
6bccc4d. Only the user's US intro 2.STR (79024848 B, SHA-256
9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13).
No writes to either installed game. No Deck use in this new trial. All
other clips excluded. Previous 60 Hz intro used for offline measurement
only. No interpolation network or synthetic motion in either trial.

## Models and inputs

Official releases, temporary download names below. ModelLoader from
Spandrel 0.4.2 for SCUNet and SwinIR, explicit torch functional evaluation
for the two other published tensor layouts. Pinned digests and weights_only.
FastDVDnet source was read to verify topology and normalization. No
downloaded executable or model code was run. See also
[FastDVDnet](https://arxiv.org/abs/1907.01361),
[SCUNet](https://github.com/cszn/SCUNet),
[EDSR](https://github.com/sanghyun-son/EDSR-PyTorch) and
[SwinIR](https://github.com/JingyunLiang/SwinIR).

| Local checkpoint | SHA-256 |
| --- | --- |
| [fast.pth](https://raw.githubusercontent.com/m-tassano/fastdvdnet/master/model.pth) | 9d9d8413c33e3d9d961d07c530237befa1197610b9d60602ff42fd77975d2a17 |
| [scunet.pth](https://github.com/cszn/KAIR/releases/download/v1.0/scunet_color_real_psnr.pth) | fa78899ba2caec9d235a900e91d96c689da71c42029230c2028b00f09f809c2e |
| [swin.pth](https://github.com/JingyunLiang/SwinIR/releases/download/v0.0/002_lightweightSR_DIV2K_s64w8_SwinIR-S_x4.pth) | 09fad24e32ae62722e1a055efde9921328f4137981bab0a42a4a3a806306c58e |
| [edsr.pt](https://cv.snu.ac.kr/research/EDSR/models/edsr_baseline_x4-6b446fab.pt) | 6b446fab734f4de74448d2fd1f3f990f5bae726e49dc7eff2ae9cefe444a1723 |

PC Windows, GeForce RTX 5070 Ti Laptop, driver 621.40, ComfyUI venv
PyTorch 2.10.0+cu130, FFmpeg 8.1.2. Pilot frames (0-based) 134, 947,
1235, 1821, 630, 2415, 1680, 2835. Decode progressive full-range
320×160 MDEC to RGB24 as-is. The varying focus in the face close-up
is in the source. Initial pilot call missed FFmpeg argument. Repeated
with full executable path. The probe ran 4-image batches at about
27 ms/image for half SCUNet and 114 ms/image for float SwinIR. A future
torch.meshgrid indexing warning was nonfatal. ModelLoader did not
recognize the baseline EDSR file, so used the 16-block version with
the checkpoint's own colour shifts and two pixel shuffle passes.

FastDVDnet with sigma 9 and 16 changed average source channels by
1.79 and 2.44 code values respectively, SCUNet PSNR by 2.28. Sigma 16
lost small objects and stars. Clean before enlargement. The unbounded
SwinIR pilot (float32 and autocast bfloat16) drew very thin, hard
edges on lettering. The controlled full comparisons share the softer
EDSR baseline x4, fixed 80% of the difference from a bilinear enlargement
with per-channel residual capped at 0.09 before blending. Bound the
result to the interpolated cleaned 3×3 colour extrema. No CAS, GAN,
sharpening filter, dynamic contrast, RealBasicVSR or RIFE. Pilot contrasts
do not isolate SR from the limiter. The A/B comparison isolates denoising.

## Reproduce

Run from the repo. Use fresh output filenames under an existing OUT.
Use the private FFmpeg build for FFMPEG. With --samples the render
tool writes just the eight raw RGB24 frames. For the check script use
PC Python 3.10.11 with OpenCV 5.0.0 and NumPy 2.2.6. Pass the previous
private pack's movies/2.mkv as OLD. Its frames are sampled nearest each
real source instant. Only the source and new trials are needed to render.

```sh
python -B tools/fmv_intro_trial.py ../fmv_raw/raw_str/2.STR OUT/A-FastDVDnet-EDSR.mkv --weights WEIGHTS --ffmpeg FFMPEG --clean dvd --sr edsr --sigma 10
python -B tools/fmv_intro_trial.py ../fmv_raw/raw_str/2.STR OUT/B-SCUNet-EDSR.mkv --weights WEIGHTS --ffmpeg FFMPEG --clean scunet --sr edsr
python -B tools/validation/check_intro_trial.py OLD OUT/A-FastDVDnet-EDSR.mkv OUT/B-SCUNet-EDSR.mkv --ffmpeg FFMPEG --report OUT/noise.json
```

A uses the published five-frame denoiser in two triplet stages with
batch-normalization folded into convolutions. Clamp context at detected
cuts (mean RGB change >28 or >24% of channels change by >42 at stride 4).
B processes each picture independently with the real PSNR weights.
Both use CUDA FP16, 8 source frames/batch, H.264 CRF 13 fast, yuv420p TV
range, 1280×640. Source rate follows the two-field schedule in
tools/prepare_fmv.py. 16934400/566107 = 29.91377955 Hz. The STR demuxer's
15 fps label would double duration. The 8 start and 37 end held frames
align the picture with the original 113 s stereo XA window. Discard only
the verified silent XA padding. Verify the 3336 real pictures plus 45
holds, zero generated intermediates, 4271400 samples per channel at
37800 Hz and presentation error below 0.5 ms. The current Reborn player
would expand native frames into 60 Hz presentation packets using FFmpeg
fps=60. No changes to player or installed files. Preview files directly.

## Measurements and limitations

Local sibling Reborn-Intro-native-private. A 85935351 bytes, 87.78 s to
render and verify. B 86986593 bytes, 150.44 s. Both decoded completely,
max PTS error 0.499882 ms. The decoded 37800 Hz 16-bit stereo stream in
each matched the source segment byte for byte, SHA-256
d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75.
Individual output JSON files include parameters and verified SHA-256.
The new outputs and unmodified input match in duration after excluding
the verified silent sector padding. No subjective listening test.

Apply the earlier temporal high-pass proxy on matched real frames only.
Three-way shared mask at 640×320. Use 3121 quiet pairs with ≥1024
eligible pixels. For strong edges use 1589 pairs with ≥512 pixels of
9×9 local spread ≥64 and the same low motion gate. Edge change is the
absolute difference of mean absolute high-pass luma between consecutive
images on those pixels. Units in 8-bit codes. noise.json retains results.

| Output | Weighted Y / chroma | p95 Y / chroma | p95 edge change |
| --- | --- | --- | --- |
| Previous VSR sampled at native instants | 1.85343 / 0.27692 | 4.56456 / 0.89399 | 2.56986 |
| A | 0.36347 / 0.10316 | 0.67889 / 0.36412 | 0.51631 |
| B | 0.42894 / 0.12468 | 0.76652 / 0.39993 | 0.55194 |

These are indicators of temporal variation, sensitive to blur, residual
motion and compression as well as undesirable noise. The prior baseline
can contain interpolated frames near the matched timestamps. No claim
of recovered original detail or elimination of artefacts. Max edge
change on both new encodes at source index 493 near the moving grating
and steam (16.75 s), previously 1025 at the arm and bright face (34.53 s).
A is calmer in flat areas but the facial contour shows more MDEC residue
and small stars fade. B cleans this face better and preserves more light
points in the hangar. Small objects and faces still soft, the face at
the knife is already defocused in the disc frames. No other clips to
process until user reviews motion.

AB-1..4.png compare left A / right B at encoded frames 142, 955, 1243,
1829. FFmpeg select exact indices, crop=622:334:198:76 per input,
hstack, passthrough. For offline pilots, qa/sheet.png is source /
DVD sigma 9 / DVD sigma 16 / SCUNet. qa/edsr.png is limited EDSR /
unlimited SwinIR pilot on SCUNet output. qa/edge.png is the original
source check. qa/pilot.py takes ffmpeg as first parameter and qa/probe.py
checks available models. Copy them to a new scratch folder beside the
weights and run from repo root. No runtime, decoder or Deck updates.

PC only. Free C/D/E/F/G at start 23712428032 / 174218764288 /
31791964160 / 583493713920 / 1389836107776 bytes. Scratch
build-fmv-source29 contains 93 disposable files, 521508585 bytes of
test weights, context pilots, RGB frame buffers and CUDA cache. All
test processes finished. Personal encodes and evidence are outside it.

The 93-file scratch tree was deleted after verifying the exact directory,
no reparse points, evidence copies and both deliverable hashes. Free C/D/E/F/G
after cleanup 23711961088 / 174218764288 / 31612416000 / 583493713920 /
1389836107776 bytes. No temporary settings, simulated inputs or pending cleanup.
