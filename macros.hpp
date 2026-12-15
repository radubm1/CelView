#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "dsl.hpp"
#include "sheet.hpp"

struct RecordedStep {
    uint32_t r, c;
    std::string input;
};

struct MacroRecorder {
    bool active = false;
    std::vector<RecordedStep> steps;

    void start();
    void record(uint32_t r, uint32_t c, const std::string& input);
    void export_tmp_cpp(const std::string& macro_name) const;
};

void register_user_macros(MacroBook<Sheet>& macros);
bool append_macro_to_file(const std::string& filepath, const std::string& name,
                          const std::vector<RecordedStep>& steps);
void load_runtime_macros(MacroBook<Sheet>& macros, const std::string& filepath);
