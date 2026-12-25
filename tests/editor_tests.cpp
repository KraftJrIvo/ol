#include "demo/demo.h"
#include "demo/room_templates.h"
#include "demo/school_worlds.h"
#include "demo/structure_x_catalogue.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>
#include <memory>

namespace {
using namespace ol;
using K = BuildKind;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "Editor test failed at line %d: %s\n", __LINE__, #expr); return false; \
} } while (false)

void start(World& world) {
    world_init(&world);
    const u32 room = world_add_dimension(&world, "Workshop", 16, 64);
    build_start_floor(*world_get_dimension(&world, room), room);
}

bool catalogue(const BuildLibrary& library) {
    CHECK(!library.empty() && library.front().name == "Portal cube");
    CHECK(library.front().parts.size() > 1);
    auto world = std::make_unique<World>();
    start(*world);
    auto& d = *world_get_dimension(world.get(), 0);
    BuildScene scene;
    scene.library = &library;
    const auto original = d.meshes.count;
    for (u32 i = 0; i < library.size(); ++i) {
        const auto& a = library[i];
        CHECK(!a.name.empty() && !a.parts.empty() && a.parts.size() <= 48);
        Vector3 lo = a.size, hi = -a.size;
        for (const auto& p : a.parts) {
            const auto& g = p.geometry;
            CHECK(g.vertex_count && g.vertex_count <= max_vertices_per_geometry);
            CHECK(g.triangle_count && g.triangle_count <= max_triangles_per_geometry);
            for (u32 v = 0; v < g.vertex_count; ++v) {
                const auto vertex = Vector3Transform(g.vertices[v], p.transform) + p.offset;
                lo = Vector3Min(lo, vertex);
                hi = Vector3Max(hi, vertex);
            }
            for (u32 t = 0; t < g.triangle_count; ++t) {
                const auto tri = g.triangles[t];
                CHECK(std::max({tri.a, tri.b, tri.c}) < g.vertex_count);
            }
        }
        const auto outside = hi - a.size * .5f;
        CHECK(Vector3Length(lo + hi) < .001f && std::max({outside.x, outside.y, outside.z}) < .001f);
        BuildChange add{0, 0, build_brush(K::asset)};
        add.object.destination = i;
        add.object.size = a.size;
        add.object.yaw = 90;
        CHECK(build_apply(*world, scene, add));
        const auto& r = *build_record(scene, add.id);
        CHECK(r.meshes.size() == a.parts.size());
        for (u32 m : r.meshes) {
            CHECK(arena_has(&d.meshes, m));
            CHECK(build_pick(scene, 0, m, invalid_id) == add.id);
        }
        BuildChange remove{add.id, r.version, build_brush(K::erase)};
        CHECK(build_apply(*world, scene, remove));
        CHECK(d.meshes.count == original);
    }
    return true;
}

std::string save(const BuildScene& scene) {
    std::string data;
    for (const auto& line : scene.journal) data += line + "\n";
    return data;
}

