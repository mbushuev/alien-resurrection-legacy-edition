# Intro-only Topaz Video AI test · 2026-12-29

PC, base 7521813. User requested only US 2.STR, original timing and a
comparison with [E](2026-12-28-intro-focus.md). No game or profile changes.
No Deck access. User explicitly approved an official watermarked local
demo. No subscription, upload, watermark modification or cloud processing.

## Search for complete existing work

Searches in English and Russian for the game title combined with PSX,
PS1, SLUS, FMV, full cutscenes, HD, Topaz, upscale, STR and replacement
packs. Checked game-specific videos, fan discussions, GitHub and mod sites.
As of this search no verified, timing-matched replacement set surfaced
for all seven US assets (0, 1, 2, 3, 20, 30 and 40). This is not proof
that none exists. The other six clips were not processed.

- [Pernoelle](https://www.youtube.com/watch?v=bQRkyn1KgWk) and
  [another 1080p60 intro](https://www.youtube.com/watch?v=rnpQfhMa1WY)
  list the opening. The titles do not establish original master quality.
- The [4K60 longplay](https://www.youtube.com/watch?v=ZO2pU2WqONY)
  describes an upscaled PlayStation capture. The
  [Beetle HW texture trial](https://www.youtube.com/watch?v=fhXHYS0ZoF0)
  concerns textures. [Reverse engineering](https://www.youtube.com/watch?v=wjHPI51zXow)
  describes extracting the game's videos.
- No complete replacement set was documented in the READMEs examined,
  including [AlienReRecomp](https://github.com/DiegoDeDios/AlienReRecomp),
  [Heromachine](https://github.com/Heromachine/AlienResurrection-Recompilation)
  and [the other port](https://github.com/alexbeavs-ps1-ports/alien-resurrection-recomp).
  No third-party footage was downloaded.
- [Wing Commander IV](https://wcrespace.com/remastering-a-masterpiece/)
  used an older Topaz generation and DVD sources with different preparation.
  Here the game source is progressive 320×160 MDEC. The
  [Topaz enhancement guide](https://docs.topazlabs.com/video-ai/filters/enhancement)
  describes Iris for compressed subjects and faces, Proteus for general
  restoration and Gaia CG for line work.

## PC environment and installation

Windows, NVIDIA GeForce RTX 5070 Ti Laptop, driver 621.40. No Topaz
installation found in the initial application list, standard folders,
AI directories or Start Menu. The vendor
[trial guidance](https://community.topazlabs.com/t/is-there-a-topaz-video-trial/99441)
directs testers to [legacy Video AI](https://docs.topazlabs.com/other-apps/legacy).
The official Windows redirect resolved to
[Topaz Video AI 7.1.5](https://downloads.topazlabs.com/deploy/TopazVideoAI/7.1.5/TopazVideoAI-7.1.5.msi).
387776512 bytes, SHA-256 9c851773897e6921b52b158b0cb78d5002901b2d04da040c5a97262ff74e5f24.
Verified Authenticode Topaz Labs LLC before running. MSI per machine,
ADDLOCAL=Complete,VCRedist, no AEPlugin or OFXPlugin, no restart. First
Windows elevation was cancelled. User explicitly requested retry, then
the approved installation returned 0. Installed EXE signature valid,
version 7.1.5.0. Trial sign-in is interactive. The user handles credentials.
Application and program data measured 852673612 bytes before model downloads.
PC free C/D/E/F/G at start in bytes 23745941504 / 174218764288 /
31253471232 / 583493713920 / 1389836107776.

## Exact handoff

Python 3.10, stock FFmpeg 8.1.2. Source SHA-256
9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13.
Baseline E SHA-256 db01f7b92894395e8e624e72ec4c5f1b342ccd6c77cef251755fe2db2d790686.
Both verified. FFmpeg reads 15 Hz from the STR demuxer. Use the same
two console fields per picture as E, 16934400/566107 Hz. Convert full
range to TV 4:2:0 once, H.264 QP 0 with no spatial filters, 1:1 SAR.
3381 pictures including the 8 head and 37 tail holds around the 3336 real
frames. Silent input by design to keep the original PCM out of the
restoration process. No interpolation or deinterlacing.

From repo root, set $ff to stock FFmpeg and use a fresh destination.
```powershell
$o = "../Reborn-Intro-Topaz-private"
$e = "../Reborn-Intro-focus-private/E-Motion-Focus.mkv"
python -B tools/fmv_intro_external.py --source ../fmv_raw/raw_str/2.STR --out $o --ffmpeg $ff
```

Intro-Source.mp4 64769205 bytes. SHA-256
784d8720026b77ad0f644be28626203fc7135bde577b23f0a58a4d2b2f5c6f9b.
Decoded YUV SHA-256 bb4ede4ada39adf26118c99d74e31e6a7239f568be3baa63beac94e632fb023c
matched all normalized input planes byte for byte. Measured max PTS
error 0 ms on source and 0.499882 ms on E. Incorrect 3380-frame count
was rejected on both. E's PCM equals the original 37800 Hz stereo after
the validated 113 s trim of trailing zeroes, SHA-256
d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75.

## Trial export and control

Before evaluating Topaz, a timing control used E for both inputs under
build-intro-topaz32/timing-control. Both 3381-frame paths passed. Max
relative PTS error was 0.499882 ms after MKV remux and zero for the
comparison. These two disposable control files contain no Topaz output.

The user signed in locally. In Topaz Video AI 7.1.5 Trial, import
Intro-Source.mp4, original FPS displayed 29.914. Enable only Enhancement,
Progressive, 4x Upscale (1280×640), Iris LQ v2 Auto, Add noise 0, Recover
detail 20. No frame interpolation. Codec H264 High, AMD encoder, Dynamic
High quality, MP4, no audio, no LUT. Export as on Device. The application
fetched the Iris model (iris-v3). The encoder selector alone does not
identify the device used for inference.

Repeated from the same unprocessed input with only Rhea Auto (rhea1)
at 4×, Focus Fix off, Add noise 0. No chained enhancement. Device export
elapsed time from the GUI was 1m40s for Iris and 2m14s for Rhea, including
initial model setup and concurrent checks. These are not GPU benchmarks.

## Reproduction and safeguards

Use a fresh output directory for new runs. Export the two files from the UI
under the names used here or substitute their actual names. The two
comparisons are silent, full-width E left, trial right. Each standalone
MKV includes the verified XA soundtrack. No deliverables are installed.

```powershell
python -B tools/fmv_intro_external.py --render "$o/Intro-Source_1_iris3.mp4" --model Iris --baseline $e --out $o --ffmpeg $ff
python -B tools/fmv_intro_external.py --render "$o/Intro-Source_rhea1.mp4" --model Rhea --baseline $e --out $o --ffmpeg $ff
python -B tools/validation/check_intro_trial.py $e "$o/Intro-Iris.mkv" "$o/Intro-Rhea.mkv" --ffmpeg $ff --native-only --trial-overlay --report "$o/stability-all.json"
foreach ($m in 'Iris','Rhea') {
  python -B tools/validation/check_intro_motion.py $e "$o/Intro-$m.mkv" --ffmpeg $ff --trial-overlay --report "$o/motion-$m.json"
  $select = "select='eq(n,501)+eq(n,884)+eq(n,1034)+eq(n,1238)+eq(n,1829)',setpts=PTS-STARTPTS"
  & $ff -nostdin -loglevel error -n -xerror -threads 3 -i $e -threads 3 -i "$o/Intro-$m.mkv" -filter_complex "[0:v]$select[a];[1:v]$select[b];[a][b]vstack=inputs=2[v]" -map '[v]' -fps_mode passthrough -frames:v 5 "$o/E-vs-$m-%d.png"
}
```

The first Iris pair passed packet counting (3381) but full decoding
returned only 3380. The timestamps through 3379 were exact. The last hold
at 112.9914 seconds fell at the mixed MKV/MP4 output boundary. A 40-frame
probe did not reliably expose the fault. Patching packet durations with
setts gave only 38 visible frames. Combining a rate override with
passthrough failed at FFmpeg option validation. Now feed both verified
MKVs to hstack with explicit index-based timestamps, encoder time base
566107/16934400 and exactly matching CFR. No motion synthesis. Both
comparisons decode all 3381 pictures with zero relative PTS error. Both
vendor exports also had zero relative error. Each MKV peaks at 0.499882 ms,
due to the 1 ms timestamp grid. Checked each copied video stream with
FFmpeg -map 0:v:0 -c copy -f hash -hash sha256 and each decoded PCM
against E. Both video hashes match the respective app output and PCM
matches the hash above.

| Artifact | SHA-256 |
| --- | --- |
| Intro-Source_1_iris3.mp4 | 69e6249f305d2b38d9f7b4d3c011b14364414fd689ecca9c69222fac686167b2 |
| Intro-Source_rhea1.mp4 | b5a36afe4ad590dd69a7d2e2a5390d3c163fb30b115e1c85d4b6d0ba60aeaa45 |
| Iris video payload | e50f927d2a340c2ed589a3339fc92dc12d428f3fd8d3953195015ca1a8bbc15c |
| Rhea video payload | ce6d6df1db7a37d983cbb8a0a8704f1626448a56c202fc2c65d54f86d49334fc |
| Intro-Iris.mkv | 1d3c2a66b581d9b048afb9d5087a0dd9fde8bfaa950fb7adc5db77e817378f77 |
| Intro-Rhea.mkv | 896527e317c9babe8cb15305a4040ce773e77613102c254d6d0a1364f8b763cd |
| Compare-E-Iris.mp4 | ee57026169c1a6df3511b6bc3aac483885ca161e4afd39ff4a666b5e13ede200 |
| Compare-E-Rhea.mp4 | 2028fa2712345a8309b0138ea55b69c8a09612f035efab202ac17564dc986351 |

## Findings

All 3336 real pictures sampled. Shared mask across all three versions on
the 640×320 analysis grid. Ignore x=[160,480), y=[120,200) in all scores
to avoid counting the central trial lettering as real detail. Filter margin
included. For flow also reject warped samples there. This is purely a
numerical selection. No pixels were changed for this purpose in any video
or still. Whole faces overlapping the lettering cannot be fully assessed.
The two-output pilot stability.json used the temporary name Intro-Topaz
for Iris (0.43126 / 0.59384 quiet luma change E / Iris, +37.7%).
Recomputing with a common three-way mask slightly changes the sample set.

3150 quiet pairs and 1778 edge pairs in stability-all.json. Changes are
absolute temporal differences of local high-frequency signal, in 8-bit
units. The edge ratio is the median paired ratio against E. Relative
edge change is the 95th percentile of the change in mean edge magnitude.

| Metric | E | Iris | Rhea |
| --- | ---: | ---: | ---: |
| Quiet luma change | 0.42266 | 0.58796 | 0.87193 |
| Quiet chroma change | 0.11708 | 0.09334 | 0.12087 |
| p95 quiet luma change | 0.76307 | 1.57597 | 2.13011 |
| Median edge ratio | 1.00000 | 0.90046 | 0.98418 |
| p95 relative edge change | 4.46% | 5.23% | 5.50% |

Moving areas below use Farneback flow estimated from each pair's mean.
Shown are medians of local change divided by local fine detail. Baselines
vary with pair masks. The files are motion.json for Iris and motion-rhea.json
for Rhea. A smaller value means less local change after registration, which
can also result from smoothing. Illumination, compression and motion errors
still affect these proxies. They cannot establish true image fidelity.

| Area | Pairs | E / Iris | E / Rhea |
| --- | ---: | ---: | ---: |
| Floor | 39 | .3408 / .2769 | .3151 / .4081 |
| Steam | 68 | .2162 / .3021 | .2058 / .3541 |
| Tank | 35 | .1087 / .1381 | .1096 / .1465 |
| Table | 87 | .3555 / .3020 | .3488 / .4130 |
| Focus change | 32 | .1803 / .3467 | .1798 / .3181 |
| Backlight | 61 | .1479 / .1549 | .1464 / .1648 |

Checked 128×64 gray area thumbnails of all 3381 pictures against each
half of its own 256×64 comparison. Largest frame mean absolute difference
under 0.264/255 for any half. At the top 20 frame-to-frame mean luma
changes in E all halves were closer to the same frame than to the prior
one. Mean absolute difference between E and the standalone renders on
those 20 events at offsets −2, −1, 0, +1, +2 was 99.591 / 127.614 /
2.493 / 41.403 / 45.379 (Iris) and 99.763 / 127.751 / 2.288 / 41.555 /
45.575 (Rhea). No evidence of a one-frame shift.

Visual checks against E and 3× nearest inspection of the original source
at 884, 1034 and 1238. In the tank shot the eyes read more clearly on
both models, but the tiny, heavily compressed image cannot validate their
new shape or gaze. Iris loses separation in the floor slats and softens
the out-of-focus face. Lower chroma change and the smoother floor motion
are real benefits. Rhea defines the door and adds conspicuous grain in the
jets of steam, floor and fine marks on the metal tool. At frame 1238 the
sharp instrument and soft face are already present in the input. Preserve
this focus transition. Overall prefer E for stable detail at this source
quality. If revisiting, test scene-specific temporal cleanup before the
upscale and check against the same hard cases, especially frames 501,
884 and 1238. No general conclusion about other Topaz models or cleaner
masters. Capture evidence and the two remuxes stay local outside Git.

## Storage and cleanup plan

Verified all private PNG dimensions, JSON readability, final video hashes,
and the saved note outside the scratch tree. The signed installer, download
headers, MSI log, E/E controls, three short timing probes, failed first
comparison and reproducible nearest diagnostic belong to this session.
Expected disposable total 10 files, 728373230 bytes under build-intro-topaz32.
The original QP0 input and native vendor MP4s are referenced by the user's
local Topaz project and kept with the reviewed files. The installed app
and its managed data and models remain available. No game settings, shared
files or controller state modified. Get-Volume in the restricted session
could not query CIM. A read-only host query returned all five drives.

Additional reproducibility scripts in the private qa folder. Run from
the repository root with Python -B and stock FFmpeg as first argument.
check_sync.py measures temporal offsets and check_payload.py validates
the standalone contents. timing_probe.py additionally takes a new scratch
directory as its second argument and intentionally tries an incompatible
FFmpeg combination. All three are readable. The payload audit passed again.

The local queue reported successful completion of both exports. An
attempt to close the signed-in interactive editor closed the queue view.
The Windows helper continued to report another application over the
target after the retry. Left the signed-in editor open to avoid affecting
the user's active player. No running export or test FFmpeg remained.
After checking paths, sizes and links, removed the 10 disposable files
and verified the scratch tree absent. PC free bytes after, C/D/E/F/G,
21886799872 / 174218764288 / 30537940992 / 583493713920 / 1389836107776.

## Trial watermark follow-up

The watermark is in the image. [Topaz support](https://community.topazlabs.com/t/watermark-removal-on-video/53141)
confirms that the original input needs to be processed again for a clean
export. [Legacy applications](https://docs.topazlabs.com/other-apps/legacy)
are discontinued. [Video AI vs Topaz Video](https://docs.topazlabs.com/topaz-video/tvai-vs-tv)
distinguishes an existing license covering 7.1.5 from the subscription to
the new Topaz Video. A subscriber needs the current app. The original
handoff and model settings remain available. No purchases or attempts
to alter the trial watermark. E remains available without this overlay.
