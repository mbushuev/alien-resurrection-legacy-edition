# Steam Deck controls and local neural movies · 2026-12-28

Started at 0195cb3 on vanilla-restoration. Runtime c1c23f3 plus 96dc21516f8d.
Hardware, game and local setup procedure follow [the previous run](2026-12-28-shadow-menu-fmv.md)
and [Linux notes](2026-12-28-linux-setup.md). US SLUS-00633 CUE, four BIN files.
The customer uses Desktop Mode, direct from Game. No edits to Steam,
its layouts, the original installation, saved games, ComfyUI or the model trees.

## Input baseline and design

Galileo, SteamOS 3.9.8, Wayland, SDL 3.4.18, RADV VANGOGH Mesa 26.2.0-devel
794b26a23d. Steam's virtual Xbox device existed in procfs. Default SDL
reported Steam Deck Controller via /dev/hidraw3, VID 28de PID 1205.
Disabling HIDAPI produced no detected controller. Forcing Linux classic
reported two devices. Keep default discovery. Neither experiment changed
user environment settings. The old config had modern controls, PC prompts,
stock PS1 pad assignments, responsive_sticks false, speed 150, dead zone 10,
smooth curve. LB also opened weapon selection while forwarding L1. Tab
had no equivalent for items. The right stick reached both the wheel and
the camera. No sprint binding. The PS1 invert option affected stick look.

Controls and menu behaviour are listed in [Linux setup](../LINUX_SETUP.md).
New bindings live under reborn_controller. Keep controller for the original
layout, including customized profiles. Stock Reborn profiles select direct
radial input and default to Xbox prompts on Deck. The prompt atlas uses
the actual Reborn bindings. Reborn direct stick Y defaults to up for up,
independent of the saved disc option. No guest setting writes in gameplay.
The overlay can invert the stick independently. Vanilla keeps guest handling.
Native Deck pad samples take priority over simultaneous mirrored desktop
clicks, wheel and keyboard input. This also suppresses intentional simultaneous
mouse and keyboard input on those samples. It cannot change Steam desktop
shortcuts handled outside the application. Movement and stick selection
are independent. Confirmation is edge-triggered and the camera waits for
return to centre. Analog triggers have distinct down and up thresholds.

PC Release installer target compiled with CMake, Ninja, w64devkit GCC 16.1
and SDL 3.4.18. check_host_ui.py found 427 keys per language across six catalogs
and 274 required source keys. Link each of tools/validation/test_settings.c
and test_reborn_pad.c separately with src/platform/settings.c, the generated
identity.h directory, src/platform, src/runtime, src/hw, SDL3 headers and
library. Pass a new file to test_settings and optionally a read-only copy of
the stock Reborn config to test_reborn_pad. Both passed on Windows. SDL
virtual axes and buttons exercise the 16 bindings, held menu buttons,
Vanilla, left-stick walking, right-stick selection and centring, A/RT
confirmation, and the mirrored mouse case. The first Zig -O1 build defined
NDEBUG and skipped assert expressions. A missing input file negative check
exposed this, so undo NDEBUG in both tests. Recompile on device with
Zig 0.14.1 cc -O1 -UNDEBUG and the packaged SDL3. Assertions enabled,
physical device identified, virtual tests passed with the copied profile
(layout 1, direct 1, inverted 0, prompt 1). No physical buttons were pressed
by a tester during this run.

## Local video work

Source is the user's fmv_raw/raw_str directory. The old offline Spline36
and CAS pack had 310588660 bytes. The earlier FFV1 extracts lacked four
source frames. This run uses the complete STRs, local FFmpeg 8.1.2 and
[the neural workflow](../REBORN_MEDIA.md) with --ids 2 0 1 3 20 30 40,
batch 4. Windows NVIDIA GeForce RTX 5070 Ti Laptop GPU 12227 MiB, driver
621.40, PyTorch 2.10.0+cu130 using the ComfyUI venv. Local checkpoints
RealESRGAN_x4plus.pth and RIFE 4.25 Lite train_log/flownet.pkl.

| Local input | SHA-256 |
| --- | --- |
| RealESRGAN | 4fa0d38905f75ac06eb49a7951b426670021be3018265fd191d2125df9d682f1 |
| RIFE | 81cdba223fe72a120130cc8552e5d2ecac824259d406f0c15323b3decf96b8b1 |
| IFNet_HDv3.py | ea5eb5f05a391a2ac26402b16acf9fdb91968f299373f9be24aa4a8c5483d3d3 |

The first pilot imported tools/dis.py instead of the standard library.
The second exposed training-only teacher/caltime entries. Move the tools
path after the standard library and require a strict match for all inference
weights. Pilot 3, ID 2 frames [2240,2480), 35.81 s cold, 240 different
decoded frames, 222 interpolated, 18 anchors. Estimate motion on the
2x pair, upsample the flow and learned mask in float32 and warp the two
4x images once. Preserve low-frequency colour and mix 88% neural detail.
Use the same field clock, lead and silent-trailer handling as the prior run.
No soundtrack changes. Static and hard-cut pairs are protected heuristically.

| ID | Size | 60 Hz frames | RIFE | Holds | Anchors | Seconds to process |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| 0 | 1280×960 | 565 | 456 | 88 | 21 | 26.12 |
| 1 | 1280×640 | 456 | 214 | 231 | 11 | 16.16 |
| 2 | 1280×640 | 6780 | 5969 | 498 | 313 | 406.72 |
| 3 | 1280×640 | 5531 | 4323 | 977 | 231 | 361.05 |
| 20 | 768×640 | 709 | 627 | 60 | 22 | 30.97 |
| 30 | 1280×640 | 610 | 536 | 57 | 17 | 40.80 |
| 40 | 1280×640 | 1330 | 984 | 295 | 51 | 78.02 |

