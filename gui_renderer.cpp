#include "gui_renderer.hpp"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "app_config.hpp"
#include "bake.hpp"
#include "dsl.hpp"
#include "imgui.h"
#include "inference_graph.hpp"
#include "regex_lowering.hpp"
#include "regression.hpp"

void handle_keyboard_input(EditorState& state, Sheet& sheet, MacroRecorder& recorder) {
    ImGuiIO& io = ImGui::GetIO();
    if (!ImGui::IsMouseDown(0)) state.is_mouse_dragging = false;

    if (!state.is_editing_cell && !io.WantTextInput) {
        bool shift = io.KeyShift;
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && state.cur_r > 0)
            state.select_cell(sheet, state.cur_r - 1, state.cur_c, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && state.cur_r + 1 < app_cfg::MAX_CELL_ROW)
            state.select_cell(sheet, state.cur_r + 1, state.cur_c, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && state.cur_c > 0)
            state.select_cell(sheet, state.cur_r, state.cur_c - 1, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && state.cur_c + 1 < app_cfg::MAX_CELL_COL)
            state.select_cell(sheet, state.cur_r, state.cur_c + 1, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_PageUp) && state.cur_r >= app_cfg::WIN_ROWS)
            state.select_cell(sheet, state.cur_r - app_cfg::WIN_ROWS, state.cur_c, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_PageDown) && state.cur_r + app_cfg::WIN_ROWS < app_cfg::MAX_CELL_ROW)
            state.select_cell(sheet, state.cur_r + app_cfg::WIN_ROWS, state.cur_c, shift);
        else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Home))
            state.select_cell(sheet, 0, 0, shift);
        else if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
            state.clear_selection(sheet);
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
            state.perform_copy(sheet, false);
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X)) {
            state.perform_copy(sheet, true);
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
            state.perform_paste(sheet);
        } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
            state.run_undo_redo(sheet, recorder, true);
            state.sync_formula_bar(sheet, state.cur_r, state.cur_c);
        } else if (io.KeyCtrl && (ImGui::IsKeyPressed(ImGuiKey_Y) ||
                   (shift && ImGui::IsKeyPressed(ImGuiKey_Z)))) {
            state.run_undo_redo(sheet, recorder, false);
            state.sync_formula_bar(sheet, state.cur_r, state.cur_c);
        } else if (!io.KeyCtrl && !io.KeyAlt && io.InputQueueCharacters.Size > 0) {
            std::string initial_chars;
            for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
                ImWchar ch = io.InputQueueCharacters[i];
                if (ch >= 32 && ch < 127) {
                    initial_chars.push_back(static_cast<char>(ch));
                }
            }
            if (!initial_chars.empty()) {
                state.start_editing(sheet, state.cur_r, state.cur_c, initial_chars);
            }
        }
    }
}

