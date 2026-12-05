# Incomplete Prompt Backlog

These are the aspects from the initial prompt that are present only as scaffolding,
partial behavior, or first-pass demo code.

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
  non-emissive triangles currently use a cached static BVH, players use a separate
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
- Real LOD generation/selection. A mesh can reference one LOD mesh, but there is no
  tool/import pipeline, streaming policy, or per-material LOD behavior.
- Custom shader sprite paths are not complete.
- Interactive, general-purpose mesh import. The included build tools convert Structure-X scenes and School maps.

## World And Editing

- Runtime creation/deletion of dimensions, chunks, meshes, sprites, materials, and
  colliders by players. Data layout anticipates this, but there is no editor protocol
  or UI.
- General-purpose chunk streaming for arbitrary edited worlds. The procedural hills
  demo has velocity-directed prefetch and bounded incremental load/unload commits,
  but other dimensions still generate eagerly.
- Cross-chunk object bounds. Objects are assigned by origin chunk only.
- Saving arbitrary runtime geometry edits. Sessions currently persist dimension-relative poses, paint, Structure-X objects and puzzle progress.

## Physics

- Full capsule/cylinder link collision. Link collision currently samples a few
  spheres along the link, which is a practical approximation.
- Oriented box collision. Box records have rotation fields, but current support is
  minimal and not validated.
- Box linking by corners/center. Not implemented.
- Collision groups are present but need gameplay-level group definitions and tests.
- Sleeping/islands and stable broadphase updates for large worlds. Current CPU hash
  is simple and rebuilt every solver pass.
- Compute shader physics. Deliberately deferred for authoritative simulation.
- Better first-person character controller tuning. Basic walking/sprinting/crouching
  works, but slopes, steps, head clearance, and camera smoothing need passes.

## Multiplayer

- Authoritative server tick loop. The design is documented, but current network code
  is mostly a lobby/packet shell.
- Client input prediction and replay.
- Server snapshots and interpolation for remote players.
- Physics reconciliation after correction.
- Session persistence across host disconnect/reconnect.
- Steam lobby callbacks and member tracking integrated with the new authoritative
  model.
- Networked interactive editing operations and conflict/permission rules.

## Memory And Assets

- One explicit reserved memory block with sub-arenas. Current arenas are fixed
  arrays inside engine structs, not a single handmade-style memory layout.
- Asset table for textures, normal maps, shaders, materials, and fonts.
- Hot reload/dev reload of assets.
- Bounds checks/reporting when arenas fill.

## Demo

- Procedural playground is minimal and mostly box-based.
