# RebornSetup for Windows x64

## Playing and updating

Use your own unmodified North American PlayStation disc (SLUS-00633). Keep its CUE and all the BIN tracks together. The setup accepts the CUE or a raw MODE2/2352 Track 1 BIN. The launcher still needs the CUE and the game files. PAL, CHD, ISO and modified executable images are outside this installer’s supported inputs. Other packages retain the existing interpreter.

1. Close Reborn and open a trusted copy of `RebornSetup.exe` on Windows with .NET Framework 4.8. Choose a new writable directory or select the directory containing the previous `AlienResurrectionReborn.exe`. The default is under Local AppData. No administrator account is required.
2. Select your CUE. You can leave this field empty on subsequent updates when the recorded path still works. The installer includes the HD interface, weapon and item wheels, tracker, splash, widescreen loading art, three fonts and six languages. Choose Reborn in the launcher to use them. Upgrading an older setup adds missing files and backs up replaced files. Vanilla and existing profile choices are preserved. Movie smoothing uses your disc and a verified FFmpeg download (about 120 MB). Allow 3 GB free with this option. For CLI use `--smooth-movies` with `--download` or `--ffmpeg-zip PATH`. See [Reborn media](REBORN_MEDIA.md).
3. For the first installation allow the download of [w64devkit 2.8.0 x64](https://github.com/skeeto/w64devkit/releases/tag/v2.8.0) from GitHub or place the original `w64devkit-x64-2.8.0.7z.exe` next to setup. The compiler download is about 60 MB. Its SHA-256 must match the pinned release. No disc or profile data is sent. Leave about 2 GB of free space for temporary compilation and allow several minutes for a first build.
4. Choose **Install or update**, then run `AlienResurrectionReborn.exe`. On first launch the installer’s disc path is a hint. An explicit argument or an existing profile takes priority. Normal gameplay needs no compiler, network connection or Python installation.
5. For future releases run the new setup, choose the same directory and keep the original disc available. This is a manual offline-capable update path. It does not check for releases in the background.

The installed executable, compiled archive, backups and local paths in `.reborn` are private. Do not upload the installation directory. The candidate setup payload excludes these files. Packaging is separate from rights review. Check permission for the project’s own patches, assets, names and third-party components before publication.

## Recovery

Every installation keeps its own records under `.reborn`. Keep that directory with the executable. The installer does not write to the game profile, change save slots or delete unknown files. Close the game throughout updates. It stages the build first, backs up changed files, records before and after hashes, replaces individual files and clears the pending marker last. On interruption run setup again in the same folder to recover before retrying. This is a recoverable sequence of file replacements, not a simultaneous directory swap.

**Restore previous version** reverts the most recent change, including the first update over a pre-setup Reborn. It checks all affected files first. A changed file or a damaged backup stops rollback. Preserve custom files externally before resolving a conflict. The previous installation's data is retained under `.reborn/history`. Repeated upgrades need disk space for the changed files. For an identical reinstall no new backup is needed. The installer does not prune history.

The existing profile stays in `%APPDATA%\AlienResurrectionReborn`. The existing first-run migration from AlienResurrectionLE still applies. The state header keeps the original compatibility string `0.1.0-dev`. Change `STATE_FORMAT` or `STATE_COMPAT` and supply a migration for incompatible serialization or safe-point changes. Never assume a future incompatible state can be rolled back with the application.

## Developer build

Use a clean Windows checkout, the pinned w64devkit on PATH, the SDL 3.4.18 MinGW x64 development directory, .NET Framework's csc and Python 3.10+ for packaging. No disc is needed to package the host. Set `$media` to the reviewed local directory with `localization` and `ui_design` (a complete Reborn installation works). The builder fetches the [CPython 3.14.11 embeddable x64 package](https://www.python.org/downloads/release/python-31411/) with its license and verifies SHA-256. For offline packaging add `--python-zip PATH`. Use a fresh output directory.

```powershell
python -B tools/installer/build_setup.py --out build-setup --sdk $sdk --media-source $media
python -B tools/validation/test_installer.py -v
```

The installer build uses the same sources, flags, Windows resources, static imports, native wrappers and stack size as the local private build. The host list comes exclusively from CMake's object target. No generated game code is compiled by the packaging job. The host contains the interpreter, native hooks and instruction-site compatibility metadata. Packaging runs an additional symbol check for translated tables. The builder reads exactly the presentation inputs listed by `tools/installer/media_pack.py` and checks `media.sha256.json`. To review an intentional change, run `python -B tools/installer/media_pack.py $media` and compare the candidate hashes before updating that file. Game translations are fingerprinted separately from host UI text. Each locale receives the current launcher and F2 strings. The setup verifies the packaged bytes before installing. Media changes do not invalidate the translated code cache.

On the player's machine the two verified executable extents go to the existing generator and GCC. The local archive key includes the verified program identities, generator inputs, overrides, shared headers, compiler digest and flags. Bump that recipe for a new ABI. Changes to ordinary host code need only a relink. A missing, changed or stale archive is rebuilt. The cache hash detects accidental corruption, not malicious tampering. Use only a trusted setup and trusted installation tree. The setup is unsigned until a release maintainer signs it. Check the setup hash separately before use.

For unattended installs use `--target DIR --disc CUE --compiler ARCHIVE --log NEWFILE`. Choose `--download` for online access instead of a local archive. The legacy `--media DIR` switch explicitly overrides named bundled data files. No such input is required. Add `--rebuild` to force fresh translation. Update with `--target DIR`, restore with `--target DIR --rollback`. Use a fresh log filename for each invocation. Wait for the process to finish and check its exit code. The GUI defaults to the system's English or Russian locale.

Compare a stripped private build from the same commit, SDK and compiler with an actual install. The PE header timestamp may differ. The compatibility check covers all PE sections and a basic archive inventory. Use only a scratch installation for fault tests.

```powershell
python -B tools/validation/check_setup_equivalence.py $reference $installed build-setup/payload.zip
python -B tools/validation/check_local_install.py $installed $states build-setup/load
python -B tools/validation/check_setup_media.py build-setup/payload.zip (Split-Path $installed) --state $gameplayState --out build-setup/media-test
```
