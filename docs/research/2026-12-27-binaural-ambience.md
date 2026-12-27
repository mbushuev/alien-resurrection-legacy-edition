# Binaural room ambience and enemy direction

27 December 2026 · Windows x64 · SLUS-00633 · vanilla-restoration · 21af7c8 → 6f1c414

## What changed

[The reverb pass](2026-12-27-ship-room.md) left a strong stereo discrepancy in slot 5 (3.1, saved field 174896). It was present with the trigger untouched. Voice 20, sample start C3FE, owner 1251A4, flags 41 hex, had no attached actor. The game's volume words were 0870 and 7000 hex, with opposite polarities. The headphone mixer replaced the signed pair with one positive RMS gain and placed the resulting mono source at one direction. The wet signal still contained the room. Changing the global reverb level would also have changed the weapon and enemies.

The guest routine at 800285C8, especially 80028D58–80028DA8, retains an actorless emitter when the repeat bit is set. Use the narrow observed combination of a validated in-world owner, no actor and exactly 0x41 for this persistent loop. Keep both signed direct channels, with the existing distance, door, corner and room processing. Do this throughout a turn, including gains of the same polarity. Switching based on gain signs could cause discontinuities. No sample, channel, save or level lookup. This is a conservative classification based on this disc. Other flags or other region builds require verification.

Actors including those with 0x41, detached transients and weapon impacts keep the existing directional ear filters (HRTF). The shot on voice 19 used start 537E, the player and the existing room send. Its subsequent type 240 source on that voice, start 9E1C, still generated all 62 directional observations. New key-ons clear voice state. The trace now distinguishes bed and hrtf.

A second issue was visible during an initially inconclusive headless capture without GPU precision tracking. Slot 5 reported zero geometry, propagation or directional events. Both native and interpreted camera observation now follow the active audio listener independently of PGXP. The same no-video check then yielded 97 geometry probes, 254 loop observations and 62 directional updates. Weapon projection remains gated by PGXP. With PGXP off, Enhanced and 3D can therefore change even where there are no loops. Standard Vulkan captures below used PGXP on unless indicated.

## Slot 5 from the packaged builds

Each pair of values is stereo side/mid power in dB, 2–6 and 6–16 kHz. Compute 10 log10 of summed |L−R|² over summed |L+R|² with 4096-sample Hann windows and 50% overlap. Higher values indicate relatively more difference between channels. This does not measure perceived room size on its own.

| Segment relative to save | Classic PS1 | 3D 21af7c8 | 3D 6f1c414 |
| --- | ---: | ---: | ---: |
| No trigger, +40 through +268 | +8.856 / +9.414 | −2.704 / +0.558 | +8.751 / +9.301 |
| Before shot, +40 through +100 | +8.870 / +9.396 | −2.701 / +0.550 | +8.734 / +9.302 |
| With shot, +40 through +268 | −3.841 / −12.395 | −8.875 / −14.855 | −3.808 / −11.978 |
| Late segment, +158 through +268 | +7.586 / +0.006 | −2.459 / −1.774 | +7.866 / +3.568 |

The shot interval RMS moved from −23.722 to −23.701 dBFS (Classic −23.762). The no-trigger interval moved from −29.034 to −28.964 dBFS (Classic −29.146). The full shot interval is within 0.42 dB of Classic in both bands. The short late window still includes the directed type 240 source. Never subtract the two runs as isolated gunfire since clocks differ by 24 samples by the end. Use each run's own field boundaries.

For each matched input the game, camera, arms, actor, A/V, wall, propagation and emission records agree across builds. The one HRTF entry removed from the previous 63 in the shot capture was the persistent background. Classic and Enhanced shot captures remained byte-identical across builds.

## Campaign survey

