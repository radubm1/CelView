#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "app_config.hpp"
#include "bake.hpp"
#include "inference_graph.hpp"
#include "macros.hpp"
#include "regression.hpp"
#include "sheet.hpp"

using CellSnapshot = std::pair<CellCoord, std::string>;

struct UndoEntry {
    bool full = false;
    std::vector<CellSnapshot> changes;
};

struct ClipboardData {
    bool has_internal = false;
    uint32_t src_r = 0, src_c = 0;
    uint32_t rows = 0, cols = 0;
    std::vector<std::vector<std::string>> raw_grid;
    bool is_cut = false;
};

struct EditorState {
    uint32_t cur_r = 0, cur_c = 0;
    uint32_t anchor_r = 0, anchor_c = 0;
    uint32_t view_r0 = 0, view_c0 = 0;
    bool is_mouse_dragging = false;

    char formula_buf[256] = "10";
    bool is_editing_cell = false;
    bool focus_cell_input = false;
    bool move_cursor_to_end = false;
    char cell_edit_buf[256] = "";

    ClipboardData clipboard;
    std::string status_msg = "Ready";

    BakedSheet baked_info;
    InferenceGraph inf_graph;
    std::unordered_map<CellCoord, BakedCell> baked_lookup;
    uint32_t max_w = 1, max_d = 1, max_s = 1;
    ProfileMode prof_mode = ProfileMode::Weight;
    size_t last_cells_hash = 0;
    bool force_rebake = true;

    char macro_name_buf[64] = "";
    int selected_macro = 0;
    std::vector<std::string> macro_names;

    char reg_col_x[8] = "A";
    char reg_col_y[8] = "B";
    bool show_reg_window = false;
    RegressionResult current_reg;

    std::vector<UndoEntry> undo_stack;
    std::vector<UndoEntry> redo_stack;

    // Undo / Redo
    CellSnapshot snapshot_coord(const Sheet& sheet, CellCoord id) const;
    std::vector<CellSnapshot> snapshot_all(const Sheet& sheet) const;
    void push_undo(UndoEntry e);
    void push_undo_coords(const Sheet& sheet, const std::vector<CellCoord>& ids);
    void restore_full(Sheet& sheet, const std::vector<CellSnapshot>& snap);
    void run_undo_redo(Sheet& sheet, MacroRecorder& recorder, bool undo_dir);

    // Navigation & Selection
    void sync_formula_bar(Sheet& sheet, uint32_t r, uint32_t c);
    void ensure_visible(uint32_t r, uint32_t c);
    void commit_cell_edit(Sheet& sheet, uint32_t r, uint32_t c);
    void select_cell(Sheet& sheet, uint32_t r, uint32_t c, bool extend_selection = false);
    void start_editing(Sheet& sheet, uint32_t r, uint32_t c, const std::string& initial_text = "");

    void get_sel_bounds(uint32_t& r1, uint32_t& c1, uint32_t& r2, uint32_t& c2) const;
    std::vector<CellCoord> selection_coords() const;
    bool selection_too_large() const;

    // Clipboard & Clear
    void perform_copy(Sheet& sheet, bool cut);
    void perform_paste(Sheet& sheet);
    void clear_selection(Sheet& sheet);
};
