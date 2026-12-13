# CP Iterator trace format

The trace is the contract between **cvdb** (which writes it) and the **CP Iterator
extension** (which reads it). `tools/gdb_trace.py` emits the same format so the
two tracers can be diffed in the golden tests.

## Physical layout

One JSON value per line, UTF-8, `\n`-terminated. No enclosing array, no commas
between records. A record never contains a raw newline. A writer never emits
blank lines; a reader skips any line that is empty, so a trailing newline or a
hand-edited fixture does not break it.

```bash
{"t":"hdr","v":1,...}
{"t":"fn","id":0,...}
{"t":"step","i":0,...}
...
{"t":"end",...}
```

This is parseable incrementally: the panel can show step 0 while cvdb is still
recording step 4000, and a trace cut short (process killed, disk full) still
yields every complete line before the cut.

Every record has a `t` (type) field: `hdr`, `inp`, `fn`, `val`, `frm`, `stk`,
`hp`, `out`, `step`, `end`.

**Definition before use.** A record that is referenced by id is always emitted
on an earlier line than the first record referencing it. A reader may therefore
process the file in a single forward pass with no look-ahead and no second
parse.

**Ids** are integers assigned per table in emission order, starting at 0. They
are unique within a table, not across tables.

## hdr — first line of the file

```json
{"t":"hdr","v":1,"tool":"cvdb 0.1.0","source":"/home/u/main.cpp",
 "sha256":"9f2c…","compile":"g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie main.cpp -o main",
 "limits":{"steps":5000,"seconds":10,"heapObjects":200,"arrayElems":100,"stepElems":10000,"outputBytes":65536}}
```

