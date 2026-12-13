# Design decisions

This file is the record of *why CP Iterator behaves the way it does*. Every entry
is a question that came up while designing the tracer, the answer we settled
on, and the reason. It exists so that:

- `tools/gdb_trace.py` (the reference tracer, built on gdb) and `cvdb/` (the
  from-scratch debugger) can be written against the same rules, and the golden
  tests can compare them meaningfully;
- a decision is not silently re-litigated six months later;
- the ones that were forced by reality — not chosen — are marked as such, so
  nobody tries to "fix" them.

`docs/trace-format.md` says *what a trace looks like*. This file says *what
goes in it*. Read that one first.

---

## 0. Where the project stands

| Area | State |
| --- | --- |
| `docs/trace-format.md` | written, authoritative |
| `fixtures/tiny.*` | hand-written program + trace, 7 steps, validated against real gdb |
| `fixtures/call_crash.*` | hand-written program + trace, 7 steps, two frames, null deref, validated |
| `samples/*.cpp` | 15 programs, all have content, all compile |
| `tools/gdb_trace.py` | written: the reference tracer. Reproduces both fixtures exactly; writes a valid trace for all 15 samples |
| `tools/validate_trace.py` | written: checks a trace against the format, and compares two traces step by step |
| `tools/run_golden_tests.sh` | written: traces each fixture's program with both tracers and compares it with the fixture. 4 of 4 pass |
| `tools/compare_tracers.sh` | written: traces every sample with both tracers and diffs them; the expected differences are in §3.19 |
| `cvdb/` | written: the debugger. Passes both fixtures; agrees with `gdb_trace.py` on 8 of 15 samples, and the other 7 differ only as §3.19 explains. Unit tests in `cvdb/tests` |
| `extension/` | written: compile with squiggles, record with cvdb, the panel, editor line arrows, the complexity analyzer |

The two fixtures are the contract. The visualizer is developed against them,
and both tracers must reproduce them: both do.

---

## 1. Facts we measured, not assumed

Everything in this section was checked by running real gdb (15.1) against real
compiled programs with `-g -O0 -no-pie -fno-omit-frame-pointer`. They are facts
about the toolchain, not choices. Several of them overturned an assumption we
had written down first.

### 1.1 gdb's first stop in `main` is the opening brace

For `fixtures/tiny.cpp`, `break main; run` lands on **line 6**, `int main() {`,
not line 7. The stack-protector prologue that a local array requires is
attributed to the brace line. This is where the fixture's 7th step comes from —
the program has six interesting lines but seven steps.

### 1.2 The `return` step is the closing brace

For `tiny.cpp` the `ev:"return"` step is on **line 12** (`}`), not line 11
(`return 0;`). The frame is only about to be popped once the return statement
has already run, and line 12 is where gdb actually stops.

### 1.3 A declaration with no initialiser produces no step at all

Tested on a program with `int x;` and `double y;` as bare declarations:

```bash
STOP line=3     // int a = 1;      (has an initialiser)
STOP line=6     // Thing t;        (runs a constructor)
STOP line=2     // Thing::Thing    (stepped into automatically)
STOP line=7 ...
```

Lines 4 and 5 — the bare `int x;` and `double y;` — **never appear**. At `-O0`
they generate zero machine instructions, so there is no address in the line
table to stop at. There is nothing to step to.

This matters because it makes one decision moot (§2.7).

### 1.4 User-defined constructors are stepped into for free

The trace above shows gdb stepping from line 6 (`Thing t;`) into line 2
(`Thing::Thing`) with nothing but plain `step`. No extra work is needed to get
constructor steps for the user's own types. Only `std::`-namespaced ones need
suppressing.

### 1.5 Two statements on one line produce ONE step, not two

This corrects an earlier claim in this project's notes.

The DWARF line table for `int a = 1; int b = 2;` on line 3 contains **two**
is_stmt rows:

```bash
File name    Line number    Starting address    Stmt
two.cpp      3              0x401142            x
two.cpp      3              0x401149            x
two.cpp      4              0x401150            x
```

but gdb's `step` goes **3 → 4**, stopping on line 3 exactly once. gdb steps
until the *line number* changes, not until the line-table row changes. So
after one step on line 3, both `a` and `b` are already set.

The practical consequence: the user never sees two steps on one line, and
`int a = 1; int b = 2;` behaves as a single compound step whose effect is both
assignments at once. Nothing to design around — but also nothing we can
improve without leaving `step` behind (see §2.6).

### 1.6 gdb's Python API exposes no column information

`gdb.Symtab_and_line` has exactly these attributes:

```bash
is_valid, last, line, pc, symtab
```

No `column`. And the DWARF produced by `g++ -g` here contains no column data at
all (`readelf --debug-dump=rawline | grep -ci column` → `0`).

So highlighting a *sub-part* of a line is not available from this toolchain.
A step can only ever point at a whole line. This closes off the neatest
solution to §2.6.

### 1.7 Skipping library code also skips callbacks nested inside it

`skip -rfu ^std::` works: stepping over `std::sort` jumped line 9 → 10 → 11,
with none of the allocator/iterator noise.

But a program sorting with a custom comparator `my_compare` showed
`my_compare` **never once** while skip was active. A breakpoint on it proved it
was really being called **5 times, at stack depth 7–8**, with callers
`__gnu_cxx::__ops::_Iter_comp_iter<...>` ← `std::__insertion_sort<...>`.

Skipping is a **subtree** operation. Skip the call, skip everything inside it —
including the user's own code, when the library calls back into it.

