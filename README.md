# Competitive Programming Iterator

Step through your C++ programs inside VS Code: call stack, variables, heap objects with pointer arrows, STL containers, crashes and an estimate of time complexity. It is in the style of CodeChef's code visualizer and runs on **cvdb**, a small debugger written from scratch for this project. Shortened to **CP Iterator** in the interface and below.

![CP Iterator stepping through a binary search tree](docs/images/heap-tree.jpg)

## Requirements

- Windows with **WSL2** (Ubuntu), or Linux. cvdb uses `ptrace`, so it only runs on Linux.
- `g++` (GCC 11 or newer), `gcov` (comes with GCC) and `cmake`
- VS Code with the **WSL** extension, opened in WSL ("WSL: Connect to WSL")

## Install

From source:

```bash
# build the debugger, linked statically so it runs on any x86-64 Linux
cd cvdb && cmake -B build -DCVDB_STATIC=ON && cmake --build build
# build the extension, bundle cvdb into it, and package it
cd ../extension && npm install && npm run vsix
```

That writes `competitive-programming-iterator-linux-x64-<version>.vsix`. In VS Code run **Extensions: Install from VSIX…** and pick it. Packaging copies `cvdb/build/cvdb` into the extension (`npm run copy-cvdb` does only that step) and refuses a dynamically linked binary, which would not start on an older distribution than the one it was built on.

To try it without packaging, open **this repository** in VS Code and press **F5** ("Run CP Iterator"). That builds the extension and opens a second VS Code window with CP Iterator loaded and `samples/` open; use **Ctrl+O** there to open any other `.cpp`. Build cvdb first, or F5 will start without a debugger to record with.

Opening `extension/` on its own also works and has its own F5 configuration, but then the "Run Extension" window has no folder open.

## Giving it to other people

The `.vsix` from `npm run vsix` is self-contained: it carries a statically linked cvdb, so the only thing the other machine needs is `g++`. Send them the file and have them run **Extensions: Install from VSIX…**. On Windows they must install it **inside WSL** (connect to WSL first, then install), because cvdb is a Linux program.

### Publishing to the VS Code Marketplace

Once, to get an account:

1. Sign in at <https://dev.azure.com> and create an organization.
2. Create a Personal Access Token: user menu → **Personal access tokens** → **New Token**, with **Organization: All accessible organizations** and the scope **Marketplace → Manage**. Copy it; it is shown only once.
3. Create a publisher at <https://marketplace.visualstudio.com/manage>, and put its ID in `extension/package.json` as `publisher`.

Then, for each release:

```bash
cd cvdb && cmake -B build -DCVDB_STATIC=ON && cmake --build build
cd ../extension && npx vsce login <your-publisher-id>
npm version patch            # bump the version; the Marketplace rejects a repeat
npm run publish:marketplace
```

`publish:marketplace` runs `vsce publish --target linux-x64`. The target matters: it tells the Marketplace this build only works on x86-64 Linux, so VS Code offers it to Linux and WSL users and does not install it where it cannot run. Publishing a second platform means building cvdb on that platform and publishing another target from it.