bool templates() {
    const auto names = room_template_names();
    CHECK(names.size() == size_t(4 + school_world_count()) + std::tuple_size_v<decltype(DemoApp::structure_dimensions)>);
    auto app = std::make_unique<DemoApp>();
    app->structure_dimensions.fill(invalid_id);
    app->structure_x.cube_code = 903;
    app->dimension_id = 0;
    app->cave_emissive_mesh_ids = {99, 98, 97};
    app->landscape_cube_geom = 123;
    app->landscape_window_geom = 124;
    for (u32 index = 1; index <= names.size(); ++index) {
        start(app->world);
        const auto a = world_add_dimension(&app->world, "First", 16, 64);
        const auto b = world_add_dimension(&app->world, "Second", 16, 64);
        CHECK(!room_template_apply(*app, a, u32(names.size() + 1)));
        if (!room_template_apply(*app, a, index) || !room_template_apply(*app, b, index)) {
            std::fprintf(stderr, "Cannot instantiate room template %u (%s)\n", index, names[index - 1].c_str());
            return false;
        }
        CHECK(!room_template_apply(*app, a, index));
        const auto& d = *world_get_dimension(&app->world, a);
        const auto& copy = *world_get_dimension(&app->world, b);
        CHECK(d.meshes.count && d.meshes.count == copy.meshes.count);
        CHECK(d.physics.boxes.count || !d.static_triangles.empty());
        CHECK(d.players.count == 0 && d.physics.masses.count == 0);
        CHECK(!d.portal_meshes_immutable && app->structure_x.cube_code == 903);
        CHECK(app->dimension_id == 0 && app->cave_emissive_mesh_ids[0] == 99 && app->hills_dimension == invalid_id);
        CHECK(!app->landscape_streaming && app->landscape_cube_geom == 123 && app->landscape_window_geom == 124);
        CHECK(std::isfinite(Vector3Length(room_template_spawn(index))));
        for (const auto& p : d.portals)
            CHECK(p.source.center.dimension == a && p.destination.center.dimension == a);
        for (const auto& light : d.punctual_lights) CHECK(light.position.dimension == a);
        for (u32 i = 0; i < d.sprites.count; ++i) CHECK(d.sprites.data[i].origin.dimension == a);
        for (u32 i = 0; i < d.meshes.count; ++i) {
            const auto& m = d.meshes.data[i];
            const auto* n = arena_get(&copy.meshes, arena_id_at_slot(&d.meshes, i));
            CHECK(m.origin.dimension == a && !m.dynamic && n && n->origin.dimension == b);
            CHECK(m.geometry == n->geometry && m.texture_id == n->texture_id && std::string_view(m.name) == n->name);
            CHECK(Vector3Distance(m.origin.local, n->origin.local) < .001f);
        }
        if (index == 1) CHECK(d.portals.empty()); // Hub needs no existing destinations.
        if (index == 5) CHECK(!d.water.vertices.empty() && d.water.origin.dimension == a);
        if (index == 7) CHECK(d.sprites.count && app->structure_x.puzzle_cells.front().empty());
        if (index == 15) {
            u32 ground = 0, windows = 0;
            for (u32 i = 0; i < d.meshes.count; ++i) {
                std::string_view name = d.meshes.data[i].name;
                ground += name == "landscape terrain";
                windows += name == "hill house right wall";
            }
            // Each right wall includes four colliders around its window.
            CHECK(ground == 9 * 9 * 4 && windows > 0);
            CHECK(d.physics.boxes.count == d.meshes.count + 3 * windows && d.physics.boxes.count < max_boxes);
        }

        // A copied room is editable through the same original-surface path.
        BuildScene scene;
        BuildChange tint{0, 0, build_brush(K::source)};
        tint.object.dimension = a;
        tint.object.destination = arena_id_at_slot(&d.meshes, 0);
        tint.object.center = world_delta_meters(d.meshes.data[0].origin, {}, d.chunk_size_m);
        tint.object.color = GREEN;
        CHECK(build_apply(app->world, scene, tint));
        CHECK(ColorIsEqual(d.meshes.data[0].color, GREEN));
        CHECK(world_get_dimension(&app->world, 0)->meshes.count == 1);
    }
    return true;
}

