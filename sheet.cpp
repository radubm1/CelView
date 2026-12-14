#include "sheet.hpp"
#include "macros.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <functional>
#include <iomanip>
#include <sstream>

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
    mark_dirty(id);
}

void Sheet::mark_dirty(CellCoord id) {
    if (!cells.count(id)) return;
    cells[id].dirty = true;
    for (CellCoord parent : cells[id].rdeps) {
        if (cells.count(parent) && !cells[parent].dirty) {
            mark_dirty(parent);
        }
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
    size_t colon = arg.find(':');
    if (colon == std::string::npos) return false;

    uint32_t r1, c1, r2, c2;
    if (!parse_cell_ref(arg.substr(0, colon), r1, c1) ||
        !parse_cell_ref(arg.substr(colon + 1), r2, c2)) {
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
    return true;
}

double Sheet::Parser::parse_func(std::string name) {
    skip_ws();
    size_t start = pos;
    while (pos < src.size() && src[pos] != ')') pos++;
    std::string arg = src.substr(start, pos - start);

    if (pos < src.size() && src[pos] == ')') pos++;
    else { err = true; return 0.0; }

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
        {"COUNT", [this](const std::string& a) {
            double count = 0.0;
            if (!eval_range(a, [&](double) { count += 1.0; })) err = true;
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
    Parser p{expr, 0, *this, owner};
    double res = p.parse_expr();
    p.skip_ws();
    if (p.err || p.pos != expr.size()) return CellError{p.err_msg};
    return res;
}

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <string>
#include <utility>
#include <vector>
#include "sheet.hpp"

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

