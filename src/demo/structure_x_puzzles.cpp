#include "demo/structure_x_puzzles.h"
#include "demo/demo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace ol {
namespace {
using Board = SymbolBoard;
using PanelGrid = BoardPanelGrid;

const SymbolBoardSet& puzzle_asset() {
    static const auto asset = [] {
        SymbolBoardSet parsed;
        if (!read_symbol_boards(structure_x_resource_bytes("boards.olboards"),parsed) ||
            parsed.boards.size() > std::tuple_size_v<decltype(StructureXState::puzzle_cells)> ||
            structure_x_scene_index(parsed.scene) < 0) {
            TraceLog(LOG_ERROR,"Invalid Structure-X board catalogue");
            return SymbolBoardSet{};
        }
        return parsed;
    }();
    return asset;
}
const std::vector<Board>& boards() { return puzzle_asset().boards; }

} // namespace
int structure_x_puzzle_level() {
    static const int level = structure_x_scene_index(puzzle_asset().scene);
    return level;
}
size_t structure_x_puzzle_cell_count(size_t board) {
    return board < boards().size() ? boards()[board].initial.size() : 0;
}
void structure_x_puzzles_init(StructureXState* state) {
    for (int i = 0; i < int(boards().size()); ++i)
        if (state->puzzle_cells[i].size() != boards()[i].initial.size())
            state->puzzle_cells[i] = boards()[i].initial;
}
std::vector<PuzzleMove> structure_x_puzzle_moves(const StructureXState& state, int board, int cell) {
    if (board < 0 || board >= int(boards().size())) return {};
    return symbol_board_moves(boards()[board], state.puzzle_cells[board], cell);
}
bool structure_x_puzzle_apply(StructureXState* state, int board, int cell, int choice) {
    auto moves = structure_x_puzzle_moves(*state, board, cell);
    if (choice < 0 || choice >= static_cast<int>(moves.size()))
        return false;
    state->puzzle_history[board].push_back(std::move(state->puzzle_cells[board]));
    state->puzzle_cells[board] = std::move(moves[choice].result);
    state->puzzle_future[board].clear();
    ++state->revision;
    return true;
}
bool structure_x_puzzle_undo(StructureXState* state, int board, bool redo) {
    if (board < 0 || board >= int(boards().size()))
        return false;
    auto& src = redo ? state->puzzle_future[board] : state->puzzle_history[board];
    auto& dst = redo ? state->puzzle_history[board] : state->puzzle_future[board];
    if (src.empty())
        return false;
    dst.push_back(std::move(state->puzzle_cells[board]));
    state->puzzle_cells[board] = std::move(src.back());
    src.pop_back();
    ++state->revision;
    return true;
}

