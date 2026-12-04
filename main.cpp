#include <iostream>
#include <fstream>
#include <vector>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <cstdint>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <conio.h>
#include <windows.h>
#include <cmath>

#include "dsl.hpp" // TMP DSL (Cell<C, R>, ""_c, Range, Query, MacroBook)

using CellCoord = uint64_t;
inline CellCoord pack_coord(uint32_t r, uint32_t c) {
    return (static_cast<uint64_t>(r) << 32) | c;
}

std::string col_to_name(uint32_t col) {
    std::string s;
    col += 1;
    while (col > 0) {
        s.push_back('A' + (col - 1) % 26);
        col = (col - 1) / 26;
    }
    std::reverse(s.begin(), s.end());
    return s;
}

bool parse_cell_ref(const std::string& tok, uint32_t& r, uint32_t& c) {
    size_t i = 0;
    uint32_t col = 0;
    while (i < tok.size() && std::isalpha(static_cast<unsigned char>(tok[i]))) {
        col = col * 26 + (std::toupper(tok[i]) - 'A' + 1);
        i++;
    }
    if (i == 0 || i == tok.size()) return false;
    uint32_t row = 0;
    while (i < tok.size()) {
        if (!std::isdigit(static_cast<unsigned char>(tok[i]))) return false;
        row = row * 10 + (tok[i] - '0');
        i++;
    }
    if (row == 0 || col == 0) return false;
    r = row - 1;
    c = col - 1;
    return true;
}

// ==========================================
// MACRO RECORDER + C++ TMP CODE EXPORTER
// ==========================================
struct RecordedStep {
    uint32_t r, c;
    std::string input;
};

struct MacroRecorder {
    bool active = false;
    std::vector<RecordedStep> steps;

    void start() {
        steps.clear();
        active = true;
    }

    void record(uint32_t r, uint32_t c, const std::string& input) {
        if (active) steps.push_back({r, c, input});
    }

    // Exports recorded actions as pure C++ TMP code ("A:1"_c) into recorded_macros.hpp
    void export_tmp_cpp(const std::string& macro_name) const {
        std::ofstream out("recorded_macros.hpp", std::ios::app);
        if (!out) return;
        out << "// Auto-generated TMP macro: " << macro_name << "\n";
        out << "// Paste inside register_user_macros(MacroBook<Sheet>& macros):\n";
        out << "macros.add(\"" << macro_name << "\", [](Sheet& s) {\n";
        for (const auto& st : steps) {
            out << "    s.set(\"" << col_to_name(st.c) << ":" << (st.r + 1) << "\"_c, \""
                << st.input << "\");\n";
        }
        out << "});\n\n";
    }
};

struct CellError { std::string msg; };
using CellValue = std::variant<std::monostate, double, std::string, CellError>;

struct CellData {
    std::string raw;
    CellValue cached;
    bool dirty = true;
    std::unordered_set<CellCoord> deps;
    std::unordered_set<CellCoord> rdeps;
};

class Sheet {
public:
    std::unordered_map<CellCoord, CellData> cells;
    std::unordered_set<CellCoord> visiting;
    MacroRecorder* recorder = nullptr;

    // --- TMP DSL ADAPTERS (Used by dsl.hpp) ---
    double at(uint32_t c, uint32_t r) const {
        bool err = false;
        std::string msg;
        return const_cast<Sheet*>(this)->get_number(r, c, UINT64_MAX, err, msg);
    }

    void set_raw(uint32_t c, uint32_t r, double val) {
        std::ostringstream oss;
        oss << val;
        set_cell(r, c, oss.str());
    }

    template <uint32_t C, uint32_t R>
    void set(Cell<C, R>, double val) {
        set_raw(C, R, val);
    }

    template <uint32_t C, uint32_t R>
    void set(Cell<C, R>, const std::string& input) {
        set_cell(R, C, input);
    }
    // ------------------------------------------

    void set_cell(uint32_t r, uint32_t c, const std::string& input) {
        if (recorder) recorder->record(r, c, input);

        CellCoord id = pack_coord(r, c);
        CellData& cell = cells[id];

        for (CellCoord old_dep : cell.deps) {
            if (cells.count(old_dep)) cells[old_dep].rdeps.erase(id);
        }
        cell.deps.clear();
        cell.raw = input;
        mark_dirty(id);
    }

