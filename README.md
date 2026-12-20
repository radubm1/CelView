<img src="logo.jpg" />

# CelView

**A modern, lightweight C++ spreadsheet & data-grid engine powered by a compile-time Template Metaprogramming (TMP) DSL, real-time dependency inference, and crash-safe autosaving.**

<img src="CelView.png" />

---

## ✨ Key Features
* **High-Speed Sparse Grid Engine:** Smooth viewport panning and instant incremental recalculation across up to **1,000,000 rows × 16,384 columns** (`A` to `XFD`).
* **Smart Dependency & Inference Graph:** Tracks formula dependencies (`formula_parents` / `formula_children`) and higher-order ancestors/descendants with real-time visual heatmaps (**Complexity**, **DAG Level**, **Spatial Distance**) and directional dependency arrows.
* **Built-In Statistical Analysis:** Interactive **MSE Linear Regression** plotter (`Plot MSE`) for instant trendline calculation across any two columns.
* **Crash-Safe Atomic Autosave:** Automatically saves work in the background every 30 seconds and intercepts normal exits, crashes, and termination signals using atomic `.tmp` file swaps so `autosave.cel` is never corrupted.
* **Flexible Import / Export:** Native `.cel` format plus one-click export to **`export.csv`** and **`export.json`**.
* **Full Undo / Redo History:** Multi-step undo/redo stack (`Ctrl+Z` / `Ctrl+Y`) supporting single-cell edits, range operations, clipboard actions, and macro executions.
* **Hybrid Macro System:** Record actions visually into `user_macros.celmac` at runtime, or author zero-overhead C++ compile-time macros using the **TMP DSL** (with automatic Debug-only `.hpp` code generation).

---

## ⌨️ Controls & Shortcuts
| Action | Shortcut / Input |
|---|---|
| Navigate Cells | `Arrow Keys` / `PageUp` / `PageDown` / `Ctrl + Home` |
| Extend Selection | `Shift + Arrows` / `Shift + Click` / Click & Drag |
| Edit Cell | `Double-Click`, `F2`, `Enter`, or start typing directly |
| Copy / Cut / Paste | `Ctrl + C` / `Ctrl + X` / `Ctrl + V` *(Excel/TSV compatible)* |
| Clear Selection | `Delete` / `Backspace` |
| Undo / Redo | `Ctrl + Z` / `Ctrl + Y` *(or `Ctrl + Shift + Z`)* |
| Pan Viewport | `Mouse Wheel` (vertical) / `Shift + Wheel` or Horizontal Wheel (columns) |

---

## 🧮 Formulas & Functions
Cells starting with `=` are parsed into an AST and evaluated through a directed acyclic graph (DAG). Editing any cell immediately recalculates only its downstream dependents. Circular references are automatically detected and flagged as **`#CYCLE!`**.

### Supported Operators & Functions
* **Arithmetic:** `+`, `-`, `*`, `/`, unary `+`/`-`, and nested parentheses `(...)`
* **References:** Single cells (`A1`) and 2D ranges (`A1:B10`)
* **Math & Aggregation:** `SUM(...)`, `AVERAGE(...)`, `MIN(...)`, `MAX(...)`, `COUNT(...)`, `EXP(...)`
* **Regex Lowering:** `=REGEXEXTRACT(ref, "pattern")` and `=REGEXREPLACE(ref, "pattern", "replacement")`

```excel
=SUM(A1:A10, B1, MAX(C1:C5))
=-(A1 + B2) * 1.19
=AVERAGE(SUM(A1:A3), EXP(B1))
=REGEXEXTRACT(A1, "[0-9]+")
```

---

## 📜 The Compile-Time TMP DSL
CelView pairs **C++ Template Metaprogramming** (resolving cell addresses, ranges, and lazy filter/map pipelines at compile time) with **runtime type erasure** (`MacroBook`) so macros can be triggered dynamically from the UI.