### 1.8 `std::vector` construction is ~20 steps of library internals

`std::vector<int> v = {3,1,2};` steps through `allocator.h`,
`stl_vector.h` and `initializer_list` before reaching the next user line.
Unskipped, a single declaration swamps the trace.

### 1.9 `frame.block()` can raise, and can miss the function's locals

Probing a variable declared in a function body while stopped inside a `for`
loop raised `IndexError`, because the innermost block is the loop body and does
not contain function-body locals. The fix is to walk `block.superblock` upward
until `block.function is not None`, and collect locals from every block along
the way.

### 1.10 A loop header gets a step on every iteration

Stepping `01_arrays.cpp` gave lines 16, 17, 18, **16**, 17, 18, **16**, …
The `for (...)` line is revisited once per iteration, because the increment and
the condition live there.

### 1.11 `13_deep_recursion.cpp` cannot reach stack overflow within the limits

Measured: the program reaches **26,200 recursion levels / 26,202 frames** before
SIGSEGV. At roughly 4 steps per level that is ~105,000 steps, against a hard
`steps` limit of 5,000 — twenty-one times over.

So that sample will always end `ev:"limit"` and **never** show the
`stack_overflow` banner it was written to demonstrate. See §3.3.

### 1.12 `12_out_of_bounds.cpp` only faults because of a second, larger overrun

The sample's intended bug is an `i <= n` off-by-one. That bug reads and writes
one element past the array and **does not fault** — it quietly touches the
neighbouring variable. The program exits 139 (SIGSEGV) only because of a
separate 100,000-element overrun later in the file.

This is why out-of-bounds needs explicit detection rather than waiting for a
crash: see §3.4.

### 1.13 Operational gotchas

- `set debuginfod enabled off` is required, or gdb `-batch` stops to prompt on
  every single run.
- A variable is in scope at a stop only if `sym.line < current_line`. The
  comparison must be strict: at the line that declares `a`, `a` still holds
  junk and must not be shown. (An earlier note had this as `>` — wrong.)
  Refined while writing `gdb_trace.py`: the test applies only until the
  variable has first been shown. A `for` loop's `i` is declared on the header
  line, which comes round again every iteration (§1.10); by then `i` is live
  and must stay visible. It is hidden again once its block has been left.
- `skip -gfi /usr/include/c++/*` does **not** match anything. Globs do not
  cross `/`, and the real paths are `/usr/include/c++/13/bits/...`. Use
  `skip -rfu ^std::` instead.

### 1.14 Redirected output is lost on a crash

A program that prints and then faults:

```cpp
printf("before\n");
int *p = nullptr;
return *p;
```

Run on a terminal, it prints `before` and then segfaults. Run with stdout
redirected to a file, the file is **empty**:

```bash
--- to terminal ---        before   (then SIGSEGV)
--- redirected to file ---          file contents: []
```

glibc block-buffers stdout when it is not a TTY. The 7 bytes sat in the
userspace buffer and died with the process; nothing was flushed.

This is not an edge case — it hits every crashing sample, which is most of the
interesting ones. A recorder that captures stdout through a pipe will show an
empty **Output** panel for `11_null_deref`, `12_out_of_bounds` and
`13_deep_recursion`, and the user will conclude their program printed nothing
before it died. See §3.1.

### 1.15 Heap addresses are random between runs, but stable under gdb

The same program run three times bare:

```bash
0xb452b0    0xb452d0
0x3e24b2b0  0x3e24b2d0
0x19f592b0  0x19f592d0
```

The same program run twice under gdb:

```bash
0x4172b0    0x4172d0
0x4172b0    0x4172d0
```

gdb disables address-space randomisation for its inferior by default
(`set disable-randomization on`), so allocation addresses repeat exactly.
`0x4172b0` is the address written into `fixtures/tiny.trace.jsonl` by hand, and
it is reproducible for that reason alone.

This is load-bearing for the golden tests, which compare a cvdb trace against a
`gdb_trace.py` trace byte for byte. See §3.2.

### 1.16 The compiler can catch out-of-bounds indexing, at the exact line

Two flags, tested on an `i <= 5` loop over `int small[5]` and on `v[3]` for a
three-element `std::vector`:

```bash
-fsanitize=bounds -fsanitize-undefined-trap-on-error
    raw array:  SIGILL at oob.cpp:7, i = 5
    without:    prints total=32779, exits 0
-D_GLIBCXX_ASSERTIONS
    vector:     SIGABRT; std::__glibcxx_assert_fail on the stack,
                main at voob.cpp:6 below it
```

With `trap-on-error` the check compiles to a `ud2` instruction: no runtime
library, nothing preloaded, no change to the heap. Neither flag changes the
stop list of either fixture — both produce exactly the lines in their
`.trace.jsonl`.

### 1.17 gdb changes the program's environment

Under gdb the program sees `LINES=24` and `COLUMNS=80`, which a plain run does
not. The environment sits at the top of the stack, so every stack address moves:

```bash
plain run, ASLR off:              &local = 0x7fffffffded4
under gdb:                        &local = 0x7fffffffdeb4
under gdb, LINES/COLUMNS unset:   &local = 0x7fffffffded4
```

Unsetting the two variables makes gdb's stack addresses equal a plain run's.

### 1.18 On a pseudo-terminal, a line reaches the reader as soon as it is printed

With the program's stdout on a PTY (`set inferior-tty`, raw mode so there is
no `\r\n` translation), `printf("partial\nnoline")` delivered `partial\n` on
the step after the `printf`. `noline` — no newline — was still in glibc's buffer
when the program faulted and was never delivered. That is what a terminal shows
too: glibc line-buffers a terminal.

