# OL playthrough and performance review

December 2026 · Windows x64 Release · RTX 5090 · NVIDIA 610.88 · OpenGL 4.3

The [follow-up measurements](audit-followup.md) compare this run with the
next revision using the same poses, inputs and capture frames. The figures
below are the original audit baseline.

All 15 dimensions loaded and were exercised with the renderer running. The most expensive
ordinary actions were turning around near a portal, carrying a lit object in view of
another room and first seeing large areas of unlit geometry. Average frame time alone
hid the interruptions. A 120 Hz display gives each frame 8.33 ms, and 60 Hz gives it
16.67 ms.

## Reproduce the playthrough

Run these from a writable directory with a Release build. Give each rendered run
its own working directory if you want to keep the screenshots and timings.

```powershell
build\ol_tests.exe --world-tour
build\ol_tests.exe --interaction-audit
build\ol_tests.exe --hills-distance-benchmark
ctest --test-dir build -C Release --output-on-failure
```

The rendered tour uses the real simulation, collision, paint, portal and lighting
paths. It positions the player at the start of each independent route, allows 15 ticks
to settle, then supplies movement and interaction inputs. It explicitly opens the
001 tunnel for its traversal. A separate input audit exercises the switch itself.
This gives repeatable comparisons even when a later room requires a puzzle to enter.
It does not establish that an unaided player can discover the route.

| Test | Observed coverage |
| --- | --- |
| Rendered walk | 101 checks, 6,496 frames, 82 PNG captures. All nine Hub gates both ways, both 001 cuts, Dream Hub landing and garden hatch for 22 crossings. |
| Original maps | Spawn, walk, turn and paint in Playground, Cave and Hills. Separate distance tests check marks across near and far geometry. |
| Structure-X | Spawn, turn, paint, erase and grounded respawn in all six rooms. Crouch through 001 and sprint, jump and tuck up four platforms in 003. |
| School | Walk the Flat 207 aisle, turn on the Dream Hub landing, pass through the garden hatch, circle the well, inspect the ink arch and enter the fenced meadow. Paint tests include the mattress, mushroom, cactus and slime. The linked-world suite checks all ten School link directions. |
| Continuous input | 150 frames drawing through the Hub entrance, 167 new pixels in the corridor and zero in the Hub. Pick up, turn with and release two balls and the cube under lighting. Use `--interaction-timing` to repeat just these actions. |
| Headless interaction audit | 361 checks over 3,034 ticks, 160 presses across all 18 authored controls, six dialled PortCube transfers and six movable props including storage and retrieval. Exercises 12 panel toggles, 43 pieces on eight boards, 48 legal opening moves, undo and redo. |

All 21 CTests passed in Windows Release and in the Linux x86-64 build under WSLg
using the NVIDIA D3D12 backend. The standalone and Steam targets compiled on both
platforms. All tour timings in this report are from Windows.

The audits use staged poses and fresh state for independent interactions. They do
not solve every board, exhaust every inventory permutation, test every camera angle,
or validate a live multiplayer session. The visual captures come from the rendered
world before the HUD. Headless interaction timings exclude rendering.

## Reading the measurements

`test-output/world-tour/frames.csv` records a zero-based frame index. A log or
screenshot at `frame=100` describes the result of row index 99. The tour uses a hidden
1280 × 720 window, lighting enabled, 1/60 s simulation steps and a blocking GL timer
query. Wall time runs from simulation through GPU completion. It excludes presentation,
image readback and PNG encoding. This is a repeatable latency test. Live FPS also
depends on pipelining, monitor, resolution, render scale and input.

Wall, submission and GPU times overlap. Portal preparation, lighting, scene setup,
allocation and texel counters describe parts of the work. In particular the last
scene's counters do not include every child view. Compare `play`, `cross` and
`settle` separately. Across 6,031 play and crossing frames the median was 5.18 ms
and nearest-rank p95 was 13.15 ms. Of those frames, 1,172 exceeded 8.33 ms and 123
exceeded 16.67 ms. The route deliberately spends time on slow cases, so these
fractions depend on the chosen itinerary.

