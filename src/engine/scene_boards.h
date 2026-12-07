#pragma once

#include "engine/math.h"

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ol {

struct BoardPanelGrid {
    Vector3 origin{};
    Vector2 step{};
};
struct BoardRule {
    int cw = 0, ch = 0, rw = 0, rh = 0, ax = 0, ay = 0, group = 0;
    bool reversible = false, shown = false;
    std::vector<BoardPanelGrid> panels;
    std::vector<int> check, result;
};
struct BoardPiecePlacement {
    int cell = 0;
    Vector3 position{};
};
struct BoardFootprint {
    int w = 1, h = 1;
};
struct BoardMove {
    int rule = 0, x = 0, y = 0;
    std::vector<int> result;
};
struct SymbolBoard {
    std::string name;
    int width = 0, height = 0, depth = 1;
    float step = 0.f;
    bool tics = false, centered = false, show_rules = false, dynamic_cells = false;
    int panel_columns = 0;
    std::vector<std::pair<int, float>> widths;
    // Symbols absent from this list occupy one logical cell.
    std::vector<std::pair<int, BoardFootprint>> footprints;
    Vector3 initial_origin{};
    std::vector<Vector3> buttons;
    std::vector<int> initial;
    std::vector<BoardRule> rules;
    std::vector<BoardPiecePlacement> placements;
    std::vector<std::pair<int, std::string>> labels;
};
struct SymbolBoardSet {
    std::string scene;
    std::vector<SymbolBoard> boards;
};
bool read_symbol_boards(std::string_view bytes, SymbolBoardSet &output);
BoardFootprint symbol_board_footprint(const SymbolBoard &board, int symbol);
bool symbol_board_contains(const SymbolBoard &board, int x, int y);
// Rules operate on the front plane. Ownership returns the flat index of a piece's anchor.
int symbol_board_owner(const SymbolBoard &board, const std::vector<int> &cells, int x, int y);
bool symbol_board_matches(const SymbolBoard &board, const std::vector<int> &cells, int rule, int x, int y);
// Apply a rule at its pattern origin. Failure preserves the previous result.
bool symbol_board_rewrite(const SymbolBoard &board, const std::vector<int> &cells, int rule, int x, int y,
                          std::vector<int> &result);
std::vector<BoardMove> symbol_board_moves(const SymbolBoard &board, const std::vector<int> &cells, int cell);
} // namespace ol
