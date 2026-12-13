# OL Architecture Notes

This is the first working foundation, not the final engine. The code is deliberately
plain C++ with structs, bounded arenas, free functions and raw IDs. The goal is to keep
future interactive editing possible without committing to a heavy object model.

## World And Coordinates

The `ol_engine` library owns physics, portal traversal and rendering, room channels, audio banks, sampled animation and symbol-board assets. The `ol_worlds` library instantiates the shipped content and binds player input and saved game state to those systems. School areas, emitters, artwork and links live in `res/school`. Hub apertures declare both their destination dimension and their mounting in `res/hub/arrivals.olscene`. The Structure-X room, prop, route, animation, control and board files in `res/structure_x` are compiled from the original scenes and read by OL when the world is loaded.

A `World` owns named `Dimension` records. A dimension has constant `chunk_size_m`
and `meter_size_px`, render radii, sky/fog colors, chunks, visual records, and
physics state.

Chunk and mesh arenas allocate dense 256-entry pages as a dimension grows.
Increasing the Hills render radius to 64 loads the terrain out to 1,024 metres
and prefetches one more chunk ring. Collider generation stays within three
chunks of the player. Reducing the radius releases the unused arena pages.

Large coordinates use `WorldPos`:

```cpp
dimension id + i32 chunk coord + Vector3 local meters inside that chunk
```

Every move canonicalizes `local` back into `[0, chunk_size)`. Rendering and physics
convert only nearby objects to camera-relative floats with `world_delta_meters`.
This keeps the camera and simulated islands near the floating-point origin even if
the player walks to very large chunk coordinates.

## Chunks And Interactive Editing

Chunks hold references to global per-dimension arenas for meshes and sprites. This
makes add/remove operations straightforward: edit the global record,
then update the owning chunk reference list. Objects are assigned to the chunk that
contains their origin for now; broad bounds crossing multiple chunks should be added
when streaming/editing grows.

The hills demo predicts the next x/z chunk from player velocity while the player is
still five meters from a seam. It keeps the old visible ring resident and prepares
new terrain in distance order, with collision-bearing neighbors first. Walking
commits up to two loads and two unloads per update through radius 32, rising to
four of each at radius 64. Large view-distance changes fill or release the disk
incrementally with a 0.75 ms streaming budget.

## Portals and linked sessions

A portal has a source frame, destination frame and aperture shape. Both frames are chunk-relative and can have different orientations and scales. Each fixed step sweeps the player's motion segment against local apertures, transforms the remaining displacement, view direction and velocity, and continues in the destination dimension. Upright passages preserve floor contact across doorways of different heights. The same mapping carries Structure-X physics objects through its cuts and PortCube.

For a repeating landscape, place matching flat frames on opposite edges of the same cell, face them inward and set `Portal::periodic` in both directions. The School importer reads each room's `looping` axes and stores this flag in bit 0 of the extra byte after each `OLSC4` portal pair. The frames span the scenery above walls while ordinary colliders control where players can walk. A crossing translates the whole motion segment by one cell, preserving velocity and ground contact. A corner can cross both axes in one step. Camera rays that exhaust the three-crossing limit at a repeating edge end in the local sky.

Visible doorways and spherical openings render a cropped view of the receiving room using its native materials, lightmaps, sprites, water, edges and sky. The camera basis follows the full affine transform, including nonuniform scaling. Each destination fragment is clipped against the mapped exit plane or ellipsoid. Compositing writes the source aperture depth so a foreground object can occlude the opening. The renderer prioritizes the largest visible openings for native views and traces the destination BVH for the remaining windows. At a stationary eye, small root openings retain their native color and the second render slot fills additional visible openings over successive frames. A turn reprojects the retained image when it covers the whole opening. Translation or changes to scene content and render settings require a fresh view. The retained color pool holds at most 6 MiB. Both paths share a three-crossing limit. Cascades use a direction-dependent radiance cache per entrance. The comparison tracer samples destination geometry, materials, lights and sky independently. Changing a remote emitter, an aperture or scene geometry invalidates portal lighting. Surface lighting supports finite emitters and ranged omni/spot lights with shadows. Authored diffuse materials retain their own UV resolution when composited with the surface lightmap.