[Per-section data](2026-12-27-binaural-ambience.csv) covers all 75 entries of the streaming list, levels 1, 2, 3, 5, 6, 7, 8, 9, 11 and 12. Each row describes a scripted entry and short movement, not a complete playthrough. Counts are observations, not distinct sounds. The changed column compares the entire stereo PCM to the previous headphone path. The two bands use dB, stereo RMS uses dBFS and peak is absolute signed-16 amplitude on the new active interval.

* 17 runs changed, exactly the ones with the loop signature. These were 1.2, 1.4, 2.1, 2.3, 3.1, 5.1, 5.3, 6.1, 6.2, 6.4, 6.10, 7.1, 7.2, 9.1, 9.5, 9.10 and 12.5. The remaining 58 matched the previous 3D bus sample for sample, including 7.8 and 7.9. Peak on the surveyed active intervals was 31603. No dropped samples reported.
* The specific opposite-polarity loop at the saved angle did not recur at these entry points. Another 17 turn-only runs hit the loop in 11 cases. None reproduced the reversed loop polarity either. Six routes needed movement to reach the source. Enemy type 21 had signed pairs in 7.6, 7.9, 8.5, 9.9 and 11.4 and remained directional.
* The error could go in either direction. On the movement route through 3.1, Classic measured −14.33 / −15.98, previous 3D −5.05 / +1.21 and current 3D −13.45 / −15.38. In 2.1 the respective pairs were −6.62 / −8.44, −4.85 / −5.22 and −6.54 / −8.27. A global stereo boost would worsen both. In mixed scenes directional sources can still produce much more side energy than Classic.
* The first fixed late window selected silence or another section in 9.8 and 9.9. Use the first and last active room observations in the requested section after 24 fields of geometry warmup, with live reverb gain and direct or room level above 10. Verified 1604–2173 and 1613–1918 respectively. Keep the whole capture for the hash. Only parse completed WAVs and the full padded trace tags. Corrected the initial listener test's newline quoting before running the final suite.

### Enemy cues and the 12.3 exception

* Compared the old EXE against the new trace at the four overlapping routes. All 2084 enemy HRTF records matched, including coordinates, flags, time, identity and volume. Counts were 284 in 6.4, 92 in 6.10, 29 in 7.2 and 1679 in 9.10. All point records, wall, path, emit and A/V traces agreed too. Two further comparisons matched 198 enemy records in 7.8 and 256 in 7.9.
* The packaged 17-scenario suite passed, including live damage, marine fire, retreat, moving hatch, pistol shots and a turn. In 7.9 warrior bearing ranged in absolute value from 3.0° to 179.9°. A facehugger reached +84.6° in the turn test. The additional overhead warrior test used controlled coordinates (+83.2°). With PGXP off, the 7.9 approach produced 421 geometry probes, 183 warrior directions (2.8°–157°) and 329 facehugger updates. In 3.1 the two-turn test recorded 766 loop observations with 78 different gain pairs and zero point filters. Enhanced and 3D WAVs were identical (SHA-256 15d3f49c8140d0bc11f4dbd4ad7503592296fdbc07fb8a12a425578e15275fae).
* Standalone DSP checks passed. Lateral lag was 29 samples and near/far level difference 14.41 dB. Normalized front/rear and front/up differences were 0.566 and 0.627. Closed-door attenuation was 7.20 dB at 100 Hz and 21.56 dB at 6 kHz.
* In 12.3 the 6–16 kHz side/mid ratio was 5.74 dB below Classic. There was no matching loop, and 3D was identical across versions. Type 234 was behind a bend of 0.890 for 312 probes. Type 23 also passed through door and corner filters. On fields 1534–2677, Classic measured −18.261, Enhanced −27.091 and 3D −23.999 dB. A diagnostic build zeroed only the door and bend arguments to propagation_target. The same paths, steering and ear directions then gave −17.917 and −11.973 dB in Enhanced and 3D. Keep obstruction filtering in the release. The diagnostic confirms its contribution but cannot prove the best perceptual strength.
* These are mixer measurements. Individual localization, the physical headphone output, every camera position, all dynamic encounters and other disc regions remain unverified. For listening, compare slot 5 without firing first, then its late pistol response and the 12.3 door. Recheck any newly reported position with a copy of the exact save before expanding the loop rule.