### 1.19 How much input has been consumed can be read from outside

`/proc/PID/fdinfo/0` gives fd 0's file offset; subtracting the bytes still
unread in stdin's `FILE` buffer (`_IO_read_end − _IO_read_ptr`) gives what the
program has actually consumed. For input `42\n17\n`:

```bash
after cin >> n        consumed 2   eof no
after cin >> m        consumed 5   eof no
after a third cin >>  consumed 6   eof yes   (the _IO_EOF_SEEN bit of _flags)
```

Those are fields of glibc's public `struct _IO_FILE`, whose layout is part of
glibc's ABI. With `std::ios::sync_with_stdio(false)`, `cin` stops using
stdin's `FILE` and reads fd 0 through its own buffer, so this measures the
buffer, not the program.

### 1.20 Bare declarations have no line-table entry, and globals can be listed

`symtab.linetable().has_line(n)` is `False` for the line of `int bare;` and
`True` for `int set = 3;` — the same fact as §1.3, now checkable from the
tracer. A local declared on a line with no entry was not initialised there.

A frame's `block().static_block` and `global_block` list the file-scope
variables of the compilation unit, file-scope `static`s included. Filtering by
`symtab.filename` drops header-defined ones like `std::__ioinit`.

### 1.21 Allocator breakpoints can watch the heap without disturbing stepping

A `gdb.Breakpoint` on `_Znwm` (`operator new`) whose `stop()` returns `False`,
plus a `gdb.FinishBreakpoint` reading `$rax` on the way out, recorded
`new int(9)` → `0x4182c0`, 4 bytes, in the middle of an ordinary `step`, with
the step landing where it would have anyway.

One `delete h;` hit three breakpoints: sized `operator delete(void*, unsigned
long)`, which calls `operator delete(void*)`, which calls `free`. Only the
first was called from user code. Counting only allocator calls whose caller is
in the user's file records it once — and also keeps the vector's own storage
allocations out of the heap view.

The breakpoints must be set after `run` reaches `main`: before that, libc and
libstdc++ are not loaded and the symbols do not resolve.

### 1.22 What writing `gdb_trace.py` taught

- **A `FinishBreakpoint` does not fire when its address is reached by
  single-stepping.** `step` runs a function's epilogue one instruction at a
  time, so a finish breakpoint set to catch the return never triggers. Returns
  are found instead from the machine code: at `-O0` every `return` jumps to one
  epilogue, so the stop on the line holding the `ret` instruction is the
  `return` step. From there the tracer runs `finish`, which puts the returned
  value in gdb's value history.
- **Stop messages escape `gdb.execute(..., to_string=True)`.** "Breakpoint 1,
  ...", "Value returned is ..." and source lines are printed outside it. Writing
  a trace to stdout therefore means pointing gdb's own file descriptor 1 at
  `/dev/null` and writing through a duplicate of the original.
- **`finish` from `main` needs `set backtrace past-main on`.** Otherwise gdb
  treats `main` as the outermost frame and refuses.
- **`step` enters `printf`.** This libc has line information, so `step` goes
  into `__printf` (`stdio-common/printf.c`). `skip -rfu ^std::` does not cover
  C functions; the tracer gets back out with `finish`.
- **A declaration spread over two lines is visible before it runs.**
  `std::vector<std::string> words = {` on line 13 with its elements on line 14:
  gdb stops on 14, `13 < 14`, and the vector is shown while still unconstructed.
  Its printer then reports a garbage length. Such a value is drawn as `?`
  (§3.12).
- **gdb finds a `gdb.Frame` by walking the stack.** Touching every frame on
  every step made a 1,000-deep recursion cost depth squared: over ten minutes
  for `13_deep_recursion` before the fix, 58 seconds after. A frame suspended
  in a call cannot change line, so its line is read once.
- **`13_deep_recursion` ends on `seconds`, not `steps`,** with the default
  limits: 5,000 steps at that depth take about a minute. Either way it is a
  limit, not a crash (§3.3).
- **Traces are reproducible.** Two runs of `15_testcases` with its input give
  byte-identical traces apart from the header, so output reaching the pseudo-
  terminal is attributed to the same step every time.

---

## 2. Decisions taken

### 2.1 A loop header gets a step on every iteration

**Decided: yes.** Each iteration re-executes the increment and the condition,
`i` changes, and the user wants to see that. The whole loop is *not* one step;
every pass over the header is its own step.

### 2.2 Library code is skipped, and user functions get breakpoints anyway

**Decided:** suppress everything in the standard library, *and* set a
breakpoint on every user-defined function.

Suppression alone was the obvious answer — "for anything in `<cstdio>` or
`bits/stdc++.h`, skip the step and go straight to the output." That instinct is
right for the common case: user calls library, library does its job, library
returns, nothing of the user's is inside. `printf` is exactly that.

It breaks on **callbacks** (§1.7). `std::sort` with a comparator, `std::map`
with a custom `operator<`, `for_each` with a lambda — the library calls back
into user code, and because skipping is a subtree operation, that user code
disappears along with the library frames.

Breakpoints are the complement: skip removes the noise, breakpoints catch
anything of the user's that is called from inside the noise. When execution is
inside skipped code, resume with `continue` (which honours breakpoints) rather
than `finish` (which runs to the end of the frame).

**Deferrable.** If v1 only skips and does not set the breakpoints, a custom
comparator is simply invisible — nothing breaks, the trace is just incomplete.
Worth doing eventually, because `sort` with a comparator is very common in
competitive C++.