| Field | Meaning |
| --- | --- |
| `v` | format version, see [Versioning](#versioning) |
| `tool` | what produced the trace, for bug reports |
| `source` | absolute path of the `.cpp` file |
| `sha256` | hash of the source bytes as compiled |
| `compile` | the exact compile command |
| `limits` | the caps in force for this run, see [Limits](#limits) |

`sha256` is what lets the extension notice the user edited the file since the
trace was recorded — line 42 in the trace is then no longer line 42 in the
editor, and the right move is to re-run rather than highlight the wrong line.

## fn — static function information

Emitted once per function, the first time a frame for it appears.

```json
{"t":"fn","id":1,"name":"push_front","file":"main.cpp","params":["head","value"]}
{"t":"fn","id":2,"name":"solve","file":"main.cpp","params":["n"],"bare":["best","k"]}
```

`bare`, present only when non-empty, lists the function's locals that are
declared without an initialiser — `int k;` — so the panel can draw them as `?`
until their value first changes. See `docs/decisions.md` §3.12.

## val — a rendered value

Values are interned: equal values share one record. `k` is the kind, and the
remaining fields depend on it.

```json
{"t":"val","id":12,"k":"int","ty":"int","r":"3"}
{"t":"val","id":20,"k":"ptr","ty":"Node *","addr":"0x4f12c0"}
{"t":"val","id":21,"k":"ptr","ty":"Node *","addr":"0x0"}
{"t":"val","id":30,"k":"struct","ty":"Node","f":[["value",12],["next",21]]}
{"t":"val","id":40,"k":"arr","ty":"int [5]","e":[12,13,14,15,16]}
{"t":"val","id":50,"k":"vector","ty":"std::vector<int>","e":[12,13],"cap":4}
{"t":"val","id":60,"k":"map","ty":"std::map<int, int>","kv":[[12,13],[14,15]]}
{"t":"val","id":70,"k":"str","ty":"std::string","r":"abc","len":3}
{"t":"val","id":80,"k":"opaque","ty":"std::mt19937","r":"<not shown>"}
```

Further kinds:

```json
{"t":"val","id":13,"k":"float","ty":"double","r":"0.10000000000000001"}
{"t":"val","id":14,"k":"bool","ty":"bool","r":"true"}
{"t":"val","id":15,"k":"char","ty":"char","r":"'a'"}
{"t":"val","id":16,"k":"enum","ty":"Color","r":"RED"}
{"t":"val","id":22,"k":"ptr","ty":"const char *","addr":"0x402004","s":"hi","ro":true}
{"t":"val","id":23,"k":"ref","ty":"std::vector<int> &","addr":"0x7fffffffde90","v":50}
{"t":"val","id":71,"k":"str","ty":"char [8]","r":"ab","len":2,"cap":8}
{"t":"val","id":72,"k":"str","ty":"char [3]","r":"abc","len":3,"cap":3,"unterminated":true}
{"t":"val","id":61,"k":"set","ty":"std::set<int>","e":[12,13]}
{"t":"val","id":62,"k":"seq","ty":"std::deque<int>","e":[12,13]}
{"t":"val","id":81,"k":"opaque","ty":"","r":"24 bytes"}
```

- `float`, `bool`, `char`, `enum` are scalars like `int`: the panel prints `r`.
- A `char *` pointer also carries `s`, the string it points at (capped like a
  container), and `ro: true` when that string is in the program's read-only
  data — a string literal.
- `ref` is a reference: `addr` is the referent's address, `v` its value. The
  panel draws the referent's value with a `&` badge.
- `char` arrays are `str`, not `arr`. `cap` is the array size; an array with no
  NUL in it carries `unterminated: true`.
- `set` is any set-like container, `seq` any other sequence (`deque`, `list`,
  `stack`, `queue`, `priority_queue`, `std::array`); `ty` says which. A
  `std::pair` is a `struct`. `map` covers `unordered_map` too.
- A heap block that no typed pointer has reached yet is `opaque` with an empty
  `ty` and its size as `r` (`docs/decisions.md` §3.5).

- `r` is the text the panel prints; `ty` is the declared type.
- `addr` is always a hex string, `"0x0"` for null — the panel draws ∅ for it.
  A non-null `addr` that was a heap block earlier in the run and is absent
  from the current heap map is a **dangling** pointer and is drawn red; other
  addresses are resolved through the frames' `at` (`docs/decisions.md` §3.17). Pointers are *not* resolved in the value record; the panel
  follows them through the heap map, which is what lets it draw arrows.
- `k:"opaque"` is the escape hatch for a type cvdb cannot decode. It is not an
  error; the panel shows `r` verbatim.
- A value cut short by the `arrayElems` cap carries `trunc`, giving how many
  elements were rendered and how many exist:

  ```json
  {"t":"val","id":51,"k":"vector","ty":"std::vector<int>","e":[12,13,"…"],"cap":262144,
   "trunc":{"shown":100,"total":200000}}
  ```

  The panel must show the shortfall (`… 199,900 more`). A truncated value with
  no `trunc` field would be the renderer quietly lying about the program.

Interning requires a canonical encoding: fields in declaration order, no
insignificant whitespace, integers in decimal, floats via `%.17g`, so that two
equal values hash equal. If this slips, dedup silently stops working and the
trace gets many times larger.

## frm — one stack frame

A frame's identity includes its locals: `main` with `i = 3` and `main` with
`i = 4` are different frames. Interned.

```json
{"t":"frm","id":7,"fn":1,"line":13,"loc":[["head",21],["value",12],["fresh",20]],
 "at":[["0x7fffffffde68",8],["0x7fffffffde64",4],["0x7fffffffde78",8]]}
```

`loc` is in declaration order. A local not yet in scope is omitted rather than
given a junk value.

`at` runs parallel to `loc`: each local's own address (hex) and size in bytes,
or `null` for a reference, whose referent is already in its `ref` value. It
is what lets the panel draw a pointer to a local, or to a cell of a local
array, as an arrow (`docs/decisions.md` §3.17). It is part of the interned
record. Older traces have no `at`; a reader treats that as "no addresses
known" and draws such pointers without arrows.

The program's **globals** — variables defined at file scope in the user's
source, `static` ones included — are a frame with no function and no line:

```json
{"t":"frm","id":3,"fn":null,"line":null,"loc":[["n",12],["grid",40]],
 "at":[["0x4c6150",4],["0x4c6160",400]]}
```

A step names it in `g`. It is never part of a `stk`.

## stk — a whole call stack

```json
{"t":"stk","id":5,"f":[2,7]}
```

`f` lists frame ids outermost first, so the innermost (current) frame is last.
Interned: a loop body that calls nothing reuses one `stk` id for every
iteration in which no local changes.

## hp — heap state

The heap is a map from address to value id. Because a full map per step would
dominate the file, a heap state may be expressed as a delta from an earlier
one.

```json
{"t":"hp","id":0,"base":null,"add":[]}
{"t":"hp","id":9,"base":8,"add":[["0x4f12c0",30]],"del":[]}
{"t":"hp","id":31,"base":30,"add":[],"del":["0x4f12c0"]}
```

- `base: null` is a full snapshot; otherwise `base` is the heap id this one
  builds on. `add` sets entries, `del` removes them.
- The writer emits a full snapshot at least every 256 heap states, so
  materializing any state costs a bounded chain walk.
- `del` is what a `delete`/`free` produces. The freed address stays in whatever
  pointers still hold it, which is exactly how the dangling-pointer case in
  `samples/05_linked_list.cpp` is rendered.

## out — program output

Output is emitted as appended chunks, never repeated.

```json
{"t":"out","s":"length=3 total=6\n"}
```

Each `step` carries `o`, the **cumulative byte length** of output produced up
to and including that step. The panel concatenates all `out` chunks seen so far
and shows `output.slice(0, o)`. This keeps "output so far" available at every
step without storing it per step.

Bytes that are not valid UTF-8 are escaped as `�`; `s` is always a valid
JSON string.

## inp — the program's input

Present only when the run was given an input file, and then once, right after
`hdr`:

```json
{"t":"inp","s":"3\n5\n4 1 9 2 7\n","sha256":"c1d4…"}
```

`s` is the whole input, escaped like `out`. Each step's `ic` says how many of
its bytes the program has consumed, which the panel shows by crossing them out.

## step — one recorded step

```json
{"t":"step","i":41,"line":14,"ev":"step","stk":5,"hp":9,"o":0}
```

| Field | Meaning |
| --- | --- |
| `i` | step number, 0-based, strictly increasing by 1 |
| `line` | 1-based line in `source` that is **about to run** |
| `ev` | `step`, `call`, `return`, `crash` or `limit` |
| `stk` | stack state id |
| `hp` | heap state id |
| `o` | cumulative output length |
| `g` | globals frame id; absent when the program has no globals |
| `ic` | bytes of input consumed so far; present only when there is an `inp` record |
| `eof` | `true` once a read has hit end of input; absent until then |

`ev` values:

- `step` — an ordinary line.
- `call` — a frame was just pushed; `stk` already includes it.
- `return` — the innermost frame is about to be popped; `stk` still includes it,
  and `ret` carries the returned value id when there is one.
- `crash` — the program faulted here. Carries `crash`:

  ```json
  {"t":"step","i":812,"line":43,"ev":"crash","stk":44,"hp":31,"o":0,
   "crash":{"kind":"null_deref","addr":"0x0","msg":"memory access through a null pointer"}}
  ```

  `kind` is one of `null_deref`, `out_of_bounds`, `stack_overflow`,
  `div_by_zero`, `other`, decided by the rules in `docs/decisions.md` §3.9,
  which also fix the `msg` texts. `addr` is the faulting data address and is
  present only for `SIGSEGV` and `SIGBUS`.
  The step is on the innermost frame of the user's own code; library frames
  above it are not in `stk`. This is the step the **Jump to crash** button
  targets.
- `limit` — a hard limit stopped the recording. Carries `limit`, naming which:

  ```json
  {"t":"step","i":4999,"line":21,"ev":"limit","stk":88,"hp":31,"o":512,
   "limit":{"which":"steps","value":5000}}
  ```

  `which` is `steps`, `seconds` or `outputBytes`. See [Limits](#limits).

A `crash` or `limit` step is always the last `step` record in the file.

Because frames and values are interned, the **Changes** highlighting is a
reader-side id comparison between step *i* and *i−1*: equal id means unchanged,
no deep compare.

## end — last line of the file

```json
{"t":"end","steps":813,"why":"crash"}
```

`why` is `exit`, `crash` or `limit`; when `exit`, `code` carries the exit
status, and when `limit`, `limit` repeats which one fired so a reader that only
looks at the tail does not have to scan back for the last step. A trace with no `end` record was truncated — the reader should use what
it has and tell the user the recording is incomplete.

## Limits

The traced program is whatever the user just wrote, so the recorder must assume
it may not terminate, may allocate without bound, and may print without bound.
Six caps are in force. Their values are not baked into the format — they are
reported in `hdr.limits`, so a reader always knows what was in effect.

| Limit | Default | Kind | Reported by |
| --- | --- | --- | --- |
| `steps` | 5000 | hard | `ev:"limit"`, `which:"steps"` |
| `seconds` | 10 | hard | `ev:"limit"`, `which:"seconds"` |
| `outputBytes` | 65536 | hard | `ev:"limit"`, `which:"outputBytes"` |
| `heapObjects` | 200 | soft | `hp.over` |
| `arrayElems` | 100 | soft | `val.trunc` |
| `stepElems` | 10000 | soft | `val.trunc` |

**Hard** limits end the run. The last `step` record has `ev:"limit"` and names
which one fired, and the `end` record repeats it. The three hard limits are the
ones that bound how long the user waits and how large the trace file gets:
`steps` catches a runaway loop, `seconds` catches a program that is slow or
blocked rather than merely long (single-stepping under `ptrace` costs a stop and
a full state read per line, so a few thousand steps over large containers can
take real time), and `outputBytes` catches a program printing in a loop.

**Soft** limits do not end the run. The program is still correct and the user
still wants the next step; only the drawing is reduced.

- Past `heapObjects`, no further allocations are tracked. Heap states from that
  point carry `"over":true` and `"omitted":<count>`:
  
  ```json
  {"t":"hp","id":77,"base":76,"add":[],"del":[],"over":true,"omitted":1843}
  ```

  The panel must say the heap view is incomplete. Objects already tracked keep
  being updated, so arrows between them stay correct.
- Past `arrayElems`, a container renders its first 100 elements and carries
  `trunc` (see [val](#val--a-rendered-value)). The cap is per container: each
  row of a grid gets its own 100.
- Past `stepElems` elements rendered in one step, across all values, further
  containers render no elements and carry `trunc` with `shown: 0`.

When more than one hard limit is exceeded after the same step, the one reported
is the first of `outputBytes`, `steps`, `seconds`, in that order, so a trace
depends only on the program and its input. Golden tests run with `seconds`
turned off, because it alone depends on how fast the machine is.

A reader must not infer a limit from the data — a trace that merely ends is a
truncated file, not a limit, and is reported differently (see [end](#end--last-line-of-the-file)).
The three outcomes a user cares about — the program finished, the program
crashed, the visualizer gave up — have to be distinguishable, or they will debug
code that was never broken.

## Reading a trace

Single forward pass: keep four tables (`fn`, `val`, `frm`, `stk`), a heap chain,
the concatenated output, and a vector of step records. Rendering step *i* is a
bounded pointer chase — step → `stk` → frame ids → value ids — plus a heap
materialization, with no search. Random access for the slider needs nothing
extra, since every step names a complete state.

The one place a traversal appears is *inside* rendering: following pointers
through the heap to lay out a linked list or tree. User data can be cyclic, so
that walk needs a visited set.

## Versioning

`v` is bumped when a change would make an older reader wrong: a field renamed
or removed, or its meaning changed. Purely additive fields do not bump it, and
readers must ignore unknown fields and unknown `t` values.
A reader seeing a `v` greater than it knows must refuse the trace and say the
extension is older than cvdb, rather than parse it partially.

## Worked example

`samples/05_linked_list.cpp`, abridged: entering `push_front(nullptr, 3)` at
line 12, allocating the first node, and returning it. The blank lines between
steps are only for reading here; a real trace has none.

```bash
{"t":"hdr","v":1,"tool":"cvdb 0.1.0","source":"/home/u/samples/05_linked_list.cpp","sha256":"9f2c…","compile":"g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie 05_linked_list.cpp -o 05_linked_list","limits":{"steps":5000,"seconds":10,"heapObjects":200,"arrayElems":100,"stepElems":10000,"outputBytes":65536}}
{"t":"fn","id":0,"name":"main","file":"05_linked_list.cpp","params":[]}
{"t":"val","id":0,"k":"ptr","ty":"Node *","addr":"0x0"}
{"t":"frm","id":0,"fn":0,"line":35,"loc":[["head",0]]}
{"t":"stk","id":0,"f":[0]}
{"t":"hp","id":0,"base":null,"add":[]}
{"t":"step","i":7,"line":35,"ev":"step","stk":0,"hp":0,"o":0}

{"t":"fn","id":1,"name":"push_front","file":"05_linked_list.cpp","params":["head","value"]}
{"t":"val","id":1,"k":"int","ty":"int","r":"3"}
{"t":"frm","id":1,"fn":1,"line":12,"loc":[["head",0],["value",1]]}
{"t":"stk","id":1,"f":[0,1]}
{"t":"step","i":8,"line":12,"ev":"call","stk":1,"hp":0,"o":0}

{"t":"val","id":2,"k":"ptr","ty":"Node *","addr":"0x4f12c0"}
{"t":"val","id":3,"k":"int","ty":"int","r":"0"}
{"t":"val","id":4,"k":"struct","ty":"Node","f":[["value",3],["next",0]]}
{"t":"hp","id":1,"base":0,"add":[["0x4f12c0",4]],"del":[]}
{"t":"frm","id":2,"fn":1,"line":13,"loc":[["head",0],["value",1],["fresh",2]]}
{"t":"stk","id":2,"f":[0,2]}
{"t":"step","i":9,"line":13,"ev":"step","stk":2,"hp":1,"o":0}

{"t":"val","id":5,"k":"struct","ty":"Node","f":[["value",1],["next",0]]}
{"t":"hp","id":2,"base":1,"add":[["0x4f12c0",5]],"del":[]}
{"t":"frm","id":3,"fn":1,"line":14,"loc":[["head",0],["value",1],["fresh",2]]}
{"t":"stk","id":3,"f":[0,3]}
{"t":"step","i":10,"line":14,"ev":"step","stk":3,"hp":2,"o":0}

{"t":"frm","id":4,"fn":1,"line":15,"loc":[["head",0],["value",1],["fresh",2]]}
{"t":"stk","id":4,"f":[0,4]}
{"t":"step","i":11,"line":15,"ev":"step","stk":4,"hp":2,"o":0}

{"t":"frm","id":5,"fn":1,"line":16,"loc":[["head",0],["value",1],["fresh",2]]}
{"t":"stk","id":5,"f":[0,5]}
{"t":"step","i":12,"line":16,"ev":"return","stk":5,"hp":2,"o":0,"ret":2}
```

Note what is reused: the null pointer `val 0` serves as `main`'s `head`, as
`push_front`'s parameter, and as the new node's `next`. Steps 10–12 share heap
state 2, because nothing on the heap changes after line 13 has run. `fn 1` is
emitted once for all three `push_front` calls in the program.
The `return` is on line 16, the closing brace, not on line 15's
`return fresh;`. The frame is only about to be popped once the return
statement has run, and line 16 is also where gdb stops.
