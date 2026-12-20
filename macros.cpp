#include "macros.hpp"
#include "regex_lowering.hpp"
#include "regression.hpp"
#include <algorithm>
#include <cctype>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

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

struct ParsedAggMacro {
    std::string method; // "sum", "average", "min", "max", "count"
    std::string c1, r1;
    std::string c2, r2;
};

static std::optional<ParsedAggMacro> try_parse_dsl_agg(const std::string& raw_input) {
    std::string input = rx_trim_ws(raw_input);
    if (input.size() < 8 || input[0] != '=') return std::nullopt;

    size_t open_paren = input.find('(');
    size_t close_paren = input.rfind(')');
    if (open_paren == std::string::npos || close_paren != input.size() - 1) return std::nullopt;

    std::string func = rx_trim_ws(input.substr(1, open_paren - 1));
    for (char& ch : func) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));

    std::string dsl_method;
    if (func == "SUM") dsl_method = "sum";
    else if (func == "AVERAGE") dsl_method = "average";
    else if (func == "MIN") dsl_method = "min";
    else if (func == "MAX") dsl_method = "max";
    else if (func == "COUNT") dsl_method = "count";
    else return std::nullopt;

    std::string arg = rx_trim_ws(input.substr(open_paren + 1, close_paren - open_paren - 1));
    if (arg.find(',') != std::string::npos) return std::nullopt;

    size_t colon = arg.find(':');
    if (colon == std::string::npos) return std::nullopt;

    ParsedAggMacro res{dsl_method, "", "", "", ""};
    if (!rx_split_cell_ref(arg.substr(0, colon), res.c1, res.r1)) return std::nullopt;
    if (!rx_split_cell_ref(arg.substr(colon + 1), res.c2, res.r2)) return std::nullopt;
    return res;
}

void MacroRecorder::export_tmp_cpp(const std::string& macro_name) const {
#ifdef NDEBUG
    (void)macro_name;
        return;
#else
    std::ofstream out("recorded_macros.hpp", std::ios::app);
    if (!out) return;
    std::string safe = sanitize_macro_name(macro_name);
    out << "// Auto-generated TMP macro: " << macro_name << "\n";
    out << "macros.add(\"" << safe << "\", [](Sheet& s) {\n";

    size_t agg_idx = 0;
    for (const auto& st : steps) {
        std::string dst = "\"" + col_to_name(st.c) + ":" + std::to_string(st.r + 1) + "\"_c";

        if (auto agg = try_parse_dsl_agg(st.input)) {
            std::string start_cell = "\"" + agg->c1 + ":" + agg->r1 + "\"_c";
            std::string end_cell   = "\"" + agg->c2 + ":" + agg->r2 + "\"_c";
            std::string expr = "from(" + start_cell + " >> " + end_cell + ")." + agg->method + "(s)";
            if (agg->method == "count") {
                expr = "static_cast<double>(" + expr + ")";
            }
            std::string var_name = (agg_idx == 0) ? "dst" : ("dst_" + std::to_string(agg_idx));
            agg_idx++;
            out << "    constexpr auto " << var_name << " = " << dst << ";\n";
            out << "    s.set_raw(" << var_name << ".col, " << var_name << ".row, " << expr << ");\n";
        } else if (auto rx = lower_to_regex(st.input)) {
            std::string ref = rx->cell_col + rx->cell_row;
            std::string regex_formula = rx->is_replace
                ? ("=REGEXREPLACE(" + ref + ", \"" + rx->pattern + "\", \"" + rx->replacement + "\")")
                : ("=REGEXEXTRACT(" + ref + ", \"" + rx->pattern + "\")");
            out << "    s.set(" << dst << ", \"" << escape_cpp_string(regex_formula) << "\");\n";
        } else {
            out << "    s.set(" << dst << ", \"" << escape_cpp_string(st.input) << "\");\n";
        }
    }
    out << "});\n\n";
#endif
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
        std::string stored_input = st.input;
        if (auto rx = lower_to_regex(st.input)) {
            std::string ref = rx->cell_col + rx->cell_row;
            stored_input = rx->is_replace
                ? ("=REGEXREPLACE(" + ref + ", \"" + rx->pattern + "\", \"" + rx->replacement + "\")")
                : ("=REGEXEXTRACT(" + ref + ", \"" + rx->pattern + "\")");
        }
        out << "STEP " << st.r << ' ' << st.c << ' ' << stored_input.size() << "\n"
            << stored_input << "\n";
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
#if !defined(NDEBUG) && __has_include("recorded_macros.hpp")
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