### 2.3 User-defined constructors are stepped into; `std::` ones are not

**Decided:** step into constructors the user wrote (`struct Node`,
`class Matrix`). Suppress constructors inside `std::`.

This follows directly from §2.2, and §1.4 shows the wanted half is free. The
distinction matters: a user constructor is three lines the user wants to watch;
`std::vector`'s is twenty steps of allocator internals (§1.8).

The frontend shows the file and line of the frame it is displaying, so stepping
into another file is not confusing. **This needs no format change** — `fn`
records already carry `file`, and `frm` records already carry `line`.

### 2.4 Containers render one level deep, with click-to-expand

**Decided:** render the outer container; show its elements as collapsed boxes;
clicking a box expands it one more level.

For `vector<vector<int>> best(3, vector<int>(5, 0))` that is three collapsed
row boxes, each expandable to five cells.

### 2.5 "Show only up to the last filled element" — rejected, replaced

The idea was to render only the part of a container that has been filled in so
far, so a DP table appears to grow.

**This cannot be implemented, because "filled" does not exist in memory.**
`std::vector<std::vector<int>> best(rows, std::vector<int>(cols, 0))` —
`samples/09_grid_dp.cpp:19` — sets *every* cell to 0 in the constructor. A
vector of size 100 always has 100 real elements. `best[2][4] == 0` before the
algorithm runs and may still be 0 after, and 0 may be the genuine answer. The
difference between "not computed yet" and "computed, came out 0" is about the
programmer's intent, and nothing in the process records intent.

**What replaces it:** changed-value highlighting, which the trace format
already supports. Because values are interned, the reader compares value ids
between step *i* and step *i−1*; anything whose id differs changed on this
step and is highlighted. Watching a DP table fill in *is* that highlighting —
each cell lights up on the step that computes it. Same visual effect, no
impossible question asked of the debugger.

### 2.6 Steps are defined by gdb's stops; the source is never parsed

**Decided:** whatever gdb stops on is a step. CP Iterator does not parse C++ to
decide where steps are, and does not rewrite the user's source.

Two alternatives were considered and rejected:

**Splitting statements by semicolon.** Rejected. Writing a C++ statement
splitter means handling `for (i = 0; i < n; i++)`, string literals containing
semicolons, macros, templates with `>>`, and lambdas. It is a parser, and a
parser that is wrong produces steps that point at the wrong place — worse than
no splitting at all.

**Reformatting the source before compiling**, so that each statement gets its
own line and steps map one-to-one onto lines. Rejected, for four reasons:

1. *§1.5 removes the motivation.* We thought gdb stopped twice on a line with
   two statements, making the display ambiguous. It stops once. There is no
   ambiguity to fix — just a compound step.
2. *No off-the-shelf tool does it.* `clang-format` re-indents and re-wraps; it
   does not split `a = 1; b = 2;` into two statements. There is no option for
   it. And `clang-format` is not even installed in this environment. Doing it
   ourselves means writing the C++ parser we just rejected.
3. *The user would be shown code they did not write.* Line numbers in the trace
   refer to whatever was compiled. Reformat, and the editor must display the
   reformatted file — so its own compiler errors, its line numbers, and the
   file the user has open all disagree with the visualizer. Every bug report
   becomes "which version of my code is this?"
4. *It adds a failure mode in front of everything else.* A reformatter that
   mis-parses one program breaks tracing for that program entirely, and the
   error has nothing to do with the bug the user was chasing.

**And the cheap fallback is unavailable.** The obvious middle road — keep the
original source, and highlight a column range when two steps share a line — is
closed off: gdb's Python API has no column field and `g++ -g` emits no column
data (§1.6).

So: gdb's stops define steps. Two statements on one line are one step. This is
not ideal; it is correct, cheap, and honest about what the toolchain gives us.

### 2.7 Bare declarations — the decision is moot

The question was whether to step a line like `int x;` or skip it. The answer
chosen was "step it, do not skip."

**There is nothing to step** (§1.3). `int x;` generates no instructions at
`-O0`, has no entry in the line table, and gdb never stops there. The line is
skipped by the toolchain, not by us.

Declarations that *do* run code — `Thing t;`, `int x = f();`, `vector<int> v;` —
do get a step, and that is the behaviour wanted.

### 2.8 Heap objects are counted as allocations, not as bytes

`new int[10]` is **one** object, drawn as one rectangle (with ten cells inside
it). Not ten objects. The `heapObjects` soft limit of 200 therefore counts
allocations.

### 2.9 Linked structures are drawn as a tree

**Decided:** tree layout, root at the top.

A singly-linked list degenerates to a vertical line under this layout, which is
fine and reads well. See §2.10 for what happens when the structure is not
actually a tree.

### 2.10 Cyclic data is handled with a visited set and back-edges

*What cyclic data is:* the heap renderer works by following pointers — draw the
root object, follow each of its pointers, draw those objects, repeat. If object
A points to B and B points back to A, that walk never terminates. The renderer
hangs or blows its own stack.

This is not an exotic case. A **doubly-linked list** does it immediately: every
node has `next` and `prev`, so A→B and B→A. So does a circular buffer, a graph
with a cycle, and a tree with parent pointers.

**Decided:** keep a set of addresses already drawn. Before following a pointer,
check whether its target is in the set; if it is, draw an arrow back to the box
that already exists instead of recursing. This is required even though none of
the 15 samples contains a cycle, because real submissions will.

