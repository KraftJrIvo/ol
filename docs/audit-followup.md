# World tour follow-up

13 December 2026 · Windows Release · RTX 5090 · NVIDIA 610.88 · OpenGL 4.3

The slowest gameplay frame moved from the Hills return gate to the approach
to Flat 207. The entire 003 route stayed inside the 120 Hz frame budget. Hills
still missed that budget on 15 of 351 frames, including turns near the return
gate. None of those frames exceeded the 60 Hz budget.

## Matched replay

The [original audit](audit.md) describes the test commands, independent route
starts and controls. Both completed tours used a lit 1280 × 720 render target.
All 6,496 CSV rows matched on index, route, room, phase, position and view angles
at the logged precision. All 82 capture names and indices matched. Both tours
passed 101 checks with 22 crossings in 15 dimensions. The separate input audit
passed 361 checks over 3,034 ticks, including all 18 controls, on Windows and
Linux. Both platforms passed all 21 CTests. Linux graphics tests ran under
WSLg. The standalone and Steam targets built on both platforms. Live Steam
network sessions were outside this run.

Wall times include simulation, rendering and GPU completion. They exclude
presentation, image readback and encoding. The test advances the simulation
by 1/60 s per input tick. Timing results describe the sampled workloads and
cannot predict live FPS at another resolution or reproduce an unspecified pose.

| Workload | Frames | 95th percentile, ms | Worst frame, ms |
| --- | ---: | ---: | ---: |
| All play and crossings | 6,031 | 13.15 → 9.31 | 43.72 → 18.27 |
| Hills, all visits | 351 | 22.81 → 7.84 | 43.72 → 14.40 |
| 003, all visits | 652 | 8.25 → 3.68 | 41.88 → 4.56 |
| Hills gate route on both sides | 226 | 21.29 → 9.85 | 43.72 → 11.83 |
| Hills walk, turn and paint | 250 | 16.11 → 7.29 | 23.83 → 14.40 |
| 003 climb | 548 | 8.06 → 2.86 | 41.88 → 4.46 |
| 001 tunnel | 383 | 15.85 → 9.06 | 21.75 → 14.54 |
| 900 turn | 133 | 15.95 → 2.14 | 28.04 → 3.19 |
| Dream Hub walk | 228 | 15.10 → 14.75 | 26.16 → 17.43 |
| All crossings | 22 | 15.24 → 13.67 | 25.99 → 16.78 |
| Draw through the doorway | 150 | 8.16 → 7.29 | 8.90 → 8.21 |
| Carry the corridor ball | 151 | 7.94 → 7.06 | 9.59 → 9.12 |
| Carry the chamber ball | 151 | 7.30 → 5.96 | 8.03 → 6.93 |
| Carry the chamber cube | 151 | 9.63 → 8.22 | 11.92 → 9.35 |
| Staging and warm-up, reported separately | 465 | 12.30 → 9.89 | 81.37 → 51.48 |

Percentiles use nearest rank. The visit rows include arrivals. Individual routes
exclude crossings, so rows overlap. The play and crossing median changed from
5.175 to 4.185 ms. Frames over 1000/120 ms fell from 1,170 to 479. The original
report used 8.33 ms literally, which counts two more baseline frames. Frames
over 1000/60 ms fell from 123 to 7. The median for the corridor ball rose from
4.75 to 5.44 ms and the chamber cube rose from 5.05 to 5.58 ms even as their
worst frames improved. The doorway stroke placed the same 167 pixels in the
destination and left the Hub clean.

## What changed

- **Hills.** Streaming terrain outside the gate's ray scene was invalidating the
  Hub's lighting. The engine now tracks revisions within the exit's radius.
  Changes to distant terrain within that radius still update ray geometry and
  refresh indirect light in strips. Near edits invalidate the field immediately.
  Frames 698–704 went from 31.04–43.72 ms to 4.47–7.07 ms. Frame 2908 on the
  later walk fell from 23.32 to 5.96 ms. Across six matching Hills and gate
  captures the largest mean absolute RGB channel change was 0.04 on a 0–255 scale.
- **003.** Crossing x = 16 m and y = 0 m used to bring distant column faces into
  the lighting scene. Compact entrances now share a central probe grid with a
  half-chunk margin. Farther rooms can still move the grid. Frames 4378 and
  4716 went from 74 and 29 surface allocations to zero, taking 1.35 and 1.18 ms.
  The columns now have cooler ceramic checks and narrow brass bands. Fog and
  platform fill changed while geometry and the jump route stayed intact.
- **001 and 900.** The chamber uses softer red and violet materials. Opening
  a portal refreshes the most visible surfaces first. Matching cached faces
  can keep their previous lighting briefly while that work completes. The staged
  tunnel opening at frame 3804 fell from 71.90 to 14.71 ms. The small puzzle
  pieces in 900 use brighter unlit artwork like the board frames. They retain
  their color under different lighting and lose individual diffuse shading.
- **School.** Portal views into different parts of one room keep separate probe
  grids. The camera behind a portal no longer predicts an unrelated future
  chunk. Small previews prioritize visible surfaces. The two Dream hatches
  share an arch and the landing has a window wall. Isle houses have outward
  facing roofs, sills, windows, canopies and closed shutters on solid fronts.
  Frame 4940 on the Dream approach fell from 26.16 to 11.10 ms. The crossing
  itself at 4946 still took 16.78 ms.

## Distance run

The separate 1720 × 720 test held and panned for 200 frames each and walked
for 300 frames per radius. Visible mesh counts matched at every sample mode.
The terrain streaming fix mainly addresses the return view. Differences in
the horizon test can include run-to-run variation.

| Radius | Held mean, ms | Walk p95, ms | Walk peak, ms | Walk frames over 8.33 ms |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 0.56 → 0.53 | 5.62 → 5.29 | 8.04 → 8.61 | 0 → 1 |
| 32 | 0.87 → 0.84 | 5.86 → 5.64 | 8.53 → 8.54 | 2 → 1 |
| 64 | 2.35 → 2.25 | 8.79 → 7.53 | 12.95 → 11.76 | 19 → 4 |

## Remaining work

- The seven slowest gameplay frames were all near School portals. Four were
  on the Flat 207 return at indices 1182–1185. Three were in Dream Hub at
  4946, 4956 and 4961. Each had multiple live views. The first cold Hub frame
  also took 51.48 ms. New lightmaps can briefly show the base material.
- One intermediate replay stopped after the Isle route. Windows recorded
  an NVIDIA GPU error and LiveKernelEvent 141 at that time. Two subsequent
  full replays completed, including the final run reported here. The root
  cause is unresolved. The partial run contributes no timings to these tables.
- The tour stages repeatable interactions. It does not test an uninterrupted
  puzzle solution or a live multiplayer session. Visual comparisons cover the recorded
  camera positions. A longer stability run and another driver remain useful.
