#include "editor_state.hpp"

#include <algorithm>
#include <cstring>
#include <sstream>

#include "dsl.hpp"
#include "imgui.h"

CellSnapshot EditorState::snapshot_coord(const Sheet& sheet, CellCoord id) const {
    auto it = sheet.cells.find(id);
    return {id, it != sheet.cells.end() ? it->second.raw : std::string()};
}

std::vector<CellSnapshot> EditorState::snapshot_all(const Sheet& sheet) const {
    std::vector<CellSnapshot> v;
    v.reserve(sheet.cells.size());
    for (const auto& [id, data] : sheet.cells) v.push_back({id, data.raw});
    return v;
}

void EditorState::push_undo(UndoEntry e) {
    undo_stack.push_back(std::move(e));
    if (undo_stack.size() > app_cfg::UNDO_LIMIT) undo_stack.erase(undo_stack.begin());
    redo_stack.clear();
}

void EditorState::push_undo_coords(const Sheet& sheet, const std::vector<CellCoord>& ids) {
    UndoEntry e;
    e.changes.reserve(ids.size());
    for (CellCoord id : ids) e.changes.push_back(snapshot_coord(sheet, id));
    push_undo(std::move(e));
}

void EditorState::restore_full(Sheet& sheet, const std::vector<CellSnapshot>& snap) {
    sheet.cells.clear();
    sheet.visiting.clear();
    for (const auto& [id, raw] : snap) {
        sheet.set_cell(static_cast<uint32_t>(id >> 32),
                       static_cast<uint32_t>(id & 0xFFFFFFFFULL), raw);
    }
}

void EditorState::run_undo_redo(Sheet& sheet, MacroRecorder& recorder, bool undo_dir) {
    auto& src = undo_dir ? undo_stack : redo_stack;
    auto& dst = undo_dir ? redo_stack : undo_stack;
    if (src.empty()) return;
    bool was_rec = recorder.active;
    recorder.active = false;

    UndoEntry& e = src.back();
    UndoEntry counterpart;
    counterpart.full = e.full;
    if (e.full) {
        counterpart.changes = snapshot_all(sheet);
        restore_full(sheet, e.changes);
    } else {
        for (const auto& [id, old_raw] : e.changes) {
            counterpart.changes.push_back(snapshot_coord(sheet, id));
            sheet.set_cell(static_cast<uint32_t>(id >> 32),
                           static_cast<uint32_t>(id & 0xFFFFFFFFULL), old_raw);
        }
    }
    dst.push_back(std::move(counterpart));
    src.pop_back();
    recorder.active = was_rec;
    status_msg = undo_dir ? "Undo" : "Redo";
}

void EditorState::sync_formula_bar(Sheet& sheet, uint32_t r, uint32_t c) {
    CellCoord id = pack_coord(r, c);
    std::string raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
    std::strncpy(formula_buf, raw.c_str(), sizeof(formula_buf) - 1);
    formula_buf[sizeof(formula_buf) - 1] = '\0';
}

void EditorState::ensure_visible(uint32_t r, uint32_t c) {
    if (r < view_r0) view_r0 = r;
    else if (r >= view_r0 + app_cfg::WIN_ROWS) view_r0 = r - app_cfg::WIN_ROWS + 1;
    if (c < view_c0) view_c0 = c;
    else if (c >= view_c0 + app_cfg::WIN_COLS) view_c0 = c - app_cfg::WIN_COLS + 1;
}

void EditorState::commit_cell_edit(Sheet& sheet, uint32_t r, uint32_t c) {
    CellCoord id = pack_coord(r, c);
    std::string old_raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
    std::string new_raw(cell_edit_buf);
    if (old_raw != new_raw) {
        push_undo_coords(sheet, {id});
        sheet.set_cell(r, c, new_raw);
    }
    sync_formula_bar(sheet, r, c);
    is_editing_cell = false;
}

