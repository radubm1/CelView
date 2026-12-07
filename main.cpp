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
#include <cmath>
#include <cstring>

#include <windows.h>
#include <gl/GL.h>

// Dear ImGui headers
#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_opengl2.h"

#include "dsl.hpp" // TMP DSL (Cell<C, R>, ""_c, Range, Query, MacroBook)

// ==========================================
// CORE ENGINE
// ==========================================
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

    void export_tmp_cpp(const std::string& macro_name) const {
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
    void set(Cell<C, R>, double val) { set_raw(C, R, val); }

    template <uint32_t C, uint32_t R>
    void set(Cell<C, R>, const std::string& input) { set_cell(R, C, input); }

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

// ==========================================
// REGRESSION ENGINE
// ==========================================
struct RegressionResult {
    bool valid = false;
    double slope = 0.0;
    double intercept = 0.0;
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
        sum_x += x; sum_y += y; sum_xy += x * y; sum_xx += x * x;
    }
    double denom = n * sum_xx - sum_x * sum_x;
    if (std::abs(denom) < 1e-12) return res;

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

// ==========================================
// FORMULA RELATIVE REFERENCE SHIFT HELPER
// ==========================================
std::string shift_formula_refs(const std::string& raw, int dr, int dc) {
    if (raw.empty() || raw[0] != '=' || (dr == 0 && dc == 0)) return raw;
    std::string out = "=";
    size_t i = 1;
    while (i < raw.size()) {
        if (std::isalpha(static_cast<unsigned char>(raw[i]))) {
            size_t start = i;
            while (i < raw.size() && std::isalnum(static_cast<unsigned char>(raw[i]))) i++;
            std::string tok = raw.substr(start, i - start);
            // If followed by '(', it's a function name like SUM(, keep as-is
            if (i < raw.size() && raw[i] == '(') {
                out += tok;
            } else {
                uint32_t r = 0, c = 0;
                if (parse_cell_ref(tok, r, c)) {
                    int nr = std::max(0, static_cast<int>(r) + dr);
                    int nc = std::max(0, static_cast<int>(c) + dc);
                    out += col_to_name(static_cast<uint32_t>(nc)) + std::to_string(nr + 1);
                } else {
                    out += tok;
                }
            }
        } else {
            out.push_back(raw[i++]);
        }
    }
    return out;
}

// ==========================================
// GUI HELPER: NATIVE IMGUI REGRESSION CANVAS
// ==========================================
void RenderRegressionWindow(bool* p_open, const RegressionResult& reg, const std::string& lx, const std::string& ly) {
    if (!*p_open) return;
    ImGui::SetNextWindowSize(ImVec2(520, 400), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("MSE Linear Regression Plot", p_open)) {
        if (!reg.valid) {
            ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f),
                "Invalid data: Need at least 2 numeric (X, Y) pairs with distinct X values.");
        } else {
            ImGui::Text("Model: %s = %.4f * %s + %.4f   |   MSE: %.4f   |   R^2: %.4f",
                        ly.c_str(), reg.slope, lx.c_str(), reg.intercept, reg.mse, reg.r2);
            ImGui::Separator();

            ImVec2 canvas_p0 = ImGui::GetCursorScreenPos();
            ImVec2 canvas_sz = ImGui::GetContentRegionAvail();
            if (canvas_sz.x < 100.0f) canvas_sz.x = 100.0f;
            if (canvas_sz.y < 100.0f) canvas_sz.y = 100.0f;
            ImVec2 canvas_p1 = ImVec2(canvas_p0.x + canvas_sz.x, canvas_p0.y + canvas_sz.y);

            ImDrawList* draw_list = ImGui::GetWindowDrawList();
            draw_list->AddRectFilled(canvas_p0, canvas_p1, IM_COL32(25, 25, 28, 255));
            draw_list->AddRect(canvas_p0, canvas_p1, IM_COL32(255, 140, 0, 180));

            double min_x = reg.points[0].first, max_x = reg.points[0].first;
            double min_y = reg.points[0].second, max_y = reg.points[0].second;
            for (const auto& [x, y] : reg.points) {
                min_x = std::min(min_x, x); max_x = std::max(max_x, x);
                min_y = std::min(min_y, y); max_y = std::max(max_y, y);
            }
            double y_start = reg.slope * min_x + reg.intercept;
            double y_end   = reg.slope * max_x + reg.intercept;
            min_y = std::min({min_y, y_start, y_end});
            max_y = std::max({max_y, y_start, y_end});

            if (std::abs(max_x - min_x) < 1e-9) { min_x -= 1.0; max_x += 1.0; }
            if (std::abs(max_y - min_y) < 1e-9) { min_y -= 1.0; max_y += 1.0; }

            const float pad = 30.0f;
            auto to_screen = [&](double x, double y) -> ImVec2 {
                float nx = static_cast<float>((x - min_x) / (max_x - min_x));
                float ny = static_cast<float>((y - min_y) / (max_y - min_y));
                return ImVec2(
                    canvas_p0.x + pad + nx * (canvas_sz.x - 2 * pad),
                    canvas_p1.y - pad - ny * (canvas_sz.y - 2 * pad)
                );
            };

            draw_list->AddLine(to_screen(min_x, y_start), to_screen(max_x, y_end),
                               IM_COL32(255, 140, 0, 255), 2.5f);

            for (const auto& [x, y] : reg.points) {
                ImVec2 pt = to_screen(x, y);
                draw_list->AddCircleFilled(pt, 5.0f, IM_COL32(80, 220, 255, 255));
            }
        }
    }
    ImGui::End();
}

