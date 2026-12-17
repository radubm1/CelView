#include "sheet.hpp"
#include "macros.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

// Bugete pentru expandarea statică a dependențelor (inclusiv range-urile).
// Rețelele practice sunt mici; limitele previn blocarea UI-ului pe range-uri absurde.
constexpr uint64_t MAX_RANGE_DEP_CELLS = 1000000;
constexpr size_t MAX_FORMULA_DEPS = 2000000;

// Extrage static toate referințele de celule din formula (inclusiv range-urile
// A1:B2), fără evaluare. Acoperă același subset de gramatică ca Parser-ul de runtime;
// e o supersetă sigură (include și referințele de pe ramuri care ar eșua la evaluare).
void extract_cell_refs(const std::string& src, std::vector<CellCoord>& refs) {
    const size_t n = src.size();
    size_t i = (n > 0 && src[0] == '=') ? 1 : 0;
    size_t total = 0;

    auto add_range = [&](uint32_t r1, uint32_t c1, uint32_t r2, uint32_t c2) {
        if (r1 > r2) std::swap(r1, r2);
        if (c1 > c2) std::swap(c1, c2);
        uint64_t area = static_cast<uint64_t>(r2 - r1 + 1) * static_cast<uint64_t>(c2 - c1 + 1);
        if (area > MAX_RANGE_DEP_CELLS || total + area > MAX_FORMULA_DEPS) return;
        for (uint32_t r = r1; r <= r2; ++r) {
            for (uint32_t c = c1; c <= c2; ++c) {
                refs.push_back(pack_coord(r, c));
            }
        }
        total += static_cast<size_t>(area);
    };

    while (i < n && total < MAX_FORMULA_DEPS) {
        unsigned char ch = static_cast<unsigned char>(src[i]);
        if (std::isalpha(ch)) {
            size_t start = i;
            while (i < n) {
                unsigned char t = static_cast<unsigned char>(src[i]);
                if (!std::isalnum(t) && t != ':') break;
                ++i;
            }
            // Urmat de '(' => nume de funcție, nu referință de celulă.
            if (i < n && src[i] == '(') continue;

            std::string tok = src.substr(start, i - start);
            size_t colon = tok.find(':');
            if (colon != std::string::npos) {
                uint32_t r1 = 0, c1 = 0, r2 = 0, c2 = 0;
                if (parse_cell_ref(tok.substr(0, colon), r1, c1) &&
                    parse_cell_ref(tok.substr(colon + 1), r2, c2)) {
                    add_range(r1, c1, r2, c2);
                }
            } else {
                uint32_t r = 0, c = 0;
                if (parse_cell_ref(tok, r, c)) {
                    refs.push_back(pack_coord(r, c));
                    ++total;
                }
            }
        } else if (std::isdigit(ch) || ch == '.') {
            // Număr: consumă ca strtod (inclusiv exponentul), ca "1E5" să nu fie
            // interpretat greșit ca referința E5.
            while (i < n) {
                unsigned char t = static_cast<unsigned char>(src[i]);
                if (!std::isdigit(t) && t != '.') break;
                ++i;
            }
            if (i < n && (src[i] == 'e' || src[i] == 'E')) {
                size_t j = i + 1;
                if (j < n && (src[j] == '+' || src[j] == '-')) ++j;
                if (j < n && std::isdigit(static_cast<unsigned char>(src[j]))) {
                    i = j + 1;
                    while (i < n && std::isdigit(static_cast<unsigned char>(src[i]))) ++i;
                }
            }
        } else {
            ++i;
        }
    }
}

} // namespace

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
        col = col * 26 + (std::toupper(static_cast<unsigned char>(tok[i])) - 'A' + 1);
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