    void mark_dirty(CellCoord id) {
        if (!cells.count(id)) return;
        cells[id].dirty = true;
        for (CellCoord parent : cells[id].rdeps) {
            if (cells.count(parent) && !cells[parent].dirty) {
                mark_dirty(parent);
            }
        }
    }

    CellValue evaluate(uint32_t r, uint32_t c) {
        CellCoord id = pack_coord(r, c);
        if (!cells.count(id)) return std::monostate{};
        CellData& cell = cells[id];

        if (!cell.dirty) return cell.cached;
        if (visiting.count(id)) return CellError{"#CYCLE!"};

        visiting.insert(id);
        if (cell.raw.empty()) {
            cell.cached = std::monostate{};
        } else if (cell.raw[0] == '=') {
            cell.cached = eval_formula(id, cell.raw.substr(1));
        } else {
            char* endptr = nullptr;
            double val = std::strtod(cell.raw.c_str(), &endptr);
            if (endptr != cell.raw.c_str() && *endptr == '\0') cell.cached = val;
            else cell.cached = cell.raw;
        }
        visiting.erase(id);
        cell.dirty = false;
        return cell.cached;
    }

    double get_number(uint32_t r, uint32_t c, CellCoord requester, bool& err, std::string& err_msg) {
        CellCoord target = pack_coord(r, c);
        if (requester != UINT64_MAX) {
            cells[requester].deps.insert(target);
            cells[target].rdeps.insert(requester);
        }
        CellValue v = evaluate(r, c);
        if (std::holds_alternative<double>(v)) return std::get<double>(v);
        if (std::holds_alternative<std::monostate>(v)) return 0.0;
        if (std::holds_alternative<CellError>(v)) {
            err = true;
            err_msg = std::get<CellError>(v).msg;
            return 0.0;
        }
        err = true;
        err_msg = "#VALUE!";
        return 0.0;
    }

    std::string display_text(uint32_t r, uint32_t c) {
        CellValue v = evaluate(r, c);
        if (std::holds_alternative<std::monostate>(v)) return "";
        if (std::holds_alternative<double>(v)) {
            std::ostringstream oss;
            oss << std::fixed << std::setprecision(2) << std::get<double>(v);
            std::string s = oss.str();
            if (s.find('.') != std::string::npos) {
                s.erase(s.find_last_not_of('0') + 1, std::string::npos);
                if (s.back() == '.') s.pop_back();
            }
            return s;
        }
        if (std::holds_alternative<std::string>(v)) return std::get<std::string>(v);
        return std::get<CellError>(v).msg;
    }

private:
    struct Parser {
        const std::string& src;
        size_t pos = 0;
        Sheet& sheet;
        CellCoord owner;
        bool err = false;
        std::string err_msg = "#ERR!";

        void skip_ws() {
            while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) pos++;
        }

