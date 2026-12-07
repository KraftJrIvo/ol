#include "engine/scene_boards.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <sstream>

namespace ol {
namespace {
constexpr int max_side = 64;
constexpr int max_cells = 4096;

bool number(std::istream &in, int &out, int lo, int hi) { return bool(in >> out) && out >= lo && out <= hi; }
bool token(std::istream &in, std::string_view expected) {
    std::string found;
    return bool(in >> found) && found == expected;
}
bool name(std::istream &in, std::string &out) {
    return bool(in >> std::quoted(out)) && !out.empty() && out.size() <= 256;
}
bool real(std::istream &in, float &out) {
    return bool(in >> out) && std::isfinite(out) && std::abs(out) <= 1e6f;
}
bool point(std::istream &in, Vector3 &v) { return real(in, v.x) && real(in, v.y) && real(in, v.z); }
bool count(std::istream &in, std::string_view label, int &n, int limit) {
    return token(in, label) && number(in, n, 0, limit);
}
bool flag(std::istream &in, bool &out) {
    int value;
    if (!number(in, value, 0, 1)) return false;
    out = value != 0;
    return true;
}
bool flat_size(std::istream &in, int &w, int &h) {
    int depth;
    return number(in, w, 1, max_side) && number(in, h, 1, max_side) && number(in, depth, 0, 0);
}
bool pattern(std::istream &in, std::vector<int> &values, int n) {
    values.resize(n);
    // Negative values encode empty cells and two capture slots.
    for (int &symbol : values)
        if (!(in >> symbol) || symbol < -3) return false;
    return true;
}
bool read_rule(std::istream &in, BoardRule &rule) {
    int z, n;
    if (!token(in, "rule") || !flat_size(in, rule.cw, rule.ch) || !flat_size(in, rule.rw, rule.rh) ||
        !number(in, rule.ax, -max_side, max_side) || !number(in, rule.ay, -max_side, max_side) ||
        !number(in, z, 0, 0) || !number(in, rule.group, 0, 4096) || !flag(in, rule.reversible) ||
        !flag(in, rule.shown) || !number(in, n, 0, 3) || (n != 0 && n != 3) ||
        !pattern(in, rule.check, rule.cw * rule.ch) || !pattern(in, rule.result, rule.rw * rule.rh))
        return false;
    rule.panels.resize(n);
    for (auto &panel : rule.panels)
        if (!point(in, panel.origin) || !real(in, panel.step.x) || !real(in, panel.step.y) ||
            panel.step.x <= 0 || panel.step.y <= 0)
            return false;
    return true;
}

bool read_board(std::istream &in, SymbolBoard &b) {
    int n;
    if (!token(in, "board") || !name(in, b.name) || !number(in, b.width, 1, max_side) ||
        !number(in, b.height, 1, max_side) || !number(in, b.depth, 0, max_side) || !real(in, b.step) ||
        b.step <= 0 || !flag(in, b.tics) || !flag(in, b.centered) || !flag(in, b.show_rules) ||
        !flag(in, b.dynamic_cells) || !number(in, b.panel_columns, 0, max_side) || !token(in, "origin") ||
        !point(in, b.initial_origin))
        return false;
    b.depth = std::max(1, b.depth);
    const int cells = b.width * b.height * b.depth;
    if (cells > max_cells || !count(in, "widths", n, max_cells)) return false;
    b.widths.resize(n);
    for (auto &[id, width] : b.widths)
        if (!(in >> id) || id < 0 || !real(in, width) || width <= 0) return false;
    if (!count(in, "footprints", n, max_cells)) return false;
    b.footprints.resize(n);
    for (auto &[id, size] : b.footprints)
        if (!(in >> id) || id < 0 || !number(in, size.w, 1, max_side) || !number(in, size.h, 1, max_side))
            return false;
    std::sort(b.footprints.begin(), b.footprints.end(),
              [](const auto &a, const auto &b) { return a.first < b.first; });
    for (int i = 1; i < n; ++i)
        if (b.footprints[i - 1].first == b.footprints[i].first) return false;
    if (!count(in, "buttons", n, 64)) return false;
    b.buttons.resize(n);
    for (auto &button : b.buttons)
        if (!point(in, button)) return false;
    if (!count(in, "pieces", n, cells)) return false;
    b.initial.assign(cells, -1);
    b.placements.resize(n);
    for (auto &p : b.placements) {
        int x, y, z, uid;
        if (!number(in, x, 0, b.width - 1) || !number(in, y, 0, b.height - 1) ||
            !number(in, z, 0, b.depth - 1) || !(in >> uid) || uid < 0 || !point(in, p.position))
            return false;
        p.cell = (z * b.height + y) * b.width + x;
        if (b.initial[p.cell] != -1) return false;
        b.initial[p.cell] = uid;
    }
    if (!count(in, "labels", n, max_cells)) return false;
    b.labels.resize(n);
    for (auto &[id, label] : b.labels)
        if (!(in >> id) || id < 0 || !name(in, label)) return false;
    if (!count(in, "rules", n, 256)) return false;
    b.rules.resize(n);
    for (auto &rule : b.rules)
        if (!read_rule(in, rule)) return false;
    return true;
}
} // namespace

bool read_symbol_boards(std::string_view bytes, SymbolBoardSet &output) {
    if (bytes.empty() || bytes.size() > 1024 * 1024) return false;
    std::istringstream in{std::string(bytes)};
    SymbolBoardSet parsed;
    int version, n;
    if (!token(in, "OLBOARDS") || !number(in, version, 2, 2) || !name(in, parsed.scene) ||
        !number(in, n, 1, 64))
        return false;
    parsed.boards.resize(n);
    for (auto &b : parsed.boards)
        if (!read_board(in, b)) return false;
    in >> std::ws;
    if (!in.eof()) return false;
    output = std::move(parsed);
    return true;
}

BoardFootprint symbol_board_footprint(const SymbolBoard &b, int symbol) {
    for (const auto &[id, size] : b.footprints)
        if (id == symbol) return size;
    return {};
}

bool symbol_board_contains(const SymbolBoard &b, int x, int y) {
    return x >= 0 && y >= 0 && x < b.width && y < b.height;
}

namespace {
bool valid_cells(const SymbolBoard &b, const std::vector<int> &cells) {
    return b.width >= 1 && b.width <= max_side && b.height >= 1 && b.height <= max_side && b.depth >= 1 &&
           b.depth <= max_side && cells.size() == size_t(b.width * b.height * b.depth) &&
           cells.size() <= max_cells &&
           std::all_of(b.footprints.begin(), b.footprints.end(), [](const auto &entry) {
               const auto [w, h] = entry.second;
               return w >= 1 && w <= max_side && h >= 1 && h <= max_side;
           });
}

bool valid_rule(const BoardRule &r) {
    return r.cw > 0 && r.cw <= max_side && r.ch > 0 && r.ch <= max_side && r.rw > 0 && r.rw <= max_side &&
           r.rh > 0 && r.rh <= max_side && r.check.size() == size_t(r.cw * r.ch) &&
           r.result.size() == size_t(r.rw * r.rh) && r.ax >= -max_side && r.ax <= max_side &&
           r.ay >= -max_side && r.ay <= max_side;
}

BoardFootprint max_footprint(const SymbolBoard &b) {
    BoardFootprint limit;
    for (const auto &[id, size] : b.footprints) {
        limit.w = std::max(limit.w, size.w);
        limit.h = std::max(limit.h, size.h);
    }
    return limit;
}

int owner(const SymbolBoard &b, BoardFootprint limit, const std::vector<int> &cells, int x, int y) {
    if (!symbol_board_contains(b, x, y)) return -1;
    for (int dy = 0; dy <= y && dy < limit.h; ++dy)
        for (int dx = 0; dx <= x && dx < limit.w; ++dx) {
            const int anchor = (y - dy) * b.width + x - dx;
            if (cells[anchor] < 0) continue;
            const auto size = symbol_board_footprint(b, cells[anchor]);
            if (dx < size.w && dy < size.h) return anchor;
        }
    return -1;
}

bool push(const SymbolBoard &b, BoardFootprint limit, std::vector<int> &cells, int index, int dx, int dy) {
    const int symbol = cells[index], x = index % b.width + dx, y = index / b.width + dy;
    BoardFootprint size = symbol_board_footprint(b, symbol);
    if (!symbol_board_contains(b, x, y) || !symbol_board_contains(b, x + size.w - 1, y + size.h - 1))
        return false;
    cells[index] = -1;
    for (int j = 0; j < size.h; ++j)
        for (int i = 0; i < size.w; ++i) {
            const int blocker = owner(b, limit, cells, x + i, y + j);
            if (blocker >= 0 && !push(b, limit, cells, blocker, dx, dy)) return false;
        }
    cells[y * b.width + x] = symbol;
    return true;
}
struct BoardMatch {
    int capture[2]{-1, -1};
    std::vector<int> remove;
};

bool match_pattern(const SymbolBoard &b, BoardFootprint limit, const std::vector<int> &cells,
                   const BoardRule &rule, int x, int y, BoardMatch &match) {
    if (!symbol_board_contains(b, x, y) || !symbol_board_contains(b, x + rule.cw - 1, y + rule.ch - 1))
        return false;
    const bool capture_pair = std::find(rule.result.begin(), rule.result.end(), -3) != rule.result.end();
    for (int j = 0; j < rule.ch; ++j)
        for (int i = 0; i < rule.cw; ++i) {
            const int expected = rule.check[j * rule.cw + i];
            const int k = owner(b, limit, cells, x + i, y + j), index = (y + j) * b.width + x + i;
            if (expected >= 0) {
                if (k != index || cells[k] != expected) return false;
                match.remove.push_back(k);
            } else if (expected == -1) {
                if (k >= 0 && std::find(match.remove.begin(), match.remove.end(), k) == match.remove.end())
                    return false;
            } else if (expected < -3) {
                return false;
            } else if (capture_pair) {
                if (k < 0) return false;
                match.capture[-2 - expected] = cells[k];
                match.remove.push_back(k);
            }
        }
    return true;
}

bool rewrite(const SymbolBoard &b, BoardFootprint limit, const std::vector<int> &input, const BoardRule &rule,
             int x, int y, std::vector<int> &result) {
    if (!symbol_board_contains(b, x, y)) return false;
    const int rx = x + (rule.rw > rule.cw ? -rule.ax : rule.ax);
    const int ry = y + (rule.rh > rule.ch ? -rule.ay : rule.ay);
    BoardMatch match;
    if (!symbol_board_contains(b, rx, ry) || !symbol_board_contains(b, rx + rule.rw - 1, ry + rule.rh - 1) ||
        !match_pattern(b, limit, input, rule, x, y, match))
        return false;
    auto cells = input;
    for (int index : match.remove)
        cells[index] = -1;
    // Make room from the edge nearest the match. push() follows an entire
    // piece around its footprint and propagates through a chain until free.
    for (int j = 0; j < rule.rh; ++j)
        for (int i = 0; i < rule.rw; ++i) {
            const int xx = rx + i, yy = ry + j;
            const int dx = xx < x ? -1 : (xx >= x + rule.cw ? 1 : 0);
            const int dy = yy < y ? -1 : (yy >= y + rule.ch ? 1 : 0);
            int k = owner(b, limit, cells, xx, yy);
            if (k >= 0 && (dx || dy) && !push(b, limit, cells, k, dy ? 0 : dx, dy)) return false;
        }
    for (int j = 0; j < rule.rh; ++j)
        for (int i = 0; i < rule.rw; ++i) {
            int symbol = rule.result[j * rule.rw + i];
            if (symbol < -3) return false;
            if (symbol <= -2) symbol = match.capture[-2 - symbol];
            if (symbol < 0) continue;
            const int xx = rx + i, yy = ry + j;
            const BoardFootprint size = symbol_board_footprint(b, symbol);
            if (!symbol_board_contains(b, xx + size.w - 1, yy + size.h - 1)) return false;
            for (int sy = 0; sy < size.h; ++sy)
                for (int sx = 0; sx < size.w; ++sx)
                    if (owner(b, limit, cells, xx + sx, yy + sy) >= 0) return false;
            cells[yy * b.width + xx] = symbol;
        }
    result = std::move(cells);
    return true;
}
} // namespace

int symbol_board_owner(const SymbolBoard &b, const std::vector<int> &cells, int x, int y) {
    return valid_cells(b, cells) ? owner(b, max_footprint(b), cells, x, y) : -1;
}

bool symbol_board_matches(const SymbolBoard &b, const std::vector<int> &cells, int rule, int x, int y) {
    if (!valid_cells(b, cells) || rule < 0 || rule >= int(b.rules.size()) || !valid_rule(b.rules[rule]))
        return false;
    BoardMatch match;
    return match_pattern(b, max_footprint(b), cells, b.rules[rule], x, y, match);
}

bool symbol_board_rewrite(const SymbolBoard &b, const std::vector<int> &cells, int rule, int x, int y,
                          std::vector<int> &result) {
    return valid_cells(b, cells) && rule >= 0 && rule < int(b.rules.size()) && valid_rule(b.rules[rule]) &&
           rewrite(b, max_footprint(b), cells, b.rules[rule], x, y, result);
}

std::vector<BoardMove> symbol_board_moves(const SymbolBoard &b, const std::vector<int> &cells, int cell) {
    std::vector<BoardMove> moves;
    if (!valid_cells(b, cells) || cell < 0 || cell >= b.width * b.height) return moves;
    const auto limit = max_footprint(b);
    for (int r = 0; r < int(b.rules.size()); ++r) {
        const auto &rule = b.rules[r];
        if (!valid_rule(rule)) continue;
        for (int j = 0; j < rule.ch; ++j)
            for (int i = 0; i < rule.cw; ++i) {
                const int x = cell % b.width - i, y = cell / b.width - j;
                std::vector<int> next;
                if (rewrite(b, limit, cells, rule, x, y, next) && next != cells)
                    moves.push_back({r, x, y, std::move(next)});
            }
    }
    return moves;
}
} // namespace ol
