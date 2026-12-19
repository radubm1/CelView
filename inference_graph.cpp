#include "inference_graph.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <functional>

ImU32 heat_color(float t, float alpha) {
    t = std::clamp(t, 0.0f, 1.0f);
    float r = std::clamp(1.5f - std::abs(4.0f * t - 3.0f), 0.0f, 1.0f);
    float g = std::clamp(1.5f - std::abs(4.0f * t - 2.0f), 0.0f, 1.0f);
    float b = std::clamp(1.5f - std::abs(4.0f * t - 1.0f), 0.0f, 1.0f);
    return ImGui::GetColorU32(ImVec4(r, g, b, alpha));
}

size_t compute_sheet_hash(const Sheet& sheet) {
    size_t h = sheet.cells.size();
    std::hash<std::string> str_hash;
    for (const auto& [coord, data] : sheet.cells) {
        h ^= std::hash<uint64_t>{}(coord) + 0x9e3779b9 + (h << 6) + (h >> 2);
        h ^= str_hash(data.raw) + 0x9e3779b9 + (h << 6) + (h >> 2);
    }
    return h;
}

std::string normalize_text(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    std::string out = s.substr(first, last - first + 1);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

bool is_pure_text_value(const CellValue& v, std::string& out_norm) {
    if (!std::holds_alternative<std::string>(v)) return false;
    out_norm = normalize_text(std::get<std::string>(v));
    if (out_norm.empty()) return false;
    char* endptr = nullptr;
    std::strtod(out_norm.c_str(), &endptr);
    if (endptr != out_norm.c_str() && *endptr == '\0') return false;
    return true;
}

std::string coord_key(CellCoord id) {
    uint32_t r = static_cast<uint32_t>(id >> 32);
    uint32_t c = static_cast<uint32_t>(id & 0xFFFFFFFFULL);
    return col_to_name(c) + std::to_string(r + 1);
}

InferenceGraph build_inference_graph(Sheet& sheet) {
    InferenceGraph g;

    std::vector<CellCoord> all_coords;
    all_coords.reserve(sheet.cells.size());
    for (const auto& [coord, _] : sheet.cells) {
        all_coords.push_back(coord);
    }
    std::sort(all_coords.begin(), all_coords.end());

    for (CellCoord coord : all_coords) {
        const auto& data = sheet.cells[coord];
        uint32_t r = static_cast<uint32_t>(coord >> 32);
        uint32_t c = static_cast<uint32_t>(coord & 0xFFFFFFFFULL);

        std::string entity;
        if (!data.raw.empty()) {
            CellValue val = sheet.evaluate(r, c);
            std::string norm;
            if (is_pure_text_value(val, norm)) {
                entity = "TXT:" + norm;
            }
        }
        if (entity.empty()) {
            entity = "CELL:" + coord_key(coord);
        }

        g.cell_to_entity[coord] = entity;
        if (!g.primary_cell.count(entity)) {
            g.primary_cell[entity] = coord;
        }
    }

    for (CellCoord coord : all_coords) {
        const auto& data = sheet.cells[coord];
        const std::string& child_ent = g.cell_to_entity[coord];

        for (CellCoord d : data.deps) {
            if (d != coord) {
                g.formula_parents[coord].insert(d);
                g.formula_children[d].insert(coord);

                if (g.cell_to_entity.count(d)) {
                    const std::string& parent_ent = g.cell_to_entity[d];
                    if (parent_ent != child_ent) {
                        g.direct_parents[child_ent].insert(parent_ent);
                        g.direct_children[parent_ent].insert(child_ent);
                    }
                }
            }
        }
        for (CellCoord rd : data.rdeps) {
            if (rd != coord) {
                g.formula_children[coord].insert(rd);
                g.formula_parents[rd].insert(coord);

                if (g.cell_to_entity.count(rd)) {
                    const std::string& rchild_ent = g.cell_to_entity[rd];
                    if (rchild_ent != child_ent) {
                        g.direct_parents[rchild_ent].insert(child_ent);
                        g.direct_children[child_ent].insert(rchild_ent);
                    }
                }
            }
        }

        if (child_ent.rfind("TXT:", 0) == 0) {
            uint32_t r = static_cast<uint32_t>(coord >> 32);
            uint32_t c = static_cast<uint32_t>(coord & 0xFFFFFFFFULL);
            CellCoord right_coord = pack_coord(r, c + 1);
            auto it_right = g.cell_to_entity.find(right_coord);
            if (it_right != g.cell_to_entity.end() && it_right->second.rfind("TXT:", 0) == 0) {
                const std::string& right_ent = it_right->second;
                if (right_ent != child_ent) {
                    g.direct_parents[right_ent].insert(child_ent);
                    g.direct_children[child_ent].insert(right_ent);
                }
            }
        }
    }

    return g;
}

std::vector<std::pair<CellCoord, int>> infer_higher_order_ancestors(const InferenceGraph& g, CellCoord start_coord) {
    std::vector<std::pair<CellCoord, int>> result;
    auto it_ent = g.cell_to_entity.find(start_coord);
    if (it_ent == g.cell_to_entity.end()) return result;

    const std::string& start_ent = it_ent->second;
    std::unordered_map<std::string, int> dist;
    std::vector<std::string> q;

    dist[start_ent] = 0;
    q.push_back(start_ent);

    for (size_t i = 0; i < q.size(); ++i) {
        const std::string& curr = q[i];
        int d = dist[curr];
        auto it_p = g.direct_parents.find(curr);
        if (it_p == g.direct_parents.end()) continue;

        for (const std::string& p : it_p->second) {
            if (!dist.count(p)) {
                dist[p] = d + 1;
                q.push_back(p);
                if (d + 1 >= 2 && g.primary_cell.count(p)) {
                    result.push_back({g.primary_cell.at(p), d + 1});
                }
            }
        }
    }
    return result;
}

std::vector<std::pair<CellCoord, int>> infer_higher_order_descendants(const InferenceGraph& g, CellCoord start_coord) {
    std::vector<std::pair<CellCoord, int>> result;
    auto it_ent = g.cell_to_entity.find(start_coord);
    if (it_ent == g.cell_to_entity.end()) return result;

    const std::string& start_ent = it_ent->second;
    std::unordered_map<std::string, int> dist;
    std::vector<std::string> q;

    dist[start_ent] = 0;
    q.push_back(start_ent);

    for (size_t i = 0; i < q.size(); ++i) {
        const std::string& curr = q[i];
        int d = dist[curr];
        auto it_c = g.direct_children.find(curr);
        if (it_c == g.direct_children.end()) continue;

        for (const std::string& ch : it_c->second) {
            if (!dist.count(ch)) {
                dist[ch] = d + 1;
                q.push_back(ch);
                if (d + 1 >= 2 && g.primary_cell.count(ch)) {
                    result.push_back({g.primary_cell.at(ch), d + 1});
                }
            }
        }
    }
    return result;
}

std::string format_coord_list(const std::unordered_set<CellCoord>& coords) {
    if (coords.empty()) return "Niciuna";
    std::vector<std::string> names;
    names.reserve(coords.size());
    for (CellCoord id : coords) {
        uint32_t r = static_cast<uint32_t>(id >> 32);
        uint32_t c = static_cast<uint32_t>(id & 0xFFFFFFFFULL);
        names.push_back(col_to_name(c) + std::to_string(r + 1));
    }
    std::sort(names.begin(), names.end());
    std::string out;
    for (size_t i = 0; i < names.size(); ++i) {
        if (i > 0) out += ", ";
        if (i >= 8) {
            out += "... (+" + std::to_string(names.size() - i) + ")";
            break;
        }
        out += names[i];
    }
    return out;
}

std::string format_inferred_list(const std::vector<std::pair<CellCoord, int>>& items, bool is_ancestor) {
    if (items.empty()) return "Niciuna";
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) out += ", ";
        if (i >= 6) {
            out += "... (+" + std::to_string(items.size() - i) + ")";
            break;
        }
        CellCoord id = items[i].first;
        int deg = items[i].second;
        uint32_t r = static_cast<uint32_t>(id >> 32);
        uint32_t c = static_cast<uint32_t>(id & 0xFFFFFFFFULL);

        std::string role;
        if (deg == 2) role = is_ancestor ? "Bunic" : "Nepot";
        else if (deg == 3) role = is_ancestor ? "Strabunic" : "Stranepot";
        else role = "Grad " + std::to_string(deg);

        out += col_to_name(c) + std::to_string(r + 1) + " (" + role + ")";
    }
    return out;
}