```cpp
MacroBook<Sheet> macros;

// Define a compile-time pipeline and register it by name:
macros.add("apply_vat_and_filter", [](Sheet& sheet) {
    from("A:1"_c >> "B:10"_c)
        .filter([](double v) { return v > 100.0; }) // Keep values > 100
        .map([](double v)    { return v * 1.19; }) // Apply 19% VAT
        .into(sheet, "D:1"_c);                     // Write compactly starting at D1
});

// Invoke at runtime:
macros.exec("apply_vat_and_filter", my_sheet);
```

### How It Works Under the Hood
1. **Compile-Time Address Parsing (`"A:1"_c >> "B:10"_c`):** The user-defined literal `operator""_c()` parses cell coordinates at compile time into zero-indexed types (`Cell<0, 0>` and `Cell<1, 9>`), which `operator>>` combines into `Range<0, 0, 1, 9>`—incurring **zero runtime parsing overhead**.
2. **Lazy Pipeline Composition (`from(...).filter(...).map(...)`):** Each chained call wraps the previous predicate and transformation into a nested `Query` type without touching cell data.
3. **Fused Loop Execution (`.into(sheet, "D:1"_c)`):** Knowing the exact loop bounds at compile time allows the compiler to inline and unroll the entire lambda chain into a single tight loop, skipping filtered rows without leaving gaps in the destination range.
4. **Runtime Dispatch (`MacroBook`):** `macros.add(...)` type-erases the compiled lambda into `std::function<void(Sheet&)>` inside an `std::unordered_map` for instant lookup from the toolbar dropdown.

---

## 🛠 Building from Source

### Option 1: CMake (Recommended)
```bash
cmake -B build
cmake --build build --config Release
./build/Release/WS.exe
```

### Option 2: Code::Blocks (MinGW-w64)
1. Open `WS.cbp` in **Code::Blocks**.
2. Select the **Release** target.
3. Ensure static linking flags (`-static`, `-static-libgcc`, `-static-libstdc++`) are set under *Project → Build options → Linker settings* to produce a standalone portable `.exe`.
4. Press `Ctrl + F11` (**Build → Rebuild**).

### Running Unit Tests
```bash
cmake -B build && cmake --build build --target celview_tests
ctest --test-dir build --output-on-failure
```

---

## 📁 Project Architecture
```text
├── main.cpp                # Win32 + OpenGL2 window setup, main loop, crash/exit autosave hooks
├── gui_renderer.cpp/hpp    # Dear ImGui workspace, grid viewport, inference overlay, periodic autosave
├── editor_state.cpp/hpp    # Selection state, clipboard (TSV), undo/redo history, profiling modes
├── sheet.cpp/hpp           # Sparse cell storage, formula parser, DAG evaluator, atomic .cel/CSV/JSON I/O
├── dsl.hpp                 # Compile-time Cell/Range TMP DSL & MacroBook registry
├── macros.cpp/hpp          # Built-in macros, action recorder, runtime (.celmac) & Debug TMP (.hpp) export
├── inference_graph.cpp/hpp # Formula dependency & higher-order ancestor/descendant inference engine
├── bake.cpp/hpp            # AST complexity, DAG depth, and spatial cost profiler
├── regression.cpp/hpp      # Mean Squared Error (MSE) linear regression solver & plot window
├── regex_lowering.cpp/hpp  # REGEXEXTRACT / REGEXREPLACE formula lowering
├── win32_gl.cpp/hpp        # WGL context management & Win32 message handling
├── third_party/imgui/      # Vendored Dear ImGui library
└── tests/                  # Headless unit tests (parser, dependency graph, serialization)
```

---

## 📄 License
Distributed under the **GNU General Public License v3.0 (GPL-3.0)**. See `LICENSE` for more information.

---

## ⚠️ Disclaimer & Warranty
**Use at your own risk.** This software is provided **"AS IS"**, without warranty of any kind, express or implied, including but not limited to the warranties of merchantability, fitness for a particular purpose, and noninfringement. In no event shall the authors or copyright holders be liable for any claim, damages, data loss, or other liability arising from the use of this software. Always keep independent backups of important spreadsheets and data.
