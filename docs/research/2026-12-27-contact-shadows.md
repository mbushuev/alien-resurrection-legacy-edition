# Contact shadows, room lights and distant ladder markings

Windows x64, Windows Vulkan driver 26.11.2, SDL 3.4.18, w64devkit, shader SDK 1.4.350.0. Started on 0a52823 with private 6630777 as the baseline. USA disc, Legacy 16:9 hardware 5x, 4x MSAA, MMPX4, mipmaps, AF 16, Lanczos, full PGXP depth, true color, modern controls, RU, modern lights. Local captures only. No Deck session. C/D/E free bytes at start 24789393408 / 206632910848 / 47842918400. All work files in build-penumbra. Copied the live 9322 F5 (SHA256 1E7AFC5DE2B94FCAF11F3DDDB1015ED3EEA4B565B97D7A01A7327C7EFA92AB1B) and read the earlier 19799 arrow fixture. No user state writes.

## Diagnosis

* Pixel analysis at 2133x1200. Inline image output was unavailable. The 9322 save has a live beam. The source cycles from 82.81% to full even at rest. The old 19799 ladder test misses the alternating loss of shadow on this save. Compare the signed difference with and without flashlight shadows, with full charge forced and no input, offsets +6 through +33.
* Traced DrawCmd and HwVertex arrays at each flush. On 9324 a texture read of page 44 CLUT 30012 interrupted the world at 1938 of 2181 vertices. On 9326 it was 1635 of 2193. A fill of [384,768) marked through 769 inclusive, spuriously invalidating the page beginning at 768 and forcing the early render. On the other buffer the world fit in one pass. Clip integer fills to their true rectangle, including wrapped pieces. No skipping genuine dependencies, no temporal frame blending.
* Isolating just that fix, OpenCV grayscale decode, threshold >8. Old shadow area 15924..134439 pixels, median adjacent delta count 109091, worst 118579. Fixed 134376..134439, median zero, worst 27. Trace confirmed one world batch on both buffers. Removed test-only binary dumps and call-site instrumentation from the source.
* First receiver-plane test was too sensitive to fixed-point gather footprint rounding. At +14 on the ladder there were 2200 changed pixels above 8 to the right of x=1560 and thousands of isolated islands. Gather at cell centres with explicit bilinear weights and allow for raster precision. Right-side count returned to zero on all six tested poses. Slope is derived from the unperturbed face normal, with no displacement of the surface.
* Ordinary stick motion from 19799 climbs or descends. Neither an interaction nor a short reversal produced a distant view. Experiments offsetting the camera matrix or its memory around 8001EEC0 had no effect on the recorded vertices. Instead a temporary projection probe added a positive Z in rtp after the last MAC3 operation, before projection, for shifted non-weapon vertices only after frame 19000. This exercises the real guest subdivision and draw paths but can bring unrelated hidden geometry into view. No camera edits in the shipping executable.
* The wall (page 24, CLUT 29788) and marking (25, 29276, E7C3C09C) project to the same plane. Distance changes the marking from 32 triangles to two while the wall may stay subdivided. A grid-only ordering rule misses this case. Give that specific marking a constant, small reciprocal-depth priority independent of subdivision. Bound the depth tilt on overlapping 8x32 rail faces at a fixed physical distance. Fit the vertical direction from equal-U edges. Quads can be interleaved in the OT, so grouping consecutive pairs for an initial red-band analysis was invalid.

## Implementation in 907f98c

