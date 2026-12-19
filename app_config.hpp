#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace app_cfg {
constexpr uint32_t MAX_CELL_ROW = 1000000;
constexpr uint32_t MAX_CELL_COL = 16384;
constexpr uint32_t WIN_ROWS = 20;
constexpr uint32_t WIN_COLS = 10;
constexpr size_t MAX_OP_CELLS = 2000000;
constexpr size_t UNDO_LIMIT = 100;

inline uint32_t clamp_row(uint32_t r) { return std::min(r, MAX_CELL_ROW - 1); }
inline uint32_t clamp_col(uint32_t c) { return std::min(c, MAX_CELL_COL - 1); }
} // namespace app_cfg

enum class ProfileMode { Off = 0, Weight, Depth, Spatial };