### Crossings and turns

| Event | CSV frame | Earlier ms | Final ms |
| --- | ---: | ---: | ---: |
| Cave back to Hub | 961 | 208.61 | 8.72 |
| Hub to Dream Hub | 1344 | 112.95 | 10.74 |
| Hub to White Room | 1815 | 74.47 | 10.47 |
| Playground downward turn | 2311 | 82.13 | 6.99 |
| Recursive portals turn | 3614 | 75.67 | 3.81 |
| Dream Hub sidestep | 5000 | 135.18 | 19.90 |
| Chamber cube turn | 6372 | 70.75 | 5.14 |

Across the same 22 crossings, median / p95 / maximum changed from
6.52 / 74.47 / 112.95 ms to 6.91 / 15.24 / 25.99 ms. The median increased slightly.
The early Cave measurement came from a separate diagnostic run during development.
The other comparisons use matching zero-based frames in two complete playthroughs.

In a separate instrumented replay, switching to a 32 × 32 preview spent 91 ms
deleting the previous room's lightmaps. Batching deletes still took 86 ms.
The renderer now releases six old lightmaps per player frame, with immediate
cleanup at the 4,096-target or combined 256 MiB inactive-room limit and on shutdown.
The tour checks the budget each frame. Remote emitter movement refreshes
indirect light in valid portions of cropped surfaces too.

### Continuous actions with lighting

| Route | Earlier median / p95 / peak | Full tour median / p95 / peak |
| --- | ---: | ---: |
| Paint through the corridor door | 8.86 / 11.39 / 13.18 | 5.46 / 8.16 / 8.90 |
| Carry the corridor ball | 9.57 / 31.86 / 42.40 | 4.75 / 7.94 / 9.59 |
| Carry the chamber ball | 4.77 / 5.44 / 21.60 | 5.80 / 7.30 / 8.03 |
| Carry the chamber cube | Pickup failed | 5.05 / 9.63 / 11.92 |
| Turn in 900 | 13.02 / 25.42 / 71.19 | 9.46 / 15.95 / 28.04 |

The earlier interaction measurements came from the isolated action route during
development. The later walk had already opened the tunnel and visited the other
worlds. Cache and portal state therefore differ. The prop approach was adjusted
by 5 cm and aimed at the object centre during diagnosis. The chamber ball's median got
slower even as its worst frame improved. The room 900 comparison uses two tour runs.

The chamber cube crossed a chunk boundary, changed the mesh registry and invalidated
516 diffuse surfaces in one frame. Moving geometry still updates the portal ray
scene. Mutable rooms now key diffuse lighting on the stationary meshes and materials.
The tour checks that the chamber lighting identity survives the turn. With matching
poses, peak cube carry time went from 68.95 to 11.92 ms in the full tour and from
59.70 to 12.55 ms in the isolated replay.

Paint changes now update the affected surface or billboard separately from static
geometry and irradiance. Moving props use a dynamic triangle hierarchy for visibility
and shadows. In room 900 the animated 5,120-triangle object previously invalidated
the static scene on all 180 sampled ticks. After the change it invalidated it on
zero. Moving props receive raster lighting. Their own shading can differ from a
stationary lightmapped surface, and indirect response to moving lights can lag while
the renderer refreshes it in strips.

### Hills at the horizon

The separate 1720 × 720 benchmark holds and pans for 200 frames each and walks for
300 per radius. These results describe that view. A turn toward the Hub return gate
adds the cost of rendering another world.

| Radius | Held mean before → after | Walk p95 before → after | Walk peak before → after | Walk frames above 8.33 ms before → after |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 0.63 → 0.56 | 6.08 → 5.62 | 23.55 → 8.04 | 2 → 0 |
| 32 | 1.03 → 0.87 | 6.29 → 5.86 | 23.24 → 8.53 | 2 → 2 |
| 64 | 3.14 → 2.35 | 8.95 → 8.79 | 26.77 → 12.95 | 28 → 19 |

