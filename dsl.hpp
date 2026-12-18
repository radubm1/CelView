#ifndef DSL_HPP_INCLUDED
#define DSL_HPP_INCLUDED

#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <functional>
#include <utility>
#include <vector>

// 1. Compile-Time Cell & Range Types ("A:3"_c)
template <uint32_t C, uint32_t R>
struct Cell {
    static constexpr uint32_t col = C;
    static constexpr uint32_t row = R;

    template <int32_t DC, int32_t DR>
    constexpr auto shift() const {
        static_assert(static_cast<int64_t>(C) + DC >= 0 && static_cast<int64_t>(R) + DR >= 0);
        return Cell<static_cast<uint32_t>(C + DC), static_cast<uint32_t>(R + DR)>{};
    }
};

template <uint32_t C1, uint32_t R1, uint32_t C2, uint32_t R2>
struct Range {
    static constexpr uint32_t c1 = (C1 < C2) ? C1 : C2;
    static constexpr uint32_t r1 = (R1 < R2) ? R1 : R2;
    static constexpr uint32_t c2 = (C1 > C2) ? C1 : C2;
    static constexpr uint32_t r2 = (R1 > R2) ? R1 : R2;
};

template <uint32_t C1, uint32_t R1, uint32_t C2, uint32_t R2>
constexpr auto operator>>(Cell<C1, R1>, Cell<C2, R2>) {
    return Range<C1, R1, C2, R2>{};
}

constexpr std::pair<uint32_t, uint32_t> parse_chars(const char* s, size_t len) {
    uint32_t c = 0, r = 0;
    size_t i = 0;
    while (i < len && s[i] != ':') {
        char ch = s[i++];
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        c = c * 26 + (ch - 'A' + 1);
    }
    if (i < len && s[i] == ':') i++;
    while (i < len) r = r * 10 + (s[i++] - '0');
    return {c - 1, r - 1};
}

template <typename CharT, CharT... Chars>
constexpr auto operator""_c() {
    constexpr char buf[] = {Chars..., '\0'};
    constexpr auto coord = parse_chars(buf, sizeof...(Chars));
    return Cell<coord.first, coord.second>{};
}

// 2. Functional Pipeline (Works on ANY Sheet with .at(c,r) & .set_raw(c,r,v))
template <typename SrcRange, typename Pred, typename MapFn>
struct Query {
    SrcRange rng;
    Pred pred;
    MapFn map_fn;

    template <typename NextPred>
    constexpr auto filter(NextPred p) const {
        auto combined = [prev = pred, p](double v) { return prev(v) && p(v); };
        return Query<SrcRange, decltype(combined), MapFn>{rng, combined, map_fn};
    }

    template <typename NextMap>
    constexpr auto map(NextMap m) const {
        auto combined = [prev = map_fn, m](double v) { return m(prev(v)); };
        return Query<SrcRange, Pred, decltype(combined)>{rng, pred, combined};
    }

    template <typename Sheet>
    constexpr double sum(const Sheet& s) const {
        double acc = 0.0;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r)
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                double val = s.at(c, r);
                if (pred(val)) acc += map_fn(val);
            }
        return acc;
    }

    template <typename Sheet>
    constexpr size_t count(const Sheet& s) const {
        size_t cnt = 0;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r)
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                if (pred(s.at(c, r))) ++cnt;
            }
        return cnt;
    }

    template <typename Sheet>
    constexpr double average(const Sheet& s) const {
        double acc = 0.0;
        size_t cnt = 0;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r)
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                double val = s.at(c, r);
                if (pred(val)) {
                    acc += map_fn(val);
                    ++cnt;
                }
            }
        return cnt > 0 ? acc / static_cast<double>(cnt) : 0.0;
    }

    template <typename Sheet>
    constexpr double min(const Sheet& s) const {
        double best = 0.0;
        bool first = true;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r)
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                double val = s.at(c, r);
                if (pred(val)) {
                    double mapped = map_fn(val);
                    if (first || mapped < best) {
                        best = mapped;
                        first = false;
                    }
                }
            }
        return best;
    }

    template <typename Sheet>
    constexpr double max(const Sheet& s) const {
        double best = 0.0;
        bool first = true;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r)
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                double val = s.at(c, r);
                if (pred(val)) {
                    double mapped = map_fn(val);
                    if (first || mapped > best) {
                        best = mapped;
                        first = false;
                    }
                }
            }
        return best;
    }

    template <typename Sheet, uint32_t DC, uint32_t DR>
    constexpr void into(Sheet& s, Cell<DC, DR>) const {
        uint32_t dr = DR;
        for (uint32_t r = SrcRange::r1; r <= SrcRange::r2; ++r) {
            uint32_t dc = DC;
            bool wrote = false;
            for (uint32_t c = SrcRange::c1; c <= SrcRange::c2; ++c) {
                double val = s.at(c, r);
                if (pred(val)) {
                    s.set_raw(dc++, dr, map_fn(val));
                    wrote = true;
                }
            }
            if (wrote) ++dr;
        }
    }
};

template <uint32_t C1, uint32_t R1, uint32_t C2, uint32_t R2>
constexpr auto from(Range<C1, R1, C2, R2> r) {
    auto id_pred = [](double) { return true; };
    auto id_map  = [](double v) { return v; };
    return Query<Range<C1, R1, C2, R2>, decltype(id_pred), decltype(id_map)>{r, id_pred, id_map};
}

// 3. Standalone Macro Registry (Binds TMP scripts to callable names)
template <typename Sheet>
class MacroBook {
    std::unordered_map<std::string, std::function<void(Sheet&)>> scripts;
public:
    void add(const std::string& name, std::function<void(Sheet&)> fn) {
        scripts[name] = std::move(fn);
    }

    bool contains(const std::string& name) const {
        return scripts.find(name) != scripts.end();
    }

    bool exec(const std::string& name, Sheet& s) const {
        auto it = scripts.find(name);
        if (it == scripts.end()) return false;
        it->second(s);
        return true;
    }

    std::vector<std::string> get_names() const {
    std::vector<std::string> names;
    names.reserve(scripts.size());
    for (const auto& pair : scripts) {
        names.push_back(pair.first);
    }
    return names;
}

};

#endif // DSL_HPP_INCLUDED
