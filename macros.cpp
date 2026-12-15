#include "macros.hpp"
#include "regression.hpp"
#include <fstream>
#include <cctype>

static bool ensure_macro_header(const std::string& filepath);

void MacroRecorder::start() {
    steps.clear();
    active = true;
}

void MacroRecorder::record(uint32_t r, uint32_t c, const std::string& input) {
    if (active) steps.push_back({r, c, input});
}

static std::string escape_cpp_string(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '"' || ch == '\\') out += '\\';
        out += ch;
    }
    return out;
}

static std::string sanitize_macro_name(const std::string& name) {
    std::string out;
    for (char ch : name) {
        if (std::isalnum(static_cast<unsigned char>(ch)) || ch == '_') out += ch;
        else out += '_';
    }
    if (out.empty()) out = "macro";
    return out;
}

void MacroRecorder::export_tmp_cpp(const std::string& macro_name) const {
    std::ofstream out("recorded_macros.hpp", std::ios::app);
    if (!out) return;
    std::string safe = sanitize_macro_name(macro_name);
    out << "// Auto-generated TMP macro: " << macro_name << "\n";
    out << "macros.add(\"" << safe << "\", [](Sheet& s) {\n";
    for (const auto& st : steps) {
        out << "    s.set(\"" << col_to_name(st.c) << ":" << (st.r + 1) << "\"_c, \""
            << escape_cpp_string(st.input) << "\");\n";
    }
    out << "});\n\n";
}

bool append_macro_to_file(const std::string& filepath, const std::string& name,
                          const std::vector<RecordedStep>& steps) {
    if (!ensure_macro_header(filepath)) return false;
    std::ofstream out(filepath, std::ios::binary | std::ios::app);
    if (!out.is_open()) return false;

    out << "BEGIN\n";
    out << "NAME " << name.size() << "\n" << name << "\n";
    out << "STEPS " << steps.size() << "\n";
    for (const auto& st : steps) {
        out << "STEP " << st.r << ' ' << st.c << ' ' << st.input.size() << "\n"
            << st.input << "\n";
    }
    out << "END\n";
    return true;
}

void load_runtime_macros(MacroBook<Sheet>& macros, const std::string& filepath) {
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open()) return;

    std::string header;
    int version = 0;
    if (!(in >> header >> version) || header != "CELVIEW_MACROS") return;

    auto read_payload = [&](size_t len, std::string& dst) {
        dst.assign(len, '\0');
        if (len) in.read(&dst[0], static_cast<std::streamsize>(len));
        in.get(); // trailing '\n'
    };

    std::string tag;
    while (in >> tag) {
        if (tag != "BEGIN") return;

        std::string name;
        size_t name_len = 0;
        if (!(in >> tag >> name_len) || tag != "NAME") return;
        in.get();
        read_payload(name_len, name);

        size_t nsteps = 0;
        if (!(in >> tag >> nsteps) || tag != "STEPS") return;

        std::vector<RecordedStep> steps;
        steps.reserve(nsteps);
        bool ok = true;
        for (size_t i = 0; i < nsteps && ok; ++i) {
            RecordedStep st{};
            size_t len = 0;
            if (!(in >> tag >> st.r >> st.c >> len) || tag != "STEP") { ok = false; break; }
            in.get();
            read_payload(len, st.input);
            steps.push_back(st);
        }
        if (!ok) return;
        if (!(in >> tag) || tag != "END") return;

        std::string macro_name = name;
        if (macros.contains(macro_name)) continue;
        auto captured = steps;
        macros.add(macro_name, [captured](Sheet& s) {
            for (const auto& step : captured) s.set_cell(step.r, step.c, step.input);
        });
    }
}

static bool ensure_macro_header(const std::string& filepath) {
    {
        std::ifstream in(filepath, std::ios::binary);
        if (in.is_open()) {
            std::string header;
            int version = 0;
            if ((in >> header >> version) && header == "CELVIEW_MACROS") return true;
        }
    }

    // File missing, empty or corrupt: (over)write header.
    std::ofstream out(filepath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;
    out << "CELVIEW_MACROS 1\n";
    return true;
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