Chunk bounds now reject off-camera work earlier and diagonal movement prepares
upcoming lighting regions. Held-view visible mesh counts stayed at 1,650, 6,328
and 24,951. The original 70 FPS observation has no exact camera pose or render
scale, so the benchmark cannot certify that specific view. Radius 64 still misses
120 Hz on some frames.

## Priorities identified on the first run

1. **Hills return turn.** Frames 698–704 stay above 30 ms. Frame 699 takes 43.72 ms,
   including 41.68 ms on the GPU, with no new root lightmap allocations. Time the
   Hub preview and the terrain lighting passes independently for that pose. This
   is the longest remaining sustained slowdown in the tour.
2. **003 steps.** Frame 4378 takes 41.88 ms with 74 new surface allocations and
   301,518 submitted texels. Stage the next landing's surfaces during the approach.
   Compare the waterline and pillar shadows before and after the jump.
3. **Dream landing and 900.** The same-room landing at frame 4946 still takes
   25.99 ms. Check whether the two hatches need all the nested views. In 900,
   time the many tiny surfaces and improve symbol contrast at the entry pose.
4. **Driver stability.** Early stress runs on NVIDIA 610.88 intermittently
   terminated inside the OpenGL driver. Synchronous GL diagnostics with a callback
   are enabled for that exact version. Repeated complete tours have since passed.
   A longer soak and a second driver version are still needed.

## Review against the world and engine goals

| Area | What works and what still needs attention |
| --- | --- |
| Hub and sessions | Nine destinations, signs aligned to their approaches, direct sessions without Hub returns, pose restore and explicit deletion when the session list fills. Pause reuses the world frame. Tests cover menu input and linked sessions. Live Steam peers and disconnect recovery need separate testing. |
| Lighting and distance | Dedicated playground and cave tests compare selected samples with a CPU path tracer and check route and seam invariance. They cannot rule out every lamp seam or certify path-traced fidelity. Secondary hits still miss ink and sprites still look flat in dark surroundings. |
| Hills and materials | World-aligned surfaces, subdued house materials, exterior contour groups and distance-stable paint have coverage. Radius 64 is available. Track the cost of return views separately from chunk crossings. |
| Spherical portals | The Structure-X distance curve opens from a dark seed at five local radii to full size at 2.5. Light transmission follows its own curve. The outline and picking share the noisy aperture, and the cube keeps the opening active during transfer. OL uses continuous local noise to approximate Godot's displaced sphere. Permanent Hub gates stay open. |
| Doorways | Native views use the destination's materials and lighting. The renderer budgets simultaneous views and keeps some small images while still. Secondary views and deeply nested portals can fall back to tracing, so visual parity from every angle remains open. Tests include linked input, object travel, aperture clipping and first-frame appearance. |
| Structure-X | Correcting the opaque cube texture fixed a centre pick that succeeded headlessly but failed in a rendered scene. The PortCube and in-world symbol boards respond to input. Check 001's saturated purple/red surfaces, 003's sparse checker pillars and 900's distant symbol contrast in the captures. |
| School | Furniture scale, walkways, door cutouts, planters, return placement and fill lighting changed. Small plants and props retain the source sprite silhouettes. The Dream landing still reads as a floating doorway and the Isle approach presents a blank brown wall. Existing paint on resized furniture can retain its old location. Dialogue, inventory, battles and platforming maps remain outside the import. |
| Reusable engine features | Portal transforms, ray interaction, moving occluders, sprite paint, animation and scene data are shared. Structure-X still has a host adapter for room and inventory mapping, animation bindings and game-specific actions. Removing that coupling requires further work. |

See [remaining engine work](incomplete.md) for import, physics, rendering and networking limits.
