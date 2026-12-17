// Headless tests for the CelView formula parser, dependency graph,
// formula-ref shifting and sheet serialization.
// Build & run via CMake:  cmake -B build && cmake --build build && ctest --test-dir build

#include <cmath>
#include <cstdio>
#include <string>
#include "sheet.hpp"
#include "bake.hpp"
#include "macros.hpp"

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { ++failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

static bool near(double a, double b, double eps = 1e-9) {
    return std::fabs(a - b) < eps;
}

static double num(Sheet& s, uint32_t r, uint32_t c) {
    bool err = false;
    std::string msg;
    return s.get_number(r, c, UINT64_MAX, err, msg);
}

int main() {
    Sheet s;

    // --- basic values & arithmetic ---
    s.set_cell(0, 0, "10");   // A1
    s.set_cell(1, 0, "25");   // A2
    s.set_cell(2, 0, "40");   // A3
    CHECK(near(num(s, 0, 0), 10.0));
    CHECK(s.display_text(0, 0) == "10");

    s.set_cell(0, 1, "=A1*2+A3");        // B1 = 60
    CHECK(near(num(s, 0, 1), 60.0));

    s.set_cell(1, 1, "=(A1+A2)*2");      // B2 = 70
    CHECK(near(num(s, 1, 1), 70.0));

    // --- unary operators ---
    s.set_cell(2, 1, "=-5+2");            // B3 = -3
    CHECK(near(num(s, 2, 1), -3.0));
    s.set_cell(3, 1, "=2*-3");            // B4 = -6
    CHECK(near(num(s, 3, 1), -6.0));
    s.set_cell(4, 1, "=--4");             // B5 = 4
    CHECK(near(num(s, 4, 1), 4.0));

    // --- functions: ranges, multiple args, nesting ---
    s.set_cell(0, 2, "=SUM(A1:A3)");            // C1 = 75
    CHECK(near(num(s, 0, 2), 75.0));
    s.set_cell(1, 2, "=SUM(A1:A2, 10, A3)");    // C2 = 85
    CHECK(near(num(s, 1, 2), 85.0));
    s.set_cell(2, 2, "=AVERAGE(A1:A3)");        // C3 = 25
    CHECK(near(num(s, 2, 2), 25.0));
    s.set_cell(3, 2, "=MIN(A1:A3)");            // C4 = 10
    CHECK(near(num(s, 3, 2), 10.0));
    s.set_cell(4, 2, "=MAX(A1:A3)");            // C5 = 40
    CHECK(near(num(s, 4, 2), 40.0));
    s.set_cell(5, 2, "=COUNT(A1:A3)");          // C6 = 3
    CHECK(near(num(s, 5, 2), 3.0));
    s.set_cell(6, 2, "=SUM(MAX(A1:A2),MIN(A2:A3))"); // C7 = 25+25 = 50
    CHECK(near(num(s, 6, 2), 50.0));
    s.set_cell(7, 2, "=SUM(A1:A2)+MAX(B1:B2)");  // C8 = 35+70 = 105
    CHECK(near(num(s, 7, 2), 105.0));
    s.set_cell(8, 2, "=SUM()");                 // C9 = 0
    CHECK(near(num(s, 8, 2), 0.0));

    // --- errors ---
    s.set_cell(0, 3, "=1/0");        // D1 -> #DIV/0!
    CHECK(s.display_text(0, 3) == "#DIV/0!");
    s.set_cell(1, 3, "=NOSUCH(1)");  // D2 -> #NAME?
    CHECK(s.display_text(1, 3) == "#NAME?");
    s.set_cell(2, 3, "=D1+1");       // D3 propagates #DIV/0!
    CHECK(s.display_text(2, 3) == "#DIV/0!");
    s.set_cell(3, 3, "=AVERAGE()");  // D4 -> #DIV/0!
    CHECK(s.display_text(3, 3) == "#DIV/0!");

    // --- cycle detection ---
    s.set_cell(0, 4, "=E2");  // E1
    s.set_cell(1, 4, "=E1");  // E2
    CHECK(s.display_text(0, 4) == "#CYCLE!");

    // --- text cells ---
    s.set_cell(0, 5, "hello");       // F1
    CHECK(s.display_text(0, 5) == "hello");
    s.set_cell(1, 5, "=F1+1");       // F2 -> #VALUE!
    CHECK(s.display_text(1, 5) == "#VALUE!");

    // --- dependency tracking: editing A1 must update dependents ---
    s.set_cell(0, 0, "20");           // A1 = 20
    CHECK(near(num(s, 0, 1), 80.0));  // B1 = 20*2+40
    CHECK(near(num(s, 0, 2), 85.0));  // C1 = 20+25+40

    // --- formula ref shifting on copy/paste ---
    CHECK(shift_formula_refs("=SUM(A1:B2)", 1, 1) == "=SUM(B2:C3)");
    CHECK(shift_formula_refs("=A1*2", 2, 0) == "=A3*2");
    CHECK(shift_formula_refs("plain", 1, 1) == "plain");
    CHECK(shift_formula_refs("=SUM(A1:A3)", 0, 0) == "=SUM(A1:A3)");

    // --- serialization round-trip ---
    const char* path = "test_sheet_tmp.cel";
    CHECK(s.save_to_file(path));
    Sheet s2;
    CHECK(s2.load_from_file(path));
    CHECK(s2.display_text(0, 2) == s.display_text(0, 2));
    CHECK(near(num(s2, 0, 1), 80.0));
    CHECK(s2.display_text(0, 5) == "hello");
    std::remove(path);

    // --- CSV / JSON export smoke test ---
    CHECK(s.export_csv("test_sheet_tmp.csv"));
    CHECK(s.export_json("test_sheet_tmp.json"));
    std::remove("test_sheet_tmp.csv");
    std::remove("test_sheet_tmp.json");

    // --- macro persistence round-trip (incl. tricky inputs) ---
    {
        const char* mpath = "test_macros.celmac";
        std::vector<RecordedStep> steps = {
            {0, 0, "=1+1"},
            {1, 0, "42"},
            {2, 2, "say \"hi\"\n=1+1"},   // quotes + embedded newline
        };
        CHECK(append_macro_to_file(mpath, "m1", steps));
        CHECK(append_macro_to_file(mpath, "m2", {{5, 5, "x"}}));

        MacroBook<Sheet> mb;
        load_runtime_macros(mb, mpath);
        CHECK(mb.contains("m1"));
        CHECK(mb.contains("m2"));

        Sheet s3;
        CHECK(mb.exec("m1", s3));
        CHECK(s3.display_text(0, 0) == "2");
        CHECK(s3.display_text(1, 0) == "42");
        CHECK(s3.cells[pack_coord(2, 2)].raw == steps[2].input);
        std::remove(mpath);
    }

    // --- dependency graph is built eagerly at set_cell (fără evaluate) ---
    {
        Sheet s4;
        s4.set_cell(0, 0, "5");            // A1
        s4.set_cell(1, 0, "7");            // A2
        s4.set_cell(0, 1, "=A1*2");        // B1
        s4.set_cell(2, 1, "=SUM(A1:A2)");  // B3 — range deps
        s4.set_cell(3, 1, "=1E3+A2");      // B4 — exponent, fără fals-pozitiv E2

        CHECK(s4.cells[pack_coord(0, 1)].deps.count(pack_coord(0, 0)) == 1);
        CHECK(s4.cells[pack_coord(0, 0)].rdeps.count(pack_coord(0, 1)) == 1);
        CHECK(s4.cells[pack_coord(2, 1)].deps.count(pack_coord(1, 0)) == 1);
        // "1E3" e un număr (exponent), nu referința E3 — singura dep e A2
        CHECK(s4.cells[pack_coord(3, 1)].deps.size() == 1);
        CHECK(s4.cells[pack_coord(3, 1)].deps.count(pack_coord(1, 0)) == 1);

        // bake fără niciun evaluate() prealabil — ordinea topologică trebuie corectă
        BakedSheet b = bake_sheet(s4);
        CHECK(!b.has_cycles);
        auto pos_of = [&](uint32_t r, uint32_t c) {
            for (size_t i = 0; i < b.ordered_cells.size(); ++i)
                if (b.ordered_cells[i].r == r && b.ordered_cells[i].c == c) return i;
            return b.ordered_cells.size();
        };
        CHECK(pos_of(0, 0) < pos_of(0, 1));  // A1 înainte de B1
        CHECK(pos_of(1, 0) < pos_of(2, 1));  // A2 înainte de B3

        // cicluri detectate corect
        s4.set_cell(0, 4, "=E2");
        s4.set_cell(1, 4, "=E1");
        BakedSheet b2 = bake_sheet(s4);
        CHECK(b2.has_cycles);
    }

    // --- baked .cel round-trip (inclusiv text cu newline în sexpr) ---
    {
        Sheet s5;
        s5.set_cell(0, 0, "=1+1");
        s5.set_cell(1, 0, "line1\nline2 \"quoted\"");
        const char* bp = "test_baked_tmp.cel";
        CHECK(save_baked_cel(s5, bp));
        Sheet s6;
        CHECK(load_baked_cel(s6, bp));
        CHECK(s6.cells[pack_coord(0, 0)].raw == "=1+1");
        CHECK(s6.cells[pack_coord(1, 0)].raw == "line1\nline2 \"quoted\"");
        CHECK(s6.display_text(0, 0) == "2");
        std::remove(bp);
    }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
