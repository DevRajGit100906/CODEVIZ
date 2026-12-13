# CodeViz

Visualize your C++ programs step by step inside VS Code: call stack, variables, heap objects with pointer arrows, STL containers, crashes and an estimate of time complexity. It is in the style of CodeChef's code visualizer and runs on **cvdb**, a small debugger written from scratch for this project.

> Status: work in progress. This file describes how CodeViz will be used once it is finished.

## Requirements

- Windows with **WSL2** (Ubuntu), or Linux. cvdb uses `ptrace`, so it only runs on Linux.
- `g++` (GCC 11 or newer) and `cmake`
- VS Code with the **WSL** extension, opened in WSL ("WSL: Connect to WSL")

## Install

From the Marketplace: search for **CodeViz** in the Extensions view and install it inside your WSL window.

From source:

```bash
# build the debugger
cd cvdb && cmake -B build && cmake --build build
# build and package the extension
cd ../extension && npm install && npx @vscode/vsce package
```

Then in VS Code run **Extensions: Install from VSIX…** and pick the `.vsix` file.

## Usage

1. Open a `.cpp` file. It must be a single file, like an online judge solution.
2. Click the **Visualize** button in the editor title bar, or run **CodeViz: Visualize** from the Command Palette.
3. If your program reads input, type it in the **Input** box of the CodeViz panel. It is remembered per file.
4. CodeViz compiles your code with `g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS` (the last three turn an out-of-bounds index into a crash on its own line), runs it under cvdb and records every step. Compile errors show as red squiggles in the editor.
5. Step through the run:
   - **← / →** or the buttons: one step back or forward
   - **Slider**: jump to any step
   - **Play**: run through the steps at the chosen speed
   - The editor highlights the line about to run (strong) and the line just run (faint).

### What the panel shows

| Part | What you see |
| --- | --- |
| Stack | One box per function call with its local variables; the newest call is highlighted |
| Heap | Objects made with `new`/`malloc`, with arrows from pointers; null as ∅, dangling pointers in red |
| Arrays | Indexed cells; 2-D arrays as grids |
| STL | `vector` (size and spare capacity), `string`, `map`/`set`, `unordered_map`, `deque`, `list`, `stack`, `queue`, `priority_queue`, `pair` |
| Changes | Values that changed since the previous step are highlighted |
| Output | Everything the program has printed up to this step |
| Crashes | A red banner with the reason (null pointer, out of bounds, stack overflow, division by zero) and a **Jump to crash** button |

### Complexity analyzer

Run **CodeViz: Analyze Complexity**. Choose an input shape (for example "n, then n numbers") or give a small generator, and enter your constraint (for example `n ≤ 200000`). CodeViz runs the program on growing inputs, counts how often each line runs, and reports the best fit (O(n), O(n log n), O(n²)…), the lines that grow fastest, and whether it is likely to exceed a time limit.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `codeviz.compilerPath` | `g++` | Compiler to use |
| `codeviz.cppStandard` | `c++17` | Value passed to `-std=` |
| `codeviz.extraFlags` | (empty) | Extra compiler flags |
| `codeviz.maxSteps` | `5000` | Recording stops after this many steps |
| `codeviz.maxSeconds` | `10` | Recording stops after this many seconds |

The other limits are fixed: 64 KiB of output, 200 heap objects drawn, 100 elements shown per container and 10,000 per step. They keep the panel readable rather than bound how long you wait, so they are not settings.

## Limits

- One `.cpp` file, one thread, GCC's standard library (libstdc++)
- Built with `-O0`; optimized builds are not supported
- Built with `-no-pie`, so run-time addresses match DWARF; position-independent executables are not supported yet
- Long-running programs stop at the step limit; the last step says so

## Project layout

```bash
cvdb/        the debugger (C++): process control, ELF/DWARF, stepping, variables, heap, STL, crashes, trace output
  include/cvdb/   headers
  src/            sources (main.cpp is the cvdb command line)
  tests/          unit tests
extension/   the VS Code extension (TypeScript) and its webview (media/)
tools/       compile_flags.sh (the one compile command), build_samples.sh,
             gdb_trace.py (reference tracer) and the golden test script
samples/     test programs
fixtures/    traces written by hand (not recorded), each beside its program:
             tiny (one frame, array, heap pointer), call_crash (two frames, null deref)
docs/        trace-format.md, the JSON format cvdb writes
```

## Using cvdb on its own

```bash
g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS main.cpp -o main
cvdb trace ./main --input in.txt --max-steps 5000 > trace.json
```

The trace format is described in `docs/trace-format.md`.