A Hub session owns the concourse, three original OL maps, six Structure-X rooms and five School areas. Direct sessions load only the requested family, retaining the same dimension IDs for saved objects. Wall-mounted apertures cut the static mesh and collision geometry when the connection is installed. Drawing, erasing and interaction share a ray traversal that compares foreground triangles with the next aperture and scales the remaining reach into each receiving dimension. Unconstrained moving point masses can transfer independently of the player. Legacy single-map sessions keep their dimension layout. Player and paint records include a dimension ID. Structure-X progress includes the PortCube's room and digits, open passages, inventory and puzzle undo state. Online sessions route shared Structure-X actions to the host and restore its state for joining clients.

Portal lighting resources follow the dimension instance and the destination probe
grid. This lets two doorways into different parts of one room retain independent
lightmaps. A crossing can reuse the matching grid immediately. The mapped camera
can be far behind that landing, so only the player's camera predicts subsequent
chunk crossings. Nested and small previews spend their lighting budget on visible
surfaces. Larger previews also prepare a limited number of offscreen surfaces.

For terrain registered as immutable, the portal renderer tracks the latest mesh
revision and occupied chunk count inside each exit's render radius. Streaming
outside that region leaves the ray scene and diffuse field intact. Changes within
it rebuild the exit's ray geometry. Changes confined to the distant terrain
refresh indirect light progressively, like motion of remote emitters. Changes
within the quality radius invalidate the incident field immediately. Mutable
rooms compare static materials and transforms separately from moving props.

## Mesh Edges

The renderer draws mesh faces in 3D, queues explicit mesh edges, clips each edge
against the camera near plane and native render target, then draws native-pixel
screen-space quads directly against the completed scene depth. Occlusion and drawing
stay on the GPU, so lighting work is not serialized by a per-frame depth or SSBO
readback. Closer meshes, sprites, and player geometry still hide covered edge spans.

The current edge pipeline is:

1. Render normal geometry into color and depth.
2. Draw sprites and ordinary player meshes into that same depth buffer.
3. Copy the final depth attachment to a GPU depth texture; no CPU readback occurs.
4. Project and near/screen-clip each authored edge.
5. Batch the resulting pixel-width quads through a fragment shader that rejects
   fragments behind the frozen scene depth.

The older CPU ray-cut and compute/readback implementations remain available to the
test benchmark as reference paths. Image comparisons cover representative hills
views and keep the shader path within a very small edge-pixel tolerance.

This gives stable pixel-width contours while avoiding 3D line-strip artifacts.
Contour selection is explicit authoring data. The stairs and tunnel use combined
contour meshes. Hills houses share a box mesh and select edge groups per instance.
The roof and foundation supply their outer perimeters, and the side walls supply
the four upright corners. Wall joints, doorway panels and furniture contribute no
extra lines.

Large streamed dimensions retain a coordinate-to-chunk hash. The renderer computes
the camera frustum once per frame and culls mesh bounds before drawing. The
OpenGL instanced path uploads each visible shape once per frame and sends transforms,
material parameters and tint per instance. It groups consecutive compatible meshes
to preserve depth and blend order. Edges retain the CPU projection path. The hills
benchmark compares color and depth against the original submission path at three
radius-32 poses. Paint-cache validation hashes meshes that own saved paint.
Entering the physics radius adds colliders to resident terrain and buildings while
preserving their mesh IDs and lighting caches.

## Rendering Backend Boundary

Raylib remains the platform, input, window, and basic resource shell; it is not the
submission boundary for the performance-sensitive renderer. The OpenGL 4.3 path
already binds SSBOs, dispatches compute work, manages depth/color attachments, and
issues memory barriers directly through GL/rlgl. Measurements consequently have to
separate engine work from the library wrapped around the context. In particular,
the synchronized 540p and 1080p motion benchmarks reproduce the reported distinction:
stationary frame times are normally high-FPS, while walking and seam crossings expose
the expensive frames, so walking is the primary acceptance bucket. Their counters
show that scene signatures and topology scans are small; the measured cave spikes
follow foreground per-face framebuffer attachments, resolves, mip operations, and
synchronous visible-region repair. This does not indicate a raylib CPU ceiling.

The current path also caches shader-uniform locations, the common radiance uniform
set for each shader/scene/frame signature, and the five scene SSBO bindings. A face
resolve therefore changes only its surface-specific uniforms instead of repeating the
same common uploads and `rlBindShaderBuffer` calls for every target. These caches trim
submission overhead, but they do not batch the remaining per-face framebuffer work.