void EditorState::select_cell(Sheet& sheet, uint32_t r, uint32_t c, bool extend_selection) {
    if (is_editing_cell && (r != cur_r || c != cur_c)) {
        commit_cell_edit(sheet, cur_r, cur_c);
    }
    cur_r = app_cfg::clamp_row(r);
    cur_c = app_cfg::clamp_col(c);
    ensure_visible(cur_r, cur_c);
    if (!extend_selection) {
        anchor_r = cur_r;
        anchor_c = cur_c;
    }
    sync_formula_bar(sheet, cur_r, cur_c);
}

void EditorState::start_editing(Sheet& sheet, uint32_t r, uint32_t c, const std::string& initial_text) {
    cur_r = app_cfg::clamp_row(r);
    cur_c = app_cfg::clamp_col(c);
    anchor_r = cur_r;
    anchor_c = cur_c;
    ensure_visible(cur_r, cur_c);
    is_editing_cell = true;
    focus_cell_input = true;
    move_cursor_to_end = !initial_text.empty();
    std::string start_str = initial_text;
    if (start_str.empty()) {
        CellCoord id = pack_coord(cur_r, cur_c);
        start_str = sheet.cells.count(id) ? sheet.cells[id].raw : "";
    }
    std::strncpy(cell_edit_buf, start_str.c_str(), sizeof(cell_edit_buf) - 1);
    cell_edit_buf[sizeof(cell_edit_buf) - 1] = '\0';
}

void EditorState::get_sel_bounds(uint32_t& r1, uint32_t& c1, uint32_t& r2, uint32_t& c2) const {
    r1 = std::min(cur_r, anchor_r);
    r2 = std::max(cur_r, anchor_r);
    c1 = std::min(cur_c, anchor_c);
    c2 = std::max(cur_c, anchor_c);
}

std::vector<CellCoord> EditorState::selection_coords() const {
    uint32_t r1, c1, r2, c2;
    get_sel_bounds(r1, c1, r2, c2);
    std::vector<CellCoord> ids;
    uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * (c2 - c1 + 1);
    if (area > app_cfg::MAX_OP_CELLS) return ids;
    ids.reserve(static_cast<size_t>(area));
    for (uint32_t r = r1; r <= r2; ++r)
        for (uint32_t c = c1; c <= c2; ++c)
            ids.push_back(pack_coord(r, c));
    return ids;
}

bool EditorState::selection_too_large() const {
    uint32_t r1, c1, r2, c2;
    get_sel_bounds(r1, c1, r2, c2);
    uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * (c2 - c1 + 1);
    return area > app_cfg::MAX_OP_CELLS;
}

void EditorState::perform_copy(Sheet& sheet, bool cut) {
    if (selection_too_large()) {
        status_msg = "Selection too large to copy";
        return;
    }
    uint32_t r1, c1, r2, c2;
    get_sel_bounds(r1, c1, r2, c2);
    clipboard.has_internal = true;
    clipboard.src_r = r1;
    clipboard.src_c = c1;
    clipboard.rows = r2 - r1 + 1;
    clipboard.cols = c2 - c1 + 1;
    clipboard.is_cut = cut;
    clipboard.raw_grid.assign(clipboard.rows, std::vector<std::string>(clipboard.cols, ""));

    if (cut) push_undo_coords(sheet, selection_coords());

    std::ostringstream tsv;
    for (uint32_t r = r1; r <= r2; ++r) {
        for (uint32_t c = c1; c <= c2; ++c) {
            CellCoord id = pack_coord(r, c);
            std::string raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
            clipboard.raw_grid[r - r1][c - c1] = raw;

            tsv << sheet.display_text(r, c);
            if (c < c2) tsv << "\t";

            if (cut) sheet.set_cell(r, c, "");
        }
        if (r < r2) tsv << "\n";
    }
    ImGui::SetClipboardText(tsv.str().c_str());
    if (cut) sync_formula_bar(sheet, cur_r, cur_c);
    status_msg = (cut ? "Cut " : "Copied ") + std::to_string(clipboard.rows) + "x" +
                 std::to_string(clipboard.cols) + " cell(s)";
}

