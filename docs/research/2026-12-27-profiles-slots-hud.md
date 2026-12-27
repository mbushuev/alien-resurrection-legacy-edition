# Mode selection, snapshot slots and the first level HUD

Windows x64, Radeon 880M, SDL 3.4.18, w64devkit GCC and CMake/Ninja Release. Base 341d779, USA SLUS-00633 disc and private recompiled build with presentation assets. Used only this PC. Initial free bytes C/D/E 24705744896 / 206632910848 / 47621812224. Scratch under build-slots. All launches use a private save directory and the only input to slot tests is a copy of the user's F5, HOST 47635, SHA-256 5DB7575F0CFB5A31CEC8DF6F131C77747D09EF7870A12A81EDFA4670C586F24D. Never point the automated tests at the live profile.

## Changes

* Offer two playable presets before starting a fresh interactive profile. Legacy Edition selects 16:9, 2×, mouse look, modern controls, HUD and text, precise geometry, filtered colour and relief with mipmaps, high contrast lighting and F5/F9. Vanilla keeps the 4:3 and original timing reference. Both turn off Extras and the optional balance patch. No migration of old config values. Unattended and comparison workflows still have the original default and the archived --profile legacy switches. Use --profile modern for the current player preset.
* Both profiles have F2 Save Game and Load Game. Quicksave is still quicksave.state. Manual slots 01–09 are independent. Verify the header, disc, version, runtime compatibility and CRC before offering a load. Use the existing temporary file and rename for writes. Before replacing a compatible snapshot, copy it through a temporary backup and rename. An unreadable or incompatible primary cannot overwrite a good backup. Recover via Load Game and the backup selector, then use a free slot. The picture, level, section and local save date live in a separate preview file tied to the state payload CRC. A stale, absent or truncated preview has no effect on state loading. Old files have no image until newly saved. Backups preserve the date in new preview files. A host snapshot is still subject to the original VSync safe point and code version checks. The memory card and BIOS path are unchanged.
* The new mode and slot pages and navigation use English or Russian following the text language. The host menu's spaced lettering now steps by UTF-8 code point. Most advanced settings are still English. Screenshot upload is on selection and the texture is released on changing selection or closing F2.
* During New Game, the menu actor persists after the level number changes to 1. Its pointer was 1103452 vs 1103064 in the first playable view. Remember the outgoing actor until it retires. The opening camera also calls the panel routine. In the USA trace the actor flags at +40 were 0x48000 / 0x49000 during this sequence and 0x440000 at frame 2567. Reject the observed 0x8000 bit for HUD only. Reject disabled displays, RGB24 movies, missing panel updates, invalid levels and zero tint. Preserve the native fade. Wheel input and timing keep their independent checks. Verify on further levels, especially scripted events, and before generalizing to PAL.

## Investigation and failures

Direct PowerShell redirection gave two empty logs for the Windows GUI build. Switched to a subprocess with an explicit working directory and captured handles. The first trace parser split a padded tag incorrectly. The first --profile legacy route had no modern HUD by design, so it was unsuitable for this test. A 47635 load experiment without --skip-intro timed out at the safety gate and continued through attract mode. This is not a successful load. The first silent window test discarded its synthetic F2 inputs with the external input filter. Only marked test-key events now pass the filter. Repeated in an isolated window on the same renderer. No system-wide keyboard/mouse events or volume changes.

The working Vulkan baseline used --headless --profile modern --loc ru --aspect 16:9 --scale 2 --renderer hw --gpu-driver vulkan --trace-controls. With --skip-intro --press 865:cross:8 --press 1920:cross:6 --frames 2750, the original code with telemetry reported 18 unwanted HUD ticks at 878–895, then 28 at 1530–1557. The corrected build showed zero before 2572 and then 179 consecutive ticks to 2750. With the full movie path, --press 9180:cross:8 --press 10300:cross:6 --frames 11550, no HUD until 10887 and then 664 ticks. The scripted controller marker, display and actor conditions are independent of these fixture frame numbers.

## Regression and settings checks

Built the interpreted target with CMake Release, Ninja, -DGAME_CODE=interpreted, w64devkit GCC and the x86_64-w64-mingw32 SDL3 prefix. The test binary found the separate presentation files in its parent folder. This first check includes the pack. In both the interpreted and the packaged private Vulkan runs the new test at tools/validation/check_hud_transitions.py reported the same 2572 and 10887 start ticks with 179 and 664 consecutive eligible ticks. It checks every tick of the two sequences, includes RGB24 movie coverage, refuses a truncated trace and checks that the HUD returns. Visually inspected the packaged captures at frames 878, 1537 and 2670. The health bar over the New Game menu is gone, the first shot of the airlock retains its subtitle without the panel, and the health panel is back in play.

Compiled tools/validation/test_settings.c with src/platform/settings.c and SDL3, using -std=gnu11 -O2 -Wall -Wextra and an unused config path. Assertions passed including aspect mismatch, hotkeys, mipmaps, Extras and balance reset, saved language, bindings, persistence and Vanilla. Ran the launcher comparison with --launcher-page modes --launcher-shot modes.png --loc ru, then selected each option with --launcher-keys Return or Right,Return in separate empty profiles. Checked the saved presets. Command-line language overrides only affect that run. Existing saved settings are not silently upgraded. The configuration-driven menu and the in-game translation pack have different purposes.