15981 video frames, 13109 interpolated, 1024568339 bytes. No external
downloads. All seven passed full decode, expected dimensions, PTS (max
0.334 ms rounding), 37800 Hz PCM equality over retained samples and the
check for all-zero discarded intro audio. File hashes checked on both
machines. The private sibling Reborn-Neural-60-private contains checks.json,
movies, instructions, comparison.png and a silent four-second comparison.mp4.
Left is the prior 4x pack, right is neural. Centre crop 640×512 per side,
start at 36 s then trim frames [80,320) after fps=60. Only personal data,
excluded from Git and install packages. The intro sample has sharper lines
and more texture, including some enhanced compression noise. Occlusions,
bright flashes and small details still warrant visual review.

## On-device checks

Packaged via tools/installer/build_linux_setup.py with verified Zig,
SDL3 and AppImage runtime, --media-source pointing at the installed game
(25 reviewed files). An early test installer carried the base revision
during development. It updated an isolated copy using local objects in
20.56 seconds. A positional CUE failed, corrected with --disc.
Booted from disc with three replacements in the scratch copy, no decoder
environment override, --headless --pace-test --profile reborn --renderer hw
--gpu-driver vulkan --save-dir . --frames 9690 --loc ru. In-game external
packets 543 / 451 / 6780 in 8960 / 7423 / 113042 ms. The second logo
padded audio from packet 448. Intro returns to disc at the loading picture
as intended. Verified frame 3550 and the menu at 9650 visually. This was
a timed run with a silent device, not a listening test. Remaining four
clips passed file checks only. The first camera diagnostic sampled an
unrelated constant player field (+0x56). Use the actual command, zero on
release and matched rendered views in check_stick_y.py instead. The two
up views with the guest invert bit toggled matched byte for byte. The
test save at field 204053 showed the ceiling for up and floor for down.
Its private SHA-256 was 96e775a4864051d0ddf43ed0696f1966fe2c6a3603406cf47a16c09f81021d5e.

Final installer SHA-256 7d9b77b833d0d9779ac6225fbe638ccac840b69a1e98c719f4e3f2500ef9ca4b,
108911096 bytes, 45 Linux host objects. Retained versioned AppImage and
checksum on Deck beside Game, plus RebornSetup-96dc215-linux-x86_64 on PC.
First fresh install rejected a target containing .. before changing files.
Retried using the absolute path /home/deck/Downloads/Reborn-Linux/Game-Reborn-60.

## Space and scratch ownership

Before runs, free bytes C/D/E/F/G 23744638976 / 174218764288 /
33781379072 / 583493713920 / 1389836107776. Deck home/tmp
26345463808 / 7684321280. Only this run's build-deckpad29 in the repo
and qa-input29 under Deck Downloads/Reborn-Linux are disposable. These
include cache directories, test runtimes, probes, copied config, state,
RAM dumps, build tools, previous candidate and temporary media. Preserve
the unique private pack, installer, playable game and notes.

## Final verification before cleanup

Clean install took 97.234 s. The same final AppImage upgraded Play in
22.101 s with verified object reuse. Both executable hashes were
c845f82b0708b404adadd5aa79b3f6236f7a488e3133223a49c8f6700d48821a.
Verified the seven installed movie hashes against checks.json. The paced
test measured 59.8276 guest fields/s across 6499 rows between fields 1160
and 7660. This is the original NTSC scheduler. Files are constant 60 fps.
No claim of 60 unique monitor refreshes per second. The tested host
uses the system FFmpeg by default. In the first timed test the host still
used the source snapshot ID. Movie logic matches the final package.

Final build with the isolated copy of the user's config. Both C tests
passed including remapped profile serialization and legacy layout migration.
Wayland --save-dir . --launcher-page controls --launcher-shot controls.png
showed Russian, Reborn and responsive on, invert off, 10% dead zone, 150%
speed and smooth response. check_stick_y.py EXE STATE NEW_DIR passed
against the installed revision. Commands at +24 were -6144, -6144 and
6144. Returned to zero by +34 in all runs. Headless Vulkan with
--skip-intro --profile reborn --loc ru --trace-controls --load-state
800:../slot-01.state --frames 204380 exercised the following inputs.

| Field | Action and duration | Observation |
| --- | --- | --- |
| 204069 | weapon_wheel 48 | Shotgun 4/11, LB and RB hints |
| 204130 | item_wheel 48 | Item 64 armed, 8 medikits remain, A or RT to use |
| 204188 | flashlight 8 | Flags 0 to 0x1000 |
| 204213 | l1 9 | Pulse rifle 60/300 |
| 204286 | r1 9 | Burst reduced magazine to 58, spare 300 |
| 204340 | cross 9 | Crouch viewpoint |

These were scripted in-game actions and separate SDL virtual input tests.
No end-to-end hand-held comfort or custom Steam layout test. Check simultaneous
mouse use and wheel centring by hand in the next play session. See the private
pack's Deck subdirectory for actual frames. The original executable, install
manifest and live config all retained their initial digests. Deck free
home/tmp 22506573824 / 7684321280 before cleanup. Checked the scratch
path, mount list and process paths, no scratch executables or nested mounts.
SDL SDK and Zig caches have symlinks. Clean only with the symlink-safe
descriptor-relative implementation. PC scratch has no reparse points.

Cleanup verified on both machines. No running test processes, simulated input,
mounts or temporary settings left behind. Both scratch directories absent.
Final free bytes C/D/E/F/G 23717400576 / 174218764288 / 32567730176 /
583493713920 / 1389836107776 and Deck home/tmp 25063206912 / 7684321280.
Confirmed the final installer, playable executable, seven-file receipt,
research notes and comparison evidence remain readable outside scratch.
