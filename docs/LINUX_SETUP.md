# RebornSetup for Linux x86_64 and Steam Deck

## Installation

The offline AppImage targets x86_64 Linux with glibc 2.31 or newer, Python 3.10+ and a Vulkan driver. The graphical wizard uses Zenity. Tested on SteamOS 3.9.8 in a Wayland session. Other distributions need validation. The Deck can stay in its normal read-only system configuration.

1. Keep the North American SLUS-00633 CUE and all four unmodified BIN tracks together. Select a writable installation folder on a filesystem that permits executables. Allow about 2 GB for temporary work and more for future backups.
2. On Steam Deck switch to Desktop Mode. Mark the trusted AppImage executable in Properties → Permissions, then open it. Choose Install Reborn, select the folder and the CUE. The English or Russian wizard follows the desktop language. The first compilation takes a few minutes. The setup includes the compiler, SDL3, icons, HD interface, fonts and six languages. Internet access, a developer SDK and root permissions are unnecessary.
3. Launch `AlienResurrectionReborn` in the chosen folder. To use Gaming Mode, add that executable to Steam as a non-Steam game and leave forced Proton compatibility off. Select Reborn in the launcher. Keep the disc files available for gameplay. With /usr/bin/ffmpeg you can select local video smoothing or pass `--smooth-movies`. Allow 3 GB free for setup with video. See [movie setup](REBORN_MEDIA.md#smoothing-in-rebornsetup).

The command line works without Zenity. If mounting an AppImage is unavailable, prefix the invocation with `APPIMAGE_EXTRACT_AND_RUN=1`. Copy the app to a filesystem that allows execution. A shell example follows.

```sh
chmod +x RebornSetup-x86_64.AppImage
game="$HOME/Games/Alien Resurrection Reborn"
./RebornSetup-x86_64.AppImage --target "$game" --disc "$HOME/ISO/Alien Resurrection (USA).cue"
"$game/AlienResurrectionReborn"
```

## Steam Deck controls

Launch the native executable from the game directory in Desktop Mode.
Use the Reborn profile. In Gaming Mode use a normal gamepad layout with
the right stick configured as a joystick. A Steam desktop preset that
also sends mouse clicks or keyboard shortcuts can cause duplicate actions.

| Control | In game |
| --- | --- |
| Left stick / click | Move / sprint until centred |
| Right stick / click | Look / quick turn |
| Right trackpad | Swipe to look, or to pick a sector with LB or RB held |
| RT / LT | Fire / toggle flashlight |
| A / B | Interact / crouch |
| X / Y | Reload / next weapon |
| Hold LB / RB | Weapon wheel / item wheel |
| D-pad up / down | Use selected item / previous weapon |
| D-pad left / right | Previous / next inventory item |
| Menu / View | Pause / Reborn overlay |

With Mouse look enabled, the native Steam Deck Controller reports the right
trackpad directly in live gameplay. No window click is necessary. Adjust
mouse sensitivity for swipe speed. Lift your finger to reposition it. A
Steam Input layout exposing only an Xbox controller may hide both pads.

Move the right stick to pick a sector. The left stick remains available
for movement. Release LB to equip a weapon. Release RB to select an item
without consuming it. Press A or RT inside the wheel to confirm immediately.
Re-centre the right stick before looking around again. A confirms and B
goes back in menus. Reborn's Controls page has separate gamepad bindings
and a right-stick Y switch under Responsive sticks. Old custom layouts
and Vanilla keep the original mapping. Controls can be reset independently.

## Upgrade and recovery

Close Reborn, run the new AppImage, and choose the existing Linux game folder. This works over an earlier interpreted Linux release or an existing native setup. Use a separate directory for a Windows or Proton install. In the GUI select the CUE. In a terminal, an installation with a saved valid disc path needs only `--target "$game"`. To move the disc, supply `--disc` again. The launcher gives an explicit path and existing settings priority over the installer's hint.

An update rechecks the disc, generator, target, toolchain, flags and archive hash. A host change can relink without another game translation. A missing, invalidated or damaged archive triggers a new translation. Use `--rebuild` to force it. Reapplying an identical installation preserves the last actual rollback point. No background updater runs.

Choose Restore previous version or use `./RebornSetup-x86_64.AppImage --target "$game" --rollback`. Rerunning after interruption recovers pending replacements before the next update. The installer uses a per-install lock, SHA-256 receipts, a transaction journal and same-directory file replacements. Close the game throughout. Changed files or damaged backups can block rollback. Unknown files remain in place. A replaced custom version of a managed file goes into the backup. Keep independent copies of mods.

Keep `.reborn` with the game. It stores the private local program archive, original disc path, installation receipt and previous files. Space usage grows with updates. Do not share the installed directory, cached objects or backups. The game profile lives under `$XDG_DATA_HOME/AlienResurrectionReborn` or `~/.local/share/AlienResurrectionReborn`. Setup does not move profiles between systems. Incompatible future save formats will require migration.

## Building the AppImage

Use an x86_64 Linux checkout with Python, CMake, Ninja, GNU binutils, tar, xz, unzip, zstd and mksquashfs with offset support. A Git checkout or GITHUB_SHA supplies the version. Use a new work directory. Supply the reviewed presentation tree containing localization and ui_design as MEDIA. The existing CI scripts still build interpreted archives.

The following inputs reproduce the development kit. Retain the verified runtime with the build inputs since the continuous download can change. If any digest fails, stop and review the new dependency before updating the pins.

```sh
set -eu
curl -fL https://ziglang.org/download/0.14.1/zig-x86_64-linux-0.14.1.tar.xz -o zig.tar.xz
curl -fL https://github.com/AppImage/type2-runtime/releases/download/continuous/runtime-x86_64 -o runtime
curl -fL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz -o sdl.tar.gz
curl -fL https://conda.anaconda.org/conda-forge/linux-64/sdl3-3.4.18-h5330f5c_0.conda -o sdl3.conda
curl -fL https://conda.anaconda.org/conda-forge/linux-64/libiconv-1.18-h0cb94f2_3.conda -o iconv.conda
sha256sum -c <<'HASHES'
24aeeec8af16c381934a6cd7d95c807a8cb2cf7df9fa40d359aa884195c4716c  zig.tar.xz
617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46  runtime
9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3  sdl.tar.gz
4000b4e37255d86095e3a0eb5ebaab7f330c0b47f816b0a2a01f533a171def78  sdl3.conda
f943117edb9cd4d9c61cc972eee5a34291dc55ea7a6e9e38da104995841cbcb6  iconv.conda
HASHES
mkdir sdk iconv
tar xf sdl.tar.gz SDL3-3.4.18/LICENSE.txt
unzip -p sdl3.conda 'pkg-*.tar.zst' | zstd -qd | tar xf - -C sdk
unzip -p iconv.conda 'pkg-*.tar.zst' | zstd -qd | tar xf - -C iconv
unzip -p iconv.conda 'info-*.tar.zst' | zstd -qd | tar xf - -C iconv
cp -L iconv/lib/libiconv.so.2 sdk/lib/libiconv.so.2
python3 -B "$REPO/tools/installer/build_linux_setup.py" --out output --sdk sdk \
    --zig zig.tar.xz --runtime runtime --media-source "$MEDIA" \
    --sdl-license SDL3-3.4.18/LICENSE.txt --iconv-license iconv/info/licenses/COPYING.LIB
```

CMake builds the host with GAME_CODE=installer. The kit contains 45 Linux objects, ImGui, the generator and runtime headers. No game program is needed to package it. The player runs an offline local Clang build targeting x86_64-linux-gnu.2.31. The resulting ELF uses $ORIGIN/lib. The bundled compiler only runs during installation or updates.

Run `tools/validation/test_installer.py` and `tools/validation/check_linux_upgrade.py` against a scratch copy. Verify a native Vulkan run using `tools/validation/check_setup_media.py "$game" --state "$state" --out "$scratch"`. Review third-party redistribution requirements, notices, sources, branding, translations and art before publishing. The preview is unsigned.
