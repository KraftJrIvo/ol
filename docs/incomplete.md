# Incomplete Prompt Backlog

See the [playthrough and audit](audit.md) for measured results and coverage.
The items below still have limitations or need further implementation.

## Rendering

- Participating media. The raster renderer supports depth-based fog and per-dimension panoramas.
- Sprite participation in radiance-cascade lighting. Mesh lighting is evaluated at
  world-surface texel resolution; sprites remain flat texture billboards.
- Mesh normal maps and general-purpose asset loading. OL currently embeds the authored level geometry, UVs, textures and audio at build time.
- Custom vertex/fragment shaders per mesh/sprite. Fields exist, but shader loading
  and binding are not implemented.
- Material stacking beyond color, emission, and reflectivity resolution. Stack
  texture/shader/normal overrides are not yet resolved.
- A chunk/TLAS lighting accelerator and general BVH refit path. Exact transformed
  non-emissive triangles currently use a cached static BVH, players and movable props use a separate
  BVH that updates when their geometry or material changes, and moving emissive meshes
  use a compact non-occluding triangle/CDF buffer without rebuilding the static
  region. The static scene still has a guarded triangle cap.
- Batched surface-lighting storage and dispatch. The renderer currently caches common
  uniforms/SSBO bindings, keeps stable filtered color separate from a persistent R8
  dynamic-shadow mask, and repairs carried anchor textures over visible L0 regions,
  but each face is still an individual framebuffer target. A lightmap atlas or
  texture array with tiled compute dispatch is future work. Production currently
  prewarms exact target-anchor surfaces only during movement and only after emitter
  signatures stay stable for two frames, bounded to 64K texels/eight allocations per
  frame. The forced-prewarm switch remains false by default; it measured worse with
  animated cave emitters and exists only to exercise that A/B path. Cave's changing
  emitters do not trigger automatic surface preparation.
- A compact spherical-harmonic irradiance/probe representation. The current RC path
  still stores directional radiance/occlusion in its atlas; SH irradiance has only
  been identified as a possible future bandwidth and batching improvement.
- Reflected and indirect rays sample the hit mesh's base texture and material tint.
  Resolving painted pixels on those secondary hits still needs a GPU paint atlas.
- Hills uses authored near and far house geometry and streaming. Automatic LOD
  generation for imported meshes and per-material policies remain open.
- Interactive, general-purpose mesh import. The included build tools convert Structure-X scenes and School maps.

## World And Editing

- [Studio](studio.md) creates areas and edits runtime objects. Area deletion,
  arbitrary triangle editing and scripting full puzzle logic are still open.
- General-purpose chunk streaming for arbitrary edited worlds. The procedural hills
  demo has velocity-directed prefetch and bounded incremental load/unload commits,
  but other dimensions still generate eagerly.
- Cross-chunk object bounds. Objects are assigned by origin chunk only.
- Studio persists an ordered edit journal. Compaction and migration between
  incompatible revisions of original layouts are still open.

## Physics

- Extend swept contact tests for rapidly rotating supports and complex moving contacts.
- Box linking by corners/center. Not implemented.
- Collision groups are present but need gameplay-level group definitions and tests.
- Large dynamic islands still need broader profiling. Static box queries use a
  BVH with invalidation on edits. Resting contacts wake when support changes.
- Compute shader physics. Deliberately deferred for authoritative simulation.
- The controller handles stairs, crouching, head clearance and interpolated
  camera motion. Test more combinations of steps, moving props and sloping ground.

## Multiplayer

Steam lobbies exchange dimension-relative poses, paint and host-owned
Structure-X actions. Full movement authority remains a design goal.

- Authoritative server simulation of client movement from input packets.
- Client input prediction and replay.
- Server snapshots and interpolation for remote players.
- Physics reconciliation after correction.
- Session persistence across host disconnect/reconnect.
- Studio supports host-ordered revision checks and a session-wide edit lock.
  Per-player roles and simultaneous presence indicators remain open.

## Memory And Assets

- One explicit reserved memory block with sub-arenas. Current arenas are fixed
  arrays inside engine structs, not a single handmade-style memory layout.
- Asset table for textures, normal maps, shaders, materials, and fonts.
- Hot reload/dev reload of assets.
- Bounds checks/reporting when arenas fill.

## Demo

- Procedural playground is minimal and mostly box-based.