void EditorState::perform_paste(Sheet& sheet) {
    uint32_t dest_r = std::min(cur_r, anchor_r);
    uint32_t dest_c = std::min(cur_c, anchor_c);

    if (clipboard.has_internal) {
        std::vector<CellCoord> affected;
        affected.reserve(static_cast<size_t>(clipboard.rows) * clipboard.cols);
        for (uint32_t i = 0; i < clipboard.rows; ++i)
            for (uint32_t j = 0; j < clipboard.cols; ++j) {
                uint32_t tr = dest_r + i, tc = dest_c + j;
                if (tr < app_cfg::MAX_CELL_ROW && tc < app_cfg::MAX_CELL_COL)
                    affected.push_back(pack_coord(tr, tc));
            }
        push_undo_coords(sheet, affected);

        int dr = static_cast<int>(dest_r) - static_cast<int>(clipboard.src_r);
        int dc = static_cast<int>(dest_c) - static_cast<int>(clipboard.src_c);
        for (uint32_t i = 0; i < clipboard.rows; ++i) {
            for (uint32_t j = 0; j < clipboard.cols; ++j) {
                uint32_t tr = dest_r + i;
                uint32_t tc = dest_c + j;
                if (tr < app_cfg::MAX_CELL_ROW && tc < app_cfg::MAX_CELL_COL) {
                    std::string val = clipboard.raw_grid[i][j];
                    if (!clipboard.is_cut) {
                        val = shift_formula_refs(val, dr, dc);
                    }
                    sheet.set_cell(tr, tc, val);
                }
            }
        }
        if (clipboard.is_cut) clipboard.is_cut = false;
        sync_formula_bar(sheet, cur_r, cur_c);
        status_msg = "Pasted " + std::to_string(clipboard.rows) + "x" + std::to_string(clipboard.cols);
    } else {
        const char* clip_txt = ImGui::GetClipboardText();
        if (clip_txt && clip_txt[0] != '\0') {
            std::vector<std::pair<uint32_t, uint32_t>> targets;
            std::istringstream iss(clip_txt);
            std::string line;
            uint32_t r_off = 0;
            while (std::getline(iss, line) && (dest_r + r_off) < app_cfg::MAX_CELL_ROW) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::istringstream row_ss(line);
                std::string cell_val;
                uint32_t c_off = 0;
                while (std::getline(row_ss, cell_val, '\t') && (dest_c + c_off) < app_cfg::MAX_CELL_COL) {
                    targets.emplace_back(dest_r + r_off, dest_c + c_off);
                    c_off++;
                }
                r_off++;
            }
            std::vector<CellCoord> ids;
            ids.reserve(targets.size());
            for (auto& [r, c] : targets) ids.push_back(pack_coord(r, c));
            push_undo_coords(sheet, ids);
            r_off = 0;
            std::istringstream iss2(clip_txt);
            while (std::getline(iss2, line) && (dest_r + r_off) < app_cfg::MAX_CELL_ROW) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                std::istringstream row_ss(line);
                std::string cell_val;
                uint32_t c_off = 0;
                while (std::getline(row_ss, cell_val, '\t') && (dest_c + c_off) < app_cfg::MAX_CELL_COL) {
                    sheet.set_cell(dest_r + r_off, dest_c + c_off, cell_val);
                    c_off++;
                }
                r_off++;
            }
            sync_formula_bar(sheet, cur_r, cur_c);
			status_msg = "Pasted from OS clipboard";
		}
	}
}
void EditorState::clear_selection(Sheet& sheet) {
	if (selection_too_large()) {
		status_msg = "Selection too large to clear";
		return;
	}
		auto ids = selection_coords();
		push_undo_coords(sheet, ids);
		uint32_t r1, c1, r2, c2;
		get_sel_bounds(r1, c1, r2, c2);
		for (uint32_t r = r1; r <= r2; ++r)
		for (uint32_t c = c1; c <= c2; ++c)
		sheet.set_cell(r, c, "");
		sync_formula_bar(sheet, cur_r, cur_c);
		status_msg = "Cleared selection";
}