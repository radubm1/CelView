<img src = 'logo.jpg'/> 

**CelView** is a modern, lightweight spreadsheet and data-grid application built to organize, calculate, and visualize tabular data effortlessly. 

<img src = 'CelView.png'/>

## ✨ Key Features
* **Fast Grid Engine:** Smooth scrolling and instant cell calculations.
* **Unbounded Grid:** Navigate up to 1,000,000 rows × 16,384 columns with mouse-wheel or keyboard panning.
* **Clean Interface:** Distraction-free workspace focused on data clarity.
* **Flexible Export:** Native `.cel` format plus `export.csv` and `export.json` via one-click buttons.
* **Real-Time Insights:** Built-in formulas, incremental recalculation, and instant visual summaries.
* **Undo / Redo:** Full edit history (Ctrl+Z / Ctrl+Y), including multi-cell operations and macros.
* **Persistent Macros:** Record actions once, replay them forever — saved to `user_macros.celmac` and reloaded at startup.
* **Inference Engine:** Entity graph over cells (identical text merges into one entity) with BFS kinship inference — click any cell to see its formula sources/targets or inferred ancestors/descendants.
* **Weighted Bake & Baked Autosave:** `autosave.cel` stores a topologically sorted IR (per-cell AST with weight / DAG depth / spatial cost) — heat-map profiling modes plus cycle detection. Deps are extracted statically at edit time, so the graph is complete even for never-displayed cells.

## ⌨️ Controls
| Action | Shortcut |
|---|---|
| Move cell | Arrow keys / PageUp / PageDown / Ctrl+Home |
| Extend selection | Shift + arrows / Shift + click |
| Edit cell | Double-click, F2, Enter, or just start typing |
| Copy / Cut / Paste | Ctrl+C / Ctrl+X / Ctrl+V (TSV-compatible with Excel) |
| Clear selection | Del / Backspace |
| Undo / Redo | Ctrl+Z / Ctrl+Y (or Ctrl+Shift+Z) |
| Pan viewport | Mouse wheel (vertical) / Shift+wheel or horizontal wheel (columns) |

## 🧮 Formulas
Cells starting with `=` are evaluated with a dependency graph — editing a cell instantly recalculates everything that depends on it. Cycles are detected and reported as `#CYCLE!`.

Supported: `+ - * /`, parentheses, unary `+`/`-`, cell refs (`A1`), ranges (`A1:B2`), and functions `SUM`, `AVERAGE`, `MIN`, `MAX`, `COUNT` with multiple arguments and nesting:

```
=SUM(A1:A10, B1, MAX(C1:C5))
=-(A1+B2)*1.19
=SUM(SUM(A1:A3), 10)
```

## 🛠 Build

### CMake (recommended)
```bash
cmake -B build
cmake --build build --config Release
./build/Release/celview.exe
```

### Code::Blocks
Open `WS.cbp` (MinGW gcc) and build. Third-party ImGui sources live in `third_party/imgui/`.

### Tests
```bash
cmake -B build && cmake --build build --target celview_tests
ctest --test-dir build
```

## 📜 The TMP DSL
The following code snippet works by combining compile-time evaluation (for addresses and operation composition) with runtime polymorphism (for storing and invoking functions by name).

```cpp
// Defining a macro at compile time and registering it:
MacroBook<MySheet> macros;

macros.add("apply_vat_and_filter", [](MySheet& sheet) {
    from("A:1"_c >> "B:10"_c)
        .filter([](double v) { return v > 100.0; }) // Keeps values > 100
        .map([](double v) { return v * 1.19; })     // Adds 19% VAT
        .into(sheet, "D:1"_c);                      // Writes the result starting at D1
});

// Runtime execution:
macros.exec("apply_vat_and_filter", my_sheet);
```

Here is a step-by-step breakdown of what happens behind the scenes, from compilation to execution:

### 1. Compile-Time Address Translation (`"A:1"_c >> "B:10"_c`)
* **`"A:1"_c` and `"B:10"_c`:** When the compiler sees the `_c` suffix, it invokes the literal operator `operator""_c()`. The `parse_chars` function runs at compile time, converting the string into zero-indexed numeric coordinates: `Cell<0, 0>` and `Cell<1, 9>`.
* **The `>>` Operator:** Combines the two cells into a single type: `Range<0, 0, 1, 9>`. These numbers become part of the expression's data type, meaning they take up zero runtime memory and require no parsing when the program runs.

### 2. Building the "Recipe" Without Touching the Data (`from(...).filter(...).map(...)`)
This chain uses a pattern called **Lazy Evaluation**. None of these methods read from the sheet yet; they simply build a complex object that stores the steps to be executed:
1. `from(...)` creates an initial `Query` object with a pass-through filter (`true`) and an identity transformation (`v`).
2. `.filter(...)` creates a new `Query` object that wraps the old filter together with the new condition (`v > 100.0`).
3. `.map(...)` creates another `Query` object that layers the multiplication by `1.19` on top of the previous steps.

### 3. Actual Execution (`.into(sheet, "D:1"_c)`)
Only when `.into()` is called does the program begin iterating through the cells:
* The compiler knows the exact bounds of the `for` loops (columns `0..1`, rows `0..9`), allowing it to heavily optimize the code (via loop unrolling and inlining), collapsing the entire chain of lambda functions into a single, high-speed loop.
* For each cell, it checks the condition (`val > 100.0`). If true, it applies the formula (`val * 1.19`) and writes the result to the sheet starting at `D:1` (`Cell<3, 0>`).
* If no value greater than `100` is found on a given row, the write cursor does not advance to the next row, preventing blank rows in the destination.

### 4. Runtime Registration and Invocation (`MacroBook`)
* **`macros.add(...)`:** The entire `[](MySheet& sheet) { ... }` block is a lambda function. `MacroBook` converts it into a `std::function<void(MySheet&)>` (a process known as *type erasure*) and stores it in a `std::unordered_map` under the key `"apply_vat_and_filter"`.
* **`macros.exec(...)`:** At runtime, when the user (or another module) requests to execute the macro by its string name, `MacroBook` looks up the key in the map and invokes the previously compiled, optimized function.

## 📁 Project Layout
```
main.cpp            GUI shell (ImGui + Win32/OpenGL2), input, undo/redo
sheet.cpp/hpp       Cell store, formula parser, dependency graph, .cel/CSV/JSON I/O
dsl.hpp             Compile-time Cell/Range DSL + MacroBook registry
macros.cpp/hpp      Built-in macros, action recorder, runtime macro persistence
regression.cpp/hpp  Linear regression (MSE) analysis window
win32_gl.cpp/hpp    Win32 window + WGL/GL context setup
third_party/imgui/  Dear ImGui (vendored)
tests/              Headless unit tests (parser, deps, serialization)
```
