#include "bake.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <queue>
#include <sstream>
#include <unordered_map>

namespace {

struct AstBuilder {
    const std::string& src;
    size_t pos = 0;
    uint32_t owner_r = 0;
    uint32_t owner_c = 0;

    void skip_ws() {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) {
            ++pos;
        }
    }

    AstNode parse_expr() {
        AstNode left = parse_term();
        while (true) {
            skip_ws();
            if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) {
                char op = src[pos++];
                AstNode right = parse_term();
                AstNode bin;
                bin.kind = AstNode::Kind::BinOp;
                bin.op = op;
                bin.children.push_back(std::move(left));
                bin.children.push_back(std::move(right));
                left = std::move(bin);
            } else {
                break;
            }
        }
        return left;
    }

    AstNode parse_term() {
        AstNode left = parse_factor();
        while (true) {
            skip_ws();
            if (pos < src.size() && (src[pos] == '*' || src[pos] == '/')) {
                char op = src[pos++];
                AstNode right = parse_factor();
                AstNode bin;
                bin.kind = AstNode::Kind::BinOp;
                bin.op = op;
                bin.children.push_back(std::move(left));
                bin.children.push_back(std::move(right));
                left = std::move(bin);
            } else {
                break;
            }
        }
        return left;
    }

    AstNode parse_factor() {
        skip_ws();
        if (pos >= src.size()) {
            AstNode err;
            err.kind = AstNode::Kind::Error;
            err.text = "#EOF";
            return err;
        }

        if (src[pos] == '"') {
            ++pos;
            std::string lit;
            while (pos < src.size()) {
                if (src[pos] == '"' && pos + 1 < src.size() && src[pos + 1] == '"') {
                    lit.push_back('"');
                    pos += 2;
                } else if (src[pos] == '\\' && pos + 1 < src.size() &&
                           (src[pos + 1] == '"' || src[pos + 1] == '\\')) {
                    lit.push_back(src[pos + 1]);
                    pos += 2;
                } else if (src[pos] == '"') {
                    ++pos;
                    break;
                } else {
                    lit.push_back(src[pos++]);
                }
            }
            AstNode s;
            s.kind = AstNode::Kind::String;
            s.text = std::move(lit);
            return s;
        }

        if (src[pos] == '(') {
            ++pos;
            AstNode inside = parse_expr();
            skip_ws();
            if (pos < src.size() && src[pos] == ')') ++pos;
            return inside;
        }

        if (src[pos] == '-' || src[pos] == '+') {
            char sign = src[pos++];
            AstNode sub = parse_factor();
            if (sign == '+') return sub;
            AstNode zero;
            zero.kind = AstNode::Kind::Number;
            zero.num = 0.0;
            AstNode neg;
            neg.kind = AstNode::Kind::BinOp;
            neg.op = '-';
            neg.children.push_back(std::move(zero));
            neg.children.push_back(std::move(sub));
            return neg;
        }

        if (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.') {
            size_t start = pos;
            while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.')) {
                ++pos;
            }
            char* endptr = nullptr;
            std::string num_str = src.substr(start, pos - start);
            double val = std::strtod(num_str.c_str(), &endptr);
            if (endptr == num_str.c_str()) {
                AstNode err;
                err.kind = AstNode::Kind::Error;
                err.text = "#NUM!";
                return err;
            }
            AstNode n;
            n.kind = AstNode::Kind::Number;
            n.num = val;
            return n;
        }

        if (std::isalpha(static_cast<unsigned char>(src[pos]))) {
            size_t start = pos;
            while (pos < src.size() && (std::isalnum(static_cast<unsigned char>(src[pos])) || src[pos] == ':')) {
                ++pos;
            }
            std::string tok = src.substr(start, pos - start);
            skip_ws();

            if (pos < src.size() && src[pos] == '(') {
                ++pos;
                AstNode fn;
                fn.kind = AstNode::Kind::FuncCall;
                fn.text = tok;
                while (pos < src.size()) {
                    skip_ws();
                    if (src[pos] == ')') {
                        ++pos;
                        break;
                    }
                    size_t before = pos;
                    fn.children.push_back(parse_expr());
                    skip_ws();
                    if (pos < src.size() && src[pos] == ',') {
                        ++pos;
                    } else if (pos == before) {
                        ++pos; // evita bucla infinita pe token neconsumat
                    }
                }
                return fn;
            }

            size_t colon = tok.find(':');
            if (colon != std::string::npos) {
                uint32_t r1 = 0, c1 = 0, r2 = 0, c2 = 0;
                if (parse_cell_ref(tok.substr(0, colon), r1, c1) &&
                    parse_cell_ref(tok.substr(colon + 1), r2, c2)) {
                    AstNode rng;
                    rng.kind = AstNode::Kind::RangeRef;
                    rng.r1 = std::min(r1, r2);
                    rng.r2 = std::max(r1, r2);
                    rng.c1 = std::min(c1, c2);
                    rng.c2 = std::max(c1, c2);
                    return rng;
                }
            }

            uint32_t r1 = 0, c1 = 0;
            if (parse_cell_ref(tok, r1, c1)) {
                AstNode ref;
                ref.kind = AstNode::Kind::CellRef;
                ref.r1 = r1;
                ref.c1 = c1;
                return ref;
            }
        }

        ++pos; // consuma caracterul necunoscut ca sa nu blocheze parserul
        AstNode err;
        err.kind = AstNode::Kind::Error;
        err.text = "#SYNTAX";
        return err;
    }
};