std::string shift_formula_refs(const std::string& raw, int dr, int dc) {
    if (raw.empty() || raw[0] != '=' || (dr == 0 && dc == 0)) return raw;
    std::string out = "=";
    size_t i = 1;
    while (i < raw.size()) {
        if (std::isalpha(static_cast<unsigned char>(raw[i]))) {
            size_t start = i;
            while (i < raw.size() && std::isalnum(static_cast<unsigned char>(raw[i]))) i++;
            std::string tok = raw.substr(start, i - start);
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

double Sheet::at(uint32_t c, uint32_t r) const {
    bool err = false;
    std::string msg;
    return const_cast<Sheet*>(this)->get_number(r, c, UINT64_MAX, err, msg);
}

void Sheet::set_raw(uint32_t c, uint32_t r, double val) {
    std::ostringstream oss;
    oss << val;
    set_cell(r, c, oss.str());
}

void Sheet::set_cell(uint32_t r, uint32_t c, const std::string& input) {
    if (recorder) recorder->record(r, c, input);
    CellCoord id = pack_coord(r, c);
    CellData& cell = cells[id];

    for (CellCoord old_dep : cell.deps) {
        if (cells.count(old_dep)) cells[old_dep].rdeps.erase(id);
    }
    cell.deps.clear();
    cell.raw = input;

    // Construiește imediat arcele deps/rdeps din formula (fără evaluare),
    // ca bake-ul topologic, propagarea dirty și motorul de inferență să vadă
    // graful complet chiar și pentru celulele niciodată afișate/evaluate.
    if (!input.empty() && input[0] == '=') {
        std::vector<CellCoord> refs;
        extract_cell_refs(input, refs);
        for (CellCoord dep : refs) {
            cell.deps.insert(dep);
            cells[dep].rdeps.insert(id);
        }
    }
    mark_dirty(id);
}

void Sheet::mark_dirty(CellCoord id) {
    std::vector<CellCoord> stack(1, id);
    std::unordered_set<CellCoord> visited;
    while (!stack.empty()) {
        CellCoord cur = stack.back();
        stack.pop_back();
        if (!visited.insert(cur).second) continue;
        auto it = cells.find(cur);
        if (it == cells.end()) continue;
        it->second.dirty = true;
        for (CellCoord parent : it->second.rdeps) stack.push_back(parent);
    }
}

CellValue Sheet::evaluate(uint32_t r, uint32_t c) {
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

double Sheet::get_number(uint32_t r, uint32_t c, CellCoord requester, bool& err, std::string& err_msg) {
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

std::string Sheet::display_text(uint32_t r, uint32_t c) {
    CellValue v = evaluate(r, c);
    if (std::holds_alternative<std::monostate>(v)) return "";
    if (std::holds_alternative<double>(v)) {
        std::ostringstream oss;
        oss << std::fixed << std::setprecision(4) << std::get<double>(v);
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

void Sheet::Parser::skip_ws() {
    while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) pos++;
}

double Sheet::Parser::parse_expr() {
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

double Sheet::Parser::parse_term() {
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

double Sheet::Parser::parse_factor() {
    skip_ws();
    if (pos >= src.size()) { err = true; return 0.0; }
    if (src[pos] == '-') {
        pos++;
        return -parse_factor();
    }
    if (src[pos] == '+') {
        pos++;
        return parse_factor();
    }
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
        for (auto& ch : ident) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));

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

template <typename Fn>
bool Sheet::Parser::eval_range(const std::string& arg, Fn&& callback) {
    if (arg.empty()) return false;

    std::vector<std::string> tokens;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i <= arg.size(); ++i) {
        if (i == arg.size() || (arg[i] == ',' && depth == 0)) {
            std::string part = arg.substr(start, i - start);
            size_t first = part.find_first_not_of(" \t\r\n");
            if (first == std::string::npos) return false;
            size_t last = part.find_last_not_of(" \t\r\n");
            tokens.push_back(part.substr(first, last - first + 1));
            start = i + 1;
        } else if (arg[i] == '(') {
            depth++;
        } else if (arg[i] == ')') {
            depth--;
            if (depth < 0) return false;
        }
    }
    if (depth != 0) return false;

    for (const std::string& tok : tokens) {
        size_t colon = tok.find(':');
        if (colon != std::string::npos) {
            uint32_t r1, c1, r2, c2;
            if (!parse_cell_ref(tok.substr(0, colon), r1, c1) ||
                !parse_cell_ref(tok.substr(colon + 1), r2, c2)) {
                return false;
            }
            if (r1 > r2) std::swap(r1, r2);
            if (c1 > c2) std::swap(c1, c2);

            for (uint32_t r = r1; r <= r2; ++r) {
                for (uint32_t c = c1; c <= c2; ++c) {
                    double val = sheet.get_number(r, c, owner, err, err_msg);
                    if (err) return false;
                    callback(val);
                }
            }
        } else {
            Parser sub{tok, 0, sheet, owner};
            double val = sub.parse_expr();
            sub.skip_ws();
            if (sub.err || sub.pos != tok.size()) {
                err = true;
                if (!sub.err_msg.empty()) err_msg = sub.err_msg;
                return false;
            }
            callback(val);
        }
    }
    return true;
}

double Sheet::Parser::parse_func(std::string name) {
    skip_ws();
    size_t start = pos;
    int depth = 1;
    while (pos < src.size() && depth > 0) {
        if (src[pos] == '(') depth++;
        else if (src[pos] == ')') depth--;
        if (depth > 0) pos++;
    }

    if (depth != 0 || pos >= src.size() || src[pos] != ')') {
        err = true;
        return 0.0;
    }

    std::string arg = src.substr(start, pos - start);
    pos++;

    for (char& ch : name) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));

    using FuncHandler = std::function<double(const std::string&)>;
    const std::unordered_map<std::string, FuncHandler> builtins = {
        {"SUM", [this](const std::string& a) {
            double total = 0.0;
            if (!eval_range(a, [&](double v) { total += v; })) err = true;
            return total;
        }},
        {"AVERAGE", [this](const std::string& a) {
            double total = 0.0;
            size_t count = 0;
            if (!eval_range(a, [&](double v) { total += v; ++count; }) || count == 0) err = true;
            return count > 0 ? total / count : 0.0;
        }},
        {"MIN", [this](const std::string& a) {
            double best = 0.0;
            bool first = true;
            if (!eval_range(a, [&](double v) { best = first ? v : std::min(best, v); first = false; }) || first) err = true;
            return best;
        }},
        {"MAX", [this](const std::string& a) {
            double best = 0.0;
            bool first = true;
            if (!eval_range(a, [&](double v) { best = first ? v : std::max(best, v); first = false; }) || first) err = true;
            return best;
        }},
        {"EXP", [this](const std::string& a) {
            Parser sub{a, 0, sheet, owner};
            double val = sub.parse_expr();
            sub.skip_ws();
            if (sub.err || sub.pos != a.size()) {
                err = true;
                if (!sub.err_msg.empty()) err_msg = sub.err_msg;
                return 0.0;
            }
            return std::exp(val);
        }},
        {"COUNT", [this](const std::string& a) {
            double count = 0.0;
            if (!eval_range(a, [&](double) { count += 1.0; })) {
                if (err_msg == "#VALUE!") {
                    // Fallback pentru COUNT când intervalul/lista conține și celule cu text:
                    // resetăm eroarea #VALUE! și numărăm elementele ne-goale (numere + text)
                    err = false;
                    err_msg.clear();
                    count = 0.0;

                    std::vector<std::string> tokens;
                    int depth = 0;
                    size_t start = 0;
                    for (size_t i = 0; i <= a.size(); ++i) {
                        if (i == a.size() || (a[i] == ',' && depth == 0)) {
                            std::string part = a.substr(start, i - start);
                            size_t first = part.find_first_not_of(" \t\r\n");
                            if (first == std::string::npos) { err = true; return 0.0; }
                            size_t last = part.find_last_not_of(" \t\r\n");
                            tokens.push_back(part.substr(first, last - first + 1));
                            start = i + 1;
                        } else if (a[i] == '(') depth++;
                        else if (a[i] == ')') depth--;
                    }

                    auto check_cell = [&](uint32_t r, uint32_t c) -> bool {
                        bool cell_err = false;
                        std::string cell_msg;
                        sheet.get_number(r, c, owner, cell_err, cell_msg);
                        if (!cell_err) {
                            // Poate fi double sau std::monostate (celulă goală)
                            if (!sheet.display_text(r, c).empty()) count += 1.0;
                            return true;
                        }
                        if (cell_msg == "#VALUE!") {
                            // Celula conține text (std::string)
                            count += 1.0;
                            return true;
                        }
                        // Alte erori reale (#CYCLE!, #DIV/0!, etc.) se propagă
                        err = true;
                        err_msg = cell_msg;
                        return false;
                    };

                    for (const std::string& tok : tokens) {
                        size_t colon = tok.find(':');
                        if (colon != std::string::npos) {
                            uint32_t r1, c1, r2, c2;
                            if (!parse_cell_ref(tok.substr(0, colon), r1, c1) ||
                                !parse_cell_ref(tok.substr(colon + 1), r2, c2)) {
                                err = true;
                                return 0.0;
                            }
                            if (r1 > r2) std::swap(r1, r2);
                            if (c1 > c2) std::swap(c1, c2);
                            for (uint32_t r = r1; r <= r2; ++r) {
                                for (uint32_t c = c1; c <= c2; ++c) {
                                    if (!check_cell(r, c)) return 0.0;
                                }
                            }
                        } else {
                            uint32_t r = 0, c = 0;
                            if (parse_cell_ref(tok, r, c)) {
                                if (!check_cell(r, c)) return 0.0;
                            } else {
                                Parser sub{tok, 0, sheet, owner};
                                sub.parse_expr();
                                sub.skip_ws();
                                if (sub.err || sub.pos != tok.size()) {
                                    err = true;
                                    if (!sub.err_msg.empty()) err_msg = sub.err_msg;
                                    return 0.0;
                                }
                                count += 1.0;
                            }
                        }
                    }
                    return count;
                }
                err = true;
            }
            return count;
        }}
    };

    auto it = builtins.find(name);
    if (it == builtins.end()) {
        err = true;
        err_msg = "#NAME?";
        return 0.0;
    }

    double result = it->second(arg);
    if (err && err_msg.empty()) err_msg = "#VALUE!";
    return err ? 0.0 : result;
}

CellValue Sheet::eval_formula(CellCoord owner, const std::string& expr) {
    // Elimină spațiile de la început și sfârșit
    size_t first = expr.find_first_not_of(" \t\r\n");
    if (first != std::string::npos) {
        size_t last = expr.find_last_not_of(" \t\r\n");
        std::string trimmed = expr.substr(first, last - first + 1);

        // Dacă formula este doar o referință directă (ex: =I2), păstrează tipul original (inclusiv text)
        uint32_t r = 0, c = 0;
        if (parse_cell_ref(trimmed, r, c)) {
            CellCoord target = pack_coord(r, c);
            if (owner != UINT64_MAX) {
                cells[owner].deps.insert(target);
                cells[target].rdeps.insert(owner);
            }
            return evaluate(r, c);
        }
    }

    Parser p{expr, 0, *this, owner};
    double res = p.parse_expr();
    p.skip_ws();
    if (p.err || p.pos != expr.size()) return CellError{p.err_msg};
    return res;
}

// Escapes quotes and backslashes so strings/formulas remain valid C++ literals
static std::string escape_cpp_string(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for (char ch : input) {
        if (ch == '"' || ch == '\\') out += '\\';
        out += ch;
    }
    return out;
}

bool Sheet::save_to_file(const std::string& filepath) const {
    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open()) return false;

    out << "CELVIEW_SHEET 1\n";
    for (const auto& [coord, data] : cells) {
        if (data.raw.empty()) continue;

        uint32_t r = static_cast<uint32_t>(coord >> 32);
        uint32_t c = static_cast<uint32_t>(coord & 0xFFFFFFFFULL);

        // Format: r c byte_length\n<exact raw bytes>\n
        out << r << ' ' << c << ' ' << data.raw.size() << '\n';
        out.write(data.raw.data(), static_cast<std::streamsize>(data.raw.size()));
        out.put('\n');
    }
    return true;
}

bool Sheet::load_from_file(const std::string& filepath) {
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open()) return false;

    std::string header;
    int version = 0;
    if (!(in >> header >> version) || header != "CELVIEW_SHEET") {
        return false;
    }

    // Clear existing grid state before loading
    cells.clear();
    visiting.clear();

    uint32_t r = 0, c = 0;
    size_t len = 0;
    while (in >> r >> c >> len) {
        in.get(); // Consume the single '\n' after byte_length
        std::string raw(len, '\0');
        if (len > 0) {
            in.read(&raw[0], static_cast<std::streamsize>(len));
        }
        in.get(); // Consume trailing '\n'

        // Re-populates cell and rebuilds dependency graph (deps/rdeps)
        set_cell(r, c, raw);
    }
    return true;
}

std::pair<uint32_t, uint32_t> Sheet::used_bounds() {
    uint32_t max_r = 0, max_c = 0;
    for (const auto& [coord, data] : cells) {
        if (data.raw.empty()) continue;
        uint32_t r = static_cast<uint32_t>(coord >> 32);
        uint32_t c = static_cast<uint32_t>(coord & 0xFFFFFFFFULL);
        max_r = std::max(max_r, r);
        max_c = std::max(max_c, c);
    }
    return {max_r, max_c};
}

static std::string csv_escape(const std::string& s) {
    bool need_quote = s.find_first_of(",\"\n\r") != std::string::npos;
    if (!need_quote) return s;
    std::string out = "\"";
    for (char ch : s) {
        if (ch == '"') out += "\"\"";
        else out += ch;
    }
    out += "\"";
    return out;
}

static std::string json_escape(const std::string& s) {
    std::string out;
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", ch);
                    out += buf;
                } else out += ch;
        }
    }
    return out;
}

