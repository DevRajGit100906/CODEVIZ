# CodeViz

See your C++ program run, one line at a time, the way CodeChef's code visualizer shows it: the call stack with every local variable, objects on the heap with arrows from the pointers that reach them, STL containers as cells and tables, and the program's output and input as they are written and read.

## Features

- **Visualize** (▶ in the editor title bar, or Ctrl+Alt+V): compiles the open `.cpp` file, records the run with the bundled **cvdb** debugger and opens the CodeViz panel beside the code.
- **Step** with First / Prev / Play / Next / Last, the slider, ← / → in the panel, or Ctrl+Alt+← / → in the editor. The editor marks the next line to execute (red arrow) and the line that just executed (green arrow).
- **Frames and objects**: one box per call, globals on top, return values on return steps; heap objects as linked lists and trees; pointers drawn as arrows to heap objects, stack variables and array cells; `nullptr` as ∅ and dangling pointers as a red ✖.
- **Containers**: `vector` with spare capacity, `string`, `map`, `set`, `unordered_map`, `deque`, `list`, `stack`, `queue`, `priority_queue`, `array`, `pair`, `tuple`, smart pointers, iterators; 2-D arrays and `vector<vector<int>>` as grids, so a DP table fills in cell by cell.
- **Changes** since the previous step flash yellow; uninitialised locals show as `?`.
- **Crashes**: null pointer, out of bounds (raw arrays and `vector`), stack overflow and division by zero end the recording with a banner and the line marked in red.
- **Input and output**: type the program's input once per file; the panel crosses out what has been read and shows what has been printed so far.
- **Analyze Complexity** (graph button): runs the program on growing random inputs of a shape you choose, counts line executions with gcov, and reports the best-fit growth rate with a chart, the hottest lines and a time-limit estimate.

## Requirements

- Linux, or Windows with **WSL2** and VS Code connected to WSL (cvdb uses `ptrace`).
- `g++` (GCC 11 or newer) with `gcov`.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `codeviz.compilerPath` | `g++` | Compiler to use |
| `codeviz.cppStandard` | `c++17` | Value passed to `-std=` |
| `codeviz.extraFlags` | (empty) | Extra compiler flags |
| `codeviz.maxSteps` | `5000` | Recording stops after this many steps |
| `codeviz.maxSeconds` | `10` | Recording stops after this many seconds |
| `codeviz.cvdbPath` | (empty) | Path to cvdb, if not the bundled one |

## Limits

One `.cpp` file, one thread, GCC's libstdc++, built with `-O0 -no-pie`. A line with several statements runs as one step.
