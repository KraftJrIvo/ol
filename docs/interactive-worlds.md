# OL 0.3 engine review

This review compares the interactive-worlds branch with 0.2.4 (fd5087e). The priority was keeping the original first-person sandbox responsive as players change lights, surfaces, objects and travel links.

## Frame cost

The Windows tour used an RTX 5090 and a hidden 1280×720 target. Both rendering modes ran 6,496 frames, crossed 22 thresholds, captured 82 views and passed 101 checks. The table shows 95th-percentile wall time in milliseconds for non-settling frames. Each timed frame waits for the GPU query. File export, overlays and display presentation are excluded. The rows overlap.

| Route | 0.2.4 Cascades | 0.3 Cascades | 0.3 Fast |
| --- | ---: | ---: | ---: |
| All | 9.99 | 10.26 | 3.67 |
| Hub | 10.47 | 11.28 | 3.88 |
| Hills | 10.37 | 9.51 | 1.73 |
| Structure-X 003 | 3.98 | 4.22 | 0.56 |
| Carrying props | 8.83 | 8.78 | 2.59 |
| School Dream Hub | 15.23 | 16.19 | 2.83 |
| The Well | 12.02 | 12.37 | 5.62 |

The second test used the integrated AMD Radeon graphics on a Ryzen 9 9950X3D desktop under WSLg with Mesa D3D12. The laptop was unavailable. The adapter benchmark explicitly waits for the GPU on each frame, with 16 warmup frames, 20 stationary samples and 32 moving samples. These are short camera paths. Results include simulation and rendering to the target. They exclude vsync, presentation, editor UI and screenshot capture. A 120 FPS presentation budget is 8.33 ms and a 60 FPS budget is 16.67 ms.

| 1280×720 movement | 0.2.4 mean ms | 0.3 Cascades mean ms | 0.3 Fast mean ms | 0.3 Fast p95 ms |
| --- | ---: | ---: | ---: | ---: |
| Hub | 58.07 | 57.76 | 12.52 | 19.09 |
| Hills changing radius to 16 | 233.79 | 58.70 | 2.46 | 4.39 |
| Hills 16, preloaded | 66.90 | 66.40 | 2.38 | 4.14 |
| Hills 32, preloaded | — | — | 3.96 | 5.94 |
| Hills 64, preloaded | — | — | 9.41 | 10.90 |
| Structure-X 001 | 84.28 | 81.61 | 2.68 | 4.78 |
| Structure-X 003 | 11.46 | 12.43 | 2.65 | 4.63 |
| School Isle | 31.30 | 29.07 | 2.61 | 4.13 |

Fast accounts for most of the improvement. Toggling the original lighting off had left expensive work preparing portal data during terrain changes. The new renderer culls irrelevant apertures, separates the common raster path from the ray transport work, caches shadow maps and restricts mirror rendering. Hills switches to time-budgeted bulk loading for large radius changes. Walking retains bounded strip updates. A radius change can now finish during benchmark warmup. That row measures time to a responsive view after changing the setting, with different amounts of streaming left in each build.

The Hub remains the heaviest area on the integrated adapter. Its Fast p95 exceeded the 60 FPS budget, including at half resolution for some frames. The original cascade pipeline also retains long stalls. The largest moving frame on the preloaded 16-chunk Hills path was 525.67 ms with Cascades and 4.30 ms with Fast. Cascades and the path-traced reference remain available for quality comparisons.

## Visual and physics checks

- Compared eight matched Structure-X views with images from the Godot project. The mean absolute RGB channel difference on a 0–255 scale was 34.8 before, 7.9 with the revised Cascades and 7.7 with Fast. These comparisons cover selected poses and include different drivers between captures. They measure agreement with the reference, not accuracy of light transport. Additional closeups checked the cube faces, arrows, control hints, water and tunnel. Cascades can still show shadow bands at close range.
- Swept 32 headings at each of the 15 original spawns with sprint, jump and crouch inputs. The old controller failed the standing or crouching clearance check on 9,976 of 90,544 steps. The new controller had zero failures in 90,568 steps. Each path stops on leaving a platform. This isolates locomotion from scripts and portal transfers.
- Physics uses swept contacts, a static box BVH and resting support checks. The contact suite exercises large chunk coordinates, thin barriers, rotated boxes, props, links, doors and support removal. Player masses stay under controller authority. Box colliders can be edited and remain kinematic.
- Compared the 1,152 original meshes in the 15 layouts across Windows and Linux for stable handles, geometry and texture identifiers, names, positions and vertex and triangle counts. Area templates reuse the embedded room builders. See [Studio](studio.md) for the limits of the copies.
- The editor suite exercises a host and two simulated peers through the same request and replay code, including stale writes, locks, late joins, a dropped history packet, undo and redo. The rendered Studio test uses an isolated save folder, builds both ends of a doorway with pointer events, places a piece through it in first person, walks through, wraps a loop and reopens the session. Live Steam delivery between two accounts remains unverified.
- The Windows portal appearance test terminated twice during earlier full runs, coinciding with NVIDIA driver events. It passed independently. The test now presents its warmup frames at the game's 120 FPS limit. The complete Windows suite passed on rerun. The cause of the earlier terminations is unconfirmed.

## Reproduce

Run from a writable test directory. Each tour replaces its previous CSV and captures, so use a separate directory per mode. Use the standalone test binary from the corresponding build.

```text
ol_tests --world-tour
ol_tests --world-tour-fast
ol_tests --adapter fast full large
ol_tests --adapter fast half
ol_tests --adapter cascades
ol_tests --controller-sweep
ol_tests --editor
ol_tests --studio
```

The adapter test prints the OpenGL renderer. Confirm that it names the intended GPU. Frame data is under `test-output/world-tour` and `test-output/adapter-benchmark`. Studio captures are under `test-output/studio`.