An atlas or texture-array lightmap cache, tiled compute resolve, persistent scene
buffers, and a compact spherical-harmonic irradiance representation are future
structural work; none of those are implemented by the current directional RC atlas.
They would allow one or a few batched dispatches instead of a framebuffer lifecycle
per face. GPU timestamp queries and submission counters should remain the decision
inputs. Replacing raylib with raw OpenGL would keep the same driver and synchronization
costs, while a Vulkan rewrite would add explicit lifetime/synchronization machinery
without fixing fragmented work. A lower-level backend becomes worthwhile only if the
batched design later measures a real API submission ceiling or needs a platform
feature OpenGL cannot provide.

## World Texture Pixels

The developer grid has one thin neutral line per meter and a stronger line every
four meters. Floors and ceilings use world X/Z, side walls use Z/Y or X/Y,
and slopes use the plane selected by their dominant normal axis. Meshes share
the grid's world origin. The renderer reduces chunk coordinates modulo the tile
period before projection to preserve sub-texel precision in distant chunks.
The hills' lime-plaster walls and slate roofs use the same four-metre world
projection. Both albedo maps have 64 texels per side. Adjoining wall pieces
share a texture phase, and the doorway lintel uses a solid timber tint.

Each dimension owns a `pixels_per_meter` setting (16 by default). Other mesh
materials use centered planar UVs at this density. Generated mipmaps and
anisotropic filtering reduce noise at oblique angles. Sprite source pixels use
the same setting to determine their size in meters.

Painted mesh texels are assembled into filtered per-mesh, per-face texture layers.
Each layer uses the face's paint texel grid at the dimension's density. Its
premultiplied mipmaps preserve the coverage and color of thin strokes. The
raster pass draws paint on the wall's active mesh geometry and applies its
distance fog. The lighting overlay shades the same paint and fades into this
painted base as the camera leaves the lighting radius. Sprite paint stores sprite-local texel
coordinates and is baked into a cached per-sprite texture copy whenever those
pixels change; sprites therefore have no paint decal geometry. This keeps paint stable when hills chunks
unload and reload. Paint, replacement, and five-texel-diameter erase operations are
sent reliably to current peers, and the lobby host replays the paint history plus an
explicit completion marker when another player joins. Saved sessions serialize the
surviving paint records and restore them when their world is generated again.

Paint and erase rays are limited to 10 meters. Sprite raycasts consult a cached
source-texture alpha mask and use the renderer's 0.5 alpha cutoff, allowing rays to
continue through transparent sprite pixels to surfaces behind them.

Painted sprite texture copies and mesh-face paint layers receive mipmaps and 8x
anisotropic filtering. This keeps neighboring painted texels contiguous up close
while filtering the complete painted pattern in oblique and distant views.
Paint layers are indexed by their owning mesh and cached by content hash, so a
stroke rebuilds only the touched mesh; streamed topology changes resolve stale mesh
references once and preserve unaffected GPU textures.

## Surface-Texel Radiance Cascades

Lighting follows the radiance-cascade near/far tradeoff without using Trivox's
full-screen camera-ray resolve. Four distance intervals share a four-chunk span.
Each has a world-snapped lattice, with progressively fewer spatial probes and
more angular samples. RGB stores incoming radiance and alpha stores segment
occlusion. An octahedral map represents the whole sphere at each probe. Each tile
has a one-texel folded border so hardware bilinear filtering can cross its seams.
The integer half-chunk phase calculation preserves the lattice at
million-chunk coordinates.

Each level centers its window on the static geometry along axes where the first
and last probe centers can bracket the whole scene. On wider axes, the window
follows the active chunk. This keeps small rooms on the same probes as the camera
crosses a seam while terrain can stream through the finite window. Adjacent
chunks share the atlas. The default eight base probes give 8 m spacing for
16 m chunks. The outer region uses cascade coverage and presentation fades.

Rooms with `center_entry_lighting` share the origin grid while all three camera
chunk coordinates are in [−1, 1]. The four-chunk volume leaves at least half a
chunk of coverage on either side. Outside this central region the probe grid
follows the player. When a link opens, visible diffuse surfaces in these rooms
refresh in order of projected size. A pending surface can display its previous
lighting only while its paint and coverage still match. The old signature stays
in place until its lighting has been recomputed.

