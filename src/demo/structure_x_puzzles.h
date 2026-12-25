#pragma once
#include "engine/scene_boards.h"
#include <string>
#include <vector>

namespace ol {
struct DemoApp;
struct Dimension;
struct RenderState;
struct InteractionRay;
struct StructureXState;
struct MeshGeometry;

using PuzzleMove = BoardMove;
bool structure_puzzle_apply_remote(DemoApp* app, int level, const std::string& action);
int structure_x_puzzle_level();
MeshGeometry structure_x_puzzle_piece(u32 shape);
size_t structure_x_puzzle_cell_count(size_t board);
void structure_x_puzzles_init(StructureXState* state);
std::vector<PuzzleMove> structure_x_puzzle_moves(const StructureXState& state, int board, int cell);
bool structure_x_puzzle_apply(StructureXState* state, int board, int cell, int choice);
bool structure_x_puzzle_undo(StructureXState* state, int board, bool redo);
void structure_x_puzzles_build(DemoApp* app, Dimension* dim);
void structure_x_puzzle_template(Dimension* dim, u32 id);
void structure_x_puzzles_update(DemoApp* app, Dimension* dim, const InteractionRay& hit, bool use);
bool structure_puzzle_validate_target(DemoApp* app, int level, const std::string& action,
                                      const InteractionRay& ray);
} // namespace ol
