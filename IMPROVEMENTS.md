# CelView — Analiză și Îmbunătățiri

Documentație a tuturor problemelor găsite în codul original, remediilor aplicate și funcționalităților noi adăugate. Acest fișier descrie doar modificările locale — repo-ul upstream (`radubm1/CelView`) nu a fost modificat.

---

## 1. Probleme găsite în codul original

### Bug-uri critice

| # | Problemă | Locație | Impact |
|---|----------|---------|--------|
| 1 | `escape_cpp_string()` definit dar **niciodată apelat** | `macros.cpp` → `export_tmp_cpp()` | Orice input cu `"` sau `\` genera cod C++ invalid în `recorded_macros.hpp` |
| 2 | Paste și editarea **clippate la viewport** (`VIEW_ROWS`/`VIEW_COLS` = 25×12) | `main.cpp` | Date pierdute silențios la paste în afara ferestrei vizibile; grid "fals nemărginit" |
| 3 | **Fără operator unar** `+`/`-` în parser | `sheet.cpp` → `parse_factor()` | `=-5`, `=A1*-2`, `=-(1+2)` → `#ERR!` |
| 4 | Funcții cu **argumente multiple sau nested** eșuau | `sheet.cpp` → `parse_func()` | `parse_func` citea până la primul `)` → `=SUM(A1,B2)`, `=SUM(SUM(A1:A3))` stricate |
| 5 | **Seed data suprascria fișierul încărcat** | `main.cpp` | La fiecare start, A1:A4 erau resete la valori demo chiar dacă `autosave.cel` avea date |
| 6 | `mark_dirty()` **recursiv** | `sheet.cpp` | Risc de stack overflow pe lanțuri lungi de dependențe; nu marca corect părinții deja dirty |

### Mismatch documentație ↔ realitate
- README promitea export `.csv`, `.xlsx`, `.json` → **nu exista niciun export** în afară de `.cel`.

### Calitate engineering
- **Fără build system modern** — doar `WS.cbp` (Code::Blocks), hardcodat Windows/Win32+GL.
- ImGui comis la rădăcină (16 fișiere, ~70k linii) — amestecat cu codul proiectului.
- `at()` folosea `const_cast` — hack de const-correctness.
- **Macro-uri pierdute la restart** — `recorded_macros.hpp` necesita recompilare manuală.
- **Fără teste** — `regression.cpp` e o funcție de business (regresie liniară), nu test suite.
- `autosave.cel` comis în repo; fără `.gitignore` pentru artefacte.
- UI limitat: fără undo/redo, fără resize coloane, fără navigare reală.

---

## 2. Remedieri aplicate

### Parser de formule (`sheet.cpp`)
- **`parse_factor()`**: operatori unari `+`/`-` (inclusiv `=--4`).
- **`parse_func()` rescris**: parsing de argumente cu tracking de adâncime a parantezelor → argumente multiple separate prin virgulă, funcții nested, range-uri mixte cu scalari.
- **`eval_arg()` nou**: fiecare argument e fie range (`A1:B2` → toate celulele), fie expresie (evaluată recursiv prin sub-parser).
- Funcții acceptă acum orice număr de argumente: `=SUM(A1:A10, B1, MAX(C1:C5))`, `=SUM()`, `=SUM(SUM(A1:A3),10)`.
- Erori propagate corect: `#DIV/0!`, `#NAME?`, `#VALUE!`, `#CYCLE!`.

### Model de date (`sheet.cpp/.hpp`)
- **`mark_dirty()` iterativ** cu `std::vector` + `std::unordered_set` visited — fără recursie, fără revizitări.
- **`used_bounds()`**: calculează range-ul real ocupat de celule.
- **`export_csv()`**: CSV cu quoting corect (`,` `"` newline), pe range-ul folosit.
- **`export_json()`**: JSON cu `raw` + `value` evaluat per celulă.

### Macro-uri (`macros.cpp/.hpp`, `dsl.hpp`)
- **`escape_cpp_string()` folosit** + `sanitize_macro_name()` — cod generat mereu valid.
- **`append_macro_to_file()` / `load_runtime_macros()`**: persistență runtime în `user_macros.celmac` (format length-prefixed, rezistent la newline/quote în input). Macro-urile se încarcă automat la startup.
- `MacroBook::contains()` adăugat pentru a evita suprascrierea builtin-urilor.

### GUI (`main.cpp` — rescris semnificativ)
- **Grid nemărginit**: 1.000.000 rânduri × 16.384 coloane, viewport 20×10.
  - Pan: mouse wheel (rânduri), Shift/wheel orizontal (coloane), PageUp/PageDown, Ctrl+Home.
  - Headerele arată coordonatele absolute reale.
- **Undo/Redo complet** (Ctrl+Z / Ctrl+Y / butoane):
  - Snapshot parțial per-coordonată pentru editări, clear, cut, paste.
  - Snapshot complet pentru execuția de macro-uri.
  - Istoric 100 operații, redo stack invalidat la nouă mutație.
  - Recorder dezactivat temporar în timpul undo/redo.
- **Export UI**: butoane `Save` (.cel), `CSV`, `JSON`.
- **Seed fix**: datele demo se pun doar dacă `load_from_file` eșuează.
- **Selecții mari protejate**: operații peste 2M celule refuzate cu mesaj (anti-freeze).
- Coloane resizable, status bar cu coordonată + poziția viewport-ului.