The static lighting BVH groups exact transformed triangles using an eight-bin
surface-area heuristic on all three axes. Both the active scene and the staged
neighbor use this builder. Degenerate or deep nodes use a median split.
Each node stores the index to visit when the ray misses its bounds. This lets
the shaders skip whole subtrees and trace shadow rays without a per-ray stack.
Reflections and diffuse bounces sample the hit triangle's authored planar texture.
Player bodies are 32-sided triangle meshes in a separate median-split BVH. Changes
to the connected players, their positions, dimensions, colors, or the world anchor
trigger a rebuild and upload.
Material-emissive triangles have a separate power-weighted sampling table. The
renderer updates it when an emitter's geometry, transform, or emission changes.
For each represented mesh, the direct-light shader integrates projected solid
angle over the visible side of every emitting face. It clips triangles at the
receiver horizon and blends to area quadrature at small angular extents.
This keeps an unobstructed cube's irradiance smooth across its faces and their
triangle diagonals. Shadow samples select actual triangles in proportion to
their integrated contributions and test visibility with the configured ray
budget. When there are more meshes than rays, stratified power sampling selects
the represented meshes. The surface resolve and probe cascade share this code.
Emissive geometry is visible to camera
and specular rays, but shadow, sky-visibility, and ordinary diffuse-cascade rays use
the non-emissive occluder BVHs and pass through it. The visible flying light cubes
therefore illuminate without casting artificial self-shadows; an emissive hit is
transported only after a specular path explicitly reaches it. Cascade passes trace
finite intervals, evaluate emitter and sky visibility, and iterate diffuse bounce
transport. They run on changes to the scene, emitters, anchor, or lighting settings.
Jittered sampling retraces the probes each rendered frame. The visual sky
gradient also acts as an infinite overhead emitter when a traced upward ray escapes
the scene.

Static scene construction is canonical for an anchor chunk: mesh priority and the
emissive-triangle CDF are based on the anchor origin with a stable mesh-ID tie-break,
not the camera's local position. Returning to an anchor therefore reproduces the same
lighting samples. While the camera approaches a seam, motion predicts the likely
neighbor and an immutable triangle snapshot is built into a BVH on a worker thread.
The render thread incrementally uploads a separate staging scene and traces its
cascade. Promotion swaps the completed SSBOs and cascade atlas into the active
context; unfinished or stale work is rejected, and old GPU targets are retired over
later frames instead of being destroyed in one seam frame. Production enables exact
target-anchor surface preparation only when the emitter signature has remained stable
for at least two frames and the camera is moving toward the selected seam. It
selects front-facing diffuse surfaces visible from the predicted crossing position,
including lateral movement. The limit is 64K texels and eight new target allocations
per moving frame. This content-driven policy handles static-light playground/hills
seams without baking colors which are already stale before promotion. The animated
cave emitters consequently submit zero automatic surface-prewarm texels.

The public `radiance_neighbor_surface_prewarm` switch still defaults false. Enabling
it is the forced animated-emitter benchmark path, with a deliberately smaller 16K
texel/one-allocation budget; it is not the production policy. The prepared
emitter-buffer signature travels with the scene so a static destination is not
falsely treated as a moving-light update. The newly active cascade traces in the
promotion frame with the latest emitter state.

At a promoted adjacent anchor, a compatible carried face texture is used only as
storage. Every texel that can contribute to the arrival frame is synchronously
repaired under the new canonical scene signature at L0, even if normal projected
density would later select a coarser mip. The updated valid rectangle is stamped with
the new signature and offscreen texels remain invalid until visible. Evaluating this
nonlinear lighting pass at canonical L0, then filtering its mip chain, makes the
visible result match a fresh/full resolve and avoids both a whole-face seam bake and
route-dependent coarse-cell samples.

Every flat face allocates a level-zero lighting grid at the dimension's exact
`pixels_per_meter`. Cold surfaces use the raster material until their first
lighting pass. A doorway or adjacent anchor can resolve just the contributing
rectangle of a large face. Coverage checks prevent sampling uninitialized strips.
For live emitter animation, visible regions whose world texels are large on screen
still trace one shadow result per L0 world texel; progressively smaller projected
texels resolve directly into L1, L2, or L3, so one traced mip texel covers a 2x2,
4x4, or 8x8 block of the same world grid. Projected-density thresholds use hysteresis
to avoid mip thrashing. Mesh-origin distance is deliberately not a mip input, because
it made an entire face change resolution at one world-space threshold. This remains
world-texture work rather than per-screen-pixel lighting.
The resolve combines authored texture, paint, direct visibility, and indirect cascade
samples before filtered mip presentation. Magnification remains nearest-neighbor crisp
while minification uses mipmaps for stable oblique views.

