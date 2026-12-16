#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>
#include "dsl.hpp"

struct MacroRecorder;

using CellCoord = uint64_t;

inline CellCoord pack_coord(uint32_t r, uint32_t c) {
    return (static_cast<uint64_t>(r) << 32) | c;
}

std::string col_to_name(uint32_t col);
bool parse_cell_ref(const std::string& tok, uint32_t& r, uint32_t& c);
std::string shift_formula_refs(const std::string& raw, int dr, int dc);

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

    double at(uint32_t c, uint32_t r) const;
    void set_raw(uint32_t c, uint32_t r, double val);

    template <uint32_t C, uint32_t R>
    void set(Cell<C, R>, double val) { set_raw(C, R, val); }

    template <uint32_t C, uint32_t R>
    void set(Cell<C, R>, const std::string& input) { set_cell(R, C, input); }

    void set_cell(uint32_t r, uint32_t c, const std::string& input);
    void mark_dirty(CellCoord id);
    CellValue evaluate(uint32_t r, uint32_t c);
    double get_number(uint32_t r, uint32_t c, CellCoord requester, bool& err, std::string& err_msg);
    std::string display_text(uint32_t r, uint32_t c);
    CellValue get_cell_value(uint32_t r, uint32_t c, CellCoord requester);

    bool save_to_file(const std::string& filepath) const;
    bool load_from_file(const std::string& filepath);

    std::pair<uint32_t, uint32_t> used_bounds();
    bool export_csv(const std::string& filepath);
    bool export_json(const std::string& filepath);

private:
    struct Parser {
        const std::string& src;
        size_t pos = 0;
        Sheet& sheet;
        CellCoord owner;
        bool err = false;
        std::string err_msg = "#ERR!";

        void skip_ws();
        double parse_expr();
        double parse_term();
        double parse_factor();
        double parse_func(std::string name);
        bool eval_arg(const std::string& arg, std::vector<double>& out);

        template <typename Fn>
        bool eval_range(const std::string& arg, Fn&& callback);
    };

    CellValue eval_formula(CellCoord owner, const std::string& expr);
};
