# Intro detail trials C and D · 2026-12-28

The [native-rate trial B](2026-12-28-intro-native.md) reduced noise but
looked too soft. PC-only follow-up on c60114a. Only the user's US intro
2.STR, SHA-256 9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13.
Baseline B-SCUNet-EDSR.mkv SHA-256
2134384816da7d0a83632dba4bc5f12fe68fac6d30ad5fee1631b11bce2bcc6c.
Both inputs verified. No changes to the game, profile, installers, Steam
Deck, other clips or existing renders. All media and pilot evidence stay
in private folders outside the repository. No frame interpolation.

## Screening

Windows PC, GeForce RTX 5070 Ti Laptop, driver 621.40. ComfyUI venv
PyTorch 2.10.0+cu130, Spandrel 0.4.2, timm 1.0.30, einops 0.8.2.
FFmpeg 8.1.2. Validation with Python 3.10.11, OpenCV 5.0.0, NumPy 2.2.6.
Inspected the [OpenModelDB catalogue](https://github.com/OpenModelDB/open-model-database)
(672 entries, main zip SHA-256 243a20f28170256cfb96e11369c0f2e087749dac8de38223de901166ddf02293)
and upstream releases. Seven additional checkpoints, weights_only.
The previous note links scunet.pth and edsr.pt, also needed here.

| Local file and source | SHA-256 |
| --- | --- |
| [sgi.pth](https://openmodeldb.info/models/4x-SGI) | d6745bf5e30f5387b605a44eaa72b5e26585d145f516a9b377788b9c633eec58 |
| [cgi.pth](https://openmodeldb.info/models/2x-CGIMaster-v1) | 1cd831c35f1ac3a74d054e96362c145ac9d2a3abd0651fbb9802f42cc302b013 |
| [span.pth](https://openmodeldb.info/models/4x-Nomos8k-span-otf-weak) | 26e7ef6483faf93b47f48af262ed4bb8dededa20af34a923e344cb63cafeec0a |
| [medium.pth](https://openmodeldb.info/models/4x-Nomos8k-span-otf-medium) | c1a4395b6d34ffa86b1c6e8a443d32ccaba7a53fabf600f7c17d804cc8156b46 |
| [plk.pth](https://openmodeldb.info/models/4x-NomosWebPhoto-RealPLKSR) | a9db66c9b674c6a5025b6ef3bee71a57c33b8605d8a2de0980470f89002efbbe |
| [game.pth](https://github.com/Kim2091/Kim2091-Models/releases/download/2x-GameUpV2_TSCUNet/2x-GameUpV2_TSCUNet_Small.pth) | 58ad3ccdd62d76f9914a00e3c9fe4baa0972fd5399426aefdf01145add2f0c10 |
| [debink.pth](https://github.com/Kim2091/Kim2091-Models/releases/download/1x-DeBink_TFDAT/1x_DeBink_TFDAT.pth) | 5039db3caa6f63fa5d519c7c5863924b71cad8b5888b7bf03d619b196f881ff9 |

Kim2091 lists CC BY-NC-SA 4.0 for DeBink in the release metadata.
This is a local model experiment. No weights, upstream modules, film
frames or audio in Git. For C/D place original byte copies of
[tfdat_arch.py](https://raw.githubusercontent.com/Kim2091/TFDAT/490dd9a003866a3ff05ab8ac17776648475985f4/models/tfdat_arch.py)
and [arch_util.py](https://raw.githubusercontent.com/Kim2091/TFDAT/490dd9a003866a3ff05ab8ac17776648475985f4/models/arch_util.py)
under weights/models. Source inspected and hashes pinned in fmv_detail.py.
The first normalized copies had different line endings. Restored upstream
bytes before final tests. The GameUp pilot also needs an empty models/__init__.py
and network_scunet.py, network_tscunet.py from
[TSCUNet](https://github.com/Kim2091/TSCUNet/tree/dd8bb78bd4aa05be2c69221cf09d1d5502526cce/models).
Removed the unused profiling import from network_scunet.py for inference.
timm.models.layers emitted a nonfatal migration warning.

Private QA scripts pilot.py, game.py, deb.py and prec.py run from the repo
root via the torch Python with the FFmpeg path as the first argument.
Use a scratch copy next to the named weights. qa/fmv_detail.py is the
earlier 72-frame pilot implementation only. Use tools/fmv_detail.py for
both final renders. Source indices 134, 493, 630, 947, 1025, 1235, 1680,
1821, 2415, 2835 cover the title, bars, steam, face, metal and hangar.
Additional consecutive intervals 485–509, 935–954 and 1815–1831.
Pilot timing after warmup 3.22 s for 60 more images in batches of six.

- rawgrid.png compares bicubic, B, SGI, CGIMaster, Nomos weak, RealPLKSR.
  SGI made compression blocks stand out on the face. CGIMaster drew heavy
  outlines on steam and bars. RealPLKSR invented texture on smoke and skin.
- pregrid.png compares B, EDSR on clean, then SGI, weak/medium Nomos and
  RealPLKSR on 72% SCUNet plus 28% input. Direct single-frame SR still
  brought noise back, including in shadows.
- tempgrid.png compares bicubic, B, GameUp small, DeBink, DeBink with
  EDSR, DeBink with Nomos medium. GameUp retained grille highlights
  but also bright specks in the hangar. DeBink handles Bink artefacts.
  MDEC differs, so use only a bounded luminance contribution.
- trygrid and trygrid2 are pilot crops. Initial high caps (.105 at input
  and .241 on high-contrast upscaled edges) made faces and lettering too
  hard. Reduced both and added a motion check before reusing prior detail.

## Final method

B uses the SCUNet real PSNR model and EDSR x4 with a fixed .09 residual
limit at 80% weight. Both new versions still use that clean reference.
TFDAT uses the centre image plus four neighbours clamped at detected cuts.
Recover a high-frequency luma residual if local detail in the input and
prediction agrees. Clamp to ±.088, weight by .23–.48 and confidence.
Keep up to 52% prior restored patch only when both the input and restored
pixels barely changed. No reuse across detected cuts.

C uses EDSR with a .022–.176 residual bound and .73–.89 blend depending
on local support. D adds a bounded contribution from Nomos8k SPAN medium
on fine and medium luma structures. Both limit each output colour channel
to the upsampled local 3×3 extrema before encoding. No unsharp mask,
auto-contrast or synthetic frames. All four CPU invariant tests passed,
including a one-frame shot, flat areas, HDR-like outliers and motion.

## Reproduction

From the repository root in PowerShell, set $python to the ComfyUI venv
Python, $ff to FFmpeg, $i to the prepared weights directory and $o to a
fresh private folder. Use an existing verified B render.

```powershell
$B = "../Reborn-Intro-native-private/B-SCUNet-EDSR.mkv"
$C = "$o/C-Temporal-EDSR.mkv"
$D = "$o/D-Temporal-Nomos.mkv"
& $python -B tools/validation/test_intro_detail.py
& $python -B -u tools/fmv_intro_trial.py ../fmv_raw/raw_str/2.STR $C --ffmpeg $ff --weights $i --clean temporal --batch 6 --span-output $D
python -B tools/validation/check_intro_trial.py $B $C $D --native-only --ffmpeg $ff --report "$o/stability.json"
python -B tools/validation/compare_intro_detail.py $B $C $D --ffmpeg $ff --output $o --font C:/Windows/Fonts/segoeui.ttf
```

## Verified results

Private output ../Reborn-Intro-detail-private. Full 320×160 to 1280×640.
H.264 fast CRF 13 TV yuv420p. Shared CUDA FP16 pass, 197.24 s including
encoding and validation from first encoder start. 3336 real pictures,
8 intro and 37 tail holds for game timing. All 3381 timestamps at
16934400/566107 Hz (29.91377955) within 0.499882 ms, no interpolation.
PCM s16le stereo 37800 Hz, 4271400 samples per channel. Discarded only
verified silent padding beyond 113 s. Decoded PCM byte-identical to
trimmed source, SHA-256 d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75.

| File | SHA-256 |
| --- | --- |
| C-Temporal-EDSR.mkv | b21e6a9da7f75ac99cb21b31d985890cb841cb3a53bdb1858860ffda8d8fc1bf |
| D-Temporal-Nomos.mkv | 46eda2dc9b98b033dc5aac3810a716d2126748e135528e0eccb28ab9dc5c11c7 |
| Compare-BCD.mp4 | 665bac07c98220ec0a6e7cb0f4bb9be90ec016e992fbf612558c0131c88895fd |

The muted comparison uses seven synchronized 75-frame crops, 480×340
each, 1:1, no scaling. Initial MP4 frame synchronization rounded PTS
by up to 8 ticks at 16934400 Hz. Set an explicit time base and timestamps
after hstack. Final decode verifies all 525 PTS exactly 566107 ticks
apart, 17.55 s. BCD-1 through BCD-5 PNGs come from the filter graph
before MP4 compression. All five are identical across the timing fix.

For 3154 quiet pairs and 1777 strong-edge pairs in the encoded MKVs,
use shared low-motion masks at 640×320. Measure high-pass differences
in 8-bit codes. Ratio is median of per-pair edge contrast relative to B
when B exceeds 1. Relative change uses absolute edge contrast change
divided by the mean of the two instants, denominator at least 1.
First pass noise.json, second pass stability.json adds relative changes.

| Trial | Quiet Y / chroma | p95 Y / chroma | Edge median | Ratio | p95 change | p95 relative |
| --- | --- | --- | --- | --- | --- | --- |
| B | .50462 / .13130 | .86582 / .41923 | 10.76808 | 1 | .51355 | 5.605% |
| C | .48538 / .11691 | .87644 / .38805 | 11.81656 | 1.10606 | .58731 | 5.861% |
| D | .48199 / .11708 | .87143 / .39053 | 11.90271 | 1.12292 | .57486 | 5.492% |

D has the most legible thin bars and lettering. Relative to B average
quiet luma variation fell 4.5% and chroma 10.8%. Peak-region p95 Y
rose 0.65% and absolute edge modulation rose. At source frames 194,
2203 and 2275 the worst absolute changes overlap the original title fade,
red flash and movement at the grating. See qa/worst-source.png and
qa/worst-D.png, paired previous/current images. Motion and coding noise
also affect all metrics. No clean reference exists. More edge contrast
cannot establish that all inferred details are correct. Rack focus in
the original remains soft and tiny diagonal lines can still shimmer.
Review D at playback speed, especially steam, teeth on the grille and
fine facial outlines, before choosing whether to proceed beyond this intro.

## PC housekeeping

Only build-intro-detail30 used for temporary checkpoint downloads, CUDA
cache, pilots, RGB dumps and alternate comparison timing. No installs,
system setting changes, simulated input, background service or Deck access.
C/D/E/F/G free bytes before 23713067008 / 174218764288 / 31612211200 /
583493713920 / 1389836107776. Before cleanup E had 29760483328 bytes free.
Volume enumeration needed a retry with permission to query Windows CIM.

Confirmed the notes and QA evidence readable outside scratch. Rechecked
both MKV hashes and the final MP4 after copying. No test processes left.
Removed only the guarded scratch tree (160 files, 1642255187 bytes, no
reparse points) and verified its absence. Free C/D/E/F/G in bytes after
cleanup 23710343168 / 174218764288 / 31380406272 / 583493713920 /
1389836107776. No outstanding cleanup.
