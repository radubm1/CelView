#pragma once

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <vector>

struct RegexFormula {
    bool is_replace;        // false = REGEXEXTRACT, true = REGEXREPLACE
    std::string cell_col;
    std::string cell_row;
    std::string pattern;
    std::string replacement;
};

inline std::string rx_trim_ws(const std::string& s) {
    size_t first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return "";
    size_t last = s.find_last_not_of(" \t\r\n");
    return s.substr(first, last - first + 1);
}

inline std::string rx_unquote(const std::string& s) {
    std::string t = rx_trim_ws(s);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        std::string inner = t.substr(1, t.size() - 2);
        std::string res;
        res.reserve(inner.size());
        for (size_t i = 0; i < inner.size(); ++i) {
            if (inner[i] == '"' && i + 1 < inner.size() && inner[i + 1] == '"') {
                res.push_back('"');
                ++i;
            } else if (inner[i] == '\\' && i + 1 < inner.size() &&
                       (inner[i + 1] == '"' || inner[i + 1] == '\\')) {
                res.push_back(inner[++i]);
            } else {
                res.push_back(inner[i]);
            }
        }
        return res;
    }
    return t;
}

inline std::string escape_regex_literal(const std::string& lit) {
    std::string out;
    for (char c : lit) {
        if (std::string(R"(\.^$|()[]{}*+?)").find(c) != std::string::npos) {
            out.push_back('\\');
        }
        out.push_back(c);
    }
    return out;
}

inline bool rx_split_cell_ref(const std::string& tok, std::string& col_out, std::string& row_out) {
    std::string ref = rx_trim_ws(tok);
    size_t i = 0;
    while (i < ref.size() && std::isalpha(static_cast<unsigned char>(ref[i]))) {
        col_out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ref[i++]))));
    }
    if (i == 0 || i == ref.size()) return false;
    while (i < ref.size()) {
        if (!std::isdigit(static_cast<unsigned char>(ref[i]))) return false;
        row_out.push_back(ref[i++]);
    }
    return true;
}

inline std::vector<std::string> rx_split_func_args(const std::string& arg_str) {
    std::vector<std::string> args;
    int depth = 0;
    bool in_quotes = false;
    size_t start = 0;
    for (size_t i = 0; i <= arg_str.size(); ++i) {
        if (i == arg_str.size()) {
            args.push_back(rx_trim_ws(arg_str.substr(start)));
            break;
        }
        char ch = arg_str[i];
        if (ch == '"') {
            if (in_quotes && i + 1 < arg_str.size() && arg_str[i + 1] == '"') {
                ++i;
            } else if (!(in_quotes && i > 0 && arg_str[i - 1] == '\\')) {
                in_quotes = !in_quotes;
            }
        } else if (!in_quotes) {
            if (ch == '(') depth++;
            else if (ch == ')') depth--;
            else if (ch == ',' && depth == 0) {
                args.push_back(rx_trim_ws(arg_str.substr(start, i - start)));
                start = i + 1;
            }
        }
    }
    return args;
}

inline std::optional<RegexFormula> lower_to_regex(const std::string& raw_input) {
    std::string input = rx_trim_ws(raw_input);
    if (input.size() < 6 || input[0] != '=') return std::nullopt;

    size_t open_paren = input.find('(');
    size_t close_paren = input.rfind(')');
    if (open_paren == std::string::npos || close_paren != input.size() - 1) return std::nullopt;

    std::string func = rx_trim_ws(input.substr(1, open_paren - 1));
    for (char& ch : func) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));

    std::string arg_body = input.substr(open_paren + 1, close_paren - open_paren - 1);
    std::vector<std::string> args = rx_split_func_args(arg_body);
    if (args.empty()) return std::nullopt;

    std::string col, row;
    if (!rx_split_cell_ref(args[0], col, row)) return std::nullopt;

    try {
        if (func == "LEFT" && args.size() == 2) {
            int n = std::max(0, std::stoi(args[1]));
            return RegexFormula{false, col, row, "^.{0," + std::to_string(n) + "}", ""};
        }
        if (func == "RIGHT" && args.size() == 2) {
            int n = std::max(0, std::stoi(args[1]));
            return RegexFormula{false, col, row, ".{0," + std::to_string(n) + "}$", ""};
        }
        if (func == "MID" && args.size() == 3) {
            int skip = std::max(0, std::stoi(args[1]) - 1);
            int len  = std::max(0, std::stoi(args[2]));
            std::string pat = (skip == 0)
                ? ("^(.{0," + std::to_string(len) + "})")
                : ("^.{0," + std::to_string(skip) + "}(.{0," + std::to_string(len) + "})");
            return RegexFormula{false, col, row, pat, ""};
        }
        if (func == "TRIM" && args.size() == 1) {
            return RegexFormula{true, col, row, R"(^\s+|\s+$)", ""};
        }
        if (func == "SUBSTITUTE" && args.size() == 3) {
            return RegexFormula{true, col, row, escape_regex_literal(rx_unquote(args[1])), rx_unquote(args[2])};
        }
        if (func == "REGEXEXTRACT" && args.size() == 2) {
            return RegexFormula{false, col, row, rx_unquote(args[1]), ""};
        }
        if (func == "REGEXREPLACE" && args.size() == 3) {
            return RegexFormula{true, col, row, rx_unquote(args[1]), rx_unquote(args[2])};
        }
    } catch (...) {
        return std::nullopt;
    }
    return std::nullopt;
}