        double parse_expr() {
            double left = parse_term();
            while (!err) {
                skip_ws();
                if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) {
                    char op = src[pos++];
                    double right = parse_term();
                    left = (op == '+') ? (left + right) : (left - right);
                } else break;
            }
            return left;
        }

        double parse_term() {
            double left = parse_factor();
            while (!err) {
                skip_ws();
                if (pos < src.size() && (src[pos] == '*' || src[pos] == '/')) {
                    char op = src[pos++];
                    double right = parse_factor();
                    if (op == '/') {
                        if (right == 0.0) { err = true; err_msg = "#DIV/0!"; return 0.0; }
                        left /= right;
                    } else left *= right;
                } else break;
            }
            return left;
        }

        double parse_factor() {
            skip_ws();
            if (pos >= src.size()) { err = true; return 0.0; }

            if (src[pos] == '(') {
                pos++;
                double val = parse_expr();
                skip_ws();
                if (pos < src.size() && src[pos] == ')') pos++;
                else err = true;
                return val;
            }

            if (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.') {
                char* endptr = nullptr;
                double val = std::strtod(src.c_str() + pos, &endptr);
                pos = endptr - src.c_str();
                return val;
            }

            if (std::isalpha(static_cast<unsigned char>(src[pos]))) {
                size_t start = pos;
                while (pos < src.size() && std::isalnum(static_cast<unsigned char>(src[pos]))) pos++;
                std::string ident = src.substr(start, pos - start);
                for (auto& ch : ident) ch = std::toupper(ch);

                skip_ws();
                if (pos < src.size() && src[pos] == '(') {
                    pos++;
                    return parse_func(ident);
                }

                uint32_t r, c;
                if (parse_cell_ref(ident, r, c)) {
                    return sheet.get_number(r, c, owner, err, err_msg);
                }
            }
            err = true;
            return 0.0;
        }

        double parse_func(const std::string& name) {
            skip_ws();
            size_t start = pos;
            while (pos < src.size() && src[pos] != ')') pos++;
            std::string arg = src.substr(start, pos - start);
            if (pos < src.size() && src[pos] == ')') pos++;
            else { err = true; return 0.0; }

            size_t colon = arg.find(':');
            if (name == "SUM" && colon != std::string::npos) {
                uint32_t r1, c1, r2, c2;
                if (!parse_cell_ref(arg.substr(0, colon), r1, c1) ||
                    !parse_cell_ref(arg.substr(colon + 1), r2, c2)) {
                    err = true; return 0.0;
                }
                if (r1 > r2) std::swap(r1, r2);
                if (c1 > c2) std::swap(c1, c2);
                double total = 0.0;
                for (uint32_t r = r1; r <= r2; ++r) {
                    for (uint32_t c = c1; c <= c2; ++c) {
                        total += sheet.get_number(r, c, owner, err, err_msg);
                        if (err) return 0.0;
                    }
                }
                return total;
            }
            err = true;
            err_msg = "#NAME?";
            return 0.0;
        }
    };

    CellValue eval_formula(CellCoord owner, const std::string& expr) {
        Parser p{expr, 0, *this, owner};
        double res = p.parse_expr();
        p.skip_ws();
        if (p.err || p.pos != expr.size()) return CellError{p.err_msg};
        return res;
    }
};
//===================================================
// Generate regression line
//===================================================
struct RegressionResult {
    bool valid = false;
    double slope = 0.0;      // m
    double intercept = 0.0;  // b
    double mse = 0.0;
    double r2 = 0.0;
    std::vector<std::pair<double, double>> points;
};

int parse_col_name(const std::string& tok) {
    if (tok.empty()) return -1;
    uint32_t col = 0;
    for (char ch : tok) {
        if (!std::isalpha(static_cast<unsigned char>(ch))) return -1;
        col = col * 26 + (std::toupper(static_cast<unsigned char>(ch)) - 'A' + 1);
    }
    return static_cast<int>(col - 1);
}

RegressionResult compute_mse_regression(Sheet& sheet, uint32_t col_x, uint32_t col_y, uint32_t max_rows = 100) {
    RegressionResult res;
    for (uint32_t r = 0; r < max_rows; ++r) {
        CellValue vx = sheet.evaluate(r, col_x);
        CellValue vy = sheet.evaluate(r, col_y);
        if (std::holds_alternative<double>(vx) && std::holds_alternative<double>(vy)) {
            res.points.emplace_back(std::get<double>(vx), std::get<double>(vy));
        }
    }

    size_t n = res.points.size();
    if (n < 2) return res;

    double sum_x = 0, sum_y = 0, sum_xy = 0, sum_xx = 0;
    for (const auto& [x, y] : res.points) {
        sum_x += x;
        sum_y += y;
        sum_xy += x * y;
        sum_xx += x * x;
    }

    double denom = n * sum_xx - sum_x * sum_x;
    if (std::abs(denom) < 1e-12) return res; // Vertical line / zero variance in X

    res.slope = (n * sum_xy - sum_x * sum_y) / denom;
    res.intercept = (sum_y - res.slope * sum_x) / n;

    double mean_y = sum_y / n;
    double ss_res = 0.0, ss_tot = 0.0;
    for (const auto& [x, y] : res.points) {
        double y_hat = res.slope * x + res.intercept;
        double err = y - y_hat;
        ss_res += err * err;
        ss_tot += (y - mean_y) * (y - mean_y);
    }

    res.mse = ss_res / n;
    res.r2 = (ss_tot > 1e-12) ? (1.0 - ss_res / ss_tot) : 1.0;
    res.valid = true;
    return res;
}

