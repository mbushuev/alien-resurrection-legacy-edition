# Sound and movies in Reborn

These options target the US disc SLUS-00633. Vanilla uses the original mixer and movie layout.

## Sound

Open **Settings → Audio** in the launcher or **F2 → Settings → Audio**. The choice takes effect during the session. Reborn starts with Enhanced. Profiles without an audio setting use Enhanced when the Reborn 60 FPS option was on. Choose Classic for exact comparisons.

| Mode | Output |
| --- | --- |
| Classic PS1 | Original voice interpolation, fixed-point mix and PS1 effect return |
| Enhanced | Catmull-Rom interpolation, floating-point 24-voice mix, stereo room effect and soft limiting |
| 3D Binaural (HRTF) | Enhanced plus directional cues for headphones, based on the camera and current game emitters |

The headphone renderer models the direction-dependent arrival time and spectrum at each ear. It uses a generic head and pinna model. The game controls distance, activity and effect sends. Channels without a verified world position keep their stereo mix. Effects are processed at the 44.1 kHz SPU clock. Game state, speech interrupts and voice lifetime remain on the PS1 path. Changing modes or loading a state clears host filter tails.

The configuration key is `audio_mode` under `[legacy]`. Values 0, 1 and 2 follow the table order. For diagnostic runs use `--profile reborn --audio-mode 2 --trace-spatial`.

## Disc and external video

With Widescreen enabled, the active 320×160 area of STR 1, 2, 3, 30 and 40 is fitted at 2:1. A narrow black band above and below the picture on a 16:9 screen is intentional. The Fox logo (0) stays at 4:3. The autodoc (20) is a 192×160 scan inside a live 3D scene. Reborn preserves its 6:5 shape and leaves the rest of the picture in place. Provide a native 6:5 or centered pillarboxed file for the scan.

For optional local replacements put a video with a stereo audio track in `movies/<id>.mp4` or `movies/<id>.mkv` next to the executable. MP4 is tried first. Use even dimensions up to 2560×1440, e.g. 2560×1280 for 2:1. Use square pixels, start audio and picture together and match the original duration. The decoder produces 60 frames per second with 48 kHz stereo. The player fits the entire file without stretching.

Provide a trusted local FFmpeg executable in `tools/ffmpeg.exe` (`tools/ffmpeg` on Unix) or set `REBORN_FFMPEG` to its absolute path. No downloads occur at runtime. The game continues playing its own STR under the replacement. Its scene timing and skip handling remain in charge. The disc takes over on missing media, decoder failure, mid-clip state load, fast-forward or early end. Space, Enter, left click and Esc request a skip with modern controls. The intro uses the boot loader's own exit flag. Other scenes depend on the game allowing a skip.

To export only the seven original streams from your own MODE2/2352 track into a **new** directory, run

```sh
python tools/extract_movies.py "Alien Resurrection (USA) (Track 1).bin" my-local-str
```

This copies the raw sectors specified by each ISO extent, including XA subheaders, and writes a manifest. Keep media, extracted game content and decoder binaries out of source control.