void ponder_ast(AstNode& node, uint32_t owner_r, uint32_t owner_c,
                const std::unordered_map<CellCoord, uint32_t>& cell_depths,
                const std::unordered_map<CellCoord, uint32_t>& cell_weights) {
    uint32_t child_w = 0;
    uint32_t child_d = 0;
    uint32_t child_s = 0;

    for (auto& ch : node.children) {
        ponder_ast(ch, owner_r, owner_c, cell_depths, cell_weights);
        child_w += ch.weight;
        child_d = std::max(child_d, ch.depth);
        child_s += ch.spatial_cost;
    }

    auto manhattan = [&](uint32_t r, uint32_t c) -> uint32_t {
        uint32_t dr = (r > owner_r) ? (r - owner_r) : (owner_r - r);
        uint32_t dc = (c > owner_c) ? (c - owner_c) : (owner_c - c);
        return dr + dc;
    };

    switch (node.kind) {
        case AstNode::Kind::Number:
        case AstNode::Kind::String:
        case AstNode::Kind::Error:
            node.weight = 1;
            node.depth = 0;
            node.spatial_cost = 0;
            break;

        case AstNode::Kind::CellRef: {
            CellCoord target = pack_coord(node.r1, node.c1);
            uint32_t dep_w = cell_weights.count(target) ? cell_weights.at(target) : 1;
            uint32_t dep_d = cell_depths.count(target) ? cell_depths.at(target) : 0;
            node.weight = 1 + dep_w;
            node.depth = dep_d + 1;
            node.spatial_cost = manhattan(node.r1, node.c1);
            break;
        }

        case AstNode::Kind::RangeRef: {
            uint32_t area = (node.r2 - node.r1 + 1) * (node.c2 - node.c1 + 1);
            uint32_t max_d = 0;
            uint32_t sum_s = 0;
            for (uint32_t r = node.r1; r <= node.r2; ++r) {
                for (uint32_t c = node.c1; c <= node.c2; ++c) {
                    CellCoord id = pack_coord(r, c);
                    if (cell_depths.count(id)) {
                        max_d = std::max(max_d, cell_depths.at(id));
                    }
                    sum_s += manhattan(r, c);
                }
            }
            node.weight = area;
            node.depth = max_d + 1;
            node.spatial_cost = sum_s;
            break;
        }

        case AstNode::Kind::BinOp:
            node.weight = 2 + child_w;
            node.depth = child_d;
            node.spatial_cost = child_s;
            break;

        case AstNode::Kind::FuncCall:
            node.weight = 3 + child_w;
            node.depth = child_d;
            node.spatial_cost = child_s;
            break;
    }
}

void serialize_ast_sexpr(const AstNode& node, std::ostream& out) {
    out << '(';
    switch (node.kind) {
        case AstNode::Kind::Number:
            out << "NUM:w" << node.weight << ' ' << node.num;
            break;
        case AstNode::Kind::String:
            out << "STR:w" << node.weight << " \"" << node.text << '"';
            break;
        case AstNode::Kind::CellRef:
            out << "REF:w" << node.weight << ":s" << node.spatial_cost
                << ' ' << node.c1 << ' ' << node.r1;
            break;
        case AstNode::Kind::RangeRef:
            out << "RANGE:w" << node.weight << ":s" << node.spatial_cost
                << ' ' << node.c1 << ' ' << node.r1 << ' ' << node.c2 << ' ' << node.r2;
            break;
        case AstNode::Kind::BinOp:
            out << "BINOP:w" << node.weight << ' ' << node.op;
            for (const auto& ch : node.children) {
                out << ' ';
                serialize_ast_sexpr(ch, out);
            }
            break;
        case AstNode::Kind::FuncCall:
            out << "CALL:w" << node.weight << ' ' << node.text;
            for (const auto& ch : node.children) {
                out << ' ';
                serialize_ast_sexpr(ch, out);
            }
            break;
        case AstNode::Kind::Error:
            out << "ERR " << node.text;
            break;
    }
    out << ')';
}

} // namespace

