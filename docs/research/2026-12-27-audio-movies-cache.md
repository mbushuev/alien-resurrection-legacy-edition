# Reborn room response, external movies and live MMPX changes

27 December 2026 · Windows x64 · US SLUS-00633 · vanilla-restoration

## Reference and scope

The listening report used 51fbe11. The local comparison uses the later a90ff85 package with the same mixer and matching presentation assets. Source work started at 5efef16. The audio change is 58b51af and the personal Release package includes the player and renderer changes at 6d960e0. The testing tools received a follow-up for argument order and an offline comparison page.

* Baseline EXE SHA-256 `bf87f561fd15a84caa7d6983c1f4debd2d1df54f6e8b422b11f97d7c1a181050`
* Candidate EXE SHA-256 `b2b8189c1cb596a84711f69fe33540f4944a8abab27d311d7f70208ad440194f`
* AMD Radeon 880M, Vulkan 26.11.2, D3D12 32.0.32029.2010, 120 Hz desktop. SDL 3.4.18, GCC 16.1, Ninja 1.12.1, CMake 3.31.6, Python 3.10.11 with NumPy and the local FFmpeg 8.1 build.
* Offline package in sibling `AlienResurrectionReborn-0.1.0-dev-6d960e0-windows-x64-private` with the previous package's 25 local presentation files, decoder, licence and an empty movies directory. Keep disc code, captures and personal files off GitHub.

## Room changes

The original 32-register reverb still runs at the guest rate. Classic uses its output. Reborn uses a 44.1 kHz floating-point feedback delay network (FDN) for the audible return. The network was getting little low bass, short feedback and additional attenuation in the last mix. Its two output rows already contained all eight lines after the Hadamard transform. Adding a second sum would have changed the stereo response. Enhanced was already the Reborn preset default. The stored mode continues to win on normal startup.

* Reuse the four Gaussian-like weights from the existing voice code and keep fractional bits through the envelope. This uses the project's kernel approximation. The original integer voice path, IRQs, RAM, modulation, EON sends and Classic stay intact. Cubic sampling still handles fractional ear delays. Keep soft limiting. Mix 90% of the KEMAR ear response with 10% of the corresponding delayed input only in 3D.
* Read the magnitudes of vWALL, vIIR and vAPF1 to tune feedback, damping and diffusion respectively. In two inspected entry states (1.1 and 7.9) those values before taking magnitudes were −22912, 28512 and 22144, with return levels 6572 and 9537. Keep signed return gain and mute. The host network uses these three controls. Classic retains the complete original register path.
* Target low-frequency RT60 in seconds is 1.56 + 0.62 × abs(vWALL/32768) + 1.30 × min(mean span/550, 1). Scale each loop gain by its delay. Lower the DC block from about 85 to 22 Hz and darken the room input around 4 kHz. Keep six directional paths, narrow their crossfeed to 12%, spread each side with two allpasses (887/1699 samples left and 1009/1879 right). Remove the 0.64 multiplier on late output and tune the input instead.
* Use source distance before steering toward the doorway. Over 64–1024 units apply up to 68% low-passed direct audio and up to 29% more send. The game controls base gain. Filter the send through the obstruction, retaining factors of 0.75 for closed doors and 0.82 at full bend. Room input precedes HRTF. The path model approximates geometry and doors. It does not simulate material-specific reflection or every movable object. No replacement sounds.

## Measurements

Three identical entry states, three modes, both executables. Replayed in isolated save directories at 1× Vulkan with Reborn, intro skip, matching local assets, scripted stick and trigger input. PCM windows cover fields 2300–2601 for 1.1 and 2300–2849 for 7.8/7.9. Sample indices come from the A/V trace. Wet/dry is the energy ratio in dB from 100 ms pre-master measurements of the combined room return and the direct mix. RMS and spectral fractions use the final stereo WAV, 44.1 kHz, signed 16-bit. No normalization.

| Scene | Classic | Enhanced before → after | 3D before → after |
| --- | ---: | ---: | ---: |
| 1.1 steps | −10.830 | −11.314 → −8.284 | −11.162 → −8.133 |
| 7.8 marine and shots | −6.471 | −8.815 → −6.459 | −8.803 → −6.442 |
| 7.9 attack | −9.753 | −11.059 → −8.238 | −9.697 → −6.898 |