bool document(const BuildLibrary& library) {
    auto world = std::make_unique<World>();
    start(*world);
    auto& d = *world_get_dimension(world.get(), 0);
    const Color sky = d.sky_top;
    const u32 floor = arena_id_at_slot(&d.meshes, 0);
    const auto initial = *arena_get(&d.meshes, floor);
    BuildScene scene;
    scene.library = &library;
    std::array<u32, u32(K::count)> ids{};
    const auto record = [&](K kind) -> const BuildRecord& { return *build_record(scene, ids[u32(kind)]); };
    auto place = [&](BuildObject o) {
        BuildChange c{0, 0, o}, decoded;
        CHECK(build_decode(build_encode(c), decoded) && build_encode(decoded) == build_encode(c));
        if (!build_apply(*world, scene, c)) {
            std::fprintf(stderr, "%s: %s\n", build_name(o.kind), scene.error.c_str());
            return false;
        }
        ids[u32(o.kind)] = c.id;
        return true;
    };
    auto area = build_brush(K::area);
    area.name = "East gallery";
    CHECK(place(area));
    const u32 other = record(K::area).object.destination;
    auto* target = world_get_dimension(world.get(), other);
    CHECK(other != 0 && target && target->meshes.count && target->physics.boxes.count);
    for (u32 i = 1; i < u32(K::count); ++i) {
        const auto kind = K(i);
        if (kind == K::area) continue;
        auto o = build_brush(kind);
        o.center = {-8.f * i, o.size.y * .5f, 20};
        if (build_portal(kind)) {
            o.destination = other;
            o.exit = {float(i), 1, -2};
            if (kind == K::sphere) o.channel = 1;
        } else if (kind == K::source) {
            CHECK(build_source_brush(d, floor, o) && o.channel == 1);
            o.center = {32, -.25f, -8};
            o.yaw = 45;
            o.size = {6, .5f, 8};
            o.color = ORANGE;
        } else if (kind == K::asset) {
            o.destination = 0;
            o.size = library.front().size;
            o.solid = true;
        }
        CHECK(place(o));
        const auto& r = record(kind);
        for (u32 mesh : r.meshes) CHECK(build_pick(scene, 0, mesh, invalid_id) == ids[i]);
        for (u32 box : r.boxes) CHECK(arena_has(&d.physics.boxes, box));
    }
    CHECK(record(K::stairs).boxes.size() == record(K::stairs).object.count);
    CHECK(record(K::hatch).boxes.size() == 4);
    CHECK(d.punctual_lights.size() == 1 && d.punctual_lights.front().build_id == ids[u32(K::light)]);
    CHECK(record(K::collider).meshes.empty() && record(K::collider).boxes.size() == 1);
    CHECK(record(K::ramp).triangle_count > 0 && record(K::orb).triangle_count > 0);
    CHECK(record(K::asset).meshes.size() == library.front().parts.size());
    CHECK(build_pick(scene, 0, invalid_id, record(K::sprite).sprite) == ids[u32(K::sprite)]);
    CHECK(ColorIsEqual(arena_get(&d.meshes, floor)->color, ORANGE));
    const u32 floor_box = record(K::source).source_box;
    const auto* moved = arena_get(&d.physics.boxes, floor_box);
    CHECK(moved && !moved->axis_aligned && moved->half.y == .25f);
    CHECK(Vector3Length(world_delta_meters(moved->pos, arena_get(&d.meshes, floor)->origin, 16)) < .001f);
    BuildChange hide{ids[u32(K::source)], record(K::source).version, record(K::source).object};
    hide.object.solid = false;
    CHECK(build_apply(*world, scene, hide));
    CHECK(!arena_get(&d.meshes, floor)->visible && !arena_get(&d.physics.boxes, floor_box)->filter.mask);
    CHECK(d.water.vertices.size() == 6 && d.portals.size() == 6 && target->portals.size() == 2);
    Vector3 spawn;
    CHECK(build_spawn(scene, 0, spawn) && Vector3Distance(spawn, record(K::spawn).object.center) < .001f);
    const auto center = make_world_pos(0, record(K::portal).object.center, d.chunk_size_m);
    const auto before = worldpos_offset(center, {0, 0, 1}, d.chunk_size_m);
    const auto after = worldpos_offset(center, {0, 0, -1}, d.chunk_size_m);
    const auto* portal = portal_first_crossing(&d, before, after);
    CHECK(portal && portal->build_id == ids[u32(K::portal)]);
    PortalRaySegment rays[portal_max_crossings + 1];
    CHECK(portal_ray_segments(world.get(), before, {0, 0, -1}, 2.f, rays) == 2);
    CHECK(rays[1].origin.dimension == other);
    BuildChange hatch{ids[u32(K::portal)], record(K::portal).version, record(K::portal).object};
    hatch.object.count = 8; // floor entry and ceiling exit
    CHECK(build_apply(*world, scene, hatch));
    CHECK(d.portals.size() == 6 && target->portals.size() == 2);
    const auto above = worldpos_offset(center, {0, 1, 0}, d.chunk_size_m);
    CHECK(portal_ray_segments(world.get(), above, {0, -1, 0}, 2.f, rays) == 2);
    CHECK(rays[1].origin.dimension == other && rays[1].direction.y < -.999f);
    int repeats = 0;
    for (const auto& p : d.portals) {
        if (p.periodic) {
            const auto mapped = portal_map_position(p, p.source.center, 16, 16);
            CHECK(Vector3Length(world_delta_meters(mapped, p.destination.center, 16)) < .001f);
            CHECK(p.build_id == ids[u32(K::loop)]);
            ++repeats;
        } else if (p.shape == PortalShape::sphere) CHECK(!p.enabled);
    }
    CHECK(repeats == 4);
    const auto gate = record(K::gate).boxes.front();
    CHECK(arena_get(&d.physics.boxes, gate)->filter.mask != 0);
    BuildChange on{ids[u32(K::button)], record(K::button).version, record(K::button).object};
    on.object.count = 2;
    CHECK(build_apply(*world, scene, on));
    CHECK(scene.channels[1] && arena_get(&d.physics.boxes, gate)->filter.mask == 0);
    for (const auto* zone : {&d, target})
        for (const auto& p : zone->portals) CHECK(p.enabled);
    const auto count = scene.journal.size();
    CHECK(!build_apply(*world, scene, on)); // stale version
    for (auto kind : {K::loop, K::water, K::spawn, K::area, K::asset, K::portal}) {
        BuildChange bad{0, 0, kind == K::area ? area : build_brush(kind)};
        CHECK(!build_apply(*world, scene, bad));
    }
    BuildChange bad{0, 0, build_brush(K::block)};
    bad.object.size.x = std::numeric_limits<float>::quiet_NaN();
    CHECK(!build_apply(*world, scene, bad));
    CHECK(!build_decode(scene.journal.front() + " garbage", bad));
    CHECK(scene.journal.size() == count);
    auto copy = std::make_unique<World>();
    start(*copy);
    BuildScene restored;
    restored.library = &library;
    CHECK(build_replay(*copy, restored, save(scene)));
    CHECK(restored.journal == scene.journal && restored.channels == scene.channels);
    const auto& clone = *world_get_dimension(copy.get(), 0);
    CHECK(clone.meshes.count == d.meshes.count && clone.physics.boxes.count == d.physics.boxes.count);
    CHECK(clone.portals.size() == d.portals.size() && clone.static_triangles.size() == d.static_triangles.size());
    for (u32 i = 1; i < u32(K::count); ++i) {
        if (K(i) == K::area) continue;
        BuildChange erase{ids[i], record(K(i)).version, build_brush(K::erase)};
        CHECK(build_apply(*world, scene, erase));
    }
    CHECK(d.meshes.count == 1 && d.physics.boxes.count == 1 && d.sprites.count == 0);
    CHECK(arena_get(&d.meshes, floor)->visible && arena_get(&d.physics.boxes, floor_box)->filter.mask);
    CHECK(Vector3Length(world_delta_meters(arena_get(&d.physics.boxes, floor_box)->pos, initial.origin, 16)) < .001f);
    CHECK(ColorIsEqual(arena_get(&d.meshes, floor)->color, initial.color) && ColorIsEqual(d.sky_top, sky));
    CHECK(!build_spawn(scene, 0, spawn) && d.water.vertices.empty() && d.static_triangles.empty());
    CHECK(d.portals.empty() && target->portals.empty() && d.punctual_lights.empty());
    return true;
}