Moving-player shadows do not duplicate that filtered color cache. Each affected
diffuse face lazily owns a persistent single-channel R8 multiplier mask, initialized
to white. With one player under sky lighting, the renderer projects the player's
bounding cylinder along the sampled sky rays to limit the mask update. The shader
still tests the exact player mesh within that rectangle. For moving players,
the renderer updates or clears only the union of the current and previous
player footprints and composites the mask over the stable color lightmap at draw time.
An RGBA attachment is only a compatibility fallback when a driver rejects an R8 color
target--the normal update path never copies the stable RGBA lightmap. Consequently the
base texture keeps its nearest magnification and trilinear/anisotropic minification,
while the independent mask uses nearest magnification and linear minification.
Temporal accumulation uses a separate target for jittered diffuse samples with
a history length greater than one. A full-face resolve blends history only when
the previous full-resolution coverage, scene, emitters, and paint match.

Explicitly reflective, camera-facing faces remain full-resolved at their world texel
centres each time the camera, emitter, scene, paint, or player signature changes. They
follow Trivox's deterministic camera path: up to three specular bounces, then the
ordinary direct-plus-RC diffuse resolve at the first non-mirror hit. They do not run a
hashed diffuse walk when jitter is disabled, use temporal history, enter the staggered
diffuse budget, or reuse partially updated coarse mips that could preserve stale
highlights.

Lighting work decays with continuous world distance without changing the authored
world-texel grid. Projected texel
density selects L0-L3 for animated diffuse receivers, while nearby regions touched by
moving dynamic meshes are refreshed
immediately. The raster mesh pass integrates the unoccluded sky on each face using
the close solver's diffuse samples, material albedo, ambient term and tone mapping.
Detailed shadows, local light and bounce blend into that base per fragment as the
surface approaches the lighting radius. Both passes apply fog at the same distance
from the eye. New far face targets are allocated and resolved through a bounded
queue. Re-anchoring the finite trace window preserves its overlapping world-space
probe phase and face caches.
Indirect samples also fade at the shared probe volume boundary rather than clamping
out-of-volume surfaces to its outer probes. Probe density, cascade iterations,
direct-shadow and indirect sample counts, temporal history, lighting radius, jitter,
and corner-path merging are local demo quality settings; changing them invalidates
only derived GPU caches. Temporal accumulation, jitter, and corner merging default
off, matching Trivox's realtime path.
Lighting scene collection also walks a fixed coordinate neighbourhood through the
chunk hash, so signature, emitter, and surface-topology work depends on the lighting
radius rather than the much larger visual render radius.

The exhaustive lighting regressions also contain a renderer-independent deterministic
CPU path tracer. It follows complete scene paths for fixed world-surface texels and
compares their converged display values with the RC-resolved textures. Playground
samples cover varied sky/emitter exposure; cave samples cover direct emission,
occluded/indirect transport, ceiling diffuse transport, and mirror rays hitting an
emitter and adjacent light and dark floor texels. Separate route tests cross axes, corners, and chunk seams in different
subdivisions and headings, then require exact final images, visible surface state,
sampler state, and hard cache-state consistency against fresh-session references. A
partial cache may legitimately retain different invalid offscreen backing after a
different route; when the presented frame is exact, full-texture hash differences for
that backing are reported as transient diagnostics rather than rendering failures.
Active shadow-mask signatures and complete mask hashes must still match exactly; the
final exhaustive run reported zero rendered changes and zero hard or visible mask
mismatches. A continuous-motion matrix additionally crosses
the origin and both adjacent 16 m seams forward and backward, turns in place, walks
the quality-fade boundary, and repeats at million-chunk coordinates while measuring
fixed world-texel and whole-face deltas on every frame.

For interactive comparisons, `P` switches to a deterministic full-frame GPU path
tracer at the current native render resolution. Its static BVH covers the complete
visual radius and is cached until the anchor chunk, streamed topology, or radius
changes; moving emissive meshes and ordinary player cylinders remain separate small
buffers updated every frame. Four centred primary samples trace five bounces with
next-event sampling of every emissive mesh and the infinite sky. The primary hit
uses the exact unlit raster texture/paint result, secondary hits use authored planar
texture coordinates, and no temporal accumulation is involved. This renderer owns
separate buffers and leaves the normal close-radius cascade and face caches intact.
Sprites and crisp engine edges are composited afterward through the preserved depth
buffer; they are not currently participants in the path integral.

