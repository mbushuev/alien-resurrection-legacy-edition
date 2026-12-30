# Sound and movies in Reborn

These options target the US disc SLUS-00633. Vanilla uses the original mixer and movie layout.

## Sound

Open **Settings → Audio** in the launcher or **F2 → Settings → Audio**. The choice takes effect during the session. Reborn starts with Enhanced. Profiles without an audio setting use Enhanced when the Reborn 60 FPS option was on. Choose Classic for exact comparisons.

| Mode | Output |
| --- | --- |
| Classic PS1 | Original voice interpolation, fixed-point mix and PS1 effect return |
| Enhanced | Four-tap Gaussian interpolation, floating-point 24-voice mix, the game’s room program with directional reflections and soft limiting |
| 3D Binaural (HRTF) | Enhanced plus directional cues for headphones, based on the camera and current game emitters |

Both Reborn modes run the original 32-register reverb program on a separate floating-point delay buffer. Its delays, cross-channel reflections, comb filters and allpasses follow the game's live settings. A four-point cubic filter converts the 22.05 kHz return to 44.1 kHz. A small correction restores high-frequency stereo difference in the reflections. It cancels when summed to mono.

Six directional returns follow the distances to the walls, floor and ceiling. Two allpass filters spread them on each side. A quieter eight-line network extends the decay. These additions follow camera movement and room size. The game controls activity, volume and effect sends. At greater distances the direct signal loses some high frequencies and the relative room contribution grows. Both room effects receive the game sends after obstruction and before headphone filtering.

Both modes track sliding door travel and routes between connected rooms. Behind a closed panel, high frequencies fall off more than low frequencies. When a wall interrupts a direct path, the sound can arrive from a connecting passage or around a nearby corner. The static hull and live door openings approximate the environment. Other moving props and individual surface materials are outside this model.

The same processing covers every verified world emitter, including enemies, weapons, impacts and machinery. Your own weapon and footsteps still excite the room when the game enables their effect send. Menu sounds, speech and non-positional tracks keep their original routing.

In 3D, persistent background loops with no attached actor retain their original left and right gains, including the sign of each channel as you turn. These sources still pass through door, corner, distance and room processing. Enemy voices, impacts and other point sources keep their binaural cues. Camera tracking for sound also works with PGXP disabled.

