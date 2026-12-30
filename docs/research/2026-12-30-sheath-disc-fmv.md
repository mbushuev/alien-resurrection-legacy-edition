# Sheath disc playback and traditional video filters, 2026-12-30

## Installed players

Windows and Steam Deck OLED, Sheath code 22f6aa1, working base 3242291. PC free bytes at start C 21581459456, D 134298034176, E 66840363008. Private evidence, tools and comparison outputs live outside Git in ../Reborn-FMV-Classic-20261230. Scratch ../Reborn-fmv54-tmp on Windows and ~/Downloads/Reborn-Linux/qa-fmv54 on Deck.

The PC Reborn-Sheath-20261230/movies directory was already empty. The local Play launchers use ../ISO. The Windows video tool alone does not enable replacements. In src/platform/movie.c movie_tick checks only movies/<id>.mp4 and .mkv next to the executable. If neither exists the guest MDEC and XA stream continues. The earlier neural packs in separate sibling folders have no effect on that lookup. The first report search with a PowerShell brace glob failed. Repeated with rg -g.

Deck home and /tmp initially had 19387785216 and 7690104832 bytes free. Via pinned SSH steamdeck-codex on steamdeck.local the installed Game-Reborn-RQ-Sheath/runtime directory was confirmed by SHA-256 of AlienResurrectionReborn, 5224335c26f1e8edf02bddb10d5e01e22fc9ddcbfe57a7d49f5adfc622d144de. Its build script had carried movies forward from Brood. All seven MKVs matched ../Reborn-VSR-60-private/movies by size and SHA-256, total 537980137 bytes. Verified the game was closed. Ran deck.py through python3 - disable via SSH. Renamed the entire movies directory on the same filesystem to /home/deck/Downloads/Reborn-Linux/Sheath-VSR-backup-20261230 and created a new empty movies directory. Verified the backup hashes again. The home volume then had 19387781120 bytes free. Use the same script with status to verify or restore to reinstate the originals from backup while the game is closed. Restore requires an empty active directory. No changes to saves, game binaries, other releases or the user's settings. The Deck profile has intro skip off and FMV Lanczos.

## Native playback check

Ran smoke.py on Windows directly and via python3 - "/home/deck/Downloads/Reborn-Linux/ISO/Alien Resurrection (USA).cue" on Deck. Both tested the installed executable in a private working directory with --headless --renderer hw --gpu-driver vulkan --output sdr --fmv-scaler lanczos and dummy audio. AMD 880M scale 5 MSAA 4 and RADV VANGOGH scale 3 MSAA 2. Both logged movie IDs 0, 1 and 2 at sectors 58159, 59557 and 60685, offsets 2/0/0, no external decoder, four readbacks and clean exit at 2190. See pc-readback.txt, deck-readback.txt, PC-2185.png and Deck-2185.png. The smoke test covers startup only. There was no full campaign or listening test. No interactive windows or outside inputs. The seven missing replacements use the same lookup logic. The private files and captured readbacks were re-opened outside scratch. Deck scratch contained 124 files totalling 12523497 bytes, including a private Mesa cache. Before cleanup the Deck had 19374469120 home and 7690104832 tmp bytes available.

## Filter experiment

Run pilot.py Plain Soft Fine against the user's 2.STR only with the Windows Sheath FFmpeg n8.1.2-29-g703dcc25b9-20260720. Use the source schedule from tools/prepare_fmv.py. FFmpeg's 15 fps stream label and the previous 223.95 second intermediates do not describe the actual two-field video timing. This experiment is separate from both installed copies.

## Deployment cleanup and comparisons

Removed Deck scratch after saving the filtered log and readback. clean-deck.py verified the literal directory, complete inventory, readback hash, exited game and absence of links before deleting. Deck scratch is gone, free home 19387781120 and tmp 7690104832. No change to system preferences or controls.

US 2.STR SHA-256 9fe252d60b8889fa10dc9e2530152f821fcb2c27b3dab05832839ef4ef1ccd13, 320 × 160, full-range MDEC, 3336 source pictures. Source rate 16934400/566107 per second, 8 leading and 37 trailing holds. No interpolated motion. The verified silent portion of the XA padding after 113 s is excluded. Exact PCM SHA-256 d379320099d7bdbdcbfa8029651adeea83d6b7aad12e6054ac0de0e527facc75 at 37800 Hz stereo, 4271400 samples per channel. The three candidate files all passed complete decode and audio checks, including PTS error below 0.5 ms. Same H.264 CRF 13 yuv420p at 1280 × 640. Initial encode and verification times were 49.48, 53.67 and 61.19 seconds respectively. See Plain.json, Soft.json and Fine.json for complete chains and hashes.

