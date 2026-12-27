# Stage 3 checkpoint · 27 December 2026

Paused for controls, interface and lighting work. The last tested private
executable is **8fbda4b**, with comparison tools at **b04f22e**. Keep
this baseline for A/B tests. Stage 3 has open issues.

## Assumptions

* Reference disc SLUS-00633, DuckStation 0.1.13381, stock CPU and
  scph5501. Compare game ticks, not PC frame indices. One tick is about
  16.7 ms. The nominal NTSC target is 59.828 Hz.
* The original varies between two, three and occasionally more ticks
  per update. Pursuit, acid, footsteps and contact polling use estimated
  cadences. They are local corrections, not cycle-accurate AI. The
  shared random stream also advances on effects and footsteps. Never
  force an attack or reset the cursor to match one recording.
* Reproduce from New Game **and** from a lead-in. Saves preserve timing
  state, but an older lead-in can already contain a different AI state.
  Keep optional balance off for reference comparisons. USA only.
* Check full PGXP depth **together with** world depth. The old
  world-only fixture missed disappearing decals. Coverage masks measure
  stability in the sampled areas, not visibility of every triangle.

## What to revisit first

| Scene | Last observation | Next check |
| --- | --- | --- |
| 7.9 placed facehugger, slot 8 | Yaw 160 vs 4048 at 999. Rises at 1022 vs 1085, 63 ticks early. Halving scan frequency reached 1082 from a save but 1310 from boot and broke both warriors. | Trace the target at 0x6ceb4 and obstacles around 986..999 on both engines before changing steering. |
| 7.9 second warrior | Opening 15 is two ticks early. Z is still 28 units short at 1085. Repeats 14 instead of 10 then 14. The last of four 983 losses is seven ticks late. | Inspect the cursor before 0x6e8a4, pose 352 restarts, acid contacts and overlap with slot 8. Keep slot 7 at 14/14/10. |
| 8.4 survivor | All seven launches within one tick, eight contacts within three. Second apex 292.52 vs 278.65. Mean XZ error grew from 8.9 to 10.6 units. | Recheck lateral grabs, ceiling collision and taper. Separate this egg spawn from 7.9. |
| 7.8 soldiers | Slot 29 pose 6 four ticks early both times. First heat loss three ticks early. Slot 28 can branch differently. | Trace both soldiers through the second exchange. |
| Performance and A/V | Three 940-frame 7.8 windows at 59.825..59.829 FPS, no dropped samples. Earlier 62.852 ms stall did not recur even on the control. | Longer cold and warm runs with windowed Vulkan, repeated room transitions and audio queue logging. No screenshot readbacks inside measured windows. |
| Geometry | Blood, arrow and upper ladder strips improved. A bright feature still crosses the lower right return. | Check close walls, weapon turns and crawling, transparent intersections, grazing angles and distant motion with each depth mode. |
| Lifts and softlocks | 43 linked rides and 7 unlinked controls passed. Switch placement was injected and 11 entries needed additional HP. | Check normal story progression, inventory, combat interruptions, save/load and interrupted disc reads. No complete campaign or PAL certification. |

## Reproduction and evidence

Use the [final Stage 3 report](research/2026-12-27-depth.md) for
commands and CSVs, [movement and performance](research/2026-12-27-movement.md)
for rejected approaches and the slow run, and [lift fixtures](research/2026-12-26-stagecheck.md)
for the restoration matrix. Run check_motion.py, check_combat_resume.py
--through-attacks, compare_contact.py --face and check_frame_time.py
--full-depth before and after each change. Keep the four new presentation
and control modules disabled for Stage 3 comparisons. Save all test data
outside the active user slot.