## Reproduction and retained evidence

Windows x64, Radeon 880M, AMD Vulkan 26.11.2, SDL 3.4.18, GCC 16.1, Ninja 1.12.1, CMake 3.31.6, recompiled Release, Python 3.10.11 and NumPy. Use the user's NTSC-U disc, an empty scratch directory, isolated save paths and the [private build procedure](2026-12-27-audio-movies-cache.md). The 6f1c414 private EXE SHA-256 is 99D07FB56858C1F9FBE8A5946232A283BB15274ADE13E8FCD8B7F7569F5ED682. The package uses the same local assets and decoder. No added or replaced audio assets.

1. Compile and run `gcc -O2 -Wall -Wextra tools/validation/test_spu_mix.c -lm -o scratch/spu_test.exe`. Run `python -B tools/validation/check_spatial_audio.py <exe> <cue> scratch/ship` with a fresh output path. This includes the new camera and loop regressions.
2. Use the capture helper for each build with a private copy of slot 5. Add `--load-state 800:<copy> --frames 175164 --trace-actors --trace-spatial --trace-av --wav audio.wav --audio-mode <0|1|2>` and optionally `--press 174996:r1:6`. Use case names 50, 51, 52 for the three modes and suffix clean for no trigger. Slot measurements use old and final subdirectories.
3. Private evidence is beside the repository in `Reborn-audio-checks-6f1c414`. It includes compare.html, the exact 44.1 kHz PCM excerpts, campaign.csv with raw bus hashes, turn.csv, slot and acoustic results and the small probe scripts. Run scripts from the repo root with a new build-spaces folder and the probes copied into it. Use probe.py on a disposable Release Ninja build to add a parallel four-channel Classic and previous 3D reference file. It runs the previous ambient headphone path independently of the direct output on the same game clock. Copy the diagnostic EXE aside with its runtime dependencies. Use normal Ninja for production. The clear.py variant is only for the 12.3 control.
4. Run `python -B build-spaces/survey.py sweep <probe-exe> 2 all`, followed by `python -B build-spaces/audit_live.py build-spaces/sweep build-spaces/live.csv`. The loader uses Reborn, headless hardware Vulkan 1x, isolated saves, mode 2, Cross at 865, both section selectors at 874, Cross at 1920, forward at 2270 for 280 fields and look at 2550 for 110 fields, ending at 2680. turns.py instead rotates at 2170 and 2430. The comparison player uses fields 2200–2679 in these campaign clips. It shares the same file for identical 3D pairs.
5. The parallel old bus matched independent 21af7c8 PCMs for 15 sections, and the Classic bus matched an independent full Classic capture in 12.3. Five independent package runs in 2.1, 3.1, 6.4, 7.9 and 12.3 matched the new bus exactly. The probe was never shipped. The player script passed a Node DOM simulation of all 18 selections and position retention. Playback through a real browser and listening device was not measured.

## Storage

PC only. Initial free bytes C/D/E were 24062103552 / 174218764288 / 33215074304. All automation used process-local options. No desktop inputs or system audio changes. User configs, states, previews and cards were inventoried separately. No Steam Deck work.

Before cleanup verified the retained 35 file hashes (including 16 stereo WAVs), release EXE, notes and both inventories of 24 profile files. Test processes had exited. The disposable build-spaces tree held 731 files, 3119403474 bytes including generated sources, redundant packages, test states and full traces. The separate private release and comparison folder are outside that tree.

After confirming the exact root, untracked inventory and absence of reparse points, removed the disposable tree and verified it absent. C/D/E free bytes were 24037699584 / 174218764288 / 32975896576. No remaining test inputs, processes or settings.