* Preserve direction, cone and colour of the beam. Radius 2200 to 3300 world units, intensity 1.86 to 2.30, falloff denominator 1 + 1.55 r², held-weapon gain 0.32 to 0.26. The range is the attenuation cutoff. Fog, surface angle, intervening geometry and the original game's draw distance still limit visible range. The live lamp charge is compressed near the top to suppress ripple. Gameplay charge and switch-off still come from the guest.
* For reversed depth D, q = D + near/(far-near) is proportional to 1/Z. Each face has an affine depth gradient in the light's UV plane. Compare each gathered depth with the predicted receiver there. The PCF footprint widens from 0.38 to 2.23 texels with blocker separation. Removed the normal displacement and raster slope bias. The 2048² D32 map now has a matching 16 MiB reflectance buffer containing RGB565 and an octahedral normal. Four nearby samples estimate a single diffuse reflection from the beam using the relative positions, angles and surface colours. Reject long gaps, coplanar and back-facing samples. The original GGX lobe remains. A/B via --no-light-bounce. This is a local approximation without secondary visibility rays, refractive materials or full-scene reflections.
* Up to two nearby point sources get six 384² D32 faces each, one 1152x1536 atlas (6.75 MiB). Rank by colour, intensity and projected influence, with a 15% preference for an existing light. Conservative batch bounds reject irrelevant faces. The game still supplies BSP masks, colours and flash timing. Remove a bounded estimate of the blocked contribution already present in native diffuse (at most 45% per channel). Block corresponding specular highlights. Other point sources and extended tube lights retain the BSP lighting path. The maps see submitted opaque world geometry and nontransparent texels of cutouts. Missing, backface-culled, off-screen or later submitted geometry across a real VRAM dependency can still be absent. HUD, blended particles and the gun aren't occluders.
* The first five-sampler build failed on Direct3D 12 with 0xc0000005 on 9322 including with bounce off. 6630777 and the lighter ladder scene ran. Windows event log access was denied. A local debug run stopped at amdxc64 via D3D12Core and SDL D3D12_INTERNAL_WriteGPUDescriptors. SDL [release-3.4.18 source](https://github.com/libsdl-org/SDL/blob/release-3.4.18/src/gpu/d3d12/SDL_gpu_d3d12.c) checks the current index before a table write. More than one sampler can cross the 2048 limit. Count conservatively and start a new D3D12 command buffer past 2000 before binding another table. Load stored colour, MSAA, depth and finished shadow maps, without another wait. Then all four F5 samples and five 1.1 samples matched Vulkan within one gray level. No Metal device test.

## Verification

The 7.8 intermediate room-map build before bounce ran 59.827 FPS, p95 work 7024 µs, no intervals over 25 ms or audio drops. The isolated 1.1 map reduced 30882 / 59597 / 35270 / 17480 / 15255 pixels by >2 gray at 2499 / 2543 / 2599 / 2635 / 2901, peak reduction 11. Controls on 7.8 at 2861 / 2897 / 2932 / 2968 / 3097 differed by at most 2. This does not demonstrate visible occlusion in every room. At ladder +14/+34/+49/+100 the extra bounce alone lifted 8928/7516/11926/8421 pixels by >1, maximum 7. The F5 peak was 2. The static paired shadow test on the first bounce candidate gave median 0 and worst 46 pixel changes at fixed power.

## Packaged reruns

Local private Windows package 907f98c, executable SHA256 E60F8D7DF12C873B99E54EA311267E2615521D1C18FFAE86AAB761E074882F61. [Measurements](2026-12-27-contact-shadows.csv) compare unmodified 6630777 and 907f98c on the real stationary and turn tests. Offset is relative to each save. The z rows use the projection probe, with the old ordering on the first plane candidate and final ordering in a separate build of 907f98c. Lighting is off at that ladder.

| 9322 F5, 28 frames | Area above 8 | Median changed by >8 | Maximum changed by >8 |
|---|---:|---:|---:|
| 6630777 forced | 15924–134439 | 109091 | 118579 |
| 907f98c forced | 141057–141228 | 0 | 46 |
| 6630777 live | 15546–134393 | 108695 | 118049 |
| 907f98c live | 140733–141228 | 0 | 46 |

Each frame's signal is grayscale without lamp shadows minus grayscale with them. Count changes in that signal between adjacent captures. This measures a particular dropout, not all shimmer. The new lamp map also drives local bounce. The later moving 19799 sample has 26356–58424 affected pixels. No changes above threshold after settling at +100 and +126. Toggling the live 9322 lamp at 9342 and 9502 (four frames each) gave gray means 65.64 / 64.96 / 59.60 / 43.65 / 23.64 / 24.43 / 34.47 / 56.38 / 64.78 / 65.87 at +14 / 40 / 72 / 110 / 160 / 184 / 192 / 210 / 230 / 252. Switch envelope retained.

| Added projected Z | Yellow pixels before | After | Worst step before / after |
|---|---:|---:|---:|
| 1220 | 2480–16250 | 15591–16251 | 13571 / 204 |
| 2688 | 898–5757 | 5607–5839 | 4841 / 146 |
| 5830 | 161–2011 | 1248–2015 | 1500 / 499 |

The furthest sample remains variable. Rectifying the arrow by its submitted UV corners to 400×400 and measuring [164,260) x [127,201) at 5830 yielded 0–4822 yellow samples before and 4243–4831 after. Values in the whole screen box include other markings and occluders. The near arrow test returned 53141–54646, gun crop median 12.5 / peak 118, 33 identical mesh records. A wider sweep gave 0 / 5 in the more specific gun regions. Red mean peak steps 0.05 / 0.03 front, 0.20 / 0.69 narrow. The projection stress test did not establish the same improvement for every rail. In an exploratory central-pair trace, front red mean peak steps at 2688 remained around 3.5 / 8.4 and at 5830 around 24 / 4.3. Overlap, subpixel faces and unrelated geometry brought into view by the artificial projection can affect those samples. Follow up with a genuine distant standing save, including pitch and oblique motion. Material priority is specific to the measured page, CLUT and UV rectangle.

| Windowed, full beam | FPS | p95 work µs | Max work µs | Max interval µs | Intervals over 25 ms | Dropped samples |
|---|---:|---:|---:|---:|---:|---:|
| 7.8 6630777 | 59.826 | 7201 | 10478 | 18232 | 0 | 0 |
| 7.8 907f98c | 59.827 | 6839 | 11026 | 17954 | 0 | 0 |
| 7.9 6630777 | 59.828 | 6384 | 11812 | 17992 | 0 | 0 |
| 7.9 907f98c | 59.827 | 6159 | 11424 | 17917 | 0 | 0 |

940 ticks, 939 flips per segment, paced silent output. Baseline from [prior logs](2026-12-27-relight.csv). Neither new run exceeded the work budget. Treat small differences as run variability. This does not certify every level. The packaged Vulkan/D3D12 rerun matched to one gray level at 9322 +14/34/49/100, with two mouse turns as in the 19799 test shifted by the difference in save frames. The packaged 1.1 control reproduced all five room results.

## Reproduce

Use the usual personal Windows build from tools/build_windows.ps1 with the local USA sources, SDL and Legacy assets. Regenerate shader blobs with python -B tools/compile_shaders.py. Supply absolute paths to separate, fresh outputs and copies of each state.

```
python -B tools/validation/check_contact_shadows.py EXE CUE TEXTURES OUT_1 COPY_9322
python -B tools/validation/check_contact_shadows.py EXE CUE TEXTURES OUT_2 COPY_19799
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES OUT_3 sweep --modern --full-depth --state COPY_19799
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES OUT_4 arrow --modern --full-depth --state COPY_19799
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES OUT_5 7.8 --window --modern --torch --full-depth
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES OUT_6 7.9 --window --modern --torch --full-depth
```

Append --baseline for older executables on the two contact checks. Repeat check_room_lighting.capture with CONTROLS["main"] set first to [] then ["--no-room-shadows"] in separate roots. Compare unmodified grayscale captures. To reproduce the projection probe apply tools/validation/ladder_distance.patch to a disposable source copy and build it separately. Run the second contact command with the probe executable and --distance-probe. Verified on a patched copy of gte.c using a dedicated Ninja target. Do not distribute that test projection.

The local Lighting-comparison.html stores five pairs of untouched PNGs using deflate. Two adjacent F5 frames were byte-matched to the 6630777 executable. Verified all ten PNG byte round trips, JS syntax, tabs, buttons and slider endpoints via Node, SHA256 11283f4887121497352313cf7f84183d9ba5df40e11d64a8c0296921044b3496. Manual frame selection only. Requires a browser with DecompressionStream. Private captures, state and game files stay outside Git.

## Cleanup

Verified the 17-entry local Lighting-validation.zip containing helper scripts, diagnostic snippets and small numeric tables. No captures or guest code in that archive. Removed only the resolved non-linked build-penumbra tree, first 515 completed artifacts and then 1316 remaining temporary files. The private release and comparison are outside the tree. Verified the scratch directory is absent, no test process or held inputs remain and live F5 SHA256 is unchanged. No active configuration edits. Free bytes C/D/E after cleanup 24731394048 / 206632910848 / 40537767936. Pre-existing unrelated working files left alone.