For 3D Binaural, select stereo headphones and disable additional virtual surround processing. The renderer interpolates ear filters and delays from 368 [MIT KEMAR measurements](https://sound.media.mit.edu/resources/KEMAR.html) by Bill Gardner and Keith Martin. Copyright 1994 MIT Media Laboratory. Elevation is clamped below −40°. Perceived height and front/back separation vary with the listener. Player-owned footsteps and channels without a verified world position keep their game stereo balance.

Effects are processed at the 44.1 kHz SPU clock. Game state, speech interrupts and voice lifetime remain on the PS1 path. Changing modes or loading a state seeds the main room effect from the emulated delay memory and resets the added filters.

The configuration key is `audio_mode` under `[legacy]`. Values 0, 1 and 2 follow the table order. For diagnostic runs use `--profile reborn --audio-mode 2 --trace-spatial`.

## Disc and external video

With Widescreen enabled, the active 320×160 area of STR 1, 2, 3, 30 and 40 is fitted at 2:1. A narrow black band above and below the picture on a 16:9 screen is intentional. The Fox logo (0) stays at 4:3. The autodoc (20) is a 192×160 scan inside a live 3D scene. Reborn preserves its 6:5 shape and leaves the rest of the picture in place. Provide a native 6:5 or centered pillarboxed file for the scan.

For optional local replacements put a video in `movies/<id>.mp4` or `movies/<id>.mkv` next to the executable. MP4 is tried first. Use even dimensions up to 3840×2160, e.g. 2560×1280 for 2:1. Higher resolutions need more CPU and memory. Try 2560×1280 if playback cannot keep up. Use square pixels, start audio and picture together and match the original duration. The decoder produces 60 frames per second with 48 kHz stereo. If the soundtrack is missing or ends before the picture, the remaining frames play silently. A full audio queue can drop a short sound packet while the image continues. The first frame has a three-second startup allowance. The player fits the entire file without stretching.

Provide a trusted local FFmpeg executable in `tools/ffmpeg.exe` (`tools/ffmpeg` on Unix) or set `REBORN_FFMPEG` to its absolute path. Linux also checks `/usr/bin/ffmpeg` when neither path was supplied. No downloads occur at runtime. The game continues playing its own STR under the replacement. Its scene timing and skip handling remain in charge. The disc takes over on missing media, video decoder failure, mid-clip state load, fast-forward or early end of the video. Space, Enter, left click and Esc request a skip with modern controls. The intro uses the boot loader's own exit flag. Other scenes depend on the game allowing a skip.

To export only the seven original streams from your own MODE2/2352 track into a **new** directory, run

```sh
python tools/extract_movies.py "Alien Resurrection (USA) (Track 1).bin" my-local-str
```

This copies the raw sectors specified by each ISO extent, including XA subheaders, and writes a manifest. Keep media, extracted game content and decoder binaries out of source control.

### Smoothing in RebornSetup

Select movie smoothing in the wizard or pass `--smooth-movies` to
RebornSetup. The installer reads the seven verified USA streams locally.
Allow several extra minutes, 3 GB of free space for setup and extra space
for rollback history. Skipping this step leaves existing videos in place.
With an empty movies folder Reborn uses the original streams on the disc.

Windows can download the [FFmpeg 9.1 essentials archive](https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip)
from GitHub with `--download`. For offline setup put the original
`ffmpeg-9.1-essentials_build.zip` next to setup or use `--ffmpeg-zip PATH`.
The installer checks both archive and decoder hashes. On Linux the wizard
offers smoothing when `/usr/bin/ffmpeg` exists. Use a build with libx264,
deblock, atadenoise, bilateral and zscale. No movie data leaves the machine.

The installer keeps existing MP4 overrides and custom MKVs, including edited
files. It can replace the three complete recognized early preview sets.
Updates reuse matching generated MKVs. Changed managed files participate
in the same backup and rollback as the game. To force disc playback, move
your movies outside the game directory while the game is closed.

### Prepare local 4x replacements

Use your own US STR extracts with FFmpeg (tested with 8.1.2, libx264,
zscale, hqdn3d, deblock and CAS). Pick an unused output path.

```sh
python tools/prepare_fmv.py my-local-str my-local-hd --ffmpeg /path/to/ffmpeg --compare
```

This also accepts the directory `fmv_raw/raw_str`. The output contains
`movies`, a timing and PCM report in `checks.json` and, with `--compare`,
a silent video comparing a Lanczos crop on the left with the encoded 4x
crop on the right. The tool preserves the aspect ratio, applies gentle
deblocking and denoising to cinematic footage, resizes with Spline36
and sharpens luma. It skips temporal processing on title cards and the
Autodoc. It uses the NTSC field clock and includes presentation holds,
without synthesizing intermediate motion. Long silent XA padding in 2.STR
must not dictate the rate. The game displays a loading picture while still
in RGB24, so external playback of that clip ends just after the sound.

For a smaller trial, process only the opening cinematic with traditional
filters and no sharpening. This requires only `2.STR` in the source folder
and FFmpeg with `atadenoise` and `bilateral` in addition to deblock,
zscale and libx264.

```sh
python tools/prepare_fmv.py my-local-str my-intro --intro-only --smooth --compare
```

`--smooth` reduces block boundaries, averages similar pixels over five
frames, and smooths low-contrast noise before Spline36 scaling. Title
cards and the Autodoc skip the denoising steps. Both profiles retain
the disc's picture cadence. Preview `my-intro/movies/2.mkv` directly.
The tool writes to a new folder and leaves the player unchanged.
To play from disc, keep `movies` next to the executable empty or move
the replacement files to a backup folder while the game is closed.

Use the output's movies directory next to the executable as described above.
Preserve existing replacements separately, including MP4 files which take
precedence. On Steam Deck the system FFmpeg works for direct Desktop Mode launches.
This is an optional local workflow. Keep the results out of distributions.

## Offline neural 4x and 60 fps

Use the seven original US STR extracts, an empty output path, a CUDA-enabled
PyTorch environment with NumPy and Spandrel, trusted local restoration
weights, Practical-RIFE code and 4.25 Lite weights. For compressed footage
use [RealBasicVSR 300k without GAN](https://github.com/open-mmlab/mmagic/tree/main/configs/real_basicvsr)
and optionally [Real-ESRGAN General x4v3](https://github.com/xinntao/Real-ESRGAN/releases/tag/v0.2.5.0).
See [the test record](research/2026-12-28-vsr-trackpad.md) for hashes.
The RIFE directory must contain IFNet_HDv3.py and flownet.pkl. The code
directory supplies model/warplayer.py. Only use trusted local Python sources.

```sh
python tools/neural_fmv.py raw_str my-neural-movies --ffmpeg /path/to/ffmpeg \
  --video-sr /models/wogan.pth --sr /models/realesr-general-x4v3.pth \
  --practical-rife /models/Practical-RIFE \
  --rife /models/rife425_lite/train_log
```

For a quick comparison use a separate output with `--ids 2 --preview 2240 2480`.
Use `--batch 1` for smaller GPUs. Processing runs once on the PC. Copy the
resulting movies folder beside the closed game after backing up any prior
movies folder. This preset produced about 538 MB of clips. Allow 1.1 GB
if using the earlier x4plus recipe. Neither CUDA nor the models are needed for playback. The installer
does not distribute these personal movies or the source files.

The video model cleans each shot and propagates features in both directions.
At batch 4 each 32-frame window can see eight extra anchors on either side.
Adding --sr blends in 35% single-frame detail. Omit it for pure video
restoration. Using --sr alone retains the older single-frame path with
low-frequency colour correction. It can amplify coloured speckle.
RIFE estimates bidirectional flow at 2x and applies it to the 4x frames.
Each 60 Hz output time is derived from the disc field clock. High-change cuts
and nearly identical frames are held. Motion estimation may warp occlusions
or very quick flashes, and fine textures can gain invented detail. Keep
the original disc. Each output is decoded again to check dimensions,
timestamps and source PCM. See checks.json for per-clip results.