void render_workspace_ui(EditorState& state, Sheet& sheet, MacroRecorder& recorder, MacroBook<Sheet>& macros) {
    ImGuiIO& io = ImGui::GetIO();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::Begin("Workspace", nullptr,
                 ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

    if (ImGui::Button("Copy")) state.perform_copy(sheet, false);
    ImGui::SameLine();
    if (ImGui::Button("Cut")) state.perform_copy(sheet, true);
    ImGui::SameLine();
    if (ImGui::Button("Paste")) state.perform_paste(sheet);

    ImGui::SameLine(0, 10);
    ImGui::BeginDisabled(state.undo_stack.empty());
    if (ImGui::Button("Undo")) {
        state.run_undo_redo(sheet, recorder, true);
        state.sync_formula_bar(sheet, state.cur_r, state.cur_c);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(state.redo_stack.empty());
    if (ImGui::Button("Redo")) {
        state.run_undo_redo(sheet, recorder, false);
        state.sync_formula_bar(sheet, state.cur_r, state.cur_c);
    }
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
        ImGui::InputText("##MacroName", state.macro_name_buf, sizeof(state.macro_name_buf));
        if (ImGui::Button("Save", ImVec2(120, 0))) {
            std::string name(state.macro_name_buf);
            if (!name.empty()) {
                auto captured = recorder.steps;
                for (auto& step : captured) {
                    if (auto rx = lower_to_regex(step.input)) {
                        std::string ref = rx->cell_col + rx->cell_row;
                        step.input = rx->is_replace
                            ? ("=REGEXREPLACE(" + ref + ", \"" + rx->pattern + "\", \"" + rx->replacement + "\")")
                            : ("=REGEXEXTRACT(" + ref + ", \"" + rx->pattern + "\")");
                    }
                }
                macros.add(name, [captured](Sheet& s) {
                    for (const auto& step : captured) s.set_cell(step.r, step.c, step.input);
                });
                if (std::find(state.macro_names.begin(), state.macro_names.end(), name) == state.macro_names.end()) {
                    state.macro_names.push_back(name);
                    state.selected_macro = static_cast<int>(state.macro_names.size()) - 1;
                }
                append_macro_to_file("user_macros.celmac", name, captured);
                recorder.export_tmp_cpp(name);
                state.macro_name_buf[0] = '\0';
                state.status_msg = "Macro saved: " + name;
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }

    ImGui::SameLine();
    ImGui::SetNextItemWidth(120);
    if (!state.macro_names.empty() &&
        (state.selected_macro < 0 || state.selected_macro >= static_cast<int>(state.macro_names.size()))) {
        state.selected_macro = 0;
    }
    const char* current_macro_label = state.macro_names.empty() ? "" : state.macro_names[state.selected_macro].c_str();
    if (ImGui::BeginCombo("##MacroSelect", current_macro_label)) {
        for (int i = 0; i < static_cast<int>(state.macro_names.size()); ++i) {
            bool is_sel = (state.selected_macro == i);
            if (ImGui::Selectable(state.macro_names[i].c_str(), is_sel)) state.selected_macro = i;
            if (is_sel) ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    if (ImGui::Button("Run Macro") && !state.macro_names.empty()) {
        bool was_rec = recorder.active;
        recorder.active = false;
        UndoEntry e;
        e.full = true;
        e.changes = state.snapshot_all(sheet);
        state.push_undo(std::move(e));
        macros.exec(state.macro_names[state.selected_macro], sheet);
        recorder.active = was_rec;
        state.sync_formula_bar(sheet, state.cur_r, state.cur_c);
        state.status_msg = "Executed macro: " + state.macro_names[state.selected_macro];
    }

    ImGui::SameLine(0, 20);
    ImGui::Text("Reg X:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(32);
    ImGui::InputText("##RegX", state.reg_col_x, sizeof(state.reg_col_x));
    ImGui::SameLine();
    ImGui::Text("Y:");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(32);
    ImGui::InputText("##RegY", state.reg_col_y, sizeof(state.reg_col_y));
    ImGui::SameLine();
    if (ImGui::Button("Plot MSE")) {
        int cx = parse_col_name(state.reg_col_x);
        int cy = parse_col_name(state.reg_col_y);
        if (cx >= 0 && cy >= 0) {
            state.current_reg = compute_mse_regression(sheet, cx, cy);
            state.show_reg_window = true;
        }
    }

    ImGui::SameLine(0, 20);
    const char* mode_names[] = {
        "Grid Normal",
        "Inferenta: Complexitate",
        "Inferenta: Nivel DAG",
        "Inferenta: Distanta"
    };
    int current_mode = static_cast<int>(state.prof_mode);
    ImGui::SetNextItemWidth(175.0f);
    if (ImGui::Combo("##ProfMode", &current_mode, mode_names, IM_ARRAYSIZE(mode_names))) {
        state.prof_mode = static_cast<ProfileMode>(current_mode);
        if (state.prof_mode != ProfileMode::Off) state.force_rebake = true;
    }

    ImGui::Separator();

    uint32_t sel_r1, sel_c1, sel_r2, sel_c2;
    state.get_sel_bounds(sel_r1, sel_c1, sel_r2, sel_c2);
    std::string active_label = col_to_name(state.cur_c) + std::to_string(state.cur_r + 1);
    if (sel_r1 != sel_r2 || sel_c1 != sel_c2) {
        active_label = col_to_name(sel_c1) + std::to_string(sel_r1 + 1) + ":" +
                       col_to_name(sel_c2) + std::to_string(sel_r2 + 1);
    }

    ImGui::Text("Sel [%s]:", active_label.c_str());
    ImGui::SameLine();
    ImGui::SetNextItemWidth(-275);
    if (ImGui::InputText("##FormulaBar", state.formula_buf, sizeof(state.formula_buf),
                         ImGuiInputTextFlags_EnterReturnsTrue)) {
        state.push_undo_coords(sheet, {pack_coord(state.cur_r, state.cur_c)});
        sheet.set_cell(state.cur_r, state.cur_c, std::string(state.formula_buf));
        state.is_editing_cell = false;
    }
    ImGui::SameLine();
    if (ImGui::Button("Apply", ImVec2(65, 0))) {
        state.push_undo_coords(sheet, {pack_coord(state.cur_r, state.cur_c)});
        sheet.set_cell(state.cur_r, state.cur_c, std::string(state.formula_buf));
        state.is_editing_cell = false;
    }

        // --- Save / Export Helper + Periodic Autosave ---
    auto perform_save = [&](bool manual) {
        bool ok = sheet.save_to_file("autosave.cel");
        if (ok) {
            save_baked_cel(sheet, "autosave.cel");
            state.status_msg = manual ? "Saved autosave.cel!" : "Auto-saved (autosave.cel)";
        } else {
            state.status_msg = "ERROR: Failed to save autosave.cel!";
        }
    };

    static double last_autosave_time = ImGui::GetTime();
    static size_t last_autosave_hash = 0;
    constexpr double AUTOSAVE_INTERVAL_SEC = 30.0;

    if (ImGui::GetTime() - last_autosave_time >= AUTOSAVE_INTERVAL_SEC) {
        size_t cur_hash = compute_sheet_hash(sheet);
        if (cur_hash != last_autosave_hash) {
            perform_save(false);
            last_autosave_hash = cur_hash;
        }
        last_autosave_time = ImGui::GetTime();
    }

    ImGui::SameLine();
    if (ImGui::Button("Save", ImVec2(55, 0))) {
        perform_save(true);
        last_autosave_hash = compute_sheet_hash(sheet);
        last_autosave_time = ImGui::GetTime();
    }
    ImGui::SameLine();
    if (ImGui::Button("CSV", ImVec2(55, 0))) {
        state.status_msg = sheet.export_csv("export.csv") ? "Exported export.csv!" : "ERROR: CSV export failed!";
    }
    ImGui::SameLine();
    if (ImGui::Button("JSON", ImVec2(55, 0))) {
        state.status_msg = sheet.export_json("export.json") ? "Exported export.json!" : "ERROR: JSON export failed!";
    }

    ImGui::Separator();

    // Mouse wheel pans the data viewport.
    if (ImGui::IsWindowHovered() && !state.is_editing_cell) {
        if (io.MouseWheel != 0.0f) {
            int delta = static_cast<int>(io.MouseWheel * 3.0f);
            if (delta > 0) state.view_r0 = (state.view_r0 > static_cast<uint32_t>(delta)) ? state.view_r0 - delta : 0;
            else state.view_r0 = std::min(state.view_r0 + static_cast<uint32_t>(-delta), app_cfg::MAX_CELL_ROW - app_cfg::WIN_ROWS);
        }
        if (io.MouseWheelH != 0.0f) {
            int delta = static_cast<int>(io.MouseWheelH * 2.0f);
            if (delta > 0) state.view_c0 = (state.view_c0 > static_cast<uint32_t>(delta)) ? state.view_c0 - delta : 0;
            else state.view_c0 = std::min(state.view_c0 + static_cast<uint32_t>(-delta), app_cfg::MAX_CELL_COL - app_cfg::WIN_COLS);
        }
    }

    ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_Resizable;

    float footer_height = ImGui::GetFrameHeightWithSpacing();
    float avail_w = ImGui::GetContentRegionAvail().x;
    float col_w = std::max(60.0f, (avail_w - 36.0f) / static_cast<float>(app_cfg::WIN_COLS));

    if (state.prof_mode != ProfileMode::Off) {
        size_t current_hash = compute_sheet_hash(sheet);
        if (state.force_rebake || current_hash != state.last_cells_hash) {
            state.baked_info = bake_sheet(sheet);
            state.inf_graph = build_inference_graph(sheet);
            state.baked_lookup.clear();
            state.max_w = 1; state.max_d = 1; state.max_s = 1;
            for (const auto& bc : state.baked_info.ordered_cells) {
                state.max_w = std::max(state.max_w, bc.ast.weight);
                state.max_d = std::max(state.max_d, bc.ast.depth);
                state.max_s = std::max(state.max_s, bc.ast.spatial_cost);
                state.baked_lookup[bc.coord] = bc;
            }
            state.last_cells_hash = current_hash;
            state.force_rebake = false;
        }
    }

    std::unordered_map<CellCoord, ImVec2> cell_centers;

    if (ImGui::BeginTable("SpreadsheetGrid", app_cfg::WIN_COLS + 1, flags, ImVec2(0, -footer_height))) {
        ImGui::TableSetupScrollFreeze(1, 1);
        ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 36.0f);
        for (uint32_t vc = 0; vc < app_cfg::WIN_COLS; ++vc) {
            ImGui::TableSetupColumn(col_to_name(state.view_c0 + vc).c_str(),
                                    ImGuiTableColumnFlags_WidthFixed, col_w);
        }
        ImGui::TableHeadersRow();

        for (uint32_t vr = 0; vr < app_cfg::WIN_ROWS; ++vr) {
            uint32_t r = state.view_r0 + vr;
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextDisabled("%u", r + 1);

            for (uint32_t vc = 0; vc < app_cfg::WIN_COLS; ++vc) {
                uint32_t c = state.view_c0 + vc;
                ImGui::TableSetColumnIndex(vc + 1);
                CellCoord coord = pack_coord(r, c);

                if (state.prof_mode != ProfileMode::Off) {
                    auto it = state.baked_lookup.find(coord);
                    if (it != state.baked_lookup.end()) {
                        const BakedCell& bc = it->second;
                        float ratio = 0.0f;
                        if (state.prof_mode == ProfileMode::Weight)  ratio = static_cast<float>(bc.ast.weight) / state.max_w;
                        if (state.prof_mode == ProfileMode::Depth)   ratio = static_cast<float>(bc.ast.depth) / state.max_d;
                        if (state.prof_mode == ProfileMode::Spatial) ratio = static_cast<float>(bc.ast.spatial_cost) / state.max_s;

                        ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, heat_color(ratio));
                    }
                }

                ImGui::PushID(static_cast<int>(r));
                ImGui::PushID(static_cast<int>(c));

                bool is_primary = (r == state.cur_r && c == state.cur_c);
                bool in_range = (r >= sel_r1 && r <= sel_r2 && c >= sel_c1 && c <= sel_c2);

                if (is_primary && state.is_editing_cell) {
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (state.focus_cell_input) {
                        ImGui::SetKeyboardFocusHere();
                        state.focus_cell_input = false;
                    }

                    auto edit_cb = [](ImGuiInputTextCallbackData* data) -> int {
                        bool* to_end = static_cast<bool*>(data->UserData);
                        if (*to_end) {
                            data->CursorPos = data->BufTextLen;
                            data->SelectionStart = data->BufTextLen;
                            data->SelectionEnd = data->BufTextLen;
                            *to_end = false;
                        }
                        return 0;
                    };

                    bool enter_pressed = ImGui::InputText(
                        "##cell_edit", state.cell_edit_buf, sizeof(state.cell_edit_buf),
                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackAlways,
                        edit_cb, &state.move_cursor_to_end
                    );

                    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                        state.is_editing_cell = false;
                    } else if (enter_pressed) {
                        state.commit_cell_edit(sheet, r, c);
                        if (state.cur_r + 1 < app_cfg::MAX_CELL_ROW) state.select_cell(sheet, state.cur_r + 1, state.cur_c, false);
                    } else if (ImGui::IsItemDeactivatedAfterEdit() ||
                               (!ImGui::IsItemActive() && !state.focus_cell_input && ImGui::IsMouseClicked(0))) {
                        state.commit_cell_edit(sheet, r, c);
                    }
                } else {
                    std::string display = sheet.display_text(r, c);
                    std::string label = display + "##cell";
                    if (ImGui::Selectable(label.c_str(), in_range,
                                          ImGuiSelectableFlags_AllowDoubleClick, ImVec2(0, 20))) {
                        state.select_cell(sheet, r, c, io.KeyShift);
                        if (ImGui::IsMouseDoubleClicked(0)) {
                            state.start_editing(sheet, r, c);
                        }
                    }

                    if (ImGui::IsItemClicked(0)) {
                        state.is_mouse_dragging = true;
                        state.select_cell(sheet, r, c, io.KeyShift);
                    }
                    if (state.is_mouse_dragging && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem)) {
                        if (state.cur_r != r || state.cur_c != c) {
                            state.select_cell(sheet, r, c, true);
                        }
                    }

                    if (state.prof_mode != ProfileMode::Off && ImGui::IsItemHovered()) {
                        auto it = state.baked_lookup.find(coord);
                        auto cell_it = sheet.cells.find(coord);
                        std::unordered_set<CellCoord> empty_set;
                        const auto& f_in = state.inf_graph.formula_parents.count(coord) ? state.inf_graph.formula_parents[coord] : empty_set;
                        const auto& f_out = state.inf_graph.formula_children.count(coord) ? state.inf_graph.formula_children[coord] : empty_set;
                        auto higher_anc = infer_higher_order_ancestors(state.inf_graph, coord);
                        auto higher_desc = infer_higher_order_descendants(state.inf_graph, coord);

                        bool is_text_cell = state.inf_graph.cell_to_entity.count(coord) &&
                                            state.inf_graph.cell_to_entity[coord].rfind("TXT:", 0) == 0;
                        bool suppress_direct = is_text_cell && (!higher_anc.empty() || !higher_desc.empty());

                        if (it != state.baked_lookup.end() || cell_it != sheet.cells.end() || !f_in.empty() || !f_out.empty() || !higher_anc.empty() || !higher_desc.empty()) {
                            std::string raw_txt = (cell_it != sheet.cells.end() && !cell_it->second.raw.empty())
                                                  ? cell_it->second.raw : "(gol)";

                            ImGui::BeginTooltip();
                            ImGui::TextColored(ImVec4(1.0f, 0.65f, 0.15f, 1.0f),
                                               "Motor Inferenta [%s%u]", col_to_name(c).c_str(), r + 1);
                            ImGui::Separator();
                            ImGui::Text("Continut:             %s", raw_txt.c_str());

                            if (!suppress_direct) {
                                if (!f_in.empty()) {
                                    ImGui::TextColored(ImVec4(0.15f, 0.90f, 1.00f, 1.00f),
                                                       "Formule sursa:        %s", format_coord_list(f_in).c_str());
                                }
                                if (!f_out.empty()) {
                                    ImGui::TextColored(ImVec4(1.00f, 0.75f, 0.10f, 1.00f),
                                                       "Formule tinta:        %s", format_coord_list(f_out).c_str());
                                }
                            }
                            if (is_text_cell) {
                                ImGui::TextColored(ImVec4(0.85f, 0.45f, 1.00f, 1.00f),
                                                   "Stramosi (ord >= 2):  %s", format_inferred_list(higher_anc, true).c_str());
                                ImGui::TextColored(ImVec4(0.25f, 0.95f, 0.55f, 1.00f),
                                                   "Descendenti (ord >=2):%s", format_inferred_list(higher_desc, false).c_str());
                            }

                            if (it != state.baked_lookup.end()) {
                                const BakedCell& bc = it->second;
                                ImGui::Separator();
                                ImGui::TextDisabled("Complexitate: %u/%u | Nivel DAG: %u/%u | Dist: %u",
                                                    bc.ast.weight, state.max_w, bc.ast.depth, state.max_d, bc.ast.spatial_cost);
                            }
                            ImGui::EndTooltip();
                        }
                    }

                    if (ImGui::BeginPopupContextItem("CellContext")) {
                        if (!in_range) state.select_cell(sheet, r, c, false);
                        if (ImGui::MenuItem("Copy", "Ctrl+C")) state.perform_copy(sheet, false);
                        if (ImGui::MenuItem("Cut", "Ctrl+X")) state.perform_copy(sheet, true);
                        if (ImGui::MenuItem("Paste", "Ctrl+V")) state.perform_paste(sheet);
                        ImGui::Separator();
                        if (ImGui::MenuItem("Clear", "Del")) state.clear_selection(sheet);
                        ImGui::EndPopup();
                    }

                    if (is_primary && !io.WantTextInput &&
                        (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_F2))) {
                        state.start_editing(sheet, r, c);
                    }
                }

                ImVec2 r_min = ImGui::GetItemRectMin();
                ImVec2 r_max = ImGui::GetItemRectMax();
                cell_centers[coord] = ImVec2((r_min.x + r_max.x) * 0.5f, (r_min.y + r_max.y) * 0.5f);

                ImGui::PopID();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    if (state.prof_mode != ProfileMode::Off) {
        CellCoord sel_id = pack_coord(state.cur_r, state.cur_c);
        auto dst_pos_it = cell_centers.find(sel_id);
        if (dst_pos_it != cell_centers.end()) {
            ImDrawList* draw = ImGui::GetForegroundDrawList();
            ImVec2 dst = dst_pos_it->second;

            auto draw_arrow = [&](ImVec2 p1, ImVec2 p2, ImU32 col, float thickness = 2.0f) {
                draw->AddLine(p1, p2, col, thickness);
                draw->AddCircleFilled(p1, thickness + 1.5f, col);

                float dx = p2.x - p1.x, dy = p2.y - p1.y;
                float len = std::sqrt(dx * dx + dy * dy);
                if (len > 12.0f) {
                    dx /= len; dy /= len;
                    ImVec2 tip(p2.x - dx * 6.0f, p2.y - dy * 6.0f);
                    ImVec2 left(tip.x - dx * 8.0f + dy * 4.5f, tip.y - dy * 8.0f - dx * 4.5f);
                    ImVec2 right(tip.x - dx * 8.0f - dy * 4.5f, tip.y - dy * 8.0f + dx * 4.5f);
                    draw->AddTriangleFilled(tip, left, right, col);
                }
            };

            // Desenează mereu săgețile directe ale formulelor (surse și ținte)
            ImU32 col_f_in = ImGui::GetColorU32(ImVec4(0.15f, 0.90f, 1.00f, 0.95f));
            if (state.inf_graph.formula_parents.count(sel_id)) {
                for (CellCoord f_src : state.inf_graph.formula_parents[sel_id]) {
                    auto src_pos_it = cell_centers.find(f_src);
                    if (src_pos_it != cell_centers.end()) {
                        draw_arrow(src_pos_it->second, dst, col_f_in, 2.2f);
                    }
                }
            }

            ImU32 col_f_out = ImGui::GetColorU32(ImVec4(1.00f, 0.75f, 0.10f, 0.95f));
            if (state.inf_graph.formula_children.count(sel_id)) {
                for (CellCoord f_dst : state.inf_graph.formula_children[sel_id]) {
                    auto out_pos_it = cell_centers.find(f_dst);
                    if (out_pos_it != cell_centers.end()) {
                        draw_arrow(dst, out_pos_it->second, col_f_out, 2.2f);
                    }
                }
            }

            // În plus, pentru celulele text desenează și relațiile de ordin >= 2 (strămoși / descendenți)
            bool is_text_cell = state.inf_graph.cell_to_entity.count(sel_id) &&
                                state.inf_graph.cell_to_entity[sel_id].rfind("TXT:", 0) == 0;
            if (is_text_cell) {
                auto higher_ancestors = infer_higher_order_ancestors(state.inf_graph, sel_id);
                auto higher_descendants = infer_higher_order_descendants(state.inf_graph, sel_id);

                ImU32 col_anc = ImGui::GetColorU32(ImVec4(0.85f, 0.45f, 1.00f, 0.95f));
                for (const auto& [anc_coord, deg] : higher_ancestors) {
                    auto anc_pos_it = cell_centers.find(anc_coord);
                    if (anc_pos_it != cell_centers.end()) {
                        draw_arrow(anc_pos_it->second, dst, col_anc, 2.2f);
                    }
                }

                ImU32 col_desc = ImGui::GetColorU32(ImVec4(0.25f, 0.95f, 0.55f, 0.95f));
                for (const auto& [desc_coord, deg] : higher_descendants) {
                    auto desc_pos_it = cell_centers.find(desc_coord);
                    if (desc_pos_it != cell_centers.end()) {
                        draw_arrow(dst, desc_pos_it->second, col_desc, 2.2f);
                    }
                }
            }
        }
        if (state.baked_info.has_cycles) {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f),
                "Status: %s  |  Cell %s | View @%s | Graf: %zu celule active | Nivel max: %u [CICLU DETECTAT!]",
                state.status_msg.c_str(), active_label.c_str(),
                (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str(),
                state.baked_info.ordered_cells.size(), state.baked_info.max_depth);
        } else {
            ImGui::TextDisabled(
                "Status: %s  |  Cell %s | View @%s | Graf: %zu celule active | Nivel max: %u",
                state.status_msg.c_str(), active_label.c_str(),
                (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str(),
                state.baked_info.ordered_cells.size(), state.baked_info.max_depth);
        }
    } else {
        ImGui::TextDisabled("Status: %s  |  Cell %s | View @%s | Tips: Arrows/Wheel navigate, Drag/Shift+Click range, Ctrl+Z/Y undo/redo",
                            state.status_msg.c_str(), active_label.c_str(),
                            (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str());
    }

    // Highlighted Status Message
    bool is_err = state.status_msg.rfind("ERROR", 0) == 0;
    ImVec4 status_col = is_err ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f) : ImVec4(0.35f, 0.90f, 0.45f, 1.0f);
    ImGui::TextColored(status_col, "Status: %s", state.status_msg.empty() ? "Ready" : state.status_msg.c_str());
    ImGui::SameLine();

    if (state.prof_mode != ProfileMode::Off) {
        if (state.baked_info.has_cycles) {
            ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f),
                " | Cell %s | View @%s | Graf: %zu celule active | Nivel max: %u [CICLU DETECTAT!]",
                active_label.c_str(),
                (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str(),
                state.baked_info.ordered_cells.size(), state.baked_info.max_depth);
        } else {
            ImGui::TextDisabled(
                " | Cell %s | View @%s | Graf: %zu celule active | Nivel max: %u",
                active_label.c_str(),
                (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str(),
                state.baked_info.ordered_cells.size(), state.baked_info.max_depth);
        }
    } else {
        ImGui::TextDisabled(" | Cell %s | View @%s | Tips: Arrows/Wheel navigate, Drag/Shift+Click range, Ctrl+Z/Y undo/redo",
                            active_label.c_str(),
                            (col_to_name(state.view_c0) + std::to_string(state.view_r0 + 1)).c_str());
    }

    ImGui::End();
}
