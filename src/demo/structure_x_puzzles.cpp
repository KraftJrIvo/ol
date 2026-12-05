#include "demo/structure_x_puzzles.h"
#include "demo/demo.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace ol {
namespace {
struct Rule {
    int cw, ch, rw, rh, ax, ay, group;
    std::vector<int> check, result;
};
struct Board {
    const char* name;
    int width, height, depth;
    std::vector<int> initial;
    std::vector<Rule> rules;
};
const Board boards[] = {
#include "demo/structure_x_boards.inl"
};
struct Shape {
    int w, h;
};
Shape footprint(int symbol) {
    if (symbol % 10000 == 3)
        return {2, 2};
    if (symbol % 10000 == 4)
        return ((symbol / 10000000) % 4 == 2) ? Shape{2, 1} : Shape{1, 2};
    return {1, 1};
}
bool inside(const Board& b, int x, int y) { return x >= 0 && y >= 0 && x < b.width && y < b.height; }
// Cells store the anchor of each piece. This lookup also covers the rest of a
// two-cell cylinder or a two-by-two cube.
int owner(const Board& b, const std::vector<int>& cells, int x, int y) {
    if (!inside(b, x, y))
        return -1;
    for (int dy = 0; dy <= 1; ++dy)
        for (int dx = 0; dx <= 1; ++dx) {
            if (x < dx || y < dy)
                continue;
            int index = (y - dy) * b.width + x - dx;
            int symbol = cells[index];
            if (symbol >= 0 && dx < footprint(symbol).w && dy < footprint(symbol).h)
                return index;
        }
    return -1;
}
bool push(const Board& b, std::vector<int>& cells, int index, int dx, int dy) {
    const int symbol = cells[index], x = index % b.width + dx, y = index / b.width + dy;
    Shape size = footprint(symbol);
    if (!inside(b, x, y) || !inside(b, x + size.w - 1, y + size.h - 1))
        return false;
    cells[index] = -1;
    for (int j = 0; j < size.h; ++j)
        for (int i = 0; i < size.w; ++i) {
            const int blocker = owner(b, cells, x + i, y + j);
            if (blocker >= 0 && !push(b, cells, blocker, dx, dy))
                return false;
        }
    cells[y * b.width + x] = symbol;
    return true;
}
bool rewrite(const Board& b, const Rule& rule, int x, int y, std::vector<int>& cells) {
    const int rx = x + (rule.rw > rule.cw ? -rule.ax : rule.ax);
    const int ry = y + (rule.rh > rule.ch ? -rule.ay : rule.ay);
    if (!inside(b, x, y) || !inside(b, x + rule.cw - 1, y + rule.ch - 1) || !inside(b, rx, ry) ||
        !inside(b, rx + rule.rw - 1, ry + rule.rh - 1))
        return false;
    int capture[2]{-1, -1};
    std::vector<int> remove;
    for (int j = 0; j < rule.ch; ++j)
        for (int i = 0; i < rule.cw; ++i) {
            const int expected = rule.check[j * rule.cw + i];
            const int k = owner(b, cells, x + i, y + j), index = (y + j) * b.width + x + i;
            if (expected >= 0) {
                if (k != index || cells[k] != expected)
                    return false;
                remove.push_back(k);
            } else if (expected == -1) {
                if (k >= 0 && std::find(remove.begin(), remove.end(), k) == remove.end())
                    return false;
            } else if (std::find(rule.result.begin(), rule.result.end(), -3) != rule.result.end()) {
                if (k < 0)
                    return false;
                capture[-2 - expected] = cells[k];
                remove.push_back(k);
            }
        }
    for (int index : remove)
        cells[index] = -1;
    // Make room from the edge nearest the match. push() follows an entire
    // piece around its footprint and propagates through a chain until free.
    for (int j = 0; j < rule.rh; ++j)
        for (int i = 0; i < rule.rw; ++i) {
            const int xx = rx + i, yy = ry + j;
            const int dx = xx < x ? -1 : (xx >= x + rule.cw ? 1 : 0);
            const int dy = yy < y ? -1 : (yy >= y + rule.ch ? 1 : 0);
            int k = owner(b, cells, xx, yy);
            if (k >= 0 && (dx || dy) && !push(b, cells, k, dy ? 0 : dx, dy))
                return false;
        }
    for (int j = 0; j < rule.rh; ++j)
        for (int i = 0; i < rule.rw; ++i) {
            int symbol = rule.result[j * rule.rw + i];
            if (symbol <= -2)
                symbol = capture[-2 - symbol];
            if (symbol < 0)
                continue;
            const int xx = rx + i, yy = ry + j;
            const Shape size = footprint(symbol);
            if (!inside(b, xx + size.w - 1, yy + size.h - 1))
                return false;
            for (int sy = 0; sy < size.h; ++sy)
                for (int sx = 0; sx < size.w; ++sx)
                    if (owner(b, cells, xx + sx, yy + sy) >= 0)
                        return false;
            cells[yy * b.width + xx] = symbol;
        }
    return true;
}
} // namespace
void structure_x_puzzles_init(StructureXState* state) {
    for (int i = 0; i < 8; ++i)
        if (state->puzzle_cells[i].size() != boards[i].initial.size())
            state->puzzle_cells[i] = boards[i].initial;
}
std::vector<PuzzleMove> structure_x_puzzle_moves(const StructureXState& state, int board, int cell) {
    std::vector<PuzzleMove> moves;
    if (board < 0 || board >= 8)
        return moves;
    const Board& b = boards[board];
    if (cell < 0 || cell >= b.width * b.height || state.puzzle_cells[board].size() != b.initial.size())
        return moves;
    for (int r = 0; r < static_cast<int>(b.rules.size()); ++r) {
        const Rule& rule = b.rules[r];
        for (int j = 0; j < rule.ch; ++j)
            for (int i = 0; i < rule.cw; ++i) {
                const int x = cell % b.width - i, y = cell / b.width - j;
                auto next = state.puzzle_cells[board];
                if (rewrite(b, rule, x, y, next) && next != state.puzzle_cells[board])
                    moves.push_back({r, x, y, std::move(next)});
            }
    }
    return moves;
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
    if (board < 0 || board >= 8)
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
    if (level != 5 || !(input >> kind >> i >> command) || kind != "board" || i < 0 || i >= 8)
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
    if (!demo_request_structure_action(app, 5, action))
        structure_puzzle_apply_remote(app, 5, action);
}
} // namespace
namespace {
constexpr float cell_scale[] = {.125f, .25f, .125f, .125f, .1f, .1f, .1f, .1f};
constexpr Color group_colors[] = {RAYWHITE, RED, LIME, {100, 149, 237, 255}, VIOLET, SKYBLUE, ORANGE};
constexpr const char* words[] = {"One", "+", "Two", "=", "Three"};
Color symbol_color(int uid) { return group_colors[(uid / 10000) % 1000 % 7]; }
Matrix board_pose(int i) { return structure_x_authored_transform(5, boards[i].name); }
Vector3 cell_offset(int i) { return i == 4 ? Vector3{-1, 0, 0} : Vector3{}; }
MeshGeometry round_piece() {
    MeshGeometry g{};
    int rings = 5, sides = 12;
    for (int j = 0; j <= rings; ++j)
        for (int i = 0; i < sides; ++i) {
            const float a = PI * j / rings, b = 2 * PI * i / sides;
            g.vertices[g.vertex_count++] = {.5f * std::sin(a) * std::cos(b), .5f * std::cos(a),
                                            .5f * std::sin(a) * std::sin(b)};
        }
    for (int j = 0; j < rings; ++j)
        for (int i = 0; i < sides; ++i) {
            const u16 a = j * sides + i, b = j * sides + (i + 1) % sides, c = a + sides, d = b + sides;
            if (j > 0)
                g.triangles[g.triangle_count++] = {a, b, c};
            if (j + 1 < rings)
                g.triangles[g.triangle_count++] = {c, b, d};
        }
    return g;
}
MeshGeometry letter_piece() {
    MeshGeometry g{};
    g.vertex_count = 4;
    g.triangle_count = 4;
    g.has_uvs = true;
    g.vertices[0] = {-.5f, -.5f, 0};
    g.vertices[1] = {.5f, -.5f, 0};
    g.vertices[2] = {.5f, .5f, 0};
    g.vertices[3] = {-.5f, .5f, 0};
    g.triangles[0] = {0, 1, 2};
    g.triangles[1] = {2, 3, 0};
    g.triangles[2] = {2, 1, 0};
    g.triangles[3] = {0, 3, 2};
    constexpr Vector2 uv[] = {{0, 1}, {1, 1}, {1, 0}, {0, 0}};
    for (int i = 0; i < 4; ++i) {
        auto t = g.triangles[i];
        g.triangle_uvs[i].uv = {uv[t.a], uv[t.b], uv[t.c]};
    }
    return g;
}
u32 add_board_mesh(DemoApp* app, Dimension* dim, int i, int shape, Vector3 center, Vector3 sizes, Color color,
                   u32 texture = invalid_id) {
    Matrix pose = board_pose(i);
    const auto origin = Vector3Transform(center + cell_offset(i), pose);
    pose.m12 = pose.m13 = pose.m14 = 0;
    MeshInstance m{};
    m.geometry = app->structure_x.puzzle_geometry[shape];
    m.origin = make_world_pos(app->structure_dimensions[5], origin, dim->chunk_size_m);
    m.se3 = MatrixMultiply(MatrixScale(sizes.x, sizes.y, sizes.z), pose);
    m.color = color;
    m.lit = false;
    m.draw_edges = false;
    m.bounds_radius = .5f * Vector3Length(sizes);
    m.texture_id = texture;
    std::snprintf(m.name, sizeof(m.name), "symbol board %s", boards[i].name);
    return dimension_add_mesh(dim, m);
}
void update_pieces(DemoApp* app, Dimension* dim, int i) {
    auto& state = app->structure_x;
    if (state.drawn_puzzle_cells[i] == state.puzzle_cells[i])
        return;
    for (const auto id : state.puzzle_symbol_meshes[i])
        dimension_remove_mesh(dim, id);
    auto& pieces = state.puzzle_symbol_meshes[i];
    pieces.clear();
    const auto& b = boards[i];
    const float scale = cell_scale[i];
    for (int index = 0; index < static_cast<int>(state.puzzle_cells[i].size()); ++index) {
        const int uid = state.puzzle_cells[i][index];
        if (uid < 0)
            continue;
        const int base = uid % 10000;
        const Shape size = footprint(uid);
        const int layer = index / (b.width * b.height);
        const float x = (index % b.width + size.w * .5f) * scale;
        const float y = ((index / b.width) % b.height + size.h * .5f) * scale;
        const bool word = base >= 13 && base <= 17;
        const float diameter = (base == 1 ? .44f : .82f) * scale;
        const Vector3 extent{diameter * size.w, diameter * size.h, diameter};
        const float z = b.depth > 1 ? (layer + .5f) * scale : scale * .25f;
        pieces.push_back(add_board_mesh(app, dim, i, word ? 2 : (base == 0 || base == 1 || base == 4 ? 1 : 0),
                                        {x, y, z}, extent, symbol_color(uid),
                                        word ? 850 + base - 13 : invalid_id));
    }
    state.drawn_puzzle_cells[i] = state.puzzle_cells[i];
}
int pointed_board(Vector3 eye, Vector3 forward, int* cell) {
    int selected = -1;
    float nearest = 3.f;
    for (int i = 0; i < 8; ++i) {
        const Matrix inv = MatrixInvert(board_pose(i));
        const Vector3 org = Vector3Transform(eye, inv) - cell_offset(i);
        const Vector3 dir = Vector3Transform(eye + forward, inv) - Vector3Transform(eye, inv);
        if (std::fabs(dir.z) < .0001f)
            continue;
        const float t = (cell_scale[i] * .25f - org.z) / dir.z;
        if (t <= 0 || t >= nearest)
            continue;
        const auto p = org + dir * t;
        int x = static_cast<int>(std::floor(p.x / cell_scale[i])),
            y = static_cast<int>(std::floor(p.y / cell_scale[i]));
        if (inside(boards[i], x, y)) {
            nearest = t;
            selected = i;
            *cell = y * boards[i].width + x;
        }
    }
    return selected;
}
void draw_cells(const std::vector<int>& cells, int w, int h, Vector2 pos, float scale, int cursor) {
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int index = y * w + x;
            Rectangle tile{pos.x + scale * x, pos.y + scale * (h - 1 - y), scale, scale};
            DrawRectangleRec(tile, index == cursor ? Color{62, 88, 104, 255} : Color{33, 41, 49, 255});
            DrawRectangleLinesEx(tile, 1, {87, 105, 117, 255});
        }
    for (int index = 0; index < w * h; ++index) {
        int uid = cells[index];
        if (uid < 0)
            continue;
        const int base = uid % 10000;
        const Shape s = footprint(uid);
        float cx = pos.x + (index % w + s.w * .5f) * scale, cy = pos.y + (h - index / w - s.h * .5f) * scale;
        Color color = symbol_color(uid);
        if (base >= 13 && base <= 17) {
            int fs = std::max(8, static_cast<int>(scale * .34f));
            DrawText(words[base - 13], static_cast<int>(cx - MeasureText(words[base - 13], fs) * .5f),
                     static_cast<int>(cy - fs * .5f), fs, color);
        } else if (base == 0 || base == 1)
            DrawCircleV({cx, cy}, scale * (base == 0 ? .34f : .19f), color);
        else {
            Rectangle r{cx - (s.w - .24f) * scale * .5f, cy - (s.h - .24f) * scale * .5f, (s.w - .24f) * scale,
                        (s.h - .24f) * scale};
            DrawRectangleRounded(r, base == 4 ? .75f : .08f, 8, color);
        }
    }
}
} // namespace