The relative room level rose 2.35–3.03 dB. The largest change in overall RMS was 0.114 dB. Peak absolute sample in the new host mixes was 31563. All nine trace pairs matched for game, actors, eyes, arms and A/V. No dropped samples. All three full Classic WAV hashes matched between versions. The packaged run matched the tuned development run including every CSV value and full WAV hash.

The spectral metric uses 4096-sample Hann windows with a 2048-sample hop and sums both channels. The 4–16 kHz share fell by 3.08–4.77 dB in the host mixes. On 7.8 Enhanced it went from −12.21 to −15.85 dB vs Classic −15.63. The 25–250 Hz share went from −1.67 to −1.40 dB vs Classic −1.36. These figures measure signal energy. Perceived localization still depends on the listener. The attack in 3D now has 2.86 dB more relative room than Classic. Check the balance on headphones and speakers before increasing it further.

The six-second impulse test extrapolated a broadband 60 dB decay from the −5 to −25 dB backward energy slope. Small/large results were 2.07/2.82 s, vs nominal low-frequency targets of 2.42/3.28 s. First L/R arrivals were 252/277 and 734/759 samples. Late correlations were 0.007/0.008, remaining energy at 500 ms −15.45/−12.25 dB. Lateral lag was 29 samples with 14.41 dB near/far difference. The closed-door test measured −7.20 dB at 100 Hz and −21.56 dB at 6 kHz. The far-source 6 kHz send/direct test returned +5.77 dB.

The 14 spatial replays passed with matching presentation assets. They cover steps, retreat, pistol, moving hatch, marine, a real front/rear attack and damage, a high facehugger on camera turn and a controlled elevated warrior. Only the last case moves the actor explicitly. A first pass without presentation assets had no damage on 7.9 in any mode, with a different guest timeline. Repeating with matched assets resolved the mismatch. The first decay trial only separated the two sizes by about 2.98 dB at 500 ms. Adjusted the span slope. An early mix gave −4.95/−4.93 dB wet/dry on 7.8, above the −5 dB test ceiling. Reduced the path gain from 0.249 to 0.214 and the tail drive from 0.275 to 0.23. Kept the regression thresholds.

## External movies

Previously any short audio read ended the paired decoder, queue pressure failed the current picture, and a first packet delayed beyond 1.2 s fell back to the disc. Video now owns the frame timeline. A partial read keeps complete 16-bit stereo sample pairs and clears the rest of the packet, including on ring reuse. An absent audio stream yields silence. The 48 kHz queue admits a packet only when 800 stereo samples fit under 200 ms. Otherwise one packet is skipped, counted and logged at clip close. A real queue query/write error, video failure, early video end or fast-forward can still return to the disc. Startup waits up to 3 s for the first decoded packet. Later waits remain bounded at 100 ms. Even dimensions through 3840 × 2160 are accepted. Four 4K RGBA frames alone take about 126.6 MiB, before conversion, decoder and GPU memory.

Both Vulkan and Direct3D 12 passed the SDL + real FFmpeg test with an unbound audio stream. A forced 1.5 s initial delay exercised the new deadline. This simulates slow startup, without a specific antivirus workload.

| Fixture | Result on both backends |
| --- | --- |
| 2560×1280 MKV, 400 ms picture, 360 ms PCM | 24/24 frames, 17280 stereo samples with signal, partial packet 21 and trailing silence |
| Same with stalled output | 24/24 frames, 4 skipped packets, 4480 samples with signal after draining |
| Silent 384×216 MP4 | 24/24 frames, zero signal |
| Short AAC MP4 | 24/24 frames, 17408 samples with signal including encoder padding |
| 3840×2160 / 3842×2160 | 3/3 accepted at the limit, oversized file rejected |

In a disposable copy of the package the silent 2K clip 0 survived F2 at field 380 and presented 543 frames. Clip 1 exhausted sound at packet 444 and presented all 451 frames until the next scene. The logs then entered disc clip 2. Neither clip reported a fallback. With disc media only, the FPS counter test matched 21 pairs of PNGs across two 2250-field runs, three clip starts in each. Brief packet drops can be audible when a device stalls. A full-duration high-bitrate 4K stress run and physical audio device measurements remain untested.

## Texture lifetime

Previously every live target change discarded MMPX surfaces and samplers. Rebuild only for cache, filter, mip or anisotropy changes. Reset the stats snapshot on a real rebuild. VRAM reload invalidates tile stamps, so reuse still checks content. SCALE and MSAA are synthetic test actions limited to the silent window harness.

