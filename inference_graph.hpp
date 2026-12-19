#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "imgui.h"
#include "sheet.hpp"

struct InferenceGraph {
    std::unordered_map<CellCoord, std::unordered_set<CellCoord>> formula_parents;
    std::unordered_map<CellCoord, std::unordered_set<CellCoord>> formula_children;

    std::unordered_map<std::string, std::unordered_set<std::string>> direct_parents;
    std::unordered_map<std::string, std::unordered_set<std::string>> direct_children;
    std::unordered_map<std::string, CellCoord> primary_cell;
    std::unordered_map<CellCoord, std::string> cell_to_entity;
};

ImU32 heat_color(float t, float alpha = 0.38f);
size_t compute_sheet_hash(const Sheet& sheet);
std::string normalize_text(const std::string& s);
bool is_pure_text_value(const CellValue& v, std::string& out_norm);
std::string coord_key(CellCoord id);

InferenceGraph build_inference_graph(Sheet& sheet);
std::vector<std::pair<CellCoord, int>> infer_higher_order_ancestors(const InferenceGraph& g, CellCoord start_coord);
std::vector<std::pair<CellCoord, int>> infer_higher_order_descendants(const InferenceGraph& g, CellCoord start_coord);

std::string format_coord_list(const std::unordered_set<CellCoord>& coords);
std::string format_inferred_list(const std::vector<std::pair<CellCoord, int>>& items, bool is_ancestor);