Plain uses Lanczos-2 with no cleaning. This offline baseline uses matching input and encoder settings. Soft and Fine use weak 8-pixel deblocking, 5-frame adaptive temporal averaging and edge-preserving bilateral smoothing, followed by Spline16 or Spline36 respectively. No sharpening. Run tools/validation/check_intro_trial.py --native-only with Plain.mkv Soft.mkv Fine.mkv in that order and --ffmpeg and --report as appropriate. Scores in scores.json use 3158 quiet pairs and 1878 edge pairs under shared masks.

| Method | Quiet luma / chroma | p95 luma / chroma | Median edge ratio | p95 edge change |
| --- | --- | --- | --- | --- |
| Plain | 1.07824 / 0.14397 | 1.84944 / 0.63806 | 1.00000 | 0.48606 |
| Soft | 0.60749 / 0.09476 | 1.12125 / 0.41919 | 1.00200 | 0.42675 |
| Fine | 0.63734 / 0.09580 | 1.18609 / 0.42498 | 1.03359 | 0.44533 |

Inspected central crops at source frames 134, 630, 947, 1235, 1680, 1821, 2415 and 2835 via contact.py Plain Soft Fine. Fine retains stronger edge contrast with 40.9% less quiet-region luma variation than Plain. Soft is marginally steadier and smooths more. Both still show low source resolution, especially in defocused shots. Quiet variation includes residual motion and is sensitive to smoothing. The edge statistic cannot establish true detail or rule out trails. Worst edge-change frame 2275 for all three. Selected Fine for standalone preview only.

Added --smooth and --intro-only to tools/prepare_fmv.py. Run from repo with ../fmv_raw/raw_str ../Reborn-FMV-Classic-20261230/Classic --intro-only --smooth --ffmpeg ../Reborn-Sheath-20261230/tools/ffmpeg.exe --compare into a fresh destination. Checked all seven legacy graphs against the previous version and the new bypass for graphics (0, 1, 20). Only 2.STR was processed. The CLI passed its actual encode and full verification. Neither build received a replacement. The first comparison.py MP4 invocation specified both explicit output rate and passthrough, which FFmpeg rejected. Retried with constant-rate output at the original schedule.

The second comparison attempt combined the hstack output time base with explicit CFR. It generated excess duplicates and stopped advancing through source data. Stopped only the exact verified FFmpeg process with both scratch inputs and matching output. Discard its 14680112-byte incomplete Disc-scale-vs-Smooth.mp4 after verifying SHA-256 a89b89431a4ae085c3383888b629c23fe5d5ce6844b4849f9a376d6b3cb4a1a8. The successful comparison.py retimes after hstack, uses the encoder's native CFR clock, limits output to 540 frames and checks the decoded result. Original-vs-Smooth.mp4 is silent, left Plain right Fine, six central 640 × 568 crops per side at 90 frames each, total 18.05 seconds. An exact rational equality test flagged the MP4 clock 494744/16539 versus 16934400/566107. Calculated drift over 540 frames is below one nanosecond. Rechecked with a one-microsecond total tolerance. paired.py also compared the first, middle and final picture of every segment to both source encodes. Max mean absolute luma error 0.753 codes out of 255, alignment.txt.

The standalone Classic/movies/2.mkv container hash differs from the initial Fine trial. streams.py verified matching decoded picture and PCM streams, video SHA-256 8637fcf757e7f6b469f913495eb9d8dfa4fb3ed92a16d67defcc5e043ed3650a. Final file signature and timestamps in Classic/checks.json. Scripts use relative paths from the local evidence folder. verify.py reopened the retained readbacks, final file, comparison and reports. Keep the trial outside the game pending visual review. No claim of new facial detail. Other clips and in-game performance of the optional external file have not been tested in this experiment.

PC scratch verified 16 files totalling 369399412 bytes. C/D/E free before cleanup 21577764864 / 134298034176 / 66307092480. Keep only the evidence and deliverables outside scratch. No system settings or live user inputs to restore.

After cleanup the scratch tree and partial MP4 were absent. No FFmpeg or game test processes remained. verify.py passed again on retained files. Final PC free bytes C 21577740288, D 134298034176, E 66691137536. No pending cleanup on either device.

The initial Git whitespace check flagged a trailing space in this report. Removed it before the final check.