void draw_regression_chart(const RegressionResult& reg, const std::string& label_x, const std::string& label_y) {
    const int W = 60;
    const int H = 18;
    std::vector<std::string> canvas(H, std::string(W, ' '));

    double min_x = reg.points[0].first, max_x = reg.points[0].first;
    double min_y = reg.points[0].second, max_y = reg.points[0].second;

    for (const auto& [x, y] : reg.points) {
        min_x = std::min(min_x, x);
        max_x = std::max(max_x, x);
        min_y = std::min(min_y, y);
        max_y = std::max(max_y, y);
    }

    // Include line endpoints in Y bounds so the line never clips
    double y_start = reg.slope * min_x + reg.intercept;
    double y_end   = reg.slope * max_x + reg.intercept;
    min_y = std::min({min_y, y_start, y_end});
    max_y = std::max({max_y, y_start, y_end});

    if (std::abs(max_x - min_x) < 1e-9) { min_x -= 1.0; max_x += 1.0; }
    if (std::abs(max_y - min_y) < 1e-9) { min_y -= 1.0; max_y += 1.0; }

    auto to_grid_x = [&](double x) {
        return std::clamp(static_cast<int>(std::round((x - min_x) / (max_x - min_x) * (W - 1))), 0, W - 1);
    };
    auto to_grid_y = [&](double y) {
        int row = static_cast<int>(std::round((y - min_y) / (max_y - min_y) * (H - 1)));
        return std::clamp((H - 1) - row, 0, H - 1);
    };

    // 1. Plot MSE regression line ('.')
    for (int gx = 0; gx < W; ++gx) {
        double x = min_x + (static_cast<double>(gx) / (W - 1)) * (max_x - min_x);
        double y_hat = reg.slope * x + reg.intercept;
        canvas[to_grid_y(y_hat)][gx] = '.';
    }

    // 2. Plot actual data points ('*', or '#' if overlapping the line)
    for (const auto& [x, y] : reg.points) {
        int gx = to_grid_x(x);
        int gy = to_grid_y(y);
        canvas[gy][gx] = (canvas[gy][gx] == '.') ? '#' : '*';
    }

    std::cout << "\033[2J\033[H";
    std::cout << "=== MSE Linear Regression (" << label_y << " vs " << label_x << ") ===\n";
    std::cout << std::fixed << std::setprecision(4)
              << "Equation: y = " << reg.slope << " * x + " << reg.intercept
              << " | MSE: " << reg.mse << " | R^2: " << reg.r2 << "\n";
    std::cout << "Legend: [*] Data Point   [.] Regression Line   [#] Overlap\n\n";

    for (int r = 0; r < H; ++r) {
        double y_tick = max_y - (static_cast<double>(r) / (H - 1)) * (max_y - min_y);
        std::cout << std::setw(9) << std::setprecision(2) << y_tick << " |" << canvas[r] << "\n";
    }
    std::cout << "          +" << std::string(W, '-') << "\n";
    std::cout << "          " << std::left << std::setw(W / 2) << min_x
              << std::right << std::setw(W - W / 2) << max_x << "\n";
    std::cout << "\nPress any key to return to spreadsheet...";
    _getch();
}
// ==========================================
// USER TMP MACROS (Declared AFTER class Sheet)
// ==========================================
void register_user_macros(MacroBook<Sheet>& macros) {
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
    auto reg = compute_mse_regression(s, 0, 1); // Col A -> Col B
    if (!reg.valid) return;
    from("A:1"_c >> "A:10"_c)
        .map([&](double x) { return reg.slope * x + reg.intercept; })
        .into(s, "C:1"_c);
    });
}