**Layout consequence:** once there is a back-edge the structure is not a tree,
so the tree layout of §2.9 cannot place it. When the visited set detects a
back-edge, draw it as a curved arrow to the existing box rather than attempting
a re-layout.

### 2.11 Collapsed values expand on click, not on hover

**Decided:** click. Hover-to-expand fires accidentally while the mouse crosses
the panel, and makes the layout jump under the cursor.

---

## 3. Decisions taken in the second round

These were the sixteen open questions. Where the choice was a matter of
judgement, the tie-breaker was what the tools CP Iterator is modelled on show
their users.

**CodeChef's C++ visualizer** documents a feature list, not behaviour: stack
and heap tracking, every variable's value at every step, vectors resizing and
maps storing their elements, and a "Segmentation Fault Detective" that shows the
full variable state at the line that crashed.

**Python Tutor's C/C++ visualizer**, which CodeChef's closely resembles,
documents concrete behaviour. It:

- draws uninitialised values as `?`;
- has a globals area above the stack;
- marks string literals as read-only;
- shows input with the consumed part crossed out;
- detects out-of-bounds accesses (it runs on Valgrind);
- hides addresses unless the user asks for them.

Each decision below says which of these it follows, and where it departs, why.
The facts it rests on are in §1.16–§1.21.

### 3.1 Output is captured through a pseudo-terminal

**Decided: (a).** The program's stdout and stderr are a PTY in raw mode; stdin
stays the input file. glibc line-buffers a terminal, so each complete line
reaches the trace the step it is printed — including the lines before a crash
(§1.18). `o` counts bytes that **reached the terminal**.

The rule this follows: the Output panel never shows less than running the
program in a terminal would. §1.14 is exactly the panel showing less. A crash
view that shows the full state at the crash ("Segmentation Fault Detective")
is only useful if the output leading up to it is there.

- **(b) rejected.** `std::ios::sync_with_stdio(false)` — near-universal in
  competitive C++ — gives `cout` its own buffer, which a `setvbuf` on stdout
  does not touch. The shim fails for exactly the programs CP Iterator is for.
- **(c) rejected for output.** It would show bytes a real run never prints.

What is still lost is lost on a terminal too: a partial line printed just before
a crash, and, with `sync_with_stdio(false)`, anything not yet flushed by
`endl` or exit. gdb does this with `set inferior-tty`; cvdb with
`posix_openpt` + `cfmakeraw` before `exec`.

### 3.2 Addresses are reproducible in both tracers, and normalised in tests

**Decided: both (a) and (b).**

- cvdb disables randomisation with `personality(ADDR_NO_RANDOMIZE)`, as gdb
  does, and `gdb_trace.py` unsets `LINES` and `COLUMNS` so its stack addresses
  equal a plain run's (§1.17). Traces are reproducible and fixtures readable.
- The golden comparison still rewrites every address to `#0`, `#1`, … in
  first-seen order before diffing.

Both, because stack addresses also depend on the program path and every other
environment variable — anything that differs between how the two tracers launch
the program moves them. Literal comparison would fail `03_pointers` for no
reason to do with correctness. In the panel, addresses are hidden by default and
shown on request, as in Python Tutor: arrows carry the meaning.

### 3.3 No stack-overflow verdict without a real overflow

**Decided: (b).** A run that is still recursing at the step limit ends
`ev:"limit"`, not `crash`. When the stack at the last step is more than 100
frames deep, the panel adds "the stack was still growing — likely unbounded
recursion" to the limit banner. That is a reader-side hint, not a claim in the
trace.

The format's central promise is that "the program crashed" and "the visualizer
gave up" are distinguishable. (a) would show a crash banner for programs that
finish on a judge — a correct DFS over 10^5 nodes is deep too. (c) multiplies
trace size for one sample.

`stack_overflow` stays a crash kind for a real `SIGSEGV` near the stack pointer
(§3.9), which a function with a large frame reaches within the limit.
`samples/13_deep_recursion.cpp` says it expects a stack-overflow banner; it
will get the limit banner plus the hint, and its comment should say so.

### 3.4 Out-of-bounds is caught by the compiler's own checks

**Decided:** the one compile command gains
`-fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS`
(§1.16).

- `-fsanitize=bounds` checks indexing into arrays whose size is in the type:
  locals, globals, struct members. With `trap-on-error` a violation is a
  `SIGILL` on the offending line, with no runtime library and no change to
  memory layout.
- `_GLIBCXX_ASSERTIONS` makes `vector::operator[]`, `front`, `back` and the
  rest check themselves and abort.

Python Tutor gets this from Valgrind, which a debugger cannot use;
watchpoints do not scale. The compiler already knows every array's bound.

**Not covered:** indexing through a raw pointer, as in
`int *p = new int[5]; p[5]` — the bound is not in the pointer's type. That still
shows as corruption or a later `SIGSEGV`. The second loop in
`12_out_of_bounds.cpp` is that case.

### 3.5 A heap block's type comes from the first typed pointer that reaches it

**Decided.** Allocation interception (§3.10) records an address and a size. The
block stays untyped until a step on which a visible pointer of type `T *` (`T`
not `void`) holds exactly its start address — in a local, a global, or a field
of an already-typed heap block. From then on the block is a `T`, or `T[n]` with
`n = size / sizeof(T)` when larger, until it is freed.

A block no typed pointer has ever reached is drawn as `opaque`, `"N bytes"` —
a leak, usually, which is worth seeing.