bool Sheet::export_csv(const std::string& filepath) {
    auto [max_r, max_c] = used_bounds();
    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open()) return false;
    for (uint32_t r = 0; r <= max_r; ++r) {
        for (uint32_t c = 0; c <= max_c; ++c) {
            if (c) out << ',';
            out << csv_escape(display_text(r, c));
        }
        out << '\n';
    }
    return true;
}

bool Sheet::export_json(const std::string& filepath) {
    auto [max_r, max_c] = used_bounds();
    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open()) return false;
    out << "{\"rows\":" << (max_r + 1) << ",\"cols\":" << (max_c + 1) << ",\"cells\":[";
    bool first = true;
    for (uint32_t r = 0; r <= max_r; ++r) {
        for (uint32_t c = 0; c <= max_c; ++c) {
            CellCoord id = pack_coord(r, c);
            if (!cells.count(id) || cells[id].raw.empty()) continue;
            if (!first) out << ',';
            first = false;
            CellValue v = evaluate(r, c);
            out << "{\"cell\":\"" << col_to_name(c) << (r + 1) << "\","
                << "\"raw\":\"" << json_escape(cells[id].raw) << "\",";
            if (std::holds_alternative<double>(v)) {
                std::ostringstream oss;
                oss << std::setprecision(15) << std::get<double>(v);
                out << "\"value\":" << oss.str();
            } else if (std::holds_alternative<std::monostate>(v)) {
                out << "\"value\":null";
            } else if (std::holds_alternative<std::string>(v)) {
                out << "\"value\":\"" << json_escape(std::get<std::string>(v)) << "\"";
            } else {
                out << "\"value\":\"" << json_escape(std::get<CellError>(v).msg) << "\"";
            }
            out << '}';
        }
    }
    out << "]}\n";
    return true;
}