namespace {
u64 board_hash(const std::vector<int>& cells) {
    u64 hash = 14695981039346656037ull;
    for (int value : cells)
        hash = (hash ^ static_cast<u32>(value)) * 1099511628211ull;
    return hash;
}
} // namespace
bool structure_puzzle_apply_remote(DemoApp* app, int level, const std::string& action) {
    std::istringstream input(action);
    std::string kind, command;
    int i, cell = 0, choice = 0;
    u64 hash;
    if (level < 0 || level != structure_x_puzzle_level() || !(input >> kind >> i >> command) || kind != "board" || i < 0 || i >= int(boards().size()))
        return false;
    if (command == "move" && !(input >> cell >> choice))
        return false;
    if (!(input >> hash) || hash != board_hash(app->structure_x.puzzle_cells[i]) || (input >> kind))
        return false;
    if (command == "move")
        return structure_x_puzzle_apply(&app->structure_x, i, cell, choice);
    if (command == "undo" || command == "redo")
        return structure_x_puzzle_undo(&app->structure_x, i, command == "redo");
    return false;
}
namespace {
void board_action(DemoApp* app, int i, const char* command) {
    auto& state = app->structure_x;
    std::ostringstream out;
    out << "board " << i << ' ' << command;
    if (std::string_view(command) == "move")
        out << ' ' << state.puzzle_cursor << ' ' << state.puzzle_rule;
    out << ' ' << board_hash(state.puzzle_cells[i]);
    const auto action = out.str();
    if (!demo_request_structure_action(app, structure_x_puzzle_level(), action))
        structure_puzzle_apply_remote(app, structure_x_puzzle_level(), action);
}
} // namespace
namespace {
constexpr Color group_colors[] = {WHITE,
                                  {255, 0, 0, 255},
                                  {0, 255, 0, 255},
                                  {100, 149, 237, 255},
                                  {238, 130, 238, 255},
                                  {0, 255, 255, 255},
                                  {255, 165, 0, 255}};
Color symbol_color(int uid) {
    return group_colors[(uid / 10000) % 1000 % 7];
}
Matrix board_pose(int i) {
    return structure_x_authored_transform(structure_x_puzzle_level(), boards()[i].name.c_str());
}
float symbol_width(const Board& b, int uid) {
    for (auto [id, width] : b.widths)
        if (id == uid)
            return width;
    return 1.f;
}
struct GridLayout {
    std::vector<float> x;
    Vector3 center{};
};
GridLayout cell_layout(const Board& b, const std::vector<int>& cells) {
    GridLayout l;
    l.x.resize(b.width + 1);
    const bool text_row = b.centered && b.height == 1;
    float first_x = 0, last_x = 0, min_y = 0, max_y = 0;
    bool found = false;
    for (int x = 0; x < b.width; ++x) {
        const float w = text_row && cells[x] >= 0 ? symbol_width(b, cells[x]) : 1.f;
        l.x[x + 1] = l.x[x] + w * b.step;
        for (int y = 0; y < b.height; ++y) {
            if (cells[y * b.width + x] < 0)
                continue;
            const float cx = (l.x[x] + l.x[x + 1]) * .5f, cy = (y + .5f) * b.step;
            if (!found) {
                first_x = cx;
                min_y = max_y = cy;
            }
            found = true;
            last_x = cx;
            min_y = std::min(min_y, cy);
            max_y = std::max(max_y, cy);
        }
    }
    if (b.centered && found)
        l.center = {-(first_x + last_x) * .5f, b.height == 1 ? 0.f : -(min_y + max_y) * .5f, 0};
    return l;
}
GridLayout layout(const Board& b, const std::vector<int>& cells) {
    auto l = cell_layout(b, cells);
    if (b.centered)
        l.center += b.initial_origin - cell_layout(b, b.initial).center;
    return l;
}
// A freshly imported board has its own drawing state. It must not write
// any handles into the playable puzzle room or reuse its current solution.
struct BoardTarget {
    StructureXState& state;
    u32 id;
    BoardTarget(DemoApp* app) : state(app->structure_x), id(app->structure_dimensions[structure_x_puzzle_level()]) {}
    BoardTarget(StructureXState& state, u32 id) : state(state), id(id) {}
};
u32 board_sprite(BoardTarget target, Dimension* dim, int i, Vector3 center, Vector2 size, u32 texture, Color tint) {
    Matrix pose = board_pose(i);
    SpriteInstance sprite{};
    sprite.origin =
        make_world_pos(target.id, Vector3Transform(center, pose), dim->chunk_size_m);
    pose.m12 = pose.m13 = pose.m14 = 0;
    sprite.se3 = pose;
    sprite.size = size * (dim->pixels_per_meter / 96.f);
    sprite.texture_id = texture;
    sprite.color = tint;
    sprite.lit = false;
    sprite.billboard = billboard_none;
    return dimension_add_sprite(dim, sprite);
}
void remove_sprites(Dimension* dim, std::vector<u32>& ids) {
    for (auto id : ids)
        if (id != invalid_id)
            dimension_remove_sprite(dim, id);
    ids.clear();
}
u32 add_board_mesh(BoardTarget target, Dimension* dim, int i, int shape, Vector3 center, Vector3 sizes, Color color,
                   u32 texture = invalid_id) {
    Matrix pose = board_pose(i);
    const auto origin = Vector3Transform(center, pose);
    pose.m12 = pose.m13 = pose.m14 = 0;
    MeshInstance m{};
    m.geometry = target.state.puzzle_geometry[shape];
    m.origin = make_world_pos(target.id, origin, dim->chunk_size_m);
    m.se3 = MatrixMultiply(MatrixScale(sizes.x, sizes.y, sizes.z), pose);
    m.color = color;
    m.lit = false;
    m.draw_edges = false;
    m.bounds_radius = .5f * Vector3Length(sizes);
    m.texture_id = texture;
    std::snprintf(m.name, sizeof(m.name), "symbol board %s", boards()[i].name.c_str());
    return dimension_add_mesh(dim, m);
}
MeshGeometry checker_uvs(MeshGeometry g, bool round) {
    g.has_uvs = true;
    for (u32 t = 0; t < g.triangle_count; ++t) {
        const auto tri = g.triangles[t];
        Vector3 a = g.vertices[tri.a], b = g.vertices[tri.b], c = g.vertices[tri.c];
        const Vector3 n = Vector3CrossProduct(b - a, c - a);
        auto& uv = g.triangle_uvs[t].uv;
        int k = 0;
        for (auto p : {a, b, c}) {
            if (round)
                uv[k++] = {.5f + std::atan2(p.x, p.z) / (2 * PI),
                           .5f - std::asin(std::clamp(p.y * 2, -1.f, 1.f)) / PI};
            else if (std::abs(n.x) > std::abs(n.y) && std::abs(n.x) > std::abs(n.z))
                uv[k++] = {p.z + .5f, .5f - p.y};
            else if (std::abs(n.y) > std::abs(n.z))
                uv[k++] = {p.x + .5f, .5f - p.z};
            else
                uv[k++] = {p.x + .5f, .5f - p.y};
        }
        if (round && std::max({uv[0].x, uv[1].x, uv[2].x}) - std::min({uv[0].x, uv[1].x, uv[2].x}) > .5f)
            for (auto& coord : uv)
                if (coord.x < .5f)
                    coord.x += 1.f;
    }
    return g;
}
MeshGeometry cylinder_piece() {
    MeshGeometry g{};
    constexpr int n = 12;
    for (int y = 0; y < 2; ++y)
        for (int i = 0; i < n; ++i) {
            const float t = 2.f * PI * i / n;
            g.vertices[g.vertex_count++] = {.5f * std::cos(t), y - .5f, .5f * std::sin(t)};
        }
    for (u16 i = 0; i < n; ++i) {
        const u16 j = (i + 1) % n, a = i + n, b = j + n;
        g.triangles[g.triangle_count++] = {i, a, b};
        g.triangles[g.triangle_count++] = {i, b, j};
        if (i > 0 && j) {
            g.triangles[g.triangle_count++] = {0, i, j};
            g.triangles[g.triangle_count++] = {n, b, a};
        }
    }
    return g;
}
void remove_meshes(Dimension* dim, std::vector<u32>& ids) {
    for (u32 id : ids)
        if (id != invalid_id)
            dimension_remove_mesh(dim, id);
    ids.clear();
}
u32 symbol_mesh(BoardTarget target, Dimension* dim, int i, int uid, Vector3 center, float width, float step) {
    const int base = uid % 10000;
    const auto size = symbol_board_footprint(boards()[i], uid);
    constexpr float diameters[] = {.864f, .5f, .585f, .9f, .8f};
    const float d = base >= 0 && base < 5 ? diameters[base] : .90f;
    Vector3 extent{width * d * size.w, step * d * size.h, step * d};
    const int shape = base == 4 ? 2 : base < 2 ? 1 : 0;
    // Use the same unlit material as the grid and rule swatches. The pieces
    // are only a couple of world texels wide, so a lightmap per facet both
    // obscures the identifying colour and creates hundreds of tiny targets.
    const auto id = add_board_mesh(target, dim, i, shape, center, extent, symbol_color(uid), 857);
    if (base == 4 && size.w > size.h)
        if (auto* m = arena_get(&dim->meshes, id)) {
            Matrix pose = board_pose(i);
            pose.m12 = pose.m13 = pose.m14 = 0;
            m->se3 = MatrixMultiply(
                MatrixMultiply(MatrixScale(extent.y, extent.x, extent.z), MatrixRotateZ(PI * .5f)), pose);
        }
    return id;
}
void update_pieces(BoardTarget target, Dimension* dim, int i) {
    auto& s = target.state;
    const auto& cells = s.puzzle_cells[i];
    if (s.drawn_puzzle_cells[i] == cells)
        return;
    const auto& b = boards()[i];
    const auto l = layout(b, cells);
    auto& pieces = s.puzzle_symbol_meshes[i];
    remove_meshes(dim, pieces);
    pieces.resize(cells.size(), invalid_id);
    auto& sprites = s.puzzle_symbol_sprites[i];
    remove_sprites(dim, sprites);
    sprites.resize(cells.size(), invalid_id);
    for (int index = 0; index < int(cells.size()); ++index) {
        int uid = cells[index];
        if (uid < 0)
            continue;
        const int x = index % b.width, y = index / b.width % b.height, z = index / (b.width * b.height);
        auto fp = symbol_board_footprint(b, uid);
        const float w = l.x[x + 1] - l.x[x];
        Vector3 center = l.center + Vector3{l.x[x] + w * fp.w * .5f, (y + fp.h * .5f) * b.step,
                                            (z + (uid % 10000 >= 13 ? 0.f : .5f)) * b.step};
        const int base = uid % 10000;
        if (base >= 13 && base <= 17)
            sprites[index] = board_sprite(target, dim, i, center, {w * .9f, b.step * .9f}, 850 + base - 13,
                                          symbol_color(uid));
        else
            pieces[index] = symbol_mesh(target, dim, i, uid, center, w, b.step);
    }
    s.drawn_puzzle_cells[i] = cells;
}
void frame(BoardTarget target, Dimension* dim, int i, Vector3 p, float w, float h, float thick, Color col,
           std::vector<u32>& ids) {
    for (float x : {0.f, w})
        ids.push_back(add_board_mesh(target, dim, i, 0, p + Vector3{x, h * .5f, 0}, {thick, h, thick}, col));
    for (float y : {0.f, h})
        ids.push_back(add_board_mesh(target, dim, i, 0, p + Vector3{w * .5f, y, 0}, {w, thick, thick}, col));
}
void refresh_highlight(BoardTarget target, Dimension* dim, int board, const std::vector<PuzzleMove>& moves) {
    auto& s = target.state;
    if (s.highlight_board == board && s.highlight_cell == s.puzzle_cursor &&
        s.highlight_rule == s.puzzle_rule && s.highlight_revision == s.revision)
        return;
    remove_meshes(dim, s.puzzle_highlight);
    s.highlight_board = board;
    s.highlight_cell = s.puzzle_cursor;
    s.highlight_rule = s.puzzle_rule;
    s.highlight_revision = s.revision;
    if (board < 0 || moves.empty())
        return;
    const auto& b = boards()[board];
    const auto& m = moves[s.puzzle_rule % int(moves.size())];
    const auto& r = b.rules[m.rule];
    const auto l = layout(b, s.puzzle_cells[board]);
    const Vector3 start = l.center + Vector3{l.x[m.x], m.y * b.step, b.step * .08f};
    frame(target, dim, board, start, l.x[m.x + r.cw] - l.x[m.x], r.ch * b.step, .007f, group_colors[r.group % 7],
          s.puzzle_highlight);
    if (r.cw != r.rw || r.ch != r.rh) {
        const int rx = m.x + (r.rw > r.cw ? -r.ax : r.ax), ry = m.y + (r.rh > r.ch ? -r.ay : r.ay);
        frame(target, dim, board, l.center + Vector3{l.x[rx], ry * b.step, b.step * .12f},
              l.x[rx + r.rw] - l.x[rx], r.rh * b.step, .004f, WHITE, s.puzzle_highlight);
    }
}
void make_panel(BoardTarget target, Dimension* dim, int i) {
    auto& s = target.state;
    auto& panel = s.puzzle_panels[i];
    remove_meshes(dim, panel);
    auto& sprites = s.puzzle_panel_sprites[i];
    remove_sprites(dim, sprites);
    if (!s.panel_open[i])
        return;
    const auto& b = boards()[i];
    const auto l = layout(b, s.puzzle_cells[i]);
    for (const auto& rule : b.rules) {
        if(rule.panels.size()!=3) continue;
        const auto offset=l.center-b.initial_origin;
        const auto color=group_colors[rule.group%7];
        auto draw = [&](const std::vector<int>& cells,int width,int height,const PanelGrid& grid) {
            const auto origin=grid.origin+offset;
            frame(target,dim,i,origin,grid.step.x*width,grid.step.y*height,.002f,color,panel);
            for(int j=0;j<int(cells.size());++j) {
                const int uid=cells[j];
                if(uid<0) continue;
                const auto p=origin+Vector3{(j%width+.5f)*grid.step.x,(j/width+.5f)*grid.step.y,.25f*grid.step.y};
                const int base=uid%10000;
                if(base>=13 && base<=17)
                    sprites.push_back(board_sprite(target,dim,i,p,{grid.step.x,grid.step.y*.9f},850+base-13,symbol_color(uid)));
                else panel.push_back(symbol_mesh(target,dim,i,uid,p,grid.step.x,grid.step.y));
            }
        };
        draw(rule.check,rule.cw,rule.ch,rule.panels[0]);
        draw(rule.result,rule.rw,rule.rh,rule.panels[1]);
        const auto& arrow=rule.panels[2];
        sprites.push_back(board_sprite(target,dim,i,arrow.origin+offset+Vector3{arrow.step.x*.5f,arrow.step.y*.5f,0},
            arrow.step*.9f,858+int(rule.reversible),color));
    }
}
void make_controls(BoardTarget target, Dimension* dim, int i) {
    auto& s = target.state;
    auto& ids = s.puzzle_controls[i];
    remove_sprites(dim, ids);
    const auto& b = boards()[i];
    if (!b.show_rules)
        return;
    const auto l = layout(b, s.puzzle_cells[i]);
    for (int side = 0; side < int(b.buttons.size()); ++side) {
        const Vector3 center = b.buttons[side] + l.center - b.initial_origin;
        const bool open = side ? s.second_toggle[i] : s.panel_open[i];
        ids.push_back(board_sprite(target, dim, i, center, {.12f, .12f}, 855 + int(open),
                                   open ? Color{255, 0, 0, 255} : Color{0, 255, 0, 255}));
    }
}

struct BoardHit {
    int board = -1, cell = -1, control = -1;
};
BoardHit pick(DemoApp* app, const InteractionRay& hit) {
    const auto& s = app->structure_x;
    auto* dim = world_get_dimension(&app->world, hit.origin.dimension);
    if (!dim || structure_x_puzzle_level() < 0 || hit.origin.dimension != app->structure_dimensions[structure_x_puzzle_level()])
        return {};
    BoardHit result{};
    float nearest = hit.distance + .002f;
    WorldPos zero{};
    zero.dimension = hit.origin.dimension;
    const auto org = world_delta_meters(hit.origin, zero, dim->chunk_size_m);
    for (int i = 0; i < int(boards().size()); ++i) {
        const auto& b = boards()[i];
        if (hit.hit && hit.sprite_id != invalid_id) {
            const auto& controls = s.puzzle_controls[i];
            auto button = std::find(controls.begin(), controls.end(), hit.sprite_id);
            if (button != controls.end())
                return {i, -1, int(button - controls.begin())};
            const auto& pieces = s.puzzle_symbol_sprites[i];
            auto piece = std::find(pieces.begin(), pieces.end(), hit.sprite_id);
            if (piece != pieces.end())
                return {i, int(piece - pieces.begin()), -1};
        }
        if (hit.hit && hit.mesh_id != invalid_id) {
            const auto& pieces = s.puzzle_symbol_meshes[i];
            auto piece = std::find(pieces.begin(), pieces.end(), hit.mesh_id);
            if (piece != pieces.end())
                return {i, int(piece - pieces.begin()), -1};
        }
        if (b.rules.empty())
            continue;
        const auto l = layout(b, s.puzzle_cells[i]);
        const Matrix inv = MatrixInvert(board_pose(i));
        const auto o = Vector3Transform(org, inv);
        const auto d = Vector3Transform(org + hit.direction, inv) - o;
        if (std::abs(d.z) < 1e-5f)
            continue;
        const float t = (l.center.z - o.z) / d.z;
        if (t <= 0 || t > nearest)
            continue;
        const auto p = o + d * t - l.center;
        int x = int(std::upper_bound(l.x.begin(), l.x.end(), p.x) - l.x.begin()) - 1;
        int y = int(std::floor(p.y / b.step));
        if (!symbol_board_contains(b, x, y))
            continue;
        nearest = t;
        result = {i, y * b.width + x, -1};
    }
    return result;
}
} // namespace
namespace {
void add_grid_ticks(BoardTarget target, Dimension* dim, int board, const GridLayout& l) {
    const auto& b = boards()[board];
    MeshGeometry batch{};
    auto flush = [&] {
        if (!batch.vertex_count)
            return;
        const auto id = dimension_add_geometry(dim, batch);
        if (auto* g = arena_get(&dim->geometries, id))
            g->lod_geometry = id;
        const Matrix pose = board_pose(board);
        MeshInstance m{};
        m.geometry = id;
        m.origin =
            make_world_pos(target.id, Vector3Transform(l.center, pose), dim->chunk_size_m);
        m.se3 = pose;
        m.se3.m12 = m.se3.m13 = m.se3.m14 = 0;
        m.lit = false;
        m.draw_edges = false;
        m.color = {184, 201, 222, 255};
        m.bounds_radius = Vector3Length({l.x.back(), b.step * b.height, b.step * b.depth}) + .02f;
        dimension_add_mesh(dim, m);
        batch = {};
    };
    auto strip = [&](Vector3 start, Vector3 end, Vector3 side) {
        if (batch.vertex_count + 4 > max_vertices_per_geometry)
            flush();
        const u16 v = static_cast<u16>(batch.vertex_count);
        for (auto point : {start - side, end - side, end + side, start + side})
            batch.vertices[batch.vertex_count++] = point;
        auto add = [&](int a, int b, int c) {
            batch.triangles[batch.triangle_count++] = {u16(v + a), u16(v + b), u16(v + c)};
        };
        add(0, 1, 2);
        add(2, 3, 0);
        add(2, 1, 0);
        add(0, 3, 2);
    };
    const float arm = b.step * .155f, half = b.step * .024f;
    const int depth = b.depth > 1 ? b.depth : 0;
    for (int z = 0; z <= depth; ++z)
        for (int y = 0; y <= b.height; ++y)
            for (int x = 0; x <= b.width; ++x) {
                const Vector3 pos{l.x[x], y * b.step, z * b.step};
                strip(pos - Vector3{x ? arm : 0.f, 0, 0}, pos + Vector3{x < b.width ? arm : 0.f, 0, 0},
                      {0, half, 0});
                strip(pos - Vector3{0, y ? arm : 0.f, 0}, pos + Vector3{0, y < b.height ? arm : 0.f, 0},
                      {half, 0, 0});
                if (depth)
                    strip(pos - Vector3{0, 0, z ? arm : 0.f}, pos + Vector3{0, 0, z < depth ? arm : 0.f},
                          {half, 0, 0});
            }
    flush();
}
} // namespace
MeshGeometry structure_x_puzzle_piece(u32 shape) {
    if (shape == 1) return checker_uvs(make_sphere_geometry(), true);
    if (shape == 2) return checker_uvs(cylinder_piece(), false);
    return checker_uvs(make_box_geometry("symbol tile", {1, 1, 1}), false);
}
static void build_boards(BoardTarget target, Dimension* dim) {
    auto& s = target.state;
    structure_x_puzzles_init(&s);
    for (u32 i = 0; i < s.puzzle_geometry.size(); ++i)
        s.puzzle_geometry[i] = dimension_add_geometry(dim, structure_x_puzzle_piece(i));
    for (auto id : s.puzzle_geometry)
        arena_get(&dim->geometries, id)->lod_geometry = id;
    for (int i = 0; i < int(boards().size()); ++i) {
        const auto& b = boards()[i];
        auto l = layout(b, s.puzzle_cells[i]);
        if (b.tics)
            add_grid_ticks(target, dim, i, l);
        s.puzzle_symbol_meshes[i].clear();
        s.drawn_puzzle_cells[i].clear();
        s.puzzle_panels[i].clear();
        s.puzzle_controls[i].clear();
        s.puzzle_panel_sprites[i].clear();
        s.puzzle_symbol_sprites[i].clear();
        update_pieces(target, dim, i);
        make_controls(target, dim, i);
        make_panel(target, dim, i);
    }
    s.puzzle_highlight.clear();
    s.highlight_board = -1;
}
void structure_x_puzzles_build(DemoApp* app, Dimension* dim) {
    build_boards(app, dim);
}
void structure_x_puzzle_template(Dimension* dim, u32 id) {
    StructureXState initial;
    build_boards({initial, id}, dim);
}
bool structure_puzzle_validate_target(DemoApp* app, int level, const std::string& action,
                                      const InteractionRay& ray) {
    if (!app || level < 0 || level != structure_x_puzzle_level())
        return false;
    auto* dim = world_get_dimension(&app->world, app->structure_dimensions[level]);
    if (!dim)
        return false;
    std::istringstream in(action);
    std::string kind, command;
    int i = -1, cell = -1;
    if (!(in >> kind >> i >> command) || kind != "board")
        return false;
    auto target = pick(app, ray);
    return target.board == i && target.control < 0 &&
           (command != "move" || ((in >> cell) && target.cell == cell));
}
void structure_x_puzzles_update(DemoApp* app, Dimension* dim, const InteractionRay& hit, bool use) {
    auto& s = app->structure_x;
    for (int i = 0; i < int(boards().size()); ++i)
        update_pieces(app, dim, i);
    const auto target = pick(app, hit);
    const int i = target.board;
    s.hovered_puzzle = i;
    if (i < 0) {
        refresh_highlight(app, dim, -1, {});
        return;
    }
    if (target.control >= 0) {
        if (use) {
            if (target.control == 0)
                s.panel_open[i] = !s.panel_open[i];
            else
                s.second_toggle[i] = !s.second_toggle[i];
            make_controls(app, dim, i);
            make_panel(app, dim, i);
        }
        refresh_highlight(app, dim, -1, {});
        return;
    }
    if (s.highlight_board != i || s.puzzle_cursor != target.cell)
        s.puzzle_rule = 0;
    s.puzzle_cursor = target.cell;
    auto moves = structure_x_puzzle_moves(s, i, s.puzzle_cursor);
    const float wheel = app->actions.wheel;
    if (wheel && app->actions.wheel_shift)
        board_action(app, i, wheel > 0 ? "redo" : "undo");
    else if (!moves.empty()) {
        const int n = int(moves.size());
        s.puzzle_rule = (s.puzzle_rule + (wheel < 0) - (wheel > 0) + n) % n;
        if (use)
            board_action(app, i, "move");
    }
    if (s.drawn_puzzle_cells[i] != s.puzzle_cells[i]) {
        update_pieces(app, dim, i);
        make_controls(app, dim, i);
        make_panel(app, dim, i);
        moves = structure_x_puzzle_moves(s, i, s.puzzle_cursor);
        s.puzzle_rule = 0;
    }
    refresh_highlight(app, dim, i, moves);
}
} // namespace ol
