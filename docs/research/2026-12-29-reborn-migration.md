# Reborn repository migration · 2026-12-29

## Fork and branch policy

The public fork retains repository ID 1512329983 and parent DiegoDeDios/AlienReRecomp. Its GitHub name changed from `mbushuev/alien-resurrection-legacy-edition` to `mbushuev/alien-resurrection-reborn`. The project description and About credits identify @mbushuev as the author and maintainer of Reborn. Argonaut Games, Diego de Dios and the original contributors retain their respective credits.

Before the change, main pointed to `df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c`. That exact commit is also preserved on `upstream-baseline`. The previous default branch `vanilla-restoration` at `9bd78302d45b50edb87c374f29aecd7876e74f6b` became `reborn-dev`. Its local tip `c9262bbae2d7` contained 48 unpublished commits, all by mbushuev, and was 198 commits ahead of main. Both previous tips are ancestors, so main can advance by fast-forward with the full history. Use main for the default checkout and reborn-dev for development. Keep the 18 inherited topic branches and historical tags intact. Push builds on both active branches use the interpreter.

Keep the old profile ID for migration, the internal ARLE identifiers for compatibility and the old timing column name for archived captures. No game data, saves or installed profiles are needed for the rename.

## Checks before promotion

- A path and content review of the 48 pending commits covered 307 candidate entries. No flagged disc, executable, save, credential pattern or machine-specific reference was found in that range. This is a limited preflight check.
- The integration could read the repository but returned 403 when creating the baseline. The maintainer's GitHub CLI account succeeded. The first metadata update failed during shell parsing and was retried with literal quoting. Refreshing origin with fetch and prune replaced the obsolete remote-tracking ref after GitHub renamed the branch. Verify the remote with `git ls-remote --symref origin HEAD refs/heads/main refs/heads/reborn-dev refs/heads/upstream-baseline` and compare the baseline above. Verify the fork ID and default branch with GitHub's repository API.
- `python -B tools/validation/check_host_ui.py` initially caught unsorted entries in the compiled Russian fallback, including RT labels. Sorting exposed four missing backend options. Restored the values from the Russian JSON and allowed those technical labels to stay in English. The test now checks the Reborn credit in every language and runs in the Windows CI job. The final check passed with 434 sorted entries, 280 required menu keys and 434 entries each for en, ru, de, fr, it and es.
- `python -B tools/compare_timing.py --check` passed against archived data. `git diff --check` passed.
- Windows x64, CMake 4.3.2, Ninja, GCC 16.1.0, SDL 3.4.18. Configure a fresh directory with `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME_CODE=interpreted -DSDL3_DIR=<SDL prefix>/lib/cmake/SDL3`. Run `cmake --build build --target AlienResurrectionReborn -j8`, then `build/AlienResurrectionReborn.exe --version` with SDL on PATH. The working tree based on c9262bbae2d7 linked in 59 steps, printed "Alien Resurrection: Reborn v0.1.0-dev" and exited 0.
- This is a source and packaging check. It does not exercise gameplay or update installed builds. Check the first hosted jobs on both active branches after promotion. An earlier macOS job on the previous tip had timed out waiting for runner capacity.
