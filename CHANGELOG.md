# CHANGELOG — Devin fixes pe `devin/inference-bake-fixes`

Hartă detaliată a modificărilor facute peste `upstream/main` (commit `7605512`),
pe branch-ul `devin/inference-bake-fixes` (commit `ff3caee`).
Fiecare intrare indică **fișierul**, **funcția/locația** și **ce s-a schimbat + de ce**.

---

## 1. `sheet.cpp` — dependențe construite static la editare

### 1.1 Funcție nouă `extract_cell_refs()` (anonim namespace, ~linia 21)
- **Ce face:** scanează formula ca text și extrage toate referințele de celule
  (`A1`), range-urile (`A1:B2`, inclusiv în argumente de funcții, nested) —
  **fără evaluare**.
- **De ce:** înainte, `deps`/`rdeps` se populau doar în `get_number()`/`eval_formula()`
  la `evaluate()`. Celulele never-afisate/evaluate aveau graf gol → bake topologic,
  detecție ciclu și motorul de inferență vedeau dependențe lipsă.
- **Detalii de implementare:**
  - token-urile alpha includ `:` ca să prindă `A1:B2` ca un singur token;
  - token urmat de `(` = funcție → nu e referință (`SUM(`, `LOG10(` nu devin celule);
  - consum numeric cu exponent (`1E3`, `1.5e-3`) ca `strtod` — altfel `1E5` ar fi
    interpretat greșit ca referința `E5`;
  - bugete: `MAX_RANGE_DEP_CELLS = 1.000.000` per range,
    `MAX_FORMULA_DEPS = 2.000.000` per formulă (consecvent cu `MAX_OP_CELLS` din main.cpp).

### 1.2 `Sheet::set_cell()` (~linia 168)
- **Ce s-a schimbat:** după `cell.raw = input`, dacă inputul e formulă (`=` prefix),
  se apelează `extract_cell_refs()` și se populează imediat `cell.deps` +
  `cells[dep].rdeps`.
- **De ce:** graful de dependențe e complet din prima clipă — `mark_dirty`,
  `bake_sheet`, `build_inference_graph` nu mai depind de evaluarea prealabilă.
- **Notă:** inserțiile din `get_number()`/`eval_formula()` rămân (idempotente) —
  acoperă orice cale care ocolește `set_cell`.

---

## 2. `bake.cpp` — robustetea IR-ului copt

### 2.1 `AstBuilder::parse_factor()` — parsing numeric (~linia 97)
- **Înainte:** buclă manuală `[0-9.]` + `std::stod` → `1e3`, `1.5E-2` produceau
  nod `Error` deși evaluatorul real (strtod) le calculează corect.
- **Acum:** `std::strtod(src.c_str() + pos)` — identic cu `Sheet::Parser`.
  Fallback `Error "#NUM"` dacă nu există conversie.

### 2.2 `serialize_ast_sexpr()` — cazul `String` (~linia 251)
- **Înainte:** textul era scris brut între ghilimele → un `\n`, `"` sau `\` în
  conținut întrerupea linia; `load_baked_cel()` citește sexpr-ul cu `getline`,
  deci celulele următoare se puteau pierde la load.
- **Acum:** escaping complet `\"` `\\` `\n` `\r` `\t`.

---

## 3. `main.cpp` — autosave, inferență, săgeți

### 3.1 Butonul **Save** (~linia 841)
- **Înainte:** `sheet.save_to_file()` + `save_baked_cel()` scriau ambele în
  `autosave.cel` — prima scriere era suprascrisă instant (irosire).
- **Acum:** o singură scriere `save_baked_cel()` — formatul baked e superset
  lossless (păstrează raw + IR topologic + S-expr).

### 3.2 `infer_higher_order_ancestors()` / `infer_higher_order_descendants()` (~liniile 199, 230)
- **Înainte:** returnau doar rude la distanță entitate **≥ 2** — vecinii direcți
  (copiii/ părinții imediați) nu apăreau nici în tooltip, nici ca săgeți.
- **Acum:** prag `>= 1` → rudele directe sunt incluse.

### 3.3 `format_inferred_list()` (~linia 275)
- **Nou rol:** `deg == 1` → `"Parinte"` (strămoși) / `"Copil"` (urmași);
  `deg 2/3` → `Bunic/Nepot`, `Strabunic/Stranepot`; restul `Grad N`.

### 3.4 Tooltip celulă (~linia 990)
- Eliminat `suppress_direct` — listele "Formule sursa/tinta" se afișează
  întotdeauna (înainte erau ascunse pentru celule text cu rude inferate).
- Etichetele actualizate: `"Rude inferate"` / `"Urmasi inferate"`.

### 3.5 Toggle **"Toate sagetile"**
- Variabilă nouă `show_all_edges` (~linia 362), checkbox lângă combo-ul de mod
  (~linia 809, dezactivat când prof_mode = Off).
- În bucla de randare (~linia 1062): dacă e activ, se desenează **toate muchiile
  vizibile** ale DAG-ului (linii subtiri gri) sub săgețile celulei selectate.

---

## 4. `CMakeLists.txt` + `tests/test_sheet.cpp`

- `bake.cpp` adăugat în target-ul `celview_tests`.
- Teste noi:
  - deps/rdeps populate static la `set_cell` (inclusiv `SUM(A1:A2)` range),
    fără niciun `evaluate()`;
  - `bake_sheet` fără evaluare prealabilă → ordine topologică corectă;
  - ciclu `E1↔E2` → `has_cycles == true`;
  - `=1E3+A2` → singura dep e `A2` (exponentul nu devine `E3`);
  - round-trip `save_baked_cel`/`load_baked_cel` cu text `\n` + ghilimele.

---

## 5. Documentație

- `IMPROVEMENTS.md` — secțiunea 7 nouă: descrierea motorului de inferență/bake
  + tabelul remedirilor din această rundă.
- `README.md` — două bullet-uri noi: Inference Engine + Weighted Bake/Baked Autosave.
- `CHANGELOG.md` — acest fișier.

---

## Ce NU s-a atins

- `upstream/main` pe GitHub — branch separat, `main` neatins.
- `autosave.cel` (repo, 188 celule baked) și `Prof/autosave.cel` (21 celule) —
  neschimbate.
- Logica de evaluare (`Parser`, funcții) — neschimbată; extractorul de dependențe
  e o supersetă statică (include și referințe de pe ramuri care ar eșua la eval).