BakedSheet bake_sheet(const Sheet& sheet) {
    BakedSheet baked;

    std::unordered_map<CellCoord, size_t> in_degree;
    std::queue<CellCoord> q;

    for (const auto& [coord, data] : sheet.cells) {
        if (data.raw.empty()) continue;
        size_t active_deps = 0;
        for (CellCoord d : data.deps) {
            if (sheet.cells.count(d) && !sheet.cells.at(d).raw.empty()) {
                ++active_deps;
            }
        }
        in_degree[coord] = active_deps;
        if (active_deps == 0) {
            q.push(coord);
        }
    }

    std::vector<CellCoord> topo_order;
    topo_order.reserve(in_degree.size());

    while (!q.empty()) {
        CellCoord u = q.front();
        q.pop();
        topo_order.push_back(u);

        const auto& u_data = sheet.cells.at(u);
        for (CellCoord v : u_data.rdeps) {
            auto it = in_degree.find(v);
            if (it != in_degree.end() && it->second > 0) {
                if (--(it->second) == 0) {
                    q.push(v);
                }
            }
        }
    }

    if (topo_order.size() < in_degree.size()) {
        baked.has_cycles = true;
        for (const auto& [coord, deg] : in_degree) {
            if (deg > 0) {
                topo_order.push_back(coord);
            }
        }
    }

    std::unordered_map<CellCoord, uint32_t> cell_depths;
    std::unordered_map<CellCoord, uint32_t> cell_weights;

    for (CellCoord coord : topo_order) {
        const auto& data = sheet.cells.at(coord);
        uint32_t r = static_cast<uint32_t>(coord >> 32);
        uint32_t c = static_cast<uint32_t>(coord & 0xFFFFFFFFULL);

        AstNode root;
        if (!data.raw.empty() && data.raw[0] == '=') {
            AstBuilder builder{data.raw, 1, r, c};
            root = builder.parse_expr();
        } else {
            char* endptr = nullptr;
            double val = std::strtod(data.raw.c_str(), &endptr);
            if (endptr != data.raw.c_str() && *endptr == '\0') {
                root.kind = AstNode::Kind::Number;
                root.num = val;
            } else {
                root.kind = AstNode::Kind::String;
                root.text = data.raw;
            }
        }

        ponder_ast(root, r, c, cell_depths, cell_weights);

        cell_depths[coord] = root.depth;
        cell_weights[coord] = root.weight;

        baked.max_depth = std::max(baked.max_depth, root.depth);
        baked.total_weight += root.weight;
        baked.ordered_cells.push_back(BakedCell{coord, r, c, data.raw, std::move(root)});
    }

    return baked;
}

bool save_baked_cel(const Sheet& sheet, const std::string& filepath) {
    BakedSheet baked = bake_sheet(sheet);

    std::ofstream out(filepath, std::ios::binary);
    if (!out.is_open()) return false;

    out << "CELVIEW_BAKED_WEIGHTED 1\n";
    out << "# cells=" << baked.ordered_cells.size()
        << " max_depth=" << baked.max_depth
        << " total_weight=" << baked.total_weight
        << " cycles=" << (baked.has_cycles ? 1 : 0) << "\n";
    out << "# r c | depth weight spatial_cost | raw_len\n";

    for (const auto& cell : baked.ordered_cells) {
        out << cell.r << ' ' << cell.c << ' '
            << cell.ast.depth << ' ' << cell.ast.weight << ' ' << cell.ast.spatial_cost << ' '
            << cell.raw.size() << '\n';
        out.write(cell.raw.data(), static_cast<std::streamsize>(cell.raw.size()));
        out << " | ";
        serialize_ast_sexpr(cell.ast, out);
        out << '\n';
    }

    return true;
}

bool load_baked_cel(Sheet& sheet, const std::string& filepath) {
    std::ifstream in(filepath, std::ios::binary);
    if (!in.is_open()) return false;

    std::string magic;
    int version = 0;
    if (!(in >> magic >> version) || magic != "CELVIEW_BAKED_WEIGHTED") {
        return false;
    }

    // Sare peste restul liniei de antet si liniile de comentariu '#'
    std::string line;
    std::getline(in, line);
    while (in.peek() == '#') {
        std::getline(in, line);
    }

    MacroRecorder* prev_recorder = sheet.recorder;
    sheet.recorder = nullptr;
    sheet.cells.clear();
    sheet.visiting.clear();

    uint32_t r = 0, c = 0, depth = 0, weight = 0, spatial_cost = 0;
    size_t raw_len = 0;

    while (in >> r >> c >> depth >> weight >> spatial_cost >> raw_len) {
        in.get(); // consuma '\n'
        std::string raw(raw_len, '\0');
        if (raw_len > 0) {
            in.read(&raw[0], static_cast<std::streamsize>(raw_len));
        }
        // Sare peste " | (AST_SEXPR)\n"
        std::getline(in, line);

        // Celulele sunt deja in ordine topologica in fisier -> set_cell le insereaza curat
        sheet.set_cell(r, c, raw);
    }

    sheet.recorder = prev_recorder;
    return true;
}