The initial Vulkan test used a shorter prototype preview header without a timestamp. Changed it to 24 bytes so a new backup can show the original save time. Then checked the complete test on Direct3D 12, including both backup loads, a truncated primary and a mismatched preview. Tests passed. The file format for the game state itself did not change. F2 tests exercise the slot shared with F5/F9. They do not inject the user's physical hotkeys.

Reproduce with a private USA disc and a new output directory for each command. Copy the original 47635 fixture to a separate file for the slot test. In both commands EXE, CUE and F5_COPY are paths.

```text
python -B tools/validation/check_hud_transitions.py EXE CUE HUD_OUT --driver vulkan
python -B tools/validation/check_save_slots.py EXE CUE F5_COPY SLOTS_OUT --driver vulkan
python -B tools/validation/check_save_slots.py EXE CUE F5_COPY D3D_OUT --driver direct3d12
```

The intermediate private Windows binary was d03bb09, SHA-256 C0B0EFF7B47D2A540F31CA2DD5FFA58AA87551AF394C281333D432AE9C8FEFF2. Used tools/build_windows.ps1 with the generated local disc routines and -LegacyAssets .. for 24 presentation files. Restored the Windows packaging template's original marker after spotting that a reworded paragraph no longer selected the correct private-build notice. Verified the notice in the local package. No game content, state files or private captures are part of the commit.

## Fallback HUD and final verification

A separate run of the interpreted executable from three folders below any asset roots confirmed "localization/ assets not found". With no pack, the HD eligibility check passed but the actual images still had a small green PS1 health panel in the title menu and during the opening camera. The stock fallback packets were still being drawn by the widescreen hook. In Legacy with modern controls, share the scene test with those panels and the motion tracker. Keep the original radar updates and sound. Enable the two hooks also for the 4:3 modern control or HD case. Leave Vanilla and demos alone.

The regression test now requires Pillow. At 853×480 on the short route, count green pixels (G > R+15 and G > B+12) in x 14–174, y 10–59 of the three captures. This specific region has no green objects behind the HUD on the two non-playable shots. The test deliberately rejects the old no-pack captures. It is not a general detector for other scenes.

| Vulkan path | 878 menu | 1537 camera | 2670 playable |
| --- | ---: | ---: | ---: |
| With HD, original baseline | 2090 | no shot | 1119 |
| Interpreted without HD, before fallback fix | 926 | 83 | 93 |
| Interpreted without HD, corrected | 0 | 0 | 93 |
| Final private build with HD | 0 | 0 | 1116 |

See [continuous HUD intervals](2026-12-27-profiles-slots-hud.csv). The nopack and plain rows represent the interpreted build before and after the fallback fix. Both report the same HD eligibility timings, which explains why reading that signal alone missed the original panel. The fallback's short route first reported eligibility at 2573 and was continuous through 2750. The complete movie test retained 10887–11550. The final HD build kept 2572–2750 and 10887–11550.

Final private Windows package 2e4eb72, SHA-256 E5853A6E6FD9CFA60EE843492D7098D164138977F804944CFA411C99103A8BA4. Rechecked the mode screen and the saved values of both choices, including mouse look, widescreen, Legacy timing, HUD, mipmaps, lighting and quick keys. An unconfirmed first selection did not write config.ini. Repeated the full slot exercise on Vulkan with d03bb09 and Direct3D 12 with 2e4eb72. Both passed 10 populated slots, 12 valid previews including two backups, reads from both backups and the bad primary recovery test. The on-disk source F5 hash is unchanged. No writes to the live profile. The final private folder carries the UI captures and a small UI-validation.zip of scripts, filtered traces, regression captures and settings checks. No disc, saves or runtime copies in that archive.

Scope is the USA startup paths and slot fixture on Windows. The HUD tests run headless on hardware rendering and the save menu uses a silent window. No campaign-wide guarantee, full non-English settings translation, PAL, Linux, macOS, Steam Deck, real gamepad or manual mouse test in this pass. Check later transitions and unconventional actor states before extending the gate. Screenshots are optional per slot, and only the active entry shows its image. No performance claim from scripted runs.

## Cleanup

Before removal, read the durable notes and validated the 32-entry private evidence ZIP (SHA-256 537DEDF4A3C7080529D4F5006B6054BBA0CECE95ABD39379E7634F83B59B3D48). Verified both absolute roots, no links, no tracked scratch files, no running game, unchanged original F5, all 36 intermediate package files against the reference package and corrected README, and 596 temporary files totaling 642162785 bytes. Removed the scratch directory and d03bb09 test copy. Both are absent. The final package, user builds, saves and other work are retained. The tests sent only events inside their own application processes, with no pending inputs or system settings to restore. Free bytes C/D/E after cleanup 24697303040 / 206632910848 / 47497318400.