`new Node{...}` is almost always assigned to a `Node *` on the same line, so
in practice the type is known from the allocation step. Python Tutor in effect
does the same: heap memory is drawn by the pointers that lead to it. The rule
needs only pointer types from DWARF, so cvdb can implement it identically.

### 3.6 Nested containers: complete in the trace, summarised on screen

**Decided.** The tracer renders nested values to a depth of 6; deeper becomes
`opaque` `"…"`. The panel draws two levels as boxes (§2.4). From the third
level it shows a one-line text summary such as `[[1, 2], [3]]`, cut at 40
characters, and each click expands one more level. Depth is a drawing problem;
the trace is bounded by the element caps (§3.13).

### 3.7 Recording starts at `main` and stops when `main` returns

**Decided.** Step 0 is the first stop in `main`, as in both reference tools.
After `main`'s `return` step the tracer lets the process finish and records only
how it ended: the exit code, or — if a global destructor or `atexit` handler
faults — a `crash` step on `main`'s closing brace whose `msg` says it happened
after `main` returned. Global constructors are not traced.

Competitive programs do their work in `main`. Starting at the entry point
buries the first user line under libstdc++ start-up.

### 3.8 The input is in the trace, and its consumption is tracked

**Decided,** following Python Tutor's "input processed so far":

- A run with an input file carries it once, as an `inp` record right after
  `hdr`. A trace is then self-contained.
- Each step carries `ic`, the bytes of input consumed so far. The panel shows
  the input with that much crossed out.
- A step carries `eof: true` once a read has hit end of input. `cin >> n`
  failing at EOF — a classic cause of a wrong answer — becomes visible.

How is in §1.19. It reads fields of glibc's public `struct _IO_FILE`, which is
ABI. That is different from §3.1's option (c), which was rejected for
faithfulness, not for depending on glibc.

**Gap:** with `sync_with_stdio(false)`, `cin` bypasses stdin's `FILE`. `ic`
then moves in buffer-sized jumps and `eof` is not reported. The fix is the same
idea one layer up — read `cin`'s streambuf get area and its `eofbit` — and is
left for later.

### 3.9 Crash kinds come from fixed rules

**Decided.** Applied in this order, by both tracers:

| # | Condition | `kind` | `msg` |
| --- | --- | --- | --- |
| 1 | `SIGILL` in user code | `out_of_bounds` | `array index out of bounds` |
| 2 | `SIGABRT` with `std::__glibcxx_assert_fail` on the stack | `out_of_bounds` | `standard library bounds check failed` |
| 3 | `SIGFPE` with `si_code` `FPE_INTDIV` | `div_by_zero` | `integer division by zero` |
| 4 | `SIGSEGV`/`SIGBUS`, fault address < 65536 | `null_deref` | `memory access through a null pointer` |
| 5 | `SIGSEGV`, fault address within 64 KiB of the stack pointer | `stack_overflow` | `stack overflow` |
| 6 | anything else | `other` | the signal, and the fault address if any |

Rule 1 is safe because the bounds sanitizer is the only thing in the compile
command that emits traps (§3.4). The 65536 in rule 4 is Linux's
`vm.mmap_min_addr`: nothing can ever be mapped below it, and a member access
through a null `T *` faults at the member's offset, so every struct up to 64
KiB is covered.

The `crash` step is placed on the innermost frame that is user code. Library
frames above it — `abort`, `__glibcxx_assert_fail`, `operator[]` — are dropped
from `stk`. That is CodeChef's "pinpoint exactly where your code crashes":
the line to show is the user's line.

### 3.10 Both tracers watch the same allocator entry points, with breakpoints

**Decided: one mechanism.** Breakpoints on `operator new`, `operator new[]`,
`malloc`, `calloc`, `realloc`, and on sized and unsized `operator delete`,
`operator delete[]`, and `free`.

An event counts only if the allocator was called **directly from user code**,
meaning the calling frame is in the user's source file (§1.21). That rule:

- records one `delete` once, not three times;
- keeps a `std::vector`'s storage out of the heap view — it is part of the
  vector's value, drawn with the vector;
- keeps `operator new`'s internal `malloc` from being counted twice.

`realloc` is a free of the old block plus an allocation of the new one.

In `gdb_trace.py` these are breakpoints whose `stop()` returns `False`, so
stepping is undisturbed. cvdb sets `int3` breakpoints at the same symbols,
machinery it has anyway.

**The `LD_PRELOAD` shim (`shim/libcvheap.so`) is dropped.** It sees `malloc`
but not who called it, and `gdb_trace.py` could not use it, so the two tracers'
`hp` records would never agree. Agreeing is the point of the golden tests.

### 3.11 Globals are shown, in a frame of their own

**Decided: yes.** Variables defined at file scope in the user's source file —
globals and file-scope `static`s — appear in a pseudo-frame above `main`, like
Python Tutor's globals area. In the trace it is a `frm` with `fn: null` and
`line: null`, referenced from each step as `g`, and interned like any frame.

Competitive solutions put their big arrays at file scope (`int a[200005]`,
`vector<int> adj[N]`, `dp[N][N]`) precisely to keep them off the stack.
Leaving globals out would hide the data most programs are about.
Function-local `static`s appear in their function's frame, which is their
scope. Statics defined in headers, such as `std::__ioinit`, are excluded by
the source-file test (§1.20).

### 3.12 References, `char` arrays, `char *`, uninitialised locals

**Decided:**

- **References** are drawn as what they refer to, with a `&` badge: `k:"ref"`
  carrying `addr` (the referent's address) and `v` (the referent's value). A
  `vector<int> &a` parameter — common in competitive code — shows the vector,
  not a pointer. Drawing it as a second name on the referent's own box needs
  the locals' addresses in the trace; deferred.