void enable_ansi() {
    HANDLE hOut = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD dwMode = 0;
    GetConsoleMode(hOut, &dwMode);
    SetConsoleMode(hOut, dwMode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
}

int main() {
    enable_ansi();
    Sheet sheet;
    MacroRecorder recorder;
    sheet.recorder = &recorder;

    MacroBook<Sheet> macros;
    register_user_macros(macros);

    std::vector<std::string> macro_names = {"tva", "export_b", "predict_c"};

    // Seed sample data using compile-time literals ("A:1"_c)
    sheet.set("A:1"_c, "10");
    sheet.set("A:2"_c, "25");
    sheet.set("A:3"_c, "40");
    sheet.set("A:4"_c, "=SUM(A1:A3)");

    uint32_t cur_r = 0, cur_c = 0;
    const uint32_t VIEW_ROWS = 15, VIEW_COLS = 8;

    const char* THEME_BASE = "\033[30;48;2;255;140;0m";
    const char* THEME_INV  = "\033[40;38;2;255;140;0m";

    while (true) {
        std::cout << THEME_BASE << "\033[2J\033[H";
        // Header print:
        std::cout << "PureSheet + TMP DSL | Arrows: Move | Enter: Edit | R: "
                  << (recorder.active ? "[STOP REC]" : "Record")
                  << " | M: Run Macro | G: Graph | Q: Quit\n";


        if (recorder.active) {
            std::cout << THEME_INV << " *** RECORDING MACRO (" << recorder.steps.size()
                      << " steps) - Press R to stop & save *** " << THEME_BASE << "\n";
        }

        std::cout << "Cell [" << col_to_name(cur_c) << (cur_r + 1) << "] Raw: "
                  << (sheet.cells.count(pack_coord(cur_r, cur_c)) ? sheet.cells[pack_coord(cur_r, cur_c)].raw : "")
                  << "\n\n";

        std::cout << "     ";
        for (uint32_t c = 0; c < VIEW_COLS; ++c) {
            std::cout << std::setw(10) << col_to_name(c) << " ";
        }
        std::cout << "\n";

        for (uint32_t r = 0; r < VIEW_ROWS; ++r) {
            std::cout << std::setw(4) << (r + 1) << " ";
            for (uint32_t c = 0; c < VIEW_COLS; ++c) {
                std::string txt = sheet.display_text(r, c);
                if (txt.size() > 10) txt = txt.substr(0, 9) + "~";
                if (r == cur_r && c == cur_c) {
                    std::cout << THEME_INV << std::setw(10) << txt << THEME_BASE << " ";
                } else {
                    std::cout << std::setw(10) << txt << " ";
                }
            }
            std::cout << "\n";
        }

        int ch = _getch();
        if (ch == 0 || ch == 224) {
            int arrow = _getch();
            if (arrow == 72 && cur_r > 0) cur_r--;
            else if (arrow == 80 && cur_r + 1 < VIEW_ROWS) cur_r++;
            else if (arrow == 75 && cur_c > 0) cur_c--;
            else if (arrow == 77 && cur_c + 1 < VIEW_COLS) cur_c++;
        } else if (ch == 13) {
            std::cout << "\nEnter value or formula (=A1+B1, =SUM(A1:A5)): ";
            std::string input;
            std::getline(std::cin, input);
            sheet.set_cell(cur_r, cur_c, input);
        } else if (ch == 'r' || ch == 'R') {
            if (!recorder.active) {
                recorder.start();
            } else {
                recorder.active = false;
                if (!recorder.steps.empty()) {
                    std::cout << "\nSave recorded macro as: ";
                    std::string name;
                    std::getline(std::cin, name);
                    if (!name.empty()) {
                        auto captured = recorder.steps;
                        macros.add(name, [captured](Sheet& s) {
                            for (const auto& step : captured) {
                                s.set_cell(step.r, step.c, step.input);
                            }
                        });
                        macro_names.push_back(name);
                        recorder.export_tmp_cpp(name);
                    }
                }
            }
        } else if (ch == 'm' || ch == 'M') {
            std::cout << "\nAvailable macros: ";
            for (size_t i = 0; i < macro_names.size(); ++i) {
                std::cout << macro_names[i] << (i + 1 < macro_names.size() ? ", " : "");
            }
            std::cout << "\nRun macro: ";
            std::string name;
            std::getline(std::cin, name);
            // Temporarily pause recording while replaying a macro
            bool was_rec = recorder.active;
            recorder.active = false;
            macros.exec(name, sheet);
            recorder.active = was_rec;
                // Add inside the key-handling if/else chain:
        } else if (ch == 'g' || ch == 'G') {
            std::cout << "\nX column (e.g., A): ";
            std::string sx;
            std::getline(std::cin, sx);
            std::cout << "Y column (e.g., B): ";
            std::string sy;
            std::getline(std::cin, sy);

            int cx = parse_col_name(sx);
            int cy = parse_col_name(sy);
            if (cx >= 0 && cy >= 0) {
                auto reg = compute_mse_regression(sheet, static_cast<uint32_t>(cx), static_cast<uint32_t>(cy));
                if (reg.valid) {
                    draw_regression_chart(reg, col_to_name(cx), col_to_name(cy));
                } else {
                    std::cout << "Need at least 2 valid numeric (X, Y) pairs with distinct X values. Press any key...";
                    _getch();
                }
            } else {
                std::cout << "Invalid column name. Press any key...";
                _getch();
            }
        } else if (ch == 'q' || ch == 'Q') {
            std::cout << "\033[0m";
            break;
        }
    }
    return 0;
}
