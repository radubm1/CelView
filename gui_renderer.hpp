#pragma once

#include "editor_state.hpp"
#include "macros.hpp"
#include "sheet.hpp"

void handle_keyboard_input(EditorState& state, Sheet& sheet, MacroRecorder& recorder);
void render_workspace_ui(EditorState& state, Sheet& sheet, MacroRecorder& recorder, MacroBook<Sheet>& macros);