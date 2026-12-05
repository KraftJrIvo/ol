#pragma once
#include "engine/math.h"
#include <vector>
#include <string>

namespace ol {
struct DemoApp;
struct Dimension;
struct RenderState;
void register_puzzle_textures(RenderState* renderer);
struct StructureXState;

struct PuzzleMove {
    int rule, x, y;
    std::vector<int> result;
};
bool structure_puzzle_apply_remote(DemoApp* app, int level, const std::string& action);
void structure_x_puzzles_init(StructureXState* state);
std::vector<PuzzleMove> structure_x_puzzle_moves(const StructureXState& state, int board, int cell);
bool structure_x_puzzle_apply(StructureXState* state, int board, int cell, int choice);
bool structure_x_puzzle_undo(StructureXState* state, int board, bool redo);
void structure_x_puzzles_build(DemoApp* app, Dimension* dim);
void structure_x_puzzles_update(DemoApp* app, Dimension* dim, Vector3 eye, Vector3 forward, float dt);
void structure_x_puzzles_draw(DemoApp* app);
} // namespace ol
