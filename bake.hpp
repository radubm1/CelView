#pragma once

#include <cstdint>
#include <string>
#include <vector>
#include "sheet.hpp"

struct AstNode {
    enum class Kind : uint8_t { Number, String, CellRef, RangeRef, BinOp, FuncCall, Error };
    Kind kind = Kind::Number;

    double num = 0.0;
    std::string text;
    uint32_t c1 = 0, r1 = 0, c2 = 0, r2 = 0;
    char op = 0;

    // Metrici ponderate calculate in etapa de bake
    uint32_t weight = 1;        // Cost computational al subarborelui
    uint32_t depth = 0;         // Rang topologic (0 = valoare bruta, >0 = strat de calcul)
    uint32_t spatial_cost = 0;  // Distanta Manhattan cumulata fata de referinte

    std::vector<AstNode> children;
};

struct BakedCell {
    CellCoord coord;
    uint32_t r;
    uint32_t c;
    std::string raw;
    AstNode ast;
};

struct BakedSheet {
    std::vector<BakedCell> ordered_cells; // Sortate topologic
    bool has_cycles = false;
    uint32_t max_depth = 0;
    uint64_t total_weight = 0;
};

// Construieste IR-ul topologic cu noduri AST ponderate
BakedSheet bake_sheet(const Sheet& sheet);

// Exporta foaia coapta (AST ponderat + date brute) in format .cel
bool save_baked_cel(const Sheet& sheet, const std::string& filepath);

// Incarca un fisier .cel copt inapoi in Sheet (reconstruind rapid graful intr-o singura trecere)
bool load_baked_cel(Sheet& sheet, const std::string& filepath);
