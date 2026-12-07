<img src = 'logo.jpg'/> 
# CelView

**CelView** is a modern, lightweight spreadsheet and data-grid application built to organize, calculate, and visualize tabular data effortlessly. 

<img src = 'CelView.png'/>

## ✨ Key Features
* **Fast Grid Engine:** Smooth scrolling and instant cell calculations.
* **Clean Interface:** Distraction-free workspace focused on data clarity.
* **Flexible Export:** Seamless compatibility with `.csv`, `.xlsx`, and `.json` formats.
* **Real-Time Insights:** Built-in formulas and instant visual summaries.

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