void register_puzzle_textures(RenderState* renderer) {
    const auto font = GetFontDefault();
    for (int i = 0; i < 5; ++i) {
        Image img = GenImageColor(128, 64, {16, 22, 31, 255});
        const float h = 30;
        const auto size = MeasureTextEx(font, words[i], h, 1);
        ImageDrawTextEx(&img, font, words[i], {(128 - size.x) / 2, (64 - h) / 2}, h, 1, WHITE);
        int bytes = 0;
        auto* data = ExportImageToMemory(img, ".png", &bytes);
        if (data) {
            renderer_register_texture(renderer, 850 + i, data, bytes);
            MemFree(data);
        }
        UnloadImage(img);
    }
}
void structure_x_puzzles_build(DemoApp* app, Dimension* dim) {
    auto& s = app->structure_x;
    structure_x_puzzles_init(&s);
    s.puzzle_geometry = {dimension_add_geometry(dim, make_box_geometry("symbol tile", {1, 1, 1})),
                         dimension_add_geometry(dim, round_piece()),
                         dimension_add_geometry(dim, letter_piece())};
    for (auto id : s.puzzle_geometry)
        arena_get(&dim->geometries, id)->lod_geometry = id;
    for (int i = 0; i < 8; ++i) {
        const auto& b = boards[i];
        const float step = cell_scale[i], w = b.width * step, h = b.height * step;
        // Each board occupies its authored grid frame. Both faces accept input.
        add_board_mesh(app, dim, i, 0, {w * .5f, h * .5f, -.009f}, {w + .02f, h + .02f, .012f},
                       {40, 51, 58, 255});
        for (int x = 0; x <= b.width; ++x)
            add_board_mesh(app, dim, i, 0, {x * step, h * .5f, 0}, {.003f, h, .003f}, {120, 135, 143, 255});
        for (int y = 0; y <= b.height; ++y)
            add_board_mesh(app, dim, i, 0, {w * .5f, y * step, 0}, {w, .003f, .003f}, {120, 135, 143, 255});
        s.drawn_puzzle_cells[i].clear();
        s.puzzle_symbol_meshes[i].clear();
        update_pieces(app, dim, i);
    }
}
void structure_x_puzzles_update(DemoApp* app, Dimension* dim, Vector3 eye, Vector3 forward, float) {
    auto& s = app->structure_x;
    for (int i = 0; i < 8; ++i)
        update_pieces(app, dim, i);
    int hovered_cell = 0;
    s.hovered_puzzle = pointed_board(eye, forward, &hovered_cell);
    if (s.active_puzzle < 0 && s.hovered_puzzle >= 0)
        s.prompt = "Symbol grid   E inspect   Click apply   Wheel change rule";
    if (s.puzzle_input_frame == app->input_frame || !IsWindowReady())
        return;
    s.puzzle_input_frame = app->input_frame;
    const bool modal = s.active_puzzle >= 0;
    if (modal && (IsKeyPressed(KEY_ESCAPE) || IsKeyPressed(KEY_E))) {
        s.active_puzzle = -1;
        return;
    }
    const int i = modal ? s.active_puzzle : s.hovered_puzzle;
    if (i < 0)
        return;
    const auto& b = boards[i];
    const int previous = s.puzzle_cursor;
    if (!modal) {
        s.puzzle_cursor = hovered_cell;
        if (IsKeyPressed(KEY_E)) {
            s.active_puzzle = i;
            s.puzzle_rule = 0;
            return;
        }
    } else {
        const int dx = IsKeyPressed(KEY_RIGHT) - IsKeyPressed(KEY_LEFT);
        const int dy = IsKeyPressed(KEY_UP) - IsKeyPressed(KEY_DOWN);
        s.puzzle_cursor = std::clamp(s.puzzle_cursor % b.width + dx, 0, b.width - 1) +
                          b.width * std::clamp(s.puzzle_cursor / b.width + dy, 0, b.height - 1);
    }
    if (s.puzzle_cursor != previous)
        s.puzzle_rule = 0;
    auto moves = structure_x_puzzle_moves(s, i, s.puzzle_cursor);
    const float wheel = GetMouseWheelMove();
    if (!moves.empty()) {
        int count = static_cast<int>(moves.size());
        const int shift = (wheel < 0) - (wheel > 0) + IsKeyPressed(KEY_TAB);
        s.puzzle_rule = (s.puzzle_rule + shift + count) % count;
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ||
            (modal && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE))))
            board_action(app, i, "move");
    }
    if (IsKeyPressed(KEY_Z))
        board_action(app, i, IsKeyDown(KEY_LEFT_SHIFT) ? "redo" : "undo");
    if (IsKeyPressed(KEY_Y))
        board_action(app, i, "redo");
    update_pieces(app, dim, i);
}
void structure_x_puzzles_draw(DemoApp* app) {
    auto& s = app->structure_x;
    const int i = s.active_puzzle;
    if (i < 0 || i >= 8)
        return;
    const auto& b = boards[i];
    const float w = static_cast<float>(GetScreenWidth()), h = static_cast<float>(GetScreenHeight());
    const float scale = std::max(4.f, std::min({64.f, (w - 40) / b.width, (h * .55f) / b.height}));
    DrawRectangle(0, 0, GetScreenWidth(), GetScreenHeight(), {14, 21, 28, 243});
    const Vector2 origin{(w - b.width * scale) / 2, h * .15f};
    DrawText(TextFormat("Symbol grid   %s", b.name), static_cast<int>(origin.x), static_cast<int>(h * .07f),
             std::max(14, static_cast<int>(h * .04f)), RAYWHITE);
    draw_cells(s.puzzle_cells[i], b.width, b.height, origin, scale, s.puzzle_cursor);
    auto moves = structure_x_puzzle_moves(s, i, s.puzzle_cursor);
    float y = origin.y + b.height * scale + 12;
    if (!moves.empty()) {
        const auto& move = moves[s.puzzle_rule % static_cast<int>(moves.size())];
        const Rule& r = b.rules[move.rule];
        DrawText(TextFormat("Rule %i/%i", 1 + s.puzzle_rule % static_cast<int>(moves.size()),
                            static_cast<int>(moves.size())),
                 static_cast<int>(origin.x), static_cast<int>(y), 17, group_colors[r.group % 7]);
        float unit = std::min(26.f, (h - y - 64) / std::max(r.ch, r.rh));
        unit = std::max(6.f, unit);
        draw_cells(r.check, r.cw, r.ch, {origin.x, y + 23}, unit, -1);
        DrawText(">", static_cast<int>(origin.x + r.cw * unit + 6), static_cast<int>(y + 23), 18, WHITE);
        draw_cells(r.result, r.rw, r.rh, {origin.x + r.cw * unit + 26, y + 23}, unit, -1);
    } else
        DrawText("No matching rule", static_cast<int>(origin.x), static_cast<int>(y), 17, LIGHTGRAY);
    const char* controls =
        "Arrows  Select     Tab / Wheel  Rule     Enter  Apply     Z / Y  Undo / Redo     Esc  Close";
    const int fs = std::max(9, std::min(18, static_cast<int>(w / 51)));
    DrawText(controls, std::max(2, (GetScreenWidth() - MeasureText(controls, fs)) / 2),
             static_cast<int>(h) - fs - 12, fs, LIGHTGRAY);
}
} // namespace ol