The command-line performance regressions are:

- `ol_tests --hills-render-benchmark` covers streamed hills boundaries, edge paths,
  and lighting submissions at several visual radii.
- `ol_tests --cave-render-benchmark`: three animated-emitter views compared with a
  conservative legacy invalidation baseline, including submitted diffuse texels,
  static rebuilds, common-state cache reuse, and isolated bright reflection
  components. `--cave-render-benchmark-hd` runs the same workload at 1920x1080.
- `ol_tests --cave-motion-benchmark`: a fixed-step 960x540 walking route beginning
  at the reported south-wall pose, followed by a legal z=16 seam crossing and
  return. It times 180 synchronized stationary frames, every named motion phase,
  moving non-crossing frames, anchor transitions, staged surface work, and
  synchronous fallback. The A/B labels are explicit: `production` leaves the forced
  surface-prewarm switch at its false default, while `experimental-prewarm` opts into
  face resolves despite the cave's changing emitter signature. Thus automatic
  stable-emitter prewarm remains zero in both cave runs and only the forced mode
  stages face texels. Output includes moving/stationary deltas and ratios,
  counts above the 8.33, 16.67, and 33.30 ms frame budgets, actual target resolution,
  and disabled render flags. Its `shadow` counters report traced and cleared R8-mask
  texels plus the eliminated counterfactual full-face RGBA copy, while `draw` reports
  candidate, origin-gated, and unresolved faces. `--cave-motion-benchmark-hd`
  exercises the same code, route, and assertions at 1920x1080. Both modes keep
  stationary and moving buckets separate. The [README](../README.md#tests) records
  the before-and-after measurements for the production walking route.

Material layers can override color and independently add colored emission strength
or reflectivity. Emission and reflectivity are resolved per mesh, so materially
different sides are authored as separate meshes in the current whole-mesh material
model. Probe fields and light textures are derived state: multiplayer shares the
procedural meshes/materials and paint operations, not the caches.

## Lighting Quality Controls

The pause menu exposes the useful Trivox quality controls described above. Values are
discrete so shader workload stays predictable. They are saved in `ol_state.txt` as
local rendering preferences and old profiles simply use the current defaults when
those keys are absent. Screen render scale remains an independent display setting.

## Profile Persistence

Gameplay state is recorded incrementally. Player records are dirtied only when a
value changes, and the potentially large painted-pixel vector is copied only when
the dimension's paint revision advances. Periodic saves enqueue an immutable profile
snapshot to a dedicated writer thread, so filesystem latency cannot stall a rendered
frame. Session/world transitions and shutdown drain that queue and perform a final
synchronous save before the relevant state is destroyed.

## Physics Broadphase

The first implementation uses a CPU spatial hash per active dimension. Point masses
are inserted by cell, then collisions query neighboring cells instead of doing a full
O(n^2) pass. This keeps the first server-authoritative physics path deterministic and
easy to debug.

Player ground support and obstacle clearance are evaluated at the actual contact
point on the supporting surface. This keeps a broad floor valid when the player's
cylinder touches furniture or a wall, while still rejecting a smaller step whose
contact area is directly covered by another collider.

Compute shader physics is viable later for particle-like batches or purely visual
secondary simulation. It is not the right first authoritative physics path because
constraints, sleeping/islands, broadphase mutation, and cross-GPU determinism make
network reconciliation harder.

## Multiplayer Physics Sync

The target design uses an authoritative server with fixed ticks. The Steamworks section below describes what currently runs.

- Clients send compact input commands: tick, sequence, movement bits, yaw/pitch.
- The host/server owns the world, runs fixed physics, and persists sessions.
- The server sends snapshots: tick, player body transforms, and changed entity state.
- Clients predict their local player, keep unacknowledged inputs, and replay them
  after authoritative corrections.
- Remote players are interpolated from buffered snapshots.

This avoids lockstep determinism requirements for all clients. Deterministic math is
still useful for good prediction, but the server remains the source of truth.

## Steamworks Path

`engine/net.cpp` has a null/offline implementation by default and a Steamworks path
behind `OL_USE_STEAMWORKS`. It creates and joins lobbies, tracks ownership and exchanges
dimension-relative player poses. The host applies Structure-X actions and publishes
the resulting cube, inventory and puzzle state. Joining players receive the saved
paint for each dimension before they finish restoring the session.