### Build & structură
- **`CMakeLists.txt`**: target `celview` (WIN32) + `celview_tests` cu `ctest`.
- **ImGui mutat** în `third_party/imgui/` (git a păstrat istoricul — rename detection).
- **`WS.cbp`** actualizat: căi noi + `-Ithird_party/imgui`.
- **`.gitignore`**: artefacte build + runtime files (`autosave.cel`, `user_macros.celmac`, `export.*`, `recorded_macros.hpp`).
- **`tests/test_sheet.cpp`**: 44 de verificări headless — parser, dependențe, ciclu, erori, shifting, serializare `.cel`, persistența macro-urilor.

### Documentație
- **README rescris**: controale complete, sintaxă formule, build CMake/Code::Blocks, layout proiect.

---

## 3. Fișiere modificate

```
main.cpp            +320 linii — viewport, undo/redo, export, seed fix
sheet.cpp/hpp       +287 — parser nou, mark_dirty iterativ, CSV/JSON, used_bounds
macros.cpp/hpp      +112 — escaping fix, persistență runtime macro
dsl.hpp             +4   — MacroBook::contains()
WS.cbp              căi third_party/imgui + include dir
.gitignore          artefacte + runtime files
README.md           rescris complet
CMakeLists.txt      NOU — build + teste
third_party/imgui/  ImGui mutat (16 fișiere)
tests/test_sheet.cpp NOU — 44 verificări
IMPROVEMENTS.md     acest fișier
```

---

## 4. Verificare

- Compilat cu `zig c++` (clang, C++17): **aplicația completă + teste — 0 erori**.
- `test_sheet.exe`: **44 checks, 0 failures**.
- `celview.exe` build-uit local pentru testare GUI.

## 5. Cum build-uiești

```bash
# CMake (recomandat)
cmake -B build && cmake --build build --config Release

# Teste
ctest --test-dir build

# Sau direct (orice compilator C++17 + Win32)
# vezi CMakeLists.txt pentru lista de surse
```

## 6. Ce NU s-a făcut (posibile îmbunătățiri viitoare)

- Export `.xlsx` real (necesită librărie zip/XML — CSV/JSON acoperă nevoile de bază).
- Funcții suplimentare: `IF`, `SUMIF`, `VLOOKUP`, concatenație `&`.
- Formatare numere/configurabilă per celulă.
- Sortare/filtrare coloane, freeze rânduri/coloane multiple.
- Deschidere fișiere `.xlsx`/`.csv` la start (Save As dialog).
- CI (GitHub Actions) pentru build + teste.

---

## 7. CelView 1.0 — motor de inferență + autosave copt (`bake.cpp/.hpp`)

### Ce a adăugat upstream
- **`bake.cpp/.hpp`**: construiește un IR topologic (`BakedSheet`) — celulele sortate
  Kahn, fiecare cu AST ponderat (`weight` = cost computațional, `depth` = nivel DAG,
  `spatial_cost` = distanță Manhattan cumulată). Formatul `CELVIEW_BAKED_WEIGHTED`
  stochează raw + S-expr per celulă — echivalentul "memoriei neprotejate cu adrese
  fizice": la load, celulele se re-inserează în ordine topologică.
- **Motor de inferență** (`main.cpp`): graf de entități (celule text identice se
  unifică în `TXT:<text>`, restul `CELL:<coord>`), BFS pe părinți/copii direcți,
  inferență de rude la orice ordin + heuristica orizontală text-stânga→dreapta.
- **Moduri de vizualizare**: heat-map pe complexitate / nivel DAG / distanță spațială.
- **Săgeți**: click pe celulă → săgeți cyan (surse) / portocaliu (destinații) pentru
  formule, mov (rude inferate) / verde (urmași) pentru celule text.

### Remedieri aplicate în această rundă
| # | Problemă | Remediu |
|---|----------|---------|
| 1 | `deps`/`rdeps` se populau **doar la `evaluate()`** (leneș) — bake-ul vedea graf incomplet la prima activare a modului Inferență; celulele never-evaluate nu aveau muchii deloc | `extract_cell_refs()` în `set_cell` — scanare statică a formulei (inclusiv range-uri, cu bugete `MAX_RANGE_DEP_CELLS`/`MAX_FORMULA_DEPS`); graful e complet din momentul editării |
| 2 | `Save` scria de două ori în `autosave.cel` (`CELVIEW_SHEET` apoi suprascris de baked) | o singură scriere `save_baked_cel` (format lossless) |
| 3 | `serialize_ast_sexpr` nu escape-uia stringurile — `\n`/`"` într-un text corupea linia și pierdea celule la `load_baked_cel` | escaping complet (`\"` `\` `\n` `\r` `\t`) |
| 4 | Inferența ascundea vecinii direcți (distanța ≥2) — click pe celula referită nu arăta copiii direcți | prag `>= 1`, roluri noi `Parinte`/`Copil`, tooltip actualizat; eliminat `suppress_direct` (listele de formule se afișează întotdeauna) |
| 5 | `AstBuilder` nu parsea exponenți (`1e3`) — AST divergea de evaluator | `strtod` la fel ca `Parser`-ul de runtime |
| 6 | Nu se vedeau muchiile decât pentru celula selectată | checkbox **"Toate sagetile"** — DAG-ul complet vizibil, linii subtile sub săgețile selectate |

### Teste noi (`tests/test_sheet.cpp`, `bake.cpp` adăugat în `celview_tests`)
- deps/rdeps populate static la `set_cell` (inclusiv range `SUM(A1:A2)`),
  fără niciun `evaluate()` prealabil.
- `bake_sheet` fără evaluare prealabilă → ordine topologică corectă, ciclu detectat.
- `1E3` nu e interpretat ca referința `E3` (exponent vs. cell-ref).
- Round-trip `save_baked_cel`/`load_baked_cel` cu text conținând `\n` și ghilimele.