// ==========================================
// WIN32 + OPENGL2 BOILERPLATE
// ==========================================
struct WGL_WindowData { HDC hDC; };
static HGLRC g_hRC;
static WGL_WindowData g_MainWindow;
static int g_Width, g_Height;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

bool CreateDeviceWGL(HWND hWnd, WGL_WindowData* data) {
    HDC hDc = ::GetDC(hWnd);
    PIXELFORMATDESCRIPTOR pfd = { 0 };
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    const int pf = ::ChoosePixelFormat(hDc, &pfd);
    if (pf == 0 || ::SetPixelFormat(hDc, pf, &pfd) == FALSE) return false;
    ::ReleaseDC(hWnd, hDc);
    data->hDC = ::GetDC(hWnd);
    if (!g_hRC) g_hRC = wglCreateContext(data->hDC);
    return true;
}

LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    switch (msg) {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) { g_Width = LOWORD(lParam); g_Height = HIWORD(lParam); }
            return 0;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ==========================================
// MAIN ENTRY POINT
// ==========================================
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
    MacroRecorder recorder;
    sheet.recorder = &recorder;

    MacroBook<Sheet> macros;
    register_user_macros(macros);

    std::vector<std::string> macro_names;// = {"tva", "export_b", "predict_c"};

    auto saved_names = macros.get_names();
    macro_names.insert(macro_names.end(), saved_names.begin(), saved_names.end());


    sheet.set("A:1"_c, "10");
    sheet.set("A:2"_c, "25");
    sheet.set("A:3"_c, "40");
    sheet.set("A:4"_c, "=SUM(A1:A3)");

    // Selection & Inline Editing State
    uint32_t cur_r = 0, cur_c = 0;
    uint32_t anchor_r = 0, anchor_c = 0; // For Shift+Click / Shift+Arrow range selection
    const uint32_t VIEW_ROWS = 25, VIEW_COLS = 12;

    char formula_buf[256] = "10";
    bool is_editing_cell = false;
    bool focus_cell_input = false;
    char cell_edit_buf[256] = "";

    // Internal Clipboard State (Supports multi-cell ranges + relative formula shifting + OS TSV)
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

    auto sync_formula_bar = [&](uint32_t r, uint32_t c) {
        CellCoord id = pack_coord(r, c);
        std::string raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
        std::strncpy(formula_buf, raw.c_str(), sizeof(formula_buf) - 1);
        formula_buf[sizeof(formula_buf) - 1] = '\0';
    };

    auto select_cell = [&](uint32_t r, uint32_t c, bool extend_selection = false) {
        cur_r = r;
        cur_c = c;
        if (!extend_selection) {
            anchor_r = r;
            anchor_c = c;
        }
        sync_formula_bar(r, c);
    };

    auto start_editing = [&](uint32_t r, uint32_t c, const std::string& initial_text = "") {
        cur_r = r;
        cur_c = c;
        anchor_r = r;
        anchor_c = c;
        is_editing_cell = true;
        focus_cell_input = true;
        std::string start_str = initial_text;
        if (start_str.empty()) {
            CellCoord id = pack_coord(r, c);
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

    auto perform_copy = [&](bool cut) {
        uint32_t r1, c1, r2, c2;
        get_sel_bounds(r1, c1, r2, c2);
        clipboard.has_internal = true;
        clipboard.src_r = r1;
        clipboard.src_c = c1;
        clipboard.rows = r2 - r1 + 1;
        clipboard.cols = c2 - c1 + 1;
        clipboard.is_cut = cut;
        clipboard.raw_grid.assign(clipboard.rows, std::vector<std::string>(clipboard.cols, ""));

        std::ostringstream tsv;
        for (uint32_t r = r1; r <= r2; ++r) {
            for (uint32_t c = c1; c <= c2; ++c) {
                CellCoord id = pack_coord(r, c);
                std::string raw = sheet.cells.count(id) ? sheet.cells[id].raw : "";
                clipboard.raw_grid[r - r1][c - c1] = raw;

                // Export evaluated text to Windows OS clipboard (Excel compatible TSV)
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
            int dr = static_cast<int>(dest_r) - static_cast<int>(clipboard.src_r);
            int dc = static_cast<int>(dest_c) - static_cast<int>(clipboard.src_c);
            for (uint32_t i = 0; i < clipboard.rows; ++i) {
                for (uint32_t j = 0; j < clipboard.cols; ++j) {
                    uint32_t tr = dest_r + i;
                    uint32_t tc = dest_c + j;
                    if (tr < VIEW_ROWS && tc < VIEW_COLS) {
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
            // Fallback: parse external TSV/CSV text from Windows OS Clipboard (e.g. from Excel)
            const char* clip_txt = ImGui::GetClipboardText();
            if (clip_txt && clip_txt[0] != '\0') {
                std::istringstream iss(clip_txt);
                std::string line;
                uint32_t r_off = 0;
                while (std::getline(iss, line) && (dest_r + r_off) < VIEW_ROWS) {
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    std::istringstream row_ss(line);
                    std::string cell_val;
                    uint32_t c_off = 0;
                    while (std::getline(row_ss, cell_val, '\t') && (dest_c + c_off) < VIEW_COLS) {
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

        // --- GLOBAL GRID SHORTCUTS (Only when not typing inside a text input) ---
        if (!is_editing_cell && !io.WantTextInput) {
            bool shift = io.KeyShift;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow) && cur_r > 0)
                select_cell(cur_r - 1, cur_c, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow) && cur_r + 1 < VIEW_ROWS)
                select_cell(cur_r + 1, cur_c, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow) && cur_c > 0)
                select_cell(cur_r, cur_c - 1, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow) && cur_c + 1 < VIEW_COLS)
                select_cell(cur_r, cur_c + 1, shift);
            else if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                uint32_t r1, c1, r2, c2;
                get_sel_bounds(r1, c1, r2, c2);
                for (uint32_t r = r1; r <= r2; ++r)
                    for (uint32_t c = c1; c <= c2; ++c)
                        sheet.set_cell(r, c, "");
                sync_formula_bar(cur_r, cur_c);
                status_msg = "Cleared selection";
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C)) {
                perform_copy(false);
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_X)) {
                perform_copy(true);
            } else if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V)) {
                perform_paste();
            } else if (!io.KeyCtrl && !io.KeyAlt && io.InputQueueCharacters.Size > 0) {
                // Typing directly starts inline editing with that first character
                ImWchar ch = io.InputQueueCharacters[0];
                if (ch >= 32 && ch < 127) {
                    std::string first_char(1, static_cast<char>(ch));
                    start_editing(cur_r, cur_c, first_char);
                }
            }
        }

        // Full-window main workspace
        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGui::Begin("Workspace", nullptr,
                     ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                     ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus);

        // --- TOP TOOLBAR: CLIPBOARD, MACROS & REGRESSION ---
        if (ImGui::Button("Copy")) perform_copy(false);
        ImGui::SameLine();
        if (ImGui::Button("Cut")) perform_copy(true);
        ImGui::SameLine();
        if (ImGui::Button("Paste")) perform_paste();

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
                    macro_names.push_back(name);
                    selected_macro = static_cast<int>(macro_names.size()) - 1;
                    recorder.export_tmp_cpp(name);
                    macro_name_buf[0] = '\0';
                }
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel", ImVec2(120, 0))) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

        ImGui::SameLine();
        ImGui::SetNextItemWidth(120);
        if (ImGui::BeginCombo("##MacroSelect", macro_names[selected_macro].c_str())) {
            for (int i = 0; i < static_cast<int>(macro_names.size()); ++i) {
                bool is_sel = (selected_macro == i);
                if (ImGui::Selectable(macro_names[i].c_str(), is_sel)) selected_macro = i;
                if (is_sel) ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine();
        if (ImGui::Button("Run Macro")) {
            bool was_rec = recorder.active;
            recorder.active = false;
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

        // --- FORMULA BAR ---
        uint32_t sel_r1, sel_c1, sel_r2, sel_c2;
        get_sel_bounds(sel_r1, sel_c1, sel_r2, sel_c2);
        std::string active_label = col_to_name(cur_c) + std::to_string(cur_r + 1);
        if (sel_r1 != sel_r2 || sel_c1 != sel_c2) {
            active_label = col_to_name(sel_c1) + std::to_string(sel_r1 + 1) + ":" +
                           col_to_name(sel_c2) + std::to_string(sel_r2 + 1);
        }

        ImGui::Text("Sel [%s]:", active_label.c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-80);
        if (ImGui::InputText("##FormulaBar", formula_buf, sizeof(formula_buf),
                             ImGuiInputTextFlags_EnterReturnsTrue)) {
            sheet.set_cell(cur_r, cur_c, std::string(formula_buf));
            is_editing_cell = false;
        }
        ImGui::SameLine();
        if (ImGui::Button("Apply", ImVec2(70, 0))) {
            sheet.set_cell(cur_r, cur_c, std::string(formula_buf));
            is_editing_cell = false;
        }

        ImGui::Separator();

        // --- SPREADSHEET TABLE ---
        ImGuiTableFlags flags = ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_ScrollX | ImGuiTableFlags_ScrollY |
                                ImGuiTableFlags_SizingFixedFit;

        float footer_height = ImGui::GetFrameHeightWithSpacing();
        if (ImGui::BeginTable("SpreadsheetGrid", VIEW_COLS + 1, flags, ImVec2(0, -footer_height))) {
            ImGui::TableSetupScrollFreeze(1, 1);
            ImGui::TableSetupColumn("#", ImGuiTableColumnFlags_WidthFixed, 36.0f);
            for (uint32_t c = 0; c < VIEW_COLS; ++c) {
                ImGui::TableSetupColumn(col_to_name(c).c_str(), ImGuiTableColumnFlags_WidthFixed, 95.0f);
            }
            ImGui::TableHeadersRow();

            for (uint32_t r = 0; r < VIEW_ROWS; ++r) {
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextDisabled("%u", r + 1);

                for (uint32_t c = 0; c < VIEW_COLS; ++c) {
                    ImGui::TableSetColumnIndex(c + 1);
                    ImGui::PushID(static_cast<int>(r * 1000 + c));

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
                            sheet.set_cell(r, c, std::string(cell_edit_buf));
                            sync_formula_bar(r, c);
                            is_editing_cell = false;
                            if (cur_r + 1 < VIEW_ROWS) select_cell(cur_r + 1, cur_c, false);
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

                        // Right-click context menu on any cell
                        if (ImGui::BeginPopupContextItem("CellContext")) {
                            if (!in_range) select_cell(r, c, false);
                            if (ImGui::MenuItem("Copy", "Ctrl+C")) perform_copy(false);
                            if (ImGui::MenuItem("Cut", "Ctrl+X")) perform_copy(true);
                            if (ImGui::MenuItem("Paste", "Ctrl+V")) perform_paste();
                            ImGui::Separator();
                            if (ImGui::MenuItem("Clear", "Del")) {
                                uint32_t cr1, cc1, cr2, cc2;
                                get_sel_bounds(cr1, cc1, cr2, cc2);
                                for (uint32_t rr = cr1; rr <= cr2; ++rr)
                                    for (uint32_t cc = cc1; cc <= cc2; ++cc)
                                        sheet.set_cell(rr, cc, "");
                                sync_formula_bar(cur_r, cur_c);
                            }
                            ImGui::EndPopup();
                        }

                        if (is_primary && !io.WantTextInput &&
                            (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_F2))) {
                            start_editing(r, c);
                        }
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndTable();
        }

        // --- STATUS BAR ---
        ImGui::TextDisabled("Status: %s  |  Tips: Shift+Click or Shift+Arrows to select range | Ctrl+C / Ctrl+X / Ctrl+V",
                            status_msg.c_str());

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