// In-memory transport only. Keep production request, validation, versioning,
// delta batching and history code on both sides of every edit.
std::array<NetSession*, 3> peers{};
bool route(NetSession* from, u64 id, NetPacketType type, int sequence, const std::string& data) {
    for (auto* peer : peers)
        if (peer && peer->local_peer_id == id) {
            peer->build_messages.push_back({from->local_peer_id, type, sequence, data});
            return true;
        }
    return false;
}

std::unique_ptr<DemoApp> participant(u32 slot) {
    auto app = std::make_unique<DemoApp>();
    start(app->world);
    auto& net = app->net;
    net.mode = slot ? net_client : net_hosting;
    net.in_lobby = true;
    net.lobby_owner = slot == 0;
    net.host_peer_id = 12345678901ULL;
    net.local_peer_id = net.host_peer_id + slot;
    peers[slot] = &net;
    editor_restore(*app, {});
    return app;
}

BuildChange edit(const DemoApp& app, u32 id) {
    const auto& record = *build_record(app.editor.scene, id);
    return {id, record.version, record.object};
}

bool multiplayer() {
    auto host = participant(0), guest = participant(1);
    auto& h = host->editor;
    auto& g = guest->editor;
    host->net.peer_ids[host->net.peer_count++] = guest->net.local_peer_id;
    auto pump = [&] {
        editor_sync(*host, route);
        editor_sync(*guest, route);
    };
    // Replay a saved session without creating a profile or opening a window.
    auto pool = build_brush(K::area);
    pool.channel = 5;
    const auto seed = build_encode({0, 0, pool}) + "\n";
    editor_restore(*host, seed);
    CHECK(h.synced && !g.synced);
    const BuildChange block{0, 0, build_brush(K::block)};
    CHECK(!editor_change(*guest, block, EditAction::create, route));
    pump();
    CHECK(g.synced && h.scene.journal == g.scene.journal && h.scene.journal.size() == 1);
    CHECK(world_get_dimension(&guest->world, 1) && !world_get_dimension(&guest->world, 1)->water.vertices.empty());

    // An unconfirmed guest placement has no local ID. The host gets the
    // first slot if it places a portal before processing the request.
    CHECK(editor_change(*guest, block, EditAction::create, route));
    CHECK(g.pending && g.scene.records.size() == 1);
    CHECK(!editor_change(*guest, block, EditAction::create, route));
    auto door = build_brush(K::portal);
    door.destination = 1;
    door.exit = {5, 1, 2};
    CHECK(editor_change(*host, {0, 0, door}, EditAction::create, route));
    pump();
    CHECK(!g.pending && h.scene.journal == g.scene.journal && g.scene.records.size() == 3);
    CHECK(edit(*guest, 2).object.kind == K::portal && edit(*host, 3).object.kind == K::block);
    CHECK(g.undo.size() == 1 && g.undo.back().undo.id == 3 && h.undo.size() == 1);
    CHECK(host->profile_dirty && !guest->profile_dirty);
    auto moved = edit(*guest, 3);
    moved.object.center.x = 9;
    CHECK(editor_change(*guest, moved, EditAction::create, route));
    pump();
    for (bool redo : {false, false, true, true}) {
        CHECK(editor_history(*guest, redo, route));
        pump();
        CHECK(!g.pending && h.scene.journal == g.scene.journal);
        if (g.undo.empty()) CHECK(edit(*host, 3).object.kind == K::erase);
    }
    CHECK(edit(*host, 3).object.center.x == 9 && g.undo.size() == 2);

    // A stale update and then an undo must both leave the other person's edit intact.
    auto theirs = edit(*guest, 3);
    theirs.object.center.x = 20;
    auto mine = edit(*host, 3);
    mine.object.center.x = 14;
    CHECK(editor_change(*guest, theirs, EditAction::create, route));
    CHECK(editor_change(*host, mine, EditAction::create, route));
    pump();
    CHECK(!g.pending && edit(*guest, 3).object.center.x == 14 && h.scene.journal == g.scene.journal);
    CHECK(!editor_history(*guest, false, route) && !g.pending);

    // Locking a session should preserve play. Only the actual switch
    // toggle is authorized. Changing the switch position must be rejected.
    CHECK(editor_change(*host, {0, 0, build_brush(K::button)}, EditAction::create, route));
    CHECK(editor_change(*host, {0, 0, build_brush(K::gate)}, EditAction::create, route));
    h.shared = false;
    pump();
    CHECK(!g.shared && !editor_change(*guest, block, EditAction::create, route));
    auto toggle = edit(*guest, 4);
    toggle.object.count = 2;
    auto invalid = toggle;
    invalid.object.center.y += 1;
    CHECK(editor_change(*guest, invalid, EditAction::play, route));
    pump();
    CHECK(!g.pending && !h.scene.channels[1]);
    CHECK(editor_change(*guest, toggle, EditAction::play, route));
    pump();
    CHECK(!g.pending && h.scene.channels[1] && h.scene.channels == g.scene.channels);

    // Grow a multi-packet journal, then deliberately lose its first packet
    // for a late joiner. The missing range must trigger a fresh sync.
    h.shared = true;
    for (int i = 0; i < 390; ++i) {
        auto c = edit(*host, 3);
        c.object.center.x = 5.f + .03125f * i;
        c.object.name = "Shared marble block";
        CHECK(editor_change(*host, c, EditAction::create, route));
    }
    auto late = participant(2);
    host->net.peer_ids[host->net.peer_count++] = late->net.local_peer_id;
    pump();
    CHECK(!late->net.build_messages.empty());
    late->net.build_messages.clear();
    pump();
    CHECK(!late->net.build_messages.empty());
    editor_sync(*late, route);
    CHECK(!late->editor.synced && !host->net.build_messages.empty());
    for (int i = 0; i < 8 && !late->editor.synced; ++i) {
        pump();
        editor_sync(*late, route);
    }
    CHECK(g.synced && late->editor.synced && late->editor.undo.empty());
    CHECK(h.scene.journal == g.scene.journal && h.scene.journal == late->editor.scene.journal);
    CHECK(late->editor.scene.channels[1] && world_get_dimension(&late->world, 1)->portals.size() == 1);
    CHECK(editor_change(*late, block, EditAction::create, route));
    pump();
    editor_sync(*late, route);
    CHECK(!late->editor.pending && h.scene.journal == late->editor.scene.journal && h.scene.journal == g.scene.journal);
    peers = {};
    return true;
}
#undef CHECK
} // namespace

int run_editor_tests() {
    BuildLibrary library;
    structure_x_catalogue(library);
    const auto count = library.size();
    structure_x_catalogue(library);
    if (count != library.size() || !catalogue(library) || !templates() || !document(library) || !multiplayer()) return 1;
    std::printf("Editor tests passed with %zu assets, %zu templates and 3 peers\n", count, room_template_names().size());
    return 0;
}