For VSCodium and other non-Microsoft builds, the equivalent registry is [Open VSX](https://open-vsx.org): `npx ovsx publish competitive-programming-iterator-linux-x64-<version>.vsix -p <token>`.

## Usage

1. Open a `.cpp` file. It must be a single file, like an online judge solution.
2. Click the **Visualize** button (▶) in the editor title bar, press **Ctrl+Alt+V**, or run **CP Iterator: Visualize** from the Command Palette. The CP Iterator panel opens beside the editor.
3. If your program reads input, type it in the **Input** box of the panel and press **Visualize** again (or **Ctrl+Enter** in the box). The input is remembered per file.
4. CP Iterator saves the file, compiles it with `g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS` (the last three turn an out-of-bounds index into a crash on its own line), runs it under cvdb and records every step. Compile errors show as red squiggles in the editor and in the panel.
5. Step through the run:
   - **First / Prev / Next / Last**, or **← / → / Home / End** in the panel: move between steps
   - **Ctrl+Alt+← / →** in the editor: the same, without leaving the code
   - **Slider**: jump to any step
   - **Play** (**Space**): run through the steps at the chosen speed
   - The editor marks the **next line to execute** with a red arrow and the **line that just executed** with a green one, as CodeChef's visualizer does.

Steps appear while the program is still being recorded; **Stop** ends the recording early. If you edit the file, the panel says the recording is out of date until you visualize again.

### What the panel shows

| Part | What you see |
| --- | --- |
| Frames | A box per function call with its local variables, outermost first; the current call is highlighted. Global variables have a box of their own at the top. On a return step the frame shows the **return value** |
| Objects | Objects made with `new`/`malloc`, laid out as a tree (linked lists top to bottom, trees as trees), with arrows from the pointers that reach them |
| Pointers | An arrow to what they point at: a heap object, a variable on the stack, or the exact cell of an array. `nullptr` is ∅; a pointer to freed memory is a red ✖ |
| Arrays | Indexed cells; 2-D arrays and `vector<vector<…>>` as grids. Deeper nesting is summarised in one line and expands on click |
| STL | `vector` (size and spare capacity), `string`, `map`/`set`, `unordered_map`/`unordered_set`, `deque`, `list`, `stack`, `queue`, `priority_queue`, `array`, `pair`, `tuple`, `unique_ptr`/`shared_ptr`, `optional`, iterators |
| Changes | Values that changed since the previous step flash yellow; new map entries and new heap objects are marked too. Uninitialised locals show as `?` |
| Output | Everything the program has printed up to this step, with this step's output highlighted |
| Input | The input with the part already read crossed out, and a note when a read hit the end of input |
| Crashes | A red banner with the reason (null pointer, out of bounds, stack overflow, division by zero), the crashing line marked in the editor, and a **Jump to crash** button |
| Limits | An amber banner when recording stopped at the step, time or output limit (not a crash), with a hint when the stack was still growing |

Tick **addresses** to show memory addresses next to variables and objects.

### Complexity analyzer

Run **CP Iterator: Analyze Complexity** (the graph button in the editor title bar). Pick an input shape ("n, then n integers", one test case, a string, an n × n grid, a graph, n queries…) or give a generator command such as `python3 gen.py {n}`, then enter your constraint (`n ≤ 2·10^5`, `2e5` and `200000` all work) and the time limit.

CP Iterator compiles the program with `--coverage`, runs it on random inputs of growing size, counts with `gcov` how often every line runs (including the standard-library templates your code uses, so the work inside `std::sort` counts), and fits the counts to O(1), O(log n), O(√n), O(n), O(n log n), O(n²), O(n² log n), O(n³) and O(2ⁿ). The result opens beside the code: the best fit, a log-log chart, your lines that run most and how each grows, and whether the program is likely to fit the time limit at the largest n. The hottest lines are also annotated in the editor.

## Settings

| Setting | Default | Meaning |
| --- | --- | --- |
| `cpiterator.compilerPath` | `g++` | Compiler to use |
| `cpiterator.cppStandard` | `c++17` | Value passed to `-std=` |
| `cpiterator.extraFlags` | (empty) | Extra compiler flags |
| `cpiterator.maxSteps` | `5000` | Recording stops after this many steps |
| `cpiterator.maxSeconds` | `10` | Recording stops after this many seconds |
| `cpiterator.cvdbPath` | (empty) | Path to cvdb. Empty: the copy bundled with the extension, then `cvdb/build/cvdb` in the workspace, then `cvdb` on `PATH` |

The other limits are fixed: 64 KiB of output, 200 heap objects drawn, 100 elements shown per container and 10,000 per step. They keep the panel readable rather than bound how long you wait, so they are not settings.

## Limits

- One `.cpp` file, one thread, GCC's standard library (libstdc++)
- Built with `-O0`; optimized builds are not supported
- Built with `-no-pie`, so run-time addresses match DWARF; position-independent executables are not supported yet
- Long-running programs stop at the step limit; the last step says so
- A line runs as one step, even if it holds several statements (`docs/decisions.md` §1.5)

## Project layout

```bash
cvdb/        the debugger (C++): process control, ELF/DWARF, stepping, variables, heap, STL, crashes, trace output
  include/cvdb/   headers
  src/            sources (main.cpp is the cvdb command line)
  tests/          unit tests (ctest)
extension/   the VS Code extension (TypeScript, src/) and its webview (media/)
  scripts/        copy-cvdb.js, which bundles the debugger when packaging
tools/       compile_flags.sh (the one compile command), build_samples.sh, run_samples.sh,
             gdb_trace.py (reference tracer), cvdb_trace.sh / gdb_trace.sh (compile and trace),
             validate_trace.py, run_golden_tests.sh and compare_tracers.sh
samples/     test programs
fixtures/    traces written by hand (not recorded), each beside its program:
             tiny (one frame, array, heap pointer), call_crash (two frames, null deref)
docs/        trace-format.md, the JSON format cvdb writes; decisions.md, why it behaves as it does
```

## Using cvdb on its own

```bash
g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS main.cpp -o main
cvdb trace ./main --input in.txt --max-steps 5000 --max-seconds 10 > trace.jsonl
```

`tools/cvdb_trace.sh main.cpp [in.txt]` does both. The trace format is described in `docs/trace-format.md`.

## Testing

```bash
tools/run_golden_tests.sh             # both tracers against the hand-written fixtures
tools/compare_tracers.sh              # cvdb against gdb_trace.py on every sample (differences: decisions.md §3.19)
cd cvdb/build && ctest                # cvdb unit tests
cd extension && npm test              # extension tests (needs a VS Code test instance)
```
