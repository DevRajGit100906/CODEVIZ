# Competitive Programming Iterator

Step through a C++ program inside VS Code and see what it is actually doing: every variable in every stack frame, objects on the heap with arrows from the pointers that reach them, STL containers drawn as cells and tables, the output as it is printed and the input as it is read.

Built for competitive programming and for learning pointers, recursion and data structures — the things a plain debugger shows you as hex.

![Heap objects drawn as a tree, with arrows from each pointer](https://raw.githubusercontent.com/DevRajGit100906/Competitive-Programming-Iterator/main/docs/images/heap-tree.jpg)

> **Linux or WSL only.** CP Iterator records your program with `ptrace`, so it runs on x86-64 Linux. On Windows, install the **WSL** extension, run **WSL: Connect to WSL**, and install CP Iterator there. You also need `g++`.

## Quick start

1. Open a single-file `.cpp` program.
2. Click **▶ Visualize** in the editor title bar, or press <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>V</kbd>.
3. If your program reads input, type it in the panel's **Input** box and press **Visualize** again. It is remembered per file.
4. Move with **First / Prev / Play / Next / Last**, the slider, or <kbd>←</kbd> <kbd>→</kbd>. From the editor, use <kbd>Ctrl</kbd>+<kbd>Alt</kbd>+<kbd>←</kbd> / <kbd>→</kbd>.

The editor marks the **next line to execute** with a red arrow and the **line that just executed** with a green one. Steps appear while the program is still being recorded, so you can start reading immediately.

## What it draws

**Pointers become arrows.** A pointer to a heap object, to a variable on the stack, or to one exact cell of an array is drawn as an arrow to that thing. `nullptr` is `∅`. A pointer to memory you already freed turns into a red ✖, so a use-after-free is visible rather than mysterious.

**Linked structures find their own shape.** A linked list stacks downward, a tree branches. Cycles are handled, so a doubly-linked list will not hang the view.

**Containers look like what they are.** `vector` shows its size and its spare capacity, `map` and `set` their entries in order, `string` its characters. A 2-D array or a `vector<vector<int>>` is drawn as a grid, so a DP table fills in cell by cell as the algorithm runs.

![A DP table filling in, with the cell that just changed highlighted](https://raw.githubusercontent.com/DevRajGit100906/Competitive-Programming-Iterator/main/docs/images/grid-dp.jpg)

Also handled: `unordered_map`, `unordered_set`, `deque`, `list`, `stack`, `queue`, `priority_queue`, `array`, `pair`, `tuple`, `bitset`, `optional`, `unique_ptr`, `shared_ptr` and iterators. Values that changed since the previous step flash yellow; a local that has not been initialised yet shows as `?` instead of a misleading number.

**Crashes stop where you crashed.** Null dereference, index out of bounds (raw arrays *and* `vector`), stack overflow and integer division by zero each end the recording with a banner, the crashing line marked in the editor, and a **Jump to crash** button. Every variable is still there to inspect at the moment it died.

![A null pointer dereference, caught with the whole state intact](https://raw.githubusercontent.com/DevRajGit100906/Competitive-Programming-Iterator/main/docs/images/crash.jpg)

If the program instead runs too long, prints too much, or recurses forever, you get a calm amber banner saying which limit stopped the recording — never a crash message for a program that did not crash.

## Time complexity

Run **CP Iterator: Analyze Complexity** (the graph button). Choose the shape of one input — *n then n integers*, a string, an n × n grid, a graph, a batch of queries — or give a generator command like `python3 gen.py {n}`. Enter the constraint from the problem (`n ≤ 2·10^5`, `2e5` and `200000` all work) and the time limit.

CP Iterator runs your program on random inputs of growing size, counts how often each line executes with `gcov`, and fits the result against `O(1)`, `O(log n)`, `O(√n)`, `O(n)`, `O(n log n)`, `O(n²)`, `O(n² log n)`, `O(n³)` and `O(2ⁿ)`. You get the best fit with a log-log chart, your hottest lines and how each one grows, and whether it is likely to fit the time limit at the largest allowed `n`. Hot lines are annotated in the editor too.

Library templates count toward the total, so the work inside `std::sort` is not invisible.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `cpiterator.compilerPath` | `g++` | Compiler to use |
| `cpiterator.cppStandard` | `c++17` | Value passed to `-std=` |
| `cpiterator.extraFlags` | *(empty)* | Extra compiler flags, e.g. `-DLOCAL` |
| `cpiterator.maxSteps` | `5000` | Stop recording after this many steps |
| `cpiterator.maxSeconds` | `10` | Stop recording after this many seconds |
| `cpiterator.cvdbPath` | *(empty)* | Path to your own build of the recorder |

Four more caps keep the panel readable rather than limiting how long you wait, and are fixed: 64 KiB of output, 200 heap objects drawn, 100 elements per container and 10,000 per step. When one applies, the panel says so instead of quietly showing less.

## Good to know

- **One `.cpp` file, one thread.** The shape of a judge submission.
- Compiled with `-O0 -g -no-pie` plus the bounds-checking flags that turn an off-by-one into a crash on its own line. Optimised builds are not supported.
- **A line is one step**, even when it holds several statements — that is where the compiler's own line table puts the stop.
- Keep the input small while stepping. A few hundred values is plenty; much more and you will reach the step limit before the interesting part.
- If your program calls `ios_base::sync_with_stdio(false)`, the "input read so far" marker jumps in one go instead of advancing read by read, and output appears only when it is flushed. Comment that line out while visualizing.

## How it works

CP Iterator does not drive `gdb`. It records with **cvdb**, a small debugger written from scratch for this project: it reads the ELF and DWARF of your compiled program, single-steps it under `ptrace`, decodes libstdc++ containers from their memory layout, and writes a trace that the panel replays. That is why stepping backward is instant — the whole run is already recorded.

cvdb ships inside this extension as a static binary, so nothing else needs installing beyond `g++`.

## Problems or ideas

Source, issues and the design notes: **[github.com/DevRajGit100906/Competitive-Programming-Iterator](https://github.com/DevRajGit100906/Competitive-Programming-Iterator)**