- **`char` arrays** are strings: `k:"str"` with `r` (up to the first NUL),
  `len`, and `cap` (the array size). With no NUL anywhere, `r` is all `cap`
  bytes and the value carries `unterminated: true`. Python Tutor draws cells
  with a `'\0'`; CP Iterator departs from that because `char s[105];
  scanf("%s", s)` is idiomatic in competitive code and 105 cells help nobody.
  An unterminated buffer is a real bug and is flagged.
- **`char *`** stays a pointer (`k:"ptr"`), plus `s`, the string it points to
  (up to `arrayElems` characters), and `ro: true` when it points into the
  executable's read-only data — a string literal. That is Python Tutor's
  "read-only storage" label.
- **Uninitialised locals** follow Python Tutor's `?`. A local declared on a
  line with no line-table entry had no initialiser (§1.20). The `fn` record
  lists such locals in `bare`. The panel draws a bare local as `?`, with the
  raw bytes on hover, until its value id first changes. The trace stays
  factual — it carries the bytes; the `?` is the reader's inference, as with
  changed-value highlighting (§2.5). Known false case: assigning exactly the
  garbage value already there keeps the `?`.

### 3.13 `arrayElems` is per container; each step also has a budget

**Decided.** `arrayElems` caps each container: its first 100 elements are
rendered and it carries `trunc`. A new soft limit, `stepElems` = 10,000,
caps the elements rendered across one step. Once it is spent, further
containers render empty, with `trunc.shown` = 0. Both appear in `hdr.limits`.

Per container is what the panel needs: every row of a grid, up to 100. Interning
makes trace size proportional to what changes, not what exists — an unchanged
100×100 grid costs nothing on the next step — so the remaining cost is reading
memory, which `stepElems` bounds.

### 3.14 Limits have a fixed precedence; golden tests turn off the clock

**Decided.** After every step the hard limits are checked in this order:
`outputBytes`, `steps`, `seconds`. The first exceeded is the one reported.
Golden tests run with `seconds` off, because it alone depends on machine
speed. A trace then depends only on the program and its input.

`outputBytes` goes first because a printing loop is better described by its
printing than by its length.

### 3.15 The complexity analyser runs on gcov, not on the tracer

**Decided.** A separate mode that produces no trace: compile with `--coverage`
added to the usual flags, run natively on each generated input, read per-line
counts with `gcov`, and fit. It lives in the extension
(`extension/src/complexity.ts`), not in cvdb. `.gitignore` already expects the
`*.gcno`, `*.gcda`, `*.gcov` files this produces.

It needs native speed at n = 200,000, which single-stepping cannot give. This
matches CodeChef, where the Time Complexity Analyzer is a separate feature from
the visualizer.

### 3.16 Two limits are settings, four are fixed

**Decided.** `cpiterator.maxSteps` (`steps`) and `cpiterator.maxSeconds`
(`seconds`) are settings. `outputBytes`, `heapObjects`, `arrayElems` and
`stepElems` are fixed. The README lists both settings and says the rest are
fixed.

Steps and seconds bound how long the user is willing to wait, which is
personal. The others stop the panel from drawing something unreadable, which
is not.

## 3b. Open questions found while writing the tracer

### 3.17 Pointers that are not to heap blocks are drawn as dangling

The reader rule in `docs/trace-format.md` — a non-null `addr` absent from the
heap map is dangling, drawn red — is wrong for three common cases:

- a pointer to a local, such as `int *pa = &a` in `03_pointers.cpp` or the
  `x` and `y` parameters of `swap_ints`;
- a pointer into the middle of a heap array, as when walking it with `p++`;
- memory the tracer does not track: `std::make_unique` allocates from inside
  the standard library, so by §3.10 it is not a heap object.

The trace has what is needed to tell these apart only for the heap. Either
`ptr` values carry what they point into (`to: "heap" | "stack" | "global" |
"rodata" | "freed"`, with an offset), or frames carry their locals'
addresses so the reader can resolve stack pointers itself. The second also
unblocks drawing references as aliases (§3.12). Must be decided before the
panel draws arrows.

**Decided: frames carry their locals' addresses.** Every `frm` record has
`at`, parallel to `loc`: each local's own address and size in bytes, or
`null` for a reference (its referent is already in the `ref` value). Both
tracers write it; it is additive, and the golden comparison ignores it, so
the fixtures stand. The panel resolves a non-null pointer in this order:

1. the start of a heap block: an arrow to the object;
2. inside a local or global of the current step (`at` range): an arrow to
   that variable, or to the array cell it points at (index = offset ÷
   (size ÷ element count));
3. inside a heap array whose element type has a known size: an arrow to the
   cell;
4. an address that was a heap block earlier in the run and is not now:
   **dangling**, drawn as a red ✖;
5. anything else (library-owned memory such as `make_unique`'s, or a frame
   that is not drawn): a hollow dot, with the address on hover. Not red: it
   is not known to be wrong.

A `ref` whose referent is a drawn variable is labelled with that variable's
name, which is the alias drawing §3.12 deferred.

### 3.18 A deep stack makes every step's `stk` record large

`stk` lists every frame id, and a deep recursion changes the innermost frame
every step, so nothing is shared. `13_deep_recursion` at 1,000 frames writes a
13.7 MB trace, almost all of it `stk` records. A delta encoding like `hp`'s
(`base` plus the frames that changed at the top) would make it proportional to
what changed. Not urgent: only runaway recursion reaches this.

