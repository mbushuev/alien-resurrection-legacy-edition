# Sheath weapon atlas verification, 2026-12-30

## Diagnosis and change

Windows Sheath at `22f6aa1` and the shared media directory had the same obsolete `ui_design/chrome/weapons_2k_atlas.png`. The older Sheath experiment copied the UI tree from Lumen10 in `../Reborn-deck-sheath-20261230/Build.ps1` lines 10–11. That copy bypasses shared media. The older archive, its experiment script and the executable were left intact.

The reviewed atlas was available in `../AlienResurrectionReborn-0.1.0-dev-1e3349c-windows-x64-private`. Its hash matched the existing `tools/installer/media.sha256.json` entry. Replaced the file byte for byte in the shared parent directory and `../Reborn-Sheath-20261230` only. Both files are external to this Git tree. The format remains a 2048 × 512 RGBA mask, four columns by two rows of 512 × 256. All eight cells have opaque content. In-game tint still comes from the HUD renderer.

| File | Bytes | SHA-256 |
| --- | ---: | --- |
| Previous, both destinations | 1020382 | `9fdaa8d8656a8f8c00887aa1370f717036dcd42fa3296ffb4fb98d26e8e46b27` |
| Reviewed, both destinations | 282329 | `7644bbd47f039a2a441166bbe20e60def39115bbef7fdc013d4dc471f23697c8` |
| Unchanged Sheath executable | | `ebade61a73cf8f5f245afe105ddad64f9944e0a5e200d3fd755ba0900743f28e` |

## Reproduction and results

Run from the repository. Use `-LegacyAssets ..` for `tools/build_windows.ps1` and `--media-source ..` for `tools/installer/build_setup.py`. A custom `-WeaponArt` or `--weapon-atlas` explicitly replaces the input. Future experiments should stage the reviewed assets from the shared root instead of copying the UI from a prior build.

* Before replacement, the atlas was the sole mismatch in the 25 shared assets. After replacement, `python -B tools/install_legacy_assets.py .. ../Reborn-atlas-tmp-20261230/pack` staged the reviewed file unchanged. The installer's `media_pack.reviewed_media` accepted 25/25 files. No installer rebuild, Deck deployment or HDR/performance run was part of this check.
* Evidence in `../Reborn-atlas-check-20261230/` includes `check.py`, `atlas.py`, `verify.py`, native wheel readbacks `before.png` and `after.png`, `shots.zip` with the two HUD readbacks and log excerpts, and `weapons_2k_atlas.previous.png`. Run `python -B ../Reborn-atlas-check-20261230/verify.py` to recheck the files and compare both pairs with OpenCV and NumPy.
* For the live comparison, ran `check.py before`, `atlas.py install`, then `check.py after` in that order. The Windows build ran headless Vulkan SDR, 5×, MSAA 4×, MMPX4, AF16, path tracing and traced shadows, Russian modern controls, dummy audio, local USA disc and isolated disposable save directories. The inventory mask at frame 2180 exposed all eight icons for display only. Neither run equipped unavailable models or wrote to the player's profile. Both reached the limit of 2244 frames. No external input injection was used.
* At 1600 × 1200 the HUD at frame 2200 differed in 2763 pixels in one icon and the wheel at 2240 in 11350 pixels across eight icons. Region counts use an absolute channel delta above 3 followed by 11 × 11 dilation. The total pixel counts include every nonzero delta. Visual checks of both pairs found no other changes. Equipped model coverage is outside this two-frame check.
* To restore both destinations together if needed, run `python -B ../Reborn-atlas-check-20261230/atlas.py rollback`. It verifies both installed hashes and the backup before replacing files. `install` applies the reviewed copy again. Restoration would reintroduce the package hash mismatch.

## Storage and cleanup

Initial PC free bytes on C, D and E were 21582106624, 134298034176 and 66884890624 respectively. The only disposable tree was `../Reborn-atlas-tmp-20261230` containing two test runs and staged media, 31 files totalling 52068007 bytes. The evidence and backup were independently reopened and verified outside that directory. No remote device was used.

Both processes exited. Removed the verified scratch tree and confirmed no replacement temporaries remained. The evidence check passed again after cleanup. Final free bytes on C, D and E were 21580394496, 134298034176 and 66840514560 respectively.
