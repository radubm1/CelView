#include "macros.hpp"
#include "regression.hpp"
#include <fstream>

void MacroRecorder::start() {
    steps.clear();
    active = true;
}

void MacroRecorder::record(uint32_t r, uint32_t c, const std::string& input) {
    if (active) steps.push_back({r, c, input});
}

void MacroRecorder::export_tmp_cpp(const std::string& macro_name) const {
    std::ofstream out("recorded_macros.hpp", std::ios::app);
    if (!out) return;
    out << "// Auto-generated TMP macro: " << macro_name << "\n";
    out << "macros.add(\"" << macro_name << "\", [](Sheet& s) {\n";
    for (const auto& st : steps) {
        out << "    s.set(\"" << col_to_name(st.c) << ":" << (st.r + 1) << "\"_c, \""
            << st.input << "\");\n";
    }
    out << "});\n\n";
}

void register_user_macros(MacroBook<Sheet>& macros) {
    #if __has_include("recorded_macros.hpp")
        #include "recorded_macros.hpp"
    #endif

    macros.add("tva", [](Sheet& s) {
        double total = from("A:1"_c >> "A:10"_c)
            .filter([](double x) { return x > 20.0; })
            .map([](double x)    { return x * 1.19; })
            .sum(s);
        s.set("D:1"_c, total);
    });

    macros.add("export_b", [](Sheet& s) {
        from("A:1"_c >> "A:10"_c)
            .filter([](double x) { return x >= 25.0; })
            .map([](double x)    { return x * 2.0; })
            .into(s, "B:1"_c);
    });

    macros.add("predict_c", [](Sheet& s) {
        auto reg = compute_mse_regression(s, 0, 1);
        if (!reg.valid) return;
        from("A:1"_c >> "A:10"_c)
            .map([&](double x) { return reg.slope * x + reg.intercept; })
            .into(s, "C:1"_c);
    });
}
