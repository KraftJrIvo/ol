# OL

OL is a C++20 first-person engine built on raylib. It hosts connected 3D worlds with chunk-relative coordinates, fixed-step physics, portals and looping areas. Studio lets players build together while the game runs.

## Play

Download the Windows x64 standalone ZIP from [Releases](https://github.com/kraftjrivo/ol/releases), extract it to a writable folder and run `ol.exe`. The Steam build in the same release supports lobbies through a running Steam client. It uses the development app ID 480.

On a Linux x86_64 desktop with glibc 2.35 or newer and an OpenGL 4.3 driver, download the standalone `linux-x86_64.tar.gz` archive from the same release. Extract it to a writable folder, open a terminal in the extracted directory and run `./ol`. For Steam lobbies, use the `linux-x86_64-steam.tar.gz` archive and start the Steam client before launching OL. To verify either download, compare its `sha256sum` with the entry in `SHA256SUMS-linux-x86_64.txt`.

Enter a session name and click **Host session** to explore locally. A fresh profile starts with **hub** selected. Choose **Structure-X** in the world dropdown to begin directly in the starting corridor. A direct Structure-X or School session loads its own rooms and connections. Hub return gates appear only when the session begins in the Hub. Returning to a named session restores its saved position. The executable includes the maps, sounds and textures.

| Hub district | Destinations |
| --- | --- |
| Bronze arcade | Structure-X. Use the three-digit PortCube to reach all six levels. |
| Moss terraces | Playground, Hills and Cave. Walk into the sphere for Hills. |
| School street | Flat 207, Dream Hub, The Well, White Room and Isle. The Well has a spherical gate. |

In Hub sessions, the return gateways lead back to the concourse. Several entrances sit flush with the original walls. The School areas use the original room layouts and artwork, native 3D meshes, collisions and room connections. Flat 207 uses the expanded apartment. Flowers and mushrooms use the original transparent sprites and turn toward the viewer. House fronts and fences retain their fixed orientation. The two platforming campaigns, the duplicate apartment and the original RPG systems are outside this world port.

### Structure-X controls

| Action | Control |
| --- | --- |
| Activate a button or adjust a digit | Aim at it and press E or left-click |
| Grab, change distance, throw | Hold right mouse, scroll, then left-click to throw |
| Store or retrieve an object | E to store. Tab or I opens inventory. Double-click or press Enter to retrieve. |
| Use a symbol board | Aim and click to apply the selected rule. Scroll to choose a matching rule. |
| Board history and rule panels | Shift + wheel steps through history. Aim at the plus or minus control on the board to expand or collapse its rules. |
| Use a portal | Walk into its opening. Hold Ctrl through the low tunnel in 001. |

The cursor changes when a control or loose object is in reach, including through a portal. Left mouse draws on ordinary surfaces and right mouse erases. The pause menu includes a head-bob toggle.

F5 reloads the current Structure-X room. In a solo or hosted game it resets the room's switches, display digits, sky, symbol puzzles and loose original props to their authored state. The player keeps their position, inventory and held items. Visiting items and other rooms keep their progress. Guests use F5 to refresh from the host's current state. Complete an active PortCube transfer before reloading. F3 toggles the physics debugger.

The cube codes are **000** starting corridor, **001** test chamber, **002** apartment, **003** liminal space, **010** recursive portals and **900** symbol puzzles. In the starting corridor, follow it to the cube, walk around to its numbered face, then use the arrows above or below each digit. Press the button on top and walk into the sphere. The source revisions and asset conversion details are in [Structure-X](docs/licenses/Structure-X.md) and [School](docs/licenses/School.md).

## Studio

Press **F2** during play to build in first person. Select a tool with **1–9** or the wheel. Left-click to place, right-click to select, middle-click to copy and R to rotate. **Tab** switches between first person and the full editor. Press F2 to resume play.

Choose **studio** for a blank starting pad with the existing worlds available. Use the area menu to add a blank space or start from one of 15 layouts. Choose **Build** for architecture and **Systems** for portals, loops, lighting and switches. In the free camera, right-drag to look, use WASD and Q/E to fly, and click to place. The [Studio guide](docs/studio.md) explains controls, multiplayer editing, save limits and how to make a passage.

Use the Steam editions of the same version to collaborate. The host can turn **Co-edit** on and off. The host's session stores accepted changes in `ol_state.txt`. Keep a copy of that file before switching versions.

## Rendering

The [engine review](docs/interactive-worlds.md) includes frame times on discrete and integrated graphics, a comparison with Godot and instructions for repeating the tests.

The pause menu offers **Fast** and **Cascades**. **Light** turns the chosen mode on or off. Start with Fast on integrated graphics. Fast uses cached sky and lamp shadows, lit sprites and one-hop portal lighting. It evaluates up to eight local lights, shadows up to four and renders the most prominent nearby mirror at up to 384 pixels wide. Small portal previews have simplified lighting. Mirror images omit nested portals and other mirrors. Cascades has its own quality controls, and **P** switches to the independent path-traced comparison.

Cascade mesh lighting uses exact-triangle static/dynamic BVH path tracing, a compact moving
emitter buffer, an infinite emissive sky, and world-anchored radiance cascades.
Animated lights refresh the probes immediately. With jitter disabled, static
lighting reuses the probe atlas while the camera and players move within a chunk.
Diffuse shadows, painted albedo, and immediate reflections live in face
textures whose level-zero grid uses the world's `pixels_per_meter`; close shadows are
traced per L0 world texel, while animated distant diffuse updates use coarser
world-texture mip levels instead of screen-space shading.
Player-shadow motion updates a persistent R8 multiplier mask over the stable filtered
color lightmap, so it neither copies a full RGBA face nor borrows the optional temporal
history target. At chunk-anchor changes, carried faces repair only current visible
coverage, but do so at canonical L0 before regenerating filtered mips.
Emissive meshes remain visible to camera and mirror paths but do not act as shadow
blockers. The `cave` demo map contains flying colored emitters, shadow geometry,
mirrors, and polished surfaces.

The developer grid uses thin neutral one-meter lines and a stronger line every
four meters. It follows world coordinates on adjoining surfaces, including
reflections. Cube lamps integrate light over their visible faces for a continuous
falloff across walls and ceilings.

## Build

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Linux builds require CMake 3.25 or newer, a C++20 compiler, and the OpenGL and
X11 development headers (on Debian or Ubuntu, `libgl1-mesa-dev` and `xorg-dev`).
For native Wayland support, install `libwayland-dev`, `wayland-protocols` and
`libxkbcommon-dev`, and configure with `-DGLFW_BUILD_WAYLAND=ON`.
On Linux, CMake builds raylib 6.0 from source to use its OpenGL 4.3 backend
and matching loader. The source fallback on all platforms checks
`ref/plato/out/build/x64-Debug/_deps/raylib-src` before downloading raylib.
To use an existing raylib source checkout, pass its directory explicitly.

```powershell
cmake -S . -B build -DOL_RAYLIB_SOURCE_DIR=C:\path\to\raylib
```

Steamworks is optional:

```powershell
cmake -S . -B build -DOL_USE_STEAMWORKS=ON -DSTEAMWORKS_SDK_DIR=C:\sdk\steamworks
```

## Demo Controls

- First menu: edit the player and session fields directly
- First menu: click the color circle for RGB sliders
- First menu: click the session arrow for previous sessions. The profile holds 24. At capacity, remove a session explicitly to make room
- First menu: hold a session row `X` for 3 seconds to delete that saved session
- First menu: use **Host session** or, with Steam available, **Join from clipboard**
- Player name, player color, pause settings, last session, and per-session player poses are saved in `ol_state.txt`
- First menu: `Esc` closes the open picker or exits the app
- `WASD`: move
- `Mouse`: look
- `Shift`: sprint
- `Ctrl`: crouch
- `Space`: jump
- `P`: toggle the deterministic full-frame path-traced comparison (`4 spp`,
  `5` bounces, no temporal accumulation)
- `+` / `-`: change render scale
- `Esc`: pause
- The pause menu controls display settings, render distance up to 64 chunks,
  radiance-cascade quality, lighting, jitter, and corner merging.

## Tests

```powershell
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

Individual tests:

```powershell
build\ol_tests.exe --physics
build\ol_tests.exe --controller-sweep
build\ol_tests.exe --editor
build\ol_tests.exe --studio
build\ol_tests.exe --world-tour-fast
build\ol_tests.exe --adapter fast full large
build\ol_tests.exe --visual
build\ol_tests.exe --menu
build\ol_tests.exe --interaction-audit
build\ol_tests.exe --world-tour
build\ol_tests.exe --interaction-timing
build\ol_tests.exe --portal-appearance
build\ol_tests.exe --portal-crossing-benchmark --smooth-turn
build\ol_tests.exe --lighting-roundtrip
build\ol_tests.exe --lighting-route-regression
build\ol_tests.exe --lighting-user-route-regression
build\ol_tests.exe --lighting-cave-pathtrace
build\ol_tests.exe --lighting-cave-seam
build\ol_tests.exe --lighting-continuous-motion
build\ol_tests.exe --hills-render-benchmark
build\ol_tests.exe --hills-distance-benchmark
build\ol_tests.exe --hills-paint-distance
build\ol_tests.exe --cave-render-benchmark
build\ol_tests.exe --cave-render-benchmark-hd
build\ol_tests.exe --cave-stationary-regression
build\ol_tests.exe --cave-motion-benchmark
build\ol_tests.exe --cave-motion-benchmark-hd
```

With Visual Studio generators the Release executable is under `build\Release\`.

The [project audit](docs/audit.md) describes coverage and outstanding issues. The [follow-up comparison](docs/audit-followup.md) reports the latest Hills, Structure-X and School timings.
The headless `--interaction-audit` uses aimed input and fixed steps to exercise Structure-X.
The opt-in `--world-tour` runs a rendered walk through the connected worlds, including
the lit grab and painting tests. `--interaction-timing` runs just that last part.
Both write a fresh `test-output/world-tour/frames.csv` and screenshots relative to
the working directory. Use separate working directories to compare two runs.

The visual smoke tests use a hidden raylib window and write scene, cave-lighting,
menu, and pause captures under `build\test-output\`. The exhaustive lighting tests
compare fixed playground and cave surface texels with an independent deterministic
CPU path tracer; the route matrix separately checks travel and seam-crossing
invariance. Route tests require exact rendered output and visible cache state; invalid
offscreen backing in a partially resolved face is diagnostic rather than a required
full-texture hash match, while an active shadow mask must match exactly. The final
exhaustive run reported zero rendered changes and zero hard or visible shadow-mask
mismatches. The continuous-motion matrix samples fixed world texels while crossing
every nearby anchor seam in both directions, including at million-chunk coordinates.
The cave comparison traces 16,384 CPU paths per texel. It covers direct light,
an arch shadow, the ceiling, an emitter seen in a mirror, and two neighboring
mirror texels that reflect a floor tile and its four-meter grid line.
The hills benchmark covers streaming seams, edge paths, and lighting work at multiple
render radii. At the maximum setting it checks rendered depth from terrain in
the 64th chunk ring, about one kilometre away. The distance benchmark holds a
skyline view and then pans from the same spot at radii 16, 32 and 64. It reports 200 synchronized frames per view and
300 frames walking forward through terrain boundaries, at 1720×720 with
depth-tested edges, 16 indirect samples and four shadow samples.

Back-to-back Release runs on an RTX 5090 gave these 95th-percentile frame
times. The last column counts walking frames over the 8.33 ms budget for 120 FPS.

| Hills radius | Held, before → after | Panning, before → after | Walking, before → after | Walking frames over budget |
| ---: | ---: | ---: | ---: | ---: |
| 16 | 3.36 → 1.35 ms | 3.02 → 1.18 ms | 11.74 → 7.01 ms | 161 → 3 of 300 |
| 32 | 6.81 → 1.73 ms | 6.76 → 1.29 ms | 15.42 → 7.19 ms | 278 → 4 of 300 |

The cave benchmark compares animated-emitter handling with conservative
legacy invalidation while checking bounded diffuse work, batched common GPU state,
and reflective fireflies.
Its `-hd` variant runs the same workload at 1920x1080.
The stationary cave regression holds the supplied near-seam camera pose while its
emitters animate, verifying that neighbor scenes and cascades become ready without
submitting surface-prewarm texels or rebuilding the static scene. The changing
emitter signature keeps automatic target-surface prewarm disabled, while the
stationary-camera policy independently pauses any surface submissions.
The cave motion benchmark starts from that same reported pose, uses the real
fixed-step player controller to walk into and away from the south wall, then crosses
the legal interior z=16 chunk boundary in both directions. It reports synchronized
frame percentiles for a 180-frame stationary sample and every walking phase, worst
crossing and non-crossing frames, moving/stationary deltas, frame-budget overrun
counts, lighting work, staged neighbor work, promotions, and synchronous fallback.
The standard 960x540 run compares production, whose forced-prewarm flag defaults off,
with an explicitly labelled experimental mode that forces face prewarm despite the
cave's animated emitters; `--cave-motion-benchmark-hd` runs the identical route and
assertions at 1920x1080. Each result prints its actual
render-target resolution and disabled render features so comparisons remain honest,
and keeps stationary and walking percentiles separate because the measured hitches
are motion-dependent. Production always prepares neighbor scene/BVH/cascade state in
the background. During movement it additionally prewarms exact target-anchor diffuse
faces only after the emitter signature has stayed unchanged for at least two frames,
up to 64K texels and eight allocations per frame. Cave emitters change every frame,
so that automatic path submits zero face texels there; the forced benchmark path uses
the smaller 16K/one-allocation budget. Common radiance uniforms and scene SSBO
bindings are cached across per-face submissions.
The earlier cave traversal optimization was measured back to back on an RTX 5090
using the same 396 walking frames in each Release build.
These are synchronized, offscreen frame times from the production mode of
`--cave-motion-benchmark-hd` at 1920x1080, with eight indirect samples and two shadow samples.

| Version | Mean | p95 | p99 | Frames over 16.67 ms |
| --- | ---: | ---: | ---: | ---: |
| Before (`0fe97cd`) | 16.40 ms | 18.54 ms | 20.88 ms | 185 / 396 |
| After the cave traversal optimization | 7.41 ms | 8.27 ms | 10.16 ms | 0 / 396 |

The interactive `P` reference owns a separately cached BVH covering the complete
visual render radius. It traces authored mesh textures, painted primary pixels,
emissive meshes, the sky, reflections, and ordinary player geometry without
mutating or warming the normal radiance-cascade caches.

See [docs/architecture.md](docs/architecture.md) for the initial design decisions,
especially the chunk-relative coordinate, edge rendering, physics broadphase, and
network synchronization plans.

See [docs/incomplete.md](docs/incomplete.md) for the prompt backlog broken into
one-at-a-time implementation items.
