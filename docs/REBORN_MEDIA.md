# Sound and movies in Reborn

These options target the US disc SLUS-00633. Vanilla uses the original mixer and movie layout.

## Sound

Open **Settings → Audio** in the launcher or **F2 → Settings → Audio**. The choice takes effect during the session. Reborn starts with Enhanced. Profiles without an audio setting use Enhanced when the Reborn 60 FPS option was on. Choose Classic for exact comparisons.

| Mode | Output |
| --- | --- |
| Classic PS1 | Original voice interpolation, fixed-point mix and PS1 effect return |
| Enhanced | Four-tap Gaussian interpolation, floating-point 24-voice mix, directional reflections, a diffuse stereo tail and soft limiting |
| 3D Binaural (HRTF) | Enhanced plus directional cues for headphones, based on the camera and current game emitters |

Both Reborn modes sample the static collision geometry around the listener. Six early returns follow the distances to the walls, floor and ceiling. Their positions change as you turn. Two allpass filters spread the first reflections on each side. The longer, darker return uses an eight-line feedback network at 44.1 kHz. The game's wall, IIR and first allpass coefficients shape decay, damping and diffusion. The game controls volume, activity and effect sends. At greater distances the direct signal loses some high frequencies and the relative room contribution grows. Room sends use the signal after obstruction and before the headphone filters.

Both modes track sliding door travel and routes between connected rooms. Behind a closed panel, high frequencies fall off more than low frequencies. When a wall interrupts a direct path, the sound can arrive from a connecting passage or around a nearby corner. The static hull and live door openings approximate the environment. Other moving props and individual surface materials are outside this model.

The same processing covers every verified world emitter, including enemies, weapons, impacts and machinery. Your own weapon and footsteps still excite the room when the game enables their effect send. Menu sounds, speech and non-positional tracks keep their original routing.

For 3D Binaural, select stereo headphones and disable additional virtual surround processing. The renderer interpolates ear filters and delays from 368 [MIT KEMAR measurements](https://sound.media.mit.edu/resources/KEMAR.html) by Bill Gardner and Keith Martin. Copyright 1994 MIT Media Laboratory. Elevation is clamped below −40°. Perceived height and front/back separation vary with the listener. Player-owned footsteps and channels without a verified world position keep their game stereo balance.

Effects are processed at the 44.1 kHz SPU clock. Game state, speech interrupts and voice lifetime remain on the PS1 path. Changing modes or loading a state clears host filter tails.

The configuration key is `audio_mode` under `[legacy]`. Values 0, 1 and 2 follow the table order. For diagnostic runs use `--profile reborn --audio-mode 2 --trace-spatial`.

## Disc and external video

With Widescreen enabled, the active 320×160 area of STR 1, 2, 3, 30 and 40 is fitted at 2:1. A narrow black band above and below the picture on a 16:9 screen is intentional. The Fox logo (0) stays at 4:3. The autodoc (20) is a 192×160 scan inside a live 3D scene. Reborn preserves its 6:5 shape and leaves the rest of the picture in place. Provide a native 6:5 or centered pillarboxed file for the scan.

For optional local replacements put a video in `movies/<id>.mp4` or `movies/<id>.mkv` next to the executable. MP4 is tried first. Use even dimensions up to 3840×2160, e.g. 2560×1280 for 2:1. Higher resolutions need more CPU and memory. Try 2560×1280 if playback cannot keep up. Use square pixels, start audio and picture together and match the original duration. The decoder produces 60 frames per second with 48 kHz stereo. If the soundtrack is missing or ends before the picture, the remaining frames play silently. A full audio queue can drop a short sound packet while the image continues. The first frame has a three-second startup allowance. The player fits the entire file without stretching.

Provide a trusted local FFmpeg executable in `tools/ffmpeg.exe` (`tools/ffmpeg` on Unix) or set `REBORN_FFMPEG` to its absolute path. No downloads occur at runtime. The game continues playing its own STR under the replacement. Its scene timing and skip handling remain in charge. The disc takes over on missing media, video decoder failure, mid-clip state load, fast-forward or early end of the video. Space, Enter, left click and Esc request a skip with modern controls. The intro uses the boot loader's own exit flag. Other scenes depend on the game allowing a skip.

To export only the seven original streams from your own MODE2/2352 track into a **new** directory, run

```sh
python tools/extract_movies.py "Alien Resurrection (USA) (Track 1).bin" my-local-str
```

This copies the raw sectors specified by each ISO extent, including XA subheaders, and writes a manifest. Keep media, extracted game content and decoder binaries out of source control.