On the stationary frame 83553 save, 3×/4× → 2×/4× → 2×/1× → 3×/1× → 3×/4× (scale/MSAA) kept 26550 KiB through every change with zero uploads in each five-sample window on both backends. Disabling filtering cleared the cache. Enabling MMPX2 repopulated it with 72 uploads and 4125 KiB. Texture retention cannot remove cold pipeline or target allocation costs. The four live changes took 28.33/3.02/1.62/2.56 ms on Vulkan and 21.72/740.94/14.10/34.38 ms on D3D12 in these runs. Investigate the first D3D12 sample-count change separately before claiming seamless switching.

An early development run loaded slot 4 successfully. The first packaged test put the Reborn preset after intro skip, which reset that override. The load then missed the safe point during movies. Stopped the identified test process, moved the override after the preset and reran both backends from fresh directories. The game and slot were unchanged.

## Reproduction and evidence

Use an isolated Release tree with the US disc, matched local assets and SDL3 on PATH. Create the private generated source with `tools/generate_local.py` from the local US track. Build with `tools/build_windows.ps1` using `-PrivateSources`, `-SdlPrefix`, `-LegacyAssets`, `-BuildDir` and `-OutputDir`. In PowerShell, point $old and $new at the two EXEs, $cue at the US CUE, $slot at the stationary slot 4 state, $ff at FFmpeg, $sdl at the SDK prefix and $build at the configured CMake directory. Use a fresh scratch directory for every output.

```powershell
gcc -O2 -Wall -Wextra tools/validation/test_spu_mix.c -lm -o scratch/spu.exe
& ./scratch/spu.exe
python -B tools/validation/check_spatial_audio.py $new $cue scratch/spatial
python -B tools/validation/measure_audio_ab.py $old $new $cue scratch/ab
gcc -O2 -Wall -Wextra "-I$build" -Isrc -Isrc/runtime -Isrc/hw -Isrc/platform -Isrc/render "-I$sdl/include" tools/validation/test_movie.c "-L$sdl/lib" -lSDL3 -o scratch/film.exe
foreach ($driver in 'vulkan','direct3d12') {
    python -B tools/validation/check_external_movies.py scratch/film.exe $ff scratch/film-$driver --driver $driver
    python -B tools/validation/check_texture_retention.py $new $cue $slot scratch/cache-$driver --driver $driver
}
python -B tools/validation/check_movie_aspect.py $new $cue scratch/aspect
```

For the additional live test create only synthetic files in an empty movies directory of a disposable duplicate. FFmpeg used lavfi color, 2560×1280, 60 FPS, libx264 ultrafast, three threads. Use navy for 10 s with no audio as 0.mp4. Use blue for 8 s and anullsrc stereo 48 kHz lasting 7.41 s as PCM s16le for 1.mkv. Run from an isolated output directory with `--disc <cue> --save-dir . --no-launcher --renderer hw --profile reborn --gpu-driver vulkan --scale 1 --window-test --frames 1290 --trace-av --overlay-keys 380:F2,WAIT12,Escape`. Check the external frame counts and absence of premature returns in the movie log.

Local evidence in sibling `Reborn-audio-checks-6d960e0` contains 15 unnormalized clips, compare.html, audio.csv, validation.txt and SHA256SUMS.txt. The offline page uses relative WAV paths. The node control test checked all 15 links, scene reset, repeat, selection and position transfer with a simulated audio element. The format, levels and routing were verified through captured PCM and traces. No listening panel or physical headset test was performed.

## Workspace

PC only. Initial free bytes C 24303493120, D 174218764288, E 35808661504. Scratch under build-echo holds generated code, duplicate binaries, temporary states, synthetic clips, PNGs, traces and full WAVs. Tests passed explicit save directories with local scripted input. No system input, system volume, installed game or Steam Deck changes. Save, preview and card hashes matched the initial inventory. During the run the separate interactive a90ff85 session used F2 and the active Reborn INI changed at 18:11:19. Left its settings in place, including audio mode 2. The isolated window tests began later.

Verified the retained checksums and WAV format outside the scratch tree. After the test processes exited, checked the exact resolved path, Git tracking and all descendants for links. Removed only the 439 verified scratch files (645717724 bytes) and their directories. Confirmed build-echo absent. Free bytes after cleanup C 24294383616, D 174218764288, E 35551916032. No test processes, simulated input or temporary settings left active.