The panel copes with it: a stack deeper than 40 frames shows the outer 8 and
the inner 16 with a "⋮ N more frames" row between them that expands on click.
A 5,000-step, 1,000-frame trace (14 MB) loads and steps in about 0.1 s a step.

### 3.19 Where cvdb and `gdb_trace.py` step differently

`tools/compare_tracers.sh` runs both tracers on every sample. They agree on 8
of 15. The other 7 differ for three reasons, each understood and left as is:

- **Lines that start with inlined library code.** GCC inlines
  `always_inline` helpers such as `std::allocator`'s constructor even at
  `-O0`, so `std::string s = "visual";` begins with rows that belong to
  `allocator.h`. gdb treats them as an inline frame to skip and only stops
  again on the *next* line; cvdb stops on the declaration line itself. cvdb's
  is the better behaviour for the user, so `gdb_trace.py` was not changed
  (`08_map`, `09_grid_dp`, `10_strings`, `15_testcases`).
- **A stop after a return that lands on a row start.** `gdb_trace.py` leaves
  a call with `finish` and then stops if the return address happens to start
  a line-table row, which shows the caller's line a second time. cvdb follows
  gdb's own `step` rule (§1.5): same line, no stop (`06_bst`).
- **Uninitialised values.** The two tracers start the program with different
  environments, so stack garbage differs (`01_arrays`, `13_deep_recursion`).
  The panel draws those values as `?` anyway (§3.12).

Every state `gdb_trace.py` shows also appears in cvdb's trace; cvdb has a few
extra stops.

### 3.20 How cvdb works, and what it decided on the way

- **Stepping.** cvdb single-steps instructions while the program is in a
  function whose code is in the user's file, and stops at the start of a
  line-table row of the user's file whose line differs from the current one
  (§1.5). Entering a user function stops at its post-prologue address, found
  the way gdb finds it for GCC code (`endbr64; push %rbp; mov %rsp,%rbp`,
  then the next row). A call that leaves user code (a PLT stub, or a template
  instantiated from a header) is run at full speed to a breakpoint on its
  return address, with breakpoints on every user function's entry so
  callbacks such as `sort` comparators are caught (§2.2).
- **The call stack** is kept by cvdb itself (push on entry, pop on `ret`,
  pruned by the stack pointer), so frames above library code need no
  unwinding through code built without frame pointers.
- **Heap events** (§3.10) are seen at the PLT: a step from user code into
  the stub for `malloc`, `operator new`, `free` or `operator delete` *is* a
  call made directly from user code. No breakpoints in libc are needed.
- **`std::__glibcxx_assert_fail`** gets a breakpoint on its PLT stub; a later
  `SIGABRT` with it seen is rule 2 of §3.9.
- **Return values** are read right after the `ret` executes, by the System V
  rules: `rax`/`rdx`, `xmm0`/`xmm1`, `st0`, or memory at `rax` for types
  passed by reference or larger than 16 bytes.
- **Output and time limits are also checked inside a step**, every 1,024
  instructions, so a one-line infinite loop or a printing loop on one line
  still ends with a `limit` step rather than hanging.
- **The program's environment** loses `LINES`, `COLUMNS` (§1.17) and any
  `CPI_*` variable.
- **Display decisions shared by both tracers:** compiler-generated locals
  (`__for_range` and friends), empty base classes (such as `std::pair`'s
  `__pair_base`) and vtable pointers are not shown; `std::array` is a `seq`.
- **cvdb only:** standard-library types it has no decoder for are `opaque`
  `"{…}"` rather than their internals; iterators are `opaque` with the element
  they point at as text (`end()` for a map's end); `std::bitset` is a `str` of
  bits.

---

## 4. Claims corrected along the way

Recorded so they are not re-introduced:

| Earlier claim | Reality |
| --- | --- |
| gdb stops twice when a line has two statements | It stops once (§1.5) |
| Scope test is `sym.line > current_line` | Must be `<`, strictly (§1.13) |
| First stop in `main` is the first statement | It is the opening brace (§1.1) |
| The `return` step is on the `return` statement | It is on the closing brace (§1.2) |
| `skip -gfi /usr/include/c++/*` filters the STL | Matches nothing; use `skip -rfu ^std::` (§1.13) |
| A bare `int x;` can be stepped | No instructions, no stop, ever (§1.3) |
| `12_out_of_bounds.cpp` faults on its off-by-one | It does not; a later larger overrun faults (§1.12). With §3.4's flags it now stops on the off-by-one |
| A `FinishBreakpoint` catches every return | Not one reached by single-stepping (§1.22) |
| `to_string=True` captures everything gdb prints | Stop messages escape it (§1.22) |
| A trace's crash message can name the pointer's type | Neither tracer can know read from write or the type; messages are fixed (§3.9) |

---

## 5. Next step

Both tracers and the extension are written. What is known to be missing:

- **Position-independent executables.** cvdb relies on `-no-pie` (DWARF
  addresses equal run-time addresses); supporting PIE means adding the load
  base from `/proc/PID/maps`.
- **Input tracking with `sync_with_stdio(false)`** (§3.8): read `cin`'s own
  streambuf instead of stdin's `FILE`.
- **Exceptions and `longjmp`** unwind without a `ret`; cvdb prunes dead frames
  by the stack pointer, but a throw out of a library call is not caught as a
  return, so the recording continues to the end of the program without stops.
- **§3.18**, a delta encoding for `stk`, if deep traces become a problem.
