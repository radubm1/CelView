#include <algorithm>
#include <cstring>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <windows.h>
#include <gl/GL.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl2.h"

#include "dsl.hpp"
#include "sheet.hpp"
#include "macros.hpp"
#include "regression.hpp"
#include "win32_gl.hpp"

namespace {
constexpr uint32_t MAX_CELL_ROW = 1000000;
constexpr uint32_t MAX_CELL_COL = 16384;
constexpr uint32_t WIN_ROWS = 20;
constexpr uint32_t WIN_COLS = 10;
constexpr size_t MAX_OP_CELLS = 2000000;
constexpr size_t UNDO_LIMIT = 100;

inline uint32_t clamp_row(uint32_t r) { return std::min(r, MAX_CELL_ROW - 1); }
inline uint32_t clamp_col(uint32_t c) { return std::min(c, MAX_CELL_COL - 1); }
} // namespace

int main() {
    WNDCLASSEXW wc = { sizeof(wc), CS_OWNDC, WndProc, 0L, 0L, GetModuleHandle(nullptr),
                       nullptr, nullptr, nullptr, nullptr, L"CelViewClass", nullptr };
    ::RegisterClassExW(&wc);
    HWND hwnd = ::CreateWindowW(wc.lpszClassName, L"CelView + TMP DSL (GUI)",
                                WS_OVERLAPPEDWINDOW, 100, 100, 1100, 700,
                                nullptr, nullptr, wc.hInstance, nullptr);

    if (!CreateDeviceWGL(hwnd, &g_MainWindow)) return 1;
    wglMakeCurrent(g_MainWindow.hDC, g_hRC);
    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    ImGuiStyle& style = ImGui::GetStyle();
    style.Colors[ImGuiCol_Header]        = ImVec4(1.00f, 0.55f, 0.00f, 0.45f);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(1.00f, 0.55f, 0.00f, 0.70f);
    style.Colors[ImGuiCol_HeaderActive]  = ImVec4(1.00f, 0.55f, 0.00f, 0.90f);
    style.Colors[ImGuiCol_Button]        = ImVec4(0.85f, 0.45f, 0.00f, 0.65f);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(1.00f, 0.55f, 0.00f, 0.85f);

    ImGui_ImplWin32_InitForOpenGL(hwnd);
    ImGui_ImplOpenGL2_Init();

    Sheet sheet;
    bool loaded = sheet.load_from_file("autosave.cel");
    MacroRecorder recorder;
    sheet.recorder = &recorder;

    MacroBook<Sheet> macros;
    register_user_macros(macros);
    load_runtime_macros(macros, "user_macros.celmac");

    std::vector<std::string> macro_names = macros.get_names();

    if (!loaded) {
        sheet.set("A:1"_c, "10");
        sheet.set("A:2"_c, "25");
        sheet.set("A:3"_c, "40");
        sheet.set("A:4"_c, "=SUM(A1:A3)");
    }

    uint32_t cur_r = 0, cur_c = 0;
    uint32_t anchor_r = 0, anchor_c = 0;
    uint32_t view_r0 = 0, view_c0 = 0;

    char formula_buf[256] = "10";
    bool is_editing_cell = false;
    bool focus_cell_input = false;
    char cell_edit_buf[256] = "";

    struct ClipboardData {
        bool has_internal = false;
        uint32_t src_r = 0, src_c = 0;
        uint32_t rows = 0, cols = 0;
        std::vector<std::vector<std::string>> raw_grid;
        bool is_cut = false;
    } clipboard;

    std::string status_msg = "Ready";

    char macro_name_buf[64] = "";
    int selected_macro = 0;
    char reg_col_x[8] = "A";
    char reg_col_y[8] = "B";
    bool show_reg_window = false;
    RegressionResult current_reg;

    // ---- Undo / Redo ----
    using CellSnapshot = std::pair<CellCoord, std::string>;
    struct UndoEntry {
        bool full = false;
        std::vector<CellSnapshot> changes;
    };
    std::vector<UndoEntry> undo_stack, redo_stack;

    auto snapshot_coord = [&](CellCoord id) -> CellSnapshot {
        auto it = sheet.cells.find(id);
        return {id, it != sheet.cells.end() ? it->second.raw : std::string()};
    };

    auto snapshot_all = [&]() {
        std::vector<CellSnapshot> v;
        v.reserve(sheet.cells.size());
        for (const auto& [id, data] : sheet.cells) v.push_back({id, data.raw});
        return v;
    };

    auto push_undo = [&](UndoEntry e) {
        undo_stack.push_back(std::move(e));
        if (undo_stack.size() > UNDO_LIMIT) undo_stack.erase(undo_stack.begin());
        redo_stack.clear();
    };

    auto push_undo_coords = [&](const std::vector<CellCoord>& ids) {
        UndoEntry e;
        e.changes.reserve(ids.size());
        for (CellCoord id : ids) e.changes.push_back(snapshot_coord(id));
        push_undo(std::move(e));
    };

    auto restore_full = [&](const std::vector<CellSnapshot>& snap) {
        sheet.cells.clear();
        sheet.visiting.clear();
        for (const auto& [id, raw] : snap) {
            sheet.set_cell(static_cast<uint32_t>(id >> 32),
                           static_cast<uint32_t>(id & 0xFFFFFFFFULL), raw);
        }
    };

    auto run_undo_redo = [&](bool undo_dir) {
        auto& src = undo_dir ? undo_stack : redo_stack;
        auto& dst = undo_dir ? redo_stack : undo_stack;
        if (src.empty()) return;
        bool was_rec = recorder.active;
        recorder.active = false;

        UndoEntry& e = src.back();
        UndoEntry counterpart;
        counterpart.full = e.full;
        if (e.full) {
            counterpart.changes = snapshot_all();
            restore_full(e.changes);
        } else {
            for (const auto& [id, old_raw] : e.changes) {
                counterpart.changes.push_back(snapshot_coord(id));
                sheet.set_cell(static_cast<uint32_t>(id >> 32),
                               static_cast<uint32_t>(id & 0xFFFFFFFFULL), old_raw);
            }
        }
        dst.push_back(std::move(counterpart));
        src.pop_back();
        recorder.active = was_rec;
        status_msg = undo_dir ? "Undo" : "Redo";
    };

    auto sync_formula_bar = [&](uint32_t r, uint32_t c) {
        CellCoord id = pack_coord(r, c);
        std::string raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
        std::strncpy(formula_buf, raw.c_str(), sizeof(formula_buf) - 1);
        formula_buf[sizeof(formula_buf) - 1] = '\0';
    };

    auto ensure_visible = [&](uint32_t r, uint32_t c) {
        if (r < view_r0) view_r0 = r;
        else if (r >= view_r0 + WIN_ROWS) view_r0 = r - WIN_ROWS + 1;
        if (c < view_c0) view_c0 = c;
        else if (c >= view_c0 + WIN_COLS) view_c0 = c - WIN_COLS + 1;
    };

    auto select_cell = [&](uint32_t r, uint32_t c, bool extend_selection = false) {
        cur_r = clamp_row(r);
        cur_c = clamp_col(c);
        ensure_visible(cur_r, cur_c);
        if (!extend_selection) {
            anchor_r = cur_r;
            anchor_c = cur_c;
        }
        sync_formula_bar(cur_r, cur_c);
    };

    auto start_editing = [&](uint32_t r, uint32_t c, const std::string& initial_text = "") {
        cur_r = clamp_row(r);
        cur_c = clamp_col(c);
        anchor_r = cur_r;
        anchor_c = cur_c;
        ensure_visible(cur_r, cur_c);
        is_editing_cell = true;
        focus_cell_input = true;
        std::string start_str = initial_text;
        if (start_str.empty()) {
            CellCoord id = pack_coord(cur_r, cur_c);
            start_str = sheet.cells.count(id) ? sheet.cells[id].raw : "";
        }
        std::strncpy(cell_edit_buf, start_str.c_str(), sizeof(cell_edit_buf) - 1);
        cell_edit_buf[sizeof(cell_edit_buf) - 1] = '\0';
    };

    auto get_sel_bounds = [&](uint32_t& r1, uint32_t& c1, uint32_t& r2, uint32_t& c2) {
        r1 = std::min(cur_r, anchor_r);
        r2 = std::max(cur_r, anchor_r);
        c1 = std::min(cur_c, anchor_c);
        c2 = std::max(cur_c, anchor_c);
    };

    auto selection_coords = [&]() {
        uint32_t r1, c1, r2, c2;
        get_sel_bounds(r1, c1, r2, c2);
        std::vector<CellCoord> ids;
        uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * (c2 - c1 + 1);
        if (area > MAX_OP_CELLS) return ids;
        ids.reserve(static_cast<size_t>(area));
        for (uint32_t r = r1; r <= r2; ++r)
            for (uint32_t c = c1; c <= c2; ++c)
                ids.push_back(pack_coord(r, c));
        return ids;
    };

    auto selection_too_large = [&]() {
        uint32_t r1, c1, r2, c2;
        get_sel_bounds(r1, c1, r2, c2);
        uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * (c2 - c1 + 1);
        return area > MAX_OP_CELLS;
    };

    auto perform_copy = [&](bool cut) {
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

        if (cut) push_undo_coords(selection_coords());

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
        if (cut) sync_formula_bar(cur_r, cur_c);
        status_msg = (cut ? "Cut " : "Copied ") + std::to_string(clipboard.rows) + "x" +
                     std::to_string(clipboard.cols) + " cell(s)";
    };

    auto perform_paste = [&]() {
        uint32_t dest_r = std::min(cur_r, anchor_r);
        uint32_t dest_c = std::min(cur_c, anchor_c);

        if (clipboard.has_internal) {
            std::vector<CellCoord> affected;
            affected.reserve(static_cast<size_t>(clipboard.rows) * clipboard.cols);
            for (uint32_t i = 0; i < clipboard.rows; ++i)
                for (uint32_t j = 0; j < clipboard.cols; ++j) {
                    uint32_t tr = dest_r + i, tc = dest_c + j;
                    if (tr < MAX_CELL_ROW && tc < MAX_CELL_COL)
                        affected.push_back(pack_coord(tr, tc));
                }
            push_undo_coords(affected);

            int dr = static_cast<int>(dest_r) - static_cast<int>(clipboard.src_r);
            int dc = static_cast<int>(dest_c) - static_cast<int>(clipboard.src_c);
            for (uint32_t i = 0; i < clipboard.rows; ++i) {
                for (uint32_t j = 0; j < clipboard.cols; ++j) {
                    uint32_t tr = dest_r + i;
                    uint32_t tc = dest_c + j;
                    if (tr < MAX_CELL_ROW && tc < MAX_CELL_COL) {
                        std::string val = clipboard.raw_grid[i][j];
                        if (!clipboard.is_cut) {
                            val = shift_formula_refs(val, dr, dc);
                        }
                        sheet.set_cell(tr, tc, val);
                    }
                }
            }
            if (clipboard.is_cut) clipboard.is_cut = false;
            sync_formula_bar(cur_r, cur_c);
            status_msg = "Pasted " + std::to_string(clipboard.rows) + "x" + std::to_string(clipboard.cols);
        } else {
            const char* clip_txt = ImGui::GetClipboardText();
            if (clip_txt && clip_txt[0] != '\0') {
                std::vector<std::pair<uint32_t, uint32_t>> targets;
                std::istringstream iss(clip_txt);
                std::string line;
                uint32_t r_off = 0;
                while (std::getline(iss, line) && (dest_r + r_off) < MAX_CELL_ROW) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    std::istringstream row_ss(line);
                    std::string cell_val;
                    uint32_t c_off = 0;
                    while (std::getline(row_ss, cell_val, '\t') && (dest_c + c_off) < MAX_CELL_COL) {
                        targets.emplace_back(dest_r + r_off, dest_c + c_off);
                        c_off++;
                    }
                    r_off++;
                }
                std::vector<CellCoord> ids;
                ids.reserve(targets.size());
                for (auto& [r, c] : targets) ids.push_back(pack_coord(r, c));
                push_undo_coords(ids);
                r_off = 0;
                std::istringstream iss2(clip_txt);
                while (std::getline(iss2, line) && (dest_r + r_off) < MAX_CELL_ROW) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    std::istringstream row_ss(line);
                    std::string cell_val;
                    uint32_t c_off = 0;
                    while (std::getline(row_ss, cell_val, '\t') && (dest_c + c_off) < MAX_CELL_COL) {
                        sheet.set_cell(dest_r + r_off, dest_c + c_off, cell_val);
                        c_off++;
                    }
                    r_off++;
                }
                sync_formula_bar(cur_r, cur_c);
                status_msg = "Pasted from OS clipboard";
            }
        }
    };

    auto clear_selection = [&]() {
        if (selection_too_large()) {
            status_msg = "Selection too large to clear";
            return;
        }
        auto ids = selection_coords();
        push_undo_coords(ids);
        uint32_t r1, c1, r2, c2;
        get_sel_bounds(r1, c1, r2, c2);
        for (uint32_t r = r1; r <= r2; ++r)
            for (uint32_t c = c1; c <= c2; ++c)
                sheet.set_cell(r, c, "");
        sync_formula_bar(cur_r, cur_c);
        status_msg = "Cleared selection";
    };

    bool done = false;
    while (!done) {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        ImGui_ImplOpenGL2_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGuiIO& io = ImGui::GetIO();

        if (!is_editing_cell && !io.WantTextInput) {
            bool shift = io.KeyShift;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && cur_r > 0)
                select_cell(cur_r - 1, cur_c, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && cur_r + 1 < MAX_CELL_ROW)
                select_cell(cur_r + 1, cur_c, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && cur_c > 0)
                select_cell(cur_r, cur_c - 1, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && cur_c + 1 < MAX_CELL_COL)
                select_cell(cur_r, cur_c + 1, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_PageUp) && cur_r >= WIN_ROWS)
                select_cell(cur_r - WIN_ROWS, cur_c, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_PageDown) && cur_r + WIN_ROWS < MAX_CELL_ROW)
                select_cell(cur_r + WIN_ROWS, cur_c, shift);
            else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Home))
                select_cell(0, 0, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                clear_selection();
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                perform_copy(false);
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X)) {
                perform_copy(true);
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                perform_paste();
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
                run_undo_redo(true);
                sync_formula_bar(cur_r, cur_c);
            } else if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Y) ||
                       (shift && ImGui::IsKeyPressed(ImGuiKey_Z)))) {
                run_undo_redo(false);
                sync_formula_bar(cur_r, cur_c);
            } else if (!io.KeyCtrl && !io.KeyAlt && io.InputQueueCharacters.Size > 0) {
                ImWchar ch = io.InputQueueCharacters[0];
                if (ch >= 32 && ch < 127) {
                    std::string first_char(1, static_cast<char>(ch));
                    start_editing(cur_r, cur_c, first_char);
                }
            }
        }

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("Workspace", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        if (ImGui::Button("Copy")) perform_copy(false);
        ImGui::SameLine();
        if (ImGui::Button("Cut")) perform_copy(true);
        ImGui::SameLine();
        if (ImGui::Button("Paste")) perform_paste();

        ImGui::SameLine(0, 10);
        ImGui::BeginDisabled(undo_stack.empty());
        if (ImGui::Button("Undo")) { run_undo_redo(true); sync_formula_bar(cur_r, cur_c); }
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::BeginDisabled(redo_stack.empty());
        if (ImGui::Button("Redo")) { run_undo_redo(false); sync_formula_bar(cur_r, cur_c); }
        ImGui::EndDisabled();

        ImGui::SameLine(0, 20);
        if (!recorder.active) {
            if (ImGui::Button("Record Macro")) recorder.start();
        } else {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.1f, 0.1f, 1.0f));
            if (ImGui::Button("Stop & Save")) {
                recorder.active = false;
                if (!recorder.steps.empty()) ImGui::OpenPopup("SaveMacroPopup");
            }
            ImGui::PopStyleColor();
        }

        if (ImGui::BeginPopupModal("SaveMacroPopup", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::Text("Enter name for recorded TMP macro (%zu steps):", recorder.steps.size());
            ImGui::InputText("##MacroName", macro_name_buf, sizeof(macro_name_buf));
            if (ImGui::Button("Save", ImVec2(120, 0))) {
                std::string name(macro_name_buf);
                if (!name.empty()) {
                    auto captured = recorder.steps;
                    macros.add(name, [captured](Sheet& s) {
                        for (const auto& step : captured) s.set_cell(step.r, step.c, step.input);
                    });
                    if (std::find(macro_names.begin(), macro_names.end(), name) == macro_names.end()) {
                        macro_names.push_back(name);
                        selected_macro = static_cast<int>(macro_names.size()) - 1;
                    }
                    append_macro_to_file("user_macros.celmac", name, captured);
                    recorder.export_tmp_cpp(name);
                    macro_name_buf[0] = '\0';
                    status_msg = "Macro saved: " + name;
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        const char* current_macro_label = macro_names.empty() ? "" : macro_names[selected_macro].c_str();
        if (ImGui::BeginCombo("##MacroSelect", current_macro_label)) {
            for (int i = 0; i < static_cast<int>(macro_names.size()); ++i) {
                bool is_sel = (selected_macro == i);
                if (ImGui::Selectable(macro_names[i].c_str(), is_sel)) selected_macro = i;
                if (is_sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Run Macro") && !macro_names.empty()) {
            bool was_rec = recorder.active;
            recorder.active = false;
            UndoEntry e;
            e.full = true;
            e.changes = snapshot_all();
            push_undo(std::move(e));
            macros.exec(macro_names[selected_macro], sheet);
            recorder.active = was_rec;
            sync_formula_bar(cur_r, cur_c);
            status_msg = "Executed macro: " + macro_names[selected_macro];
        }

        ImGui::SameLine(0, 20);
        ImGui::Text("Reg X:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(32);
        ImGui::InputText("##RegX", reg_col_x, sizeof(reg_col_x));
        ImGui::SameLine();
        ImGui::Text("Y:");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(32);
        ImGui::InputText("##RegY", reg_col_y, sizeof(reg_col_y));
        ImGui::SameLine();
        if (ImGui::Button("Plot MSE")) {
            int cx = parse_col_name(reg_col_x);
            int cy = parse_col_name(reg_col_y);
            if (cx >= 0 && cy >= 0) {
                current_reg = compute_mse_regression(sheet, cx, cy);
                show_reg_window = true;
            }
        }

        ImGui::Separator();

        uint32_t sel_r1, sel_c1, sel_r2, sel_c2;
        get_sel_bounds(sel_r1, sel_c1, sel_r2, sel_c2);
        std::string active_label = col_to_name(cur_c) + std::to_string(cur_r + 1);
        if (sel_r1 != sel_r2 || sel_c1 != sel_c2) {
            active_label = col_to_name(sel_c1) + std::to_string(sel_r1 + 1) + ":" +
                           col_to_name(sel_c2) + std::to_string(sel_r2 + 1);
        }

        ImGui::Text("Sel [%s]:", active_label.c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-150);
        if (ImGui::InputText("##FormulaBar", formula_buf, sizeof(formula_buf),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            push_undo_coords({pack_coord(cur_r, cur_c)});
            sheet.set_cell(cur_r, cur_c, std::string(formula_buf));
            is_editing_cell = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Apply", ImVec2(70, 0))) {
            push_undo_coords({pack_coord(cur_r, cur_c)});
            sheet.set_cell(cur_r, cur_c, std::string(formula_buf));
            is_editing_cell = false;
        }

        ImGui::SameLine();
        if (ImGui::Button("Save", ImVec2(60, 0))) {
            if (sheet.save_to_file("autosave.cel")) {
                status_msg = "Saved autosave.cel";
            } else {
                status_msg = "Failed to save autosave.cel";
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("CSV", ImVec2(55, 0))) {
            status_msg = sheet.export_csv("export.csv") ? "Exported export.csv" : "CSV export failed";
        }
        ImGui::SameLine();
        if (ImGui::Button("JSON", ImVec2(55, 0))) {
            status_msg = sheet.export_json("export.json") ? "Exported export.json" : "JSON export failed";
        }

        ImGui::Separator();

        // Mouse wheel pans the data viewport.
        if (ImGui::IsWindowHovered() && !is_editing_cell) {
            if (io.MouseWheel != 0.0f) {
                int delta = static_cast<int>(io.MouseWheel * 3.0f);
                if (delta > 0) view_r0 = (view_r0 > static_cast<uint32_t>(delta)) ? view_r0 - delta : 0;
                else view_r0 = std::min(view_r0 + static_cast<uint32_t>(-delta), MAX_CELL_ROW - WIN_ROWS);
            }
            if (io.MouseWheelH != 0.0f) {
                int delta = static_cast<int>(io.MouseWheelH * 2.0f);
                if (delta > 0) view_c0 = (view_c0 > static_cast<uint32_t>(delta)) ? view_c0 - delta : 0;
                else view_c0 = std::min(view_c0 + static_cast<uint32_t>(-delta), MAX_CELL_COL - WIN_COLS);
            }
        }

        ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Resizable;

        float footer_height = ImGui::GetFrameHeightWithSpacing();
        float avail_w = ImGui::GetContentRegionAvail().x;
        float col_w = std::max(60.0f, (avail_w - 36.0f) / static_cast<float>(WIN_COLS));

        if (ImGui::BeginTable("SpreadsheetGrid", WIN_COLS + 1, flags, ImVec2(0, -footer_height))) {
            ImGui::TableSetupScrollFreeze(1, 1);
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 36.0f);
            for (uint32_t vc = 0; vc < WIN_COLS; ++vc) {
                ImGui::TableSetupColumn(col_to_name(view_c0 + vc).c_str(),
                                        ImGuiTableColumnFlags_WidthFixed, col_w);
            }
            ImGui::TableHeadersRow();

            for (uint32_t vr = 0; vr < WIN_ROWS; ++vr) {
                uint32_t r = view_r0 + vr;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextDisabled("%u", r + 1);

                for (uint32_t vc = 0; vc < WIN_COLS; ++vc) {
                    uint32_t c = view_c0 + vc;
                    ImGui::TableSetColumnIndex(vc + 1);
                    ImGui::PushID(static_cast<int>(r));
                    ImGui::PushID(static_cast<int>(c));

                    bool is_primary = (r == cur_r && c == cur_c);
                    bool in_range = (r >= sel_r1 && r <= sel_r2 && c >= sel_c1 && c <= sel_c2);

                    if (is_primary && is_editing_cell) {
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (focus_cell_input) {
                            ImGui::SetKeyboardFocusHere();
                            focus_cell_input = false;
                        }
                        if (ImGui::InputText("##cell_edit", cell_edit_buf, sizeof(cell_edit_buf),
                                             ImGuiInputTextFlags_EnterReturnsTrue)) {
                            push_undo_coords({pack_coord(r, c)});
                            sheet.set_cell(r, c, std::string(cell_edit_buf));
                            sync_formula_bar(r, c);
                            is_editing_cell = false;
                            if (cur_r + 1 < MAX_CELL_ROW) select_cell(cur_r + 1, cur_c, false);
                        }
                        if (ImGui::IsKeyPressed(ImGuiKey_Escape) ||
                            (!ImGui::IsItemActive() && !focus_cell_input && ImGui::IsMouseClicked(0))) {
                            is_editing_cell = false;
                        }
                    } else {
                        std::string display = sheet.display_text(r, c);
                        std::string label = display + "##cell";
                        if (ImGui::Selectable(label.c_str(), in_range,
                                              ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, 20))) {
                            is_editing_cell = false;
                            select_cell(r, c, io.KeyShift);
                            if (ImGui::IsMouseDoubleClicked(0)) {
                                start_editing(r, c);
                            }
                        }

                        if (ImGui::BeginPopupContextItem("CellContext")) {
                            if (!in_range) select_cell(r, c, false);
                            if (ImGui::MenuItem("Copy", "Ctrl+C")) perform_copy(false);
                            if (ImGui::MenuItem("Cut", "Ctrl+X")) perform_copy(true);
                            if (ImGui::MenuItem("Paste", "Ctrl+V")) perform_paste();
                            ImGui::Separator();
                            if (ImGui::MenuItem("Clear", "Del")) clear_selection();
                            ImGui::EndPopup();
                        }

                        if (is_primary && !io.WantTextInput &&
                            (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_F2))) {
                            start_editing(r, c);
                        }
                    }
                    ImGui::PopID();
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }

        ImGui::TextDisabled("Status: %s  |  Cell %s | View @%s | Tips: Arrows/Wheel navigate, Shift+Click range, Ctrl+Z/Y undo/redo",
                            status_msg.c_str(), active_label.c_str(),
                            (col_to_name(view_c0) + std::to_string(view_r0 + 1)).c_str());

        ImGui::End();

        RenderRegressionWindow(&show_reg_window, current_reg, reg_col_x, reg_col_y);

        ImGui::Render();
        glViewport(0, 0, g_Width, g_Height);
        glClearColor(0.10f, 0.10f, 0.12f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL2_RenderDrawData(ImGui::GetDrawData());
        ::SwapBuffers(g_MainWindow.hDC);
    }

    ImGui_ImplOpenGL2_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    wglMakeCurrent(nullptr, nullptr);
    wglDeleteContext(g_hRC);
    ::ReleaseDC(hwnd, g_MainWindow.hDC);
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return 0;
}
