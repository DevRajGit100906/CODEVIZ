"""Reference tracer: runs a program under gdb and writes a CodeViz trace.

    gdb -batch -nx -x tools/gdb_trace.py --args ./prog

or, to compile and trace in one go, tools/gdb_trace.sh prog.cpp [input.txt].

The output is the format in docs/trace-format.md; every rule about what goes
into it is in docs/decisions.md, and the section numbers in the comments below
point there. This tracer exists so that the visualizer has real traces before
cvdb does, and so that cvdb has an answer key: the golden tests compare the
two (tools/validate_trace.py --against).

Settings come from the environment, because gdb -x passes no arguments:

    CODEVIZ_TRACE        file to write the trace to (default: stdout)
    CODEVIZ_INPUT        file to give the program as stdin (default: none)
    CODEVIZ_COMPILE      the compile command, recorded in the header
    CODEVIZ_MAX_STEPS    the steps limit (default 5000)
    CODEVIZ_MAX_SECONDS  the seconds limit (default 10; 0 turns it off)
"""

import codecs
import fcntl
import hashlib
import itertools
import json
import os
import re
import select
import shlex
import struct
import sys
import termios
import threading
import time
import traceback
import tty

import gdb

VERSION = "0.1"


def _seconds():
    value = float(os.environ.get("CODEVIZ_MAX_SECONDS", "10"))
    return int(value) if value == int(value) else value


# Key order matters: it is the order the header prints them in.
LIMITS = {
    "steps": int(os.environ.get("CODEVIZ_MAX_STEPS", "5000")),
    "seconds": _seconds(),
    "heapObjects": 200,
    "arrayElems": 100,
    "stepElems": 10000,
    "outputBytes": 65536,
}
MAX_DEPTH = 6            # nesting rendered in the trace (decisions 3.6)
NULL_PAGE = 65536        # vm.mmap_min_addr (decisions 3.9)
STACK_SLACK = 65536      # "near the stack pointer" (decisions 3.9)
CSTRING_SCAN = 65536     # how far a char array is searched for its NUL
ELLIPSIS = "…"

CRASH_SIGNALS = {"SIGSEGV", "SIGBUS", "SIGILL", "SIGFPE", "SIGABRT"}
ALLOCATORS = {"_Znwm": "new", "_Znam": "new", "malloc": "new",
              "calloc": "calloc", "realloc": "realloc"}
DEALLOCATORS = ("_ZdlPv", "_ZdlPvm", "_ZdaPv", "_ZdaPvm", "free")

C = gdb
SCALAR_CODES = (C.TYPE_CODE_INT, C.TYPE_CODE_CHAR, C.TYPE_CODE_BOOL,
                C.TYPE_CODE_FLT, C.TYPE_CODE_ENUM)
REF_CODES = (C.TYPE_CODE_REF, C.TYPE_CODE_RVALUE_REF)
CHAR_NAMES = ("char", "signed char", "unsigned char", "char8_t")
SET_NAMES = ("std::set", "std::multiset", "std::unordered_set",
             "std::unordered_multiset", "std::__debug::set")
SMART_PTRS = ("std::unique_ptr", "std::shared_ptr", "std::weak_ptr")


def run(cmd):
    return gdb.execute(cmd, to_string=True)


def hexaddr(a):
    return hex(a & 0xFFFFFFFFFFFFFFFF)


def reg(name):
    return int(gdb.parse_and_eval("$" + name)) & 0xFFFFFFFFFFFFFFFF


def is_charlike(t):
    t = t.strip_typedefs()
    if t.code == C.TYPE_CODE_CHAR:
        return True
    return t.code == C.TYPE_CODE_INT and t.sizeof == 1 and str(t) in CHAR_NAMES


def char_r(n):
    special = {0: "'\\0'", 9: "'\\t'", 10: "'\\n'", 13: "'\\r'",
               39: "'\\''", 92: "'\\\\'"}
    if n in special:
        return special[n]
    if 32 <= n < 127:
        return "'%s'" % chr(n)
    return str(n)


def float_r(x):
    if x != x:
        return "nan"
    if x in (float("inf"), float("-inf")):
        return "inf" if x > 0 else "-inf"
    return "%.17g" % x


def is_empty(t):
    t = t.strip_typedefs()
    if t.code not in (C.TYPE_CODE_STRUCT, C.TYPE_CODE_UNION):
        return False
    for f in t.fields():
        if not hasattr(f, "bitpos") or f.artificial:
            continue
        if not f.is_base_class or not is_empty(f.type):
            return False
    return True


def template_base(t):
    name = t.tag or t.name or str(t)
    return re.sub(r"<.*", "", name)


def text_of(x, limit):
    """Text of a printer's to_string() result, at most limit characters."""
    lazy = (not isinstance(x, (gdb.Value, str)) and hasattr(x, "address")
            and hasattr(x, "length") and hasattr(x, "value"))   # a gdb lazy string
    if lazy:
        length = x.length if x.length >= 0 else limit
        n = min(length, limit)
        if n <= 0 or int(x.address) == 0:
            return "", max(length, 0)
        raw = gdb.selected_inferior().read_memory(x.address, n).tobytes()
        return raw.decode("utf-8", "replace"), length
    if isinstance(x, gdb.Value):
        try:
            s = x.string()
        except gdb.error:
            s = str(x)
    else:
        s = str(x)
    return s[:limit], len(s)


# ---------------------------------------------------------------- writing

class Writer:
    """One JSON record per line. Records produced while capturing a step are
    held back until the previous step has been written, so a trace reads in
    the order things happened."""

    def __init__(self, f):
        self.f = f
        self.pending = None

    def w(self, rec):
        line = json.dumps(rec, separators=(",", ":"), ensure_ascii=False)
        if self.pending is not None:
            self.pending.append(line)
        else:
            self.f.write(line + "\n")

    def hold(self):
        self.pending = []

    def release(self):
        lines, self.pending = self.pending, None
        return lines

    def put(self, lines):
        for line in lines:
            self.f.write(line + "\n")


class Tables:
    """Interning: equal records share one id (trace-format.md, val/frm/stk)."""

    def __init__(self, writer):
        self.w = writer
        self.tables = {"val": {}, "frm": {}, "stk": {}}

    def intern(self, kind, rec):
        table = self.tables[kind]
        key = json.dumps(rec, separators=(",", ":"), ensure_ascii=False)
        i = table.get(key)
        if i is None:
            i = len(table)
            table[key] = i
            out = {"t": kind, "id": i}
            out.update(rec)
            self.w.w(out)
        return i


# ---------------------------------------------------------------- program I/O

class Terminal:
    """The program's stdout and stderr: a pseudo-terminal in raw mode, so
    glibc line-buffers and nothing is translated (decisions 3.1, 1.18)."""

    def __init__(self):
        self.master, self.slave = os.openpty()
        tty.setraw(self.slave)
        flags = fcntl.fcntl(self.master, fcntl.F_GETFL)
        fcntl.fcntl(self.master, fcntl.F_SETFL, flags | os.O_NONBLOCK)
        self.name = os.ttyname(self.slave)
        self.buf = bytearray()
        self.lock = threading.Lock()
        self.done = False
        # A reader thread keeps the pty from filling up and blocking the
        # program in the middle of a step.
        self.thread = threading.Thread(target=self._pump, daemon=True)
        self.thread.start()

    def _read_available(self):
        while True:
            try:
                chunk = os.read(self.master, 65536)
            except (BlockingIOError, InterruptedError):
                return
            except OSError:
                return
            if not chunk:
                return
            self.buf += chunk

    def _pump(self):
        while not self.done:
            try:
                ready, _, _ = select.select([self.master], [], [], 0.05)
            except (OSError, ValueError):
                return
            if ready:
                with self.lock:
                    self._read_available()

    def take(self):
        """Everything written so far. The program is stopped when this runs;
        tcdrain waits for bytes still on their way through the tty layer."""
        try:
            termios.tcdrain(self.slave)
        except termios.error:
            pass
        with self.lock:
            self._read_available()
            data, self.buf = bytes(self.buf), bytearray()
        return data

    def close(self):
        self.done = True


class StepMemory:
    """Reads of inferior memory for one step, a page at a time, so the many
    small reads of a deep stack become a few large ones."""

    PAGE = 4096

    def __init__(self):
        self.inf = gdb.selected_inferior()
        self.pages = {}

    def read(self, addr, n):
        if n <= 0:
            return b""
        first = addr // self.PAGE
        last = (addr + n - 1) // self.PAGE
        if last - first > 64:
            return self.inf.read_memory(addr, n).tobytes()
        parts = []
        for p in range(first, last + 1):
            page = self.pages.get(p)
            if page is None:
                try:
                    page = self.inf.read_memory(p * self.PAGE, self.PAGE).tobytes()
                except gdb.MemoryError:
                    return self.inf.read_memory(addr, n).tobytes()
                self.pages[p] = page
            parts.append(page)
        blob = b"".join(parts)
        start = addr - first * self.PAGE
        return blob[start:start + n]


# ---------------------------------------------------------------- the heap

class Block:
    __slots__ = ("size", "vtype")

    def __init__(self, size):
        self.size = size
        self.vtype = None


class Heap:
    """Allocations made directly from user code (decisions 3.10)."""

    def __init__(self, tracer):
        self.tracer = tracer
        self.blocks = {}          # address -> Block, in allocation order
        self.omitted = 0

    def alloc(self, addr, size):
        if addr == 0:
            return
        if addr not in self.blocks and len(self.blocks) >= LIMITS["heapObjects"]:
            self.omitted += 1
            return
        self.blocks[addr] = Block(size)

    def free(self, addr):
        self.blocks.pop(addr, None)


class AllocFinish(gdb.FinishBreakpoint):
    def __init__(self, heap, size):
        super().__init__(gdb.newest_frame(), internal=True)
        self.heap = heap
        self.size = size

    def stop(self):
        self.heap.alloc(reg("rax"), self.size)
        return False

    def out_of_scope(self):
        pass


class AllocBreakpoint(gdb.Breakpoint):
    def __init__(self, spec, kind, heap, tracer):
        super().__init__(spec, internal=True)
        self.kind = kind
        self.heap = heap
        self.tracer = tracer

    def stop(self):
        if not self.tracer.called_from_user():
            return False
        if self.kind == "calloc":
            size = reg("rdi") * reg("rsi")
        elif self.kind == "realloc":
            self.heap.free(reg("rdi"))
            size = reg("rsi")
        else:
            size = reg("rdi")
        AllocFinish(self.heap, size)
        return False


class FreeBreakpoint(gdb.Breakpoint):
    def __init__(self, spec, heap, tracer):
        super().__init__(spec, internal=True)
        self.heap = heap
        self.tracer = tracer

    def stop(self):
        if self.tracer.called_from_user():
            self.heap.free(reg("rdi"))
        return False


# ---------------------------------------------------------------- frames

class Var:
    __slots__ = ("name", "addr", "type", "ref_type", "sym")

    def __init__(self, name, addr, typ, ref_type=None, sym=None):
        self.name = name
        self.addr = addr          # where the value lives (the referent, for a reference)
        self.type = typ           # declared type
        self.ref_type = ref_type  # the referent's type, for a reference
        self.sym = sym            # only kept when there is no address


class UserFrame:
    def __init__(self, frame, key, fn):
        self.frame = frame
        self.key = key
        self.fn = fn
        self.line = None
        self.vars = []
        self.introduced = set()
        self.memo = None          # (line, lo, hi, bytes, frm id, elems used, starved, sightings)


# ---------------------------------------------------------------- rendering

class Renderer:
    """Renders values for one step, within that step's element budget."""

    def __init__(self, tracer):
        self.tr = tracer
        self.T = tracer.tables
        self.mem = StepMemory()
        self.budget = LIMITS["stepElems"]
        self.starved = 0          # containers cut short by the budget, not the cap
        self.sightings = []       # (address, pointed-to type): decisions 3.5

    # -- entry points

    def at(self, addr, typ):
        """The value of type typ stored at addr, memoised on its bytes."""
        tname = str(typ)
        if self.tr.is_pure(typ):
            ext = self.tr.extent(typ)
            try:
                raw = self.mem.read(addr, ext)
            except gdb.MemoryError:
                return self.opaque(tname, "<unreadable>")
            key = (addr, tname)
            m = self.tr.vmemo.get(key)
            if m is not None and m[0] == raw and self.budget >= m[2] and not m[3]:
                self.budget -= m[2]
                self.sightings.extend(m[4])
                return m[1]
            b0, s0, st0 = self.budget, len(self.sightings), self.starved
            vid = self.value(self.value_at(addr, typ))
            self.tr.vmemo[key] = (raw, vid, b0 - self.budget, self.starved != st0,
                                  self.sightings[s0:])
            return vid
        return self.value(self.value_at(addr, typ))

    def var(self, frame, v):
        try:
            if v.ref_type is not None:
                inner = self.at(v.addr, v.ref_type)
                return self.T.intern("val", {"k": "ref", "ty": str(v.type),
                                             "addr": hexaddr(v.addr), "v": inner})
            if v.addr is not None:
                return self.at(v.addr, v.type)
            return self.value(frame.read_var(v.sym))
        except gdb.MemoryError:
            return self.opaque(str(v.type), "<unreadable>")
        except gdb.error as e:
            return self.opaque(str(v.type), "<%s>" % e)
        except Exception as e:                 # a tracer bug: visible, not fatal
            print("gdb_trace.py: could not render %s: %r" % (v.name, e), file=sys.stderr)
            return self.opaque(str(v.type), "<tracer error: %s>" % type(e).__name__)

    @staticmethod
    def value_at(addr, typ):
        return gdb.Value(addr).cast(typ.pointer()).dereference()

    # -- kinds

    def opaque(self, ty, r):
        return self.T.intern("val", {"k": "opaque", "ty": ty, "r": r})

    def scalar(self, ty, t, v):
        code = t.code
        if code == C.TYPE_CODE_BOOL:
            return {"k": "bool", "ty": ty, "r": "true" if int(v) else "false"}
        if code == C.TYPE_CODE_FLT:
            return {"k": "float", "ty": ty, "r": float_r(float(v))}
        if code == C.TYPE_CODE_ENUM:
            return {"k": "enum", "ty": ty, "r": str(v)}
        if is_charlike(t):
            return {"k": "char", "ty": ty, "r": char_r(int(v))}
        return {"k": "int", "ty": ty, "r": str(int(v))}

    def value(self, v, depth=0):
        ty = str(v.type)
        try:
            t = v.type.strip_typedefs()
            code = t.code
            if code in REF_CODES:
                target = v.referenced_value()
                addr = int(target.address) if target.address is not None else 0
                return self.T.intern("val", {"k": "ref", "ty": ty, "addr": hexaddr(addr),
                                             "v": self.value(target, depth + 1)})
            if depth >= MAX_DEPTH:
                return self.opaque(ty, ELLIPSIS)
            if code in (C.TYPE_CODE_STRUCT, C.TYPE_CODE_UNION):
                if template_base(t) == "std::array":
                    return self.std_array(v, ty, depth)
                vis = gdb.default_visualizer(v)
                if vis is not None:
                    return self.pretty(v, vis, ty, t, depth)
                return self.struct(v, t, ty, depth)
            if code in SCALAR_CODES:
                return self.T.intern("val", self.scalar(ty, t, v))
            if code == C.TYPE_CODE_PTR:
                return self.pointer(v, t, ty)
            if code == C.TYPE_CODE_ARRAY:
                return self.array(v, t, ty, depth)
            return self.opaque(ty, str(v)[:LIMITS["arrayElems"]])
        except gdb.MemoryError:
            return self.opaque(ty, "<unreadable>")

    def pointer(self, v, t, ty):
        addr = int(v.cast(self.tr.ulong)) & 0xFFFFFFFFFFFFFFFF
        rec = {"k": "ptr", "ty": ty, "addr": hexaddr(addr)}
        target = t.target()
        st = target.strip_typedefs()
        if addr != 0:
            if is_charlike(st):
                s = self.tr.cstring(addr)
                if s is not None:
                    rec["s"] = s
                if self.tr.in_rodata(addr):
                    rec["ro"] = True
            elif st.code not in (C.TYPE_CODE_VOID, C.TYPE_CODE_FUNC):
                self.sightings.append((addr, target))
        return self.T.intern("val", rec)

    def take(self, n):
        """How many of n elements to render, given the cap and the budget."""
        shown = min(n, LIMITS["arrayElems"], self.budget)
        if shown < min(n, LIMITS["arrayElems"]):
            self.starved += 1
        self.budget -= shown
        return shown

    def array(self, v, t, ty, depth):
        lo, hi = t.range()
        n = hi - lo + 1
        et = t.target()
        if is_charlike(et):
            return self.char_array(v, t, ty, n)
        shown = self.take(max(n, 0))
        fast = self.tr.scalar_format(et)
        if fast is not None and v.address is not None and shown > 0:
            fmt, size = fast
            raw = self.mem.read(int(v.address), shown * size)
            ets = et.strip_typedefs()
            ety = str(et)
            e = [self.T.intern("val", self.scalar_from(ety, ets, x))
                 for (x,) in struct.iter_unpack(fmt, raw)]
        else:
            e = [self.value(v[lo + i], depth + 1) for i in range(shown)]
        rec = {"k": "arr", "ty": ty, "e": e}
        if shown < n:
            rec["e"] = e + [ELLIPSIS]
            rec["trunc"] = {"shown": shown, "total": n}
        return self.T.intern("val", rec)

    def scalar_from(self, ty, t, x):
        code = t.code
        if code == C.TYPE_CODE_BOOL:
            return {"k": "bool", "ty": ty, "r": "true" if x else "false"}
        if code == C.TYPE_CODE_FLT:
            return {"k": "float", "ty": ty, "r": float_r(x)}
        if is_charlike(t):
            return {"k": "char", "ty": ty, "r": char_r(x)}
        return {"k": "int", "ty": ty, "r": str(x)}

    def char_array(self, v, t, ty, n):
        if v.address is not None:
            scan = min(n, CSTRING_SCAN)
            raw = self.mem.read(int(v.address), scan)
        else:
            raw = bytes(int(v[i]) & 0xFF for i in range(min(n, CSTRING_SCAN)))
        nul = raw.find(b"\0")
        text = raw if nul < 0 else raw[:nul]
        cap = LIMITS["arrayElems"]
        rec = {"k": "str", "ty": ty, "r": text[:cap].decode("utf-8", "replace"),
               "len": len(text), "cap": n}
        if nul < 0:
            rec["unterminated"] = True
        if len(text) > cap:
            rec["trunc"] = {"shown": cap, "total": len(text)}
        return self.T.intern("val", rec)

    def std_array(self, v, ty, depth):
        elems = v["_M_elems"]
        et = elems.type.strip_typedefs()
        n = 0
        if et.code == C.TYPE_CODE_ARRAY:
            lo, hi = et.range()
            n = hi - lo + 1
        shown = self.take(max(n, 0))
        e = [self.value(elems[i], depth + 1) for i in range(shown)]
        rec = {"k": "seq", "ty": ty, "e": e}
        if shown < n:
            rec["e"] = e + [ELLIPSIS]
            rec["trunc"] = {"shown": shown, "total": n}
        return self.T.intern("val", rec)

    def struct(self, v, t, ty, depth):
        fields = []
        for f in t.fields():
            if not hasattr(f, "bitpos"):
                continue                      # a static member
            if f.artificial or (f.is_base_class and is_empty(f.type)):
                continue
            name = str(f.type) if f.is_base_class else (f.name or "<anon>")
            fields.append([name, self.value(v[f], depth + 1)])
        return self.T.intern("val", {"k": "struct", "ty": ty, "f": fields})

    def child(self, x, depth):
        if isinstance(x, gdb.Value):
            return self.value(x, depth + 1)
        if isinstance(x, bool):
            return self.T.intern("val", {"k": "bool", "ty": "bool", "r": "true" if x else "false"})
        if isinstance(x, int):
            return self.T.intern("val", {"k": "int", "ty": "", "r": str(x)})
        return self.opaque("", str(x)[:LIMITS["arrayElems"]])

    def pretty(self, v, vis, ty, t, depth):
        """A standard-library value, through libstdc++'s own printers. A
        container that is in scope but not constructed yet holds garbage, and
        its printer reports nonsense or fails: that is drawn as "?", the same
        as any other uninitialised value (decisions 3.12)."""
        try:
            return self._pretty(v, vis, ty, t, depth)
        except (gdb.error, OverflowError, ValueError, MemoryError):
            return self.opaque(ty, "?")

    def _pretty(self, v, vis, ty, t, depth):
        base = template_base(t)
        hint = vis.display_hint() if hasattr(vis, "display_hint") else None
        cap = LIMITS["arrayElems"]
        if hint == "string":
            text, length = text_of(vis.to_string(), cap)
            rec = {"k": "str", "ty": ty, "r": text, "len": length}
            if length > cap:
                rec["trunc"] = {"shown": cap, "total": length}
            return self.T.intern("val", rec)
        if base in SMART_PTRS and hasattr(vis, "children"):
            for _, x in vis.children():
                if isinstance(x, gdb.Value) and x.type.strip_typedefs().code == C.TYPE_CODE_PTR:
                    return self.pointer(x, x.type.strip_typedefs(), ty)
        summary = str(vis.to_string()) if hasattr(vis, "to_string") else ""
        if not hasattr(vis, "children"):
            return self.opaque(ty, summary[:cap])
        m = re.search(r"(?:length|with) (-?\d+)", summary)
        total = int(m.group(1)) if m else None
        if total is not None and not 0 <= total < 1 << 40:
            return self.opaque(ty, "?")
        children = vis.children()
        if hint == "map":
            shown = self.take(total if total is not None else cap)
            flat = list(itertools.islice(children, 2 * shown))
            kv = [[self.child(flat[i][1], depth), self.child(flat[i + 1][1], depth)]
                  for i in range(0, len(flat) - 1, 2)]
            rec = {"k": "map", "ty": ty, "kv": kv}
            got = len(kv)
        else:
            shown = self.take(total if total is not None else cap)
            e = [self.child(x, depth) for _, x in itertools.islice(children, shown)]
            kind = "vector" if base == "std::vector" else "set" if base in SET_NAMES else "seq"
            rec = {"k": kind, "ty": ty, "e": e}
            got = len(e)
            if kind == "vector":
                cm = re.search(r"capacity (\d+)", summary)
                if cm:
                    rec["cap"] = int(cm.group(1))
        if total is not None and got < total:
            if hint == "map":
                rec["kv"] = rec["kv"] + [ELLIPSIS]
            else:
                rec["e"] = rec["e"] + [ELLIPSIS]
            rec["trunc"] = {"shown": got, "total": total}
        return self.T.intern("val", rec)


# ---------------------------------------------------------------- the tracer

class Tracer:
    def __init__(self, out):
        self.W = Writer(out)
        self.tables = Tables(self.W)
        self.ulong = gdb.lookup_type("unsigned long")
        self.heap = Heap(self)
        self.tracked = []
        self.fns = {}
        self.vmemo = {}
        self.pure_cache = {}
        self.extent_cache = {}
        self.last_stop = None
        self.exited = None
        self.hp_id = None
        self.hp_map = {}
        self.hp_since_full = 0
        self.hp_count = 0
        self.hp_omitted = 0
        self.out_bytes = 0
        self.out_over = False
        self.decoder = codecs.getincrementaldecoder("utf-8")("replace")
        self.input_text = None
        self.ret_lines = {}       # fn id -> lines holding a ret instruction
        self.user_bps = []
        self.last_output = ""

    # -- gdb plumbing

    def on_stop(self, ev):
        self.last_stop = ev

    def on_exit(self, ev):
        self.exited = ev.exit_code if hasattr(ev, "exit_code") else 0

    def resume(self, cmd):
        """Run an execution command; report ('exit', code), ('crash', signal) or None."""
        self.last_stop = None
        self.last_output = ""
        try:
            self.last_output = run(cmd)
        except gdb.error as e:
            if self.exited is None and not gdb.selected_inferior().pid:
                self.exited = 0
            if self.exited is None:
                raise RuntimeError("gdb refused %r: %s" % (cmd, e))
        if self.exited is not None:
            return ("exit", self.exited)
        ev = self.last_stop
        if isinstance(ev, gdb.SignalEvent) and ev.stop_signal in CRASH_SIGNALS:
            return ("crash", ev.stop_signal)
        if isinstance(ev, gdb.SignalEvent) and ev.stop_signal not in ("SIGTRAP", "0"):
            return ("crash", ev.stop_signal)
        return None

    def user_sal(self, frame):
        try:
            sal = frame.find_sal()
        except gdb.error:
            return None
        if sal.symtab is None or sal.symtab.filename != self.src_name:
            return None
        return sal

    def called_from_user(self):
        caller = gdb.newest_frame().older()
        return caller is not None and self.user_sal(caller) is not None

    @staticmethod
    def frame_key(frame):
        return (frame.name(), int(frame.read_register("rbp")) & 0xFFFFFFFFFFFFFFFF)

    # -- type facts

    def is_pure(self, typ):
        """Whether a value's rendering depends only on its own bytes, so it can
        be memoised on them. Pointers are pure (we draw the address); char
        pointers are not (we also draw the string); the standard library is
        not (a container's elements live elsewhere)."""
        name = str(typ)
        hit = self.pure_cache.get(name)
        if hit is not None:
            return hit
        t = typ.strip_typedefs()
        code = t.code
        if code in SCALAR_CODES:
            ok = True
        elif code == C.TYPE_CODE_PTR:
            ok = not is_charlike(t.target())
        elif code == C.TYPE_CODE_ARRAY:
            ok = is_charlike(t.target()) or self.is_pure(t.target())
        elif code in (C.TYPE_CODE_STRUCT, C.TYPE_CODE_UNION):
            tag = t.tag or ""
            ok = not tag.startswith(("std::", "__gnu")) and all(
                self.is_pure(f.type) for f in t.fields() if hasattr(f, "bitpos"))
        else:
            ok = False
        self.pure_cache[name] = ok
        return ok

    def extent(self, typ):
        """Bytes from the start of a pure value that its rendering reads."""
        name = str(typ)
        hit = self.extent_cache.get(name)
        if hit is not None:
            return hit
        t = typ.strip_typedefs()
        if t.code == C.TYPE_CODE_ARRAY:
            lo, hi = t.range()
            n = hi - lo + 1
            et = t.target()
            if n <= 0:
                ext = 0
            elif is_charlike(et):
                ext = min(n, CSTRING_SCAN)
            else:
                m = min(n, LIMITS["arrayElems"])
                ext = (m - 1) * et.strip_typedefs().sizeof + self.extent(et)
        else:
            ext = t.sizeof
        self.extent_cache[name] = ext
        return ext

    def scalar_format(self, typ):
        t = typ.strip_typedefs()
        size = t.sizeof
        if t.code == C.TYPE_CODE_FLT:
            return ({4: ("<f", 4), 8: ("<d", 8)}).get(size)
        if t.code == C.TYPE_CODE_BOOL and size == 1:
            return ("<B", 1)
        if t.code in (C.TYPE_CODE_INT, C.TYPE_CODE_CHAR) and size in (1, 2, 4, 8):
            signed = getattr(t, "is_signed", True)
            letter = {1: "b", 2: "h", 4: "i", 8: "q"}[size]
            return ("<" + (letter if signed else letter.upper()), size)
        return None

    def cstring(self, addr):
        inf = gdb.selected_inferior()
        cap = LIMITS["arrayElems"]
        try:
            raw = inf.read_memory(addr, cap + 1).tobytes()
        except gdb.MemoryError:
            raw = b""
            for i in range(cap + 1):
                try:
                    raw += inf.read_memory(addr + i, 1).tobytes()
                except gdb.MemoryError:
                    break
            if not raw:
                return None
        nul = raw.find(b"\0")
        text = raw if nul < 0 else raw[:nul]
        return text[:cap].decode("utf-8", "replace")

    def in_rodata(self, addr):
        return any(lo <= addr < hi for lo, hi in self.rodata)

    # -- setup

    def start(self, program, input_path):
        for cmd in ("set pagination off", "set confirm off", "set width 0",
                    "set debuginfod enabled off",       # decisions 1.13
                    "set disable-randomization on",     # decisions 3.2
                    "set startup-with-shell on",
                    "set backtrace past-main on",       # so main can be finished
                    "unset environment LINES",          # decisions 1.17
                    "unset environment COLUMNS"):
            run(cmd)
        gdb.events.stop.connect(self.on_stop)
        gdb.events.exited.connect(self.on_exit)
        self.term = Terminal()
        run("set inferior-tty " + self.term.name)
        gdb.Breakpoint("main", internal=True, temporary=True)
        stdin = shlex.quote(os.path.abspath(input_path)) if input_path else "/dev/null"
        if input_path:
            with open(input_path, "rb") as f:
                self.input_bytes = f.read()
            self.input_text = self.input_bytes.decode("utf-8", "replace")
        outcome = self.resume("run < " + stdin)
        if outcome is not None:
            raise RuntimeError("the program ended before reaching main: %r" % (outcome,))

        frame = gdb.newest_frame()
        symtab = frame.find_sal().symtab
        self.src_name = symtab.filename
        self.src_full = symtab.fullname()
        self.linetable = symtab.linetable()
        self.pid = gdb.selected_inferior().pid

        # decisions 2.2: library code is skipped, user functions are caught
        run("skip -rfu ^std::")
        run("skip -rfu ^__gnu_cxx::")
        block = frame.block()
        seen = set()
        for scope in (block.static_block, block.global_block):
            for sym in scope:
                if (sym.is_function and sym.symtab is not None
                        and sym.symtab.filename == self.src_name
                        and sym.name != "main" and sym.name not in seen):
                    seen.add(sym.name)
                    try:
                        self.user_bps.append(gdb.Breakpoint(
                            source=self.src_full, function=sym.name, internal=True))
                    except (gdb.error, RuntimeError):
                        pass

        # decisions 3.10: one heap mechanism, set once the libraries are loaded
        for spec, kind in ALLOCATORS.items():
            try:
                AllocBreakpoint(spec, kind, self.heap, self)
            except (gdb.error, RuntimeError):
                pass
        for spec in DEALLOCATORS:
            try:
                FreeBreakpoint(spec, self.heap, self)
            except (gdb.error, RuntimeError):
                pass

        # decisions 3.11: the user's file-scope variables
        self.globals = []
        for scope in (block.static_block, block.global_block):
            for sym in scope:
                if (sym.is_variable and sym.symtab is not None
                        and sym.symtab.filename == self.src_name):
                    self.globals.append(sym)
        self.globals.sort(key=lambda s: (s.line, s.name))
        self.global_vars = [self.make_var(None, sym) for sym in self.globals]

        self.rodata = []
        for m in re.finditer(r"(0x[0-9a-f]+) - (0x[0-9a-f]+) is \.rodata\s*$",
                             run("info files"), re.M):
            self.rodata.append((int(m.group(1), 16), int(m.group(2), 16)))
        try:
            self.stdin_file = int(gdb.parse_and_eval("(long)&_IO_2_1_stdin_"))
        except gdb.error:
            self.stdin_file = None

        with open(self.src_full, "rb") as f:
            sha = hashlib.sha256(f.read()).hexdigest()
        compile_cmd = os.environ.get("CODEVIZ_COMPILE") or "g++ %s %s -o %s" % (
            os.environ.get("CODEVIZ_FLAGS", "-std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie "
                           "-fsanitize=bounds -fsanitize-undefined-trap-on-error "
                           "-D_GLIBCXX_ASSERTIONS"),
            os.path.basename(self.src_full), os.path.basename(program))
        self.W.w({"t": "hdr", "v": 1, "tool": "gdb_trace.py %s (gdb %s)" % (VERSION, gdb.VERSION),
                  "source": self.src_full, "sha256": sha, "compile": compile_cmd,
                  "limits": LIMITS})
        if self.input_text is not None:
            self.W.w({"t": "inp", "s": self.input_text,
                      "sha256": hashlib.sha256(self.input_bytes).hexdigest()})

    # -- functions and frames

    def fn_id(self, frame):
        block = frame.block()
        while block.function is None:
            block = block.superblock
        key = block.start
        hit = self.fns.get(key)
        if hit is not None:
            return hit
        params = [s.name for s in block if s.is_argument]
        bare = set()
        seen_blocks = set()
        for entry in self.linetable:
            if not block.start <= entry.pc < block.end:
                continue
            b = gdb.block_for_pc(entry.pc)
            while b is not None and b.start not in seen_blocks:
                seen_blocks.add(b.start)
                for s in b:
                    if (s.is_variable and not s.is_argument
                            and s.addr_class != gdb.SYMBOL_LOC_STATIC
                            and not self.linetable.has_line(s.line)):
                        bare.add((s.line, s.name))
                if b.function is not None:
                    break
                b = b.superblock
        # At -O0 every return jumps to one epilogue; the step on the line
        # holding its ret instruction is the function's return step.
        rets = set()
        try:
            for insn in frame.architecture().disassemble(block.start, block.end - 1):
                if insn["asm"].split()[0] in ("ret", "retq"):
                    rets.add(gdb.find_pc_line(insn["addr"]).line)
        except gdb.error:
            pass
        rec = {"t": "fn", "id": len(self.fns), "name": frame.name(),
               "file": os.path.basename(self.src_name), "params": params}
        if bare:
            rec["bare"] = [name for _, name in sorted(bare)]
        self.W.w(rec)
        self.fns[key] = rec["id"]
        self.ret_lines[rec["id"]] = rets
        return rec["id"]

    def sync_frames(self):
        """Bring the tracked user frames up to date. Walks out from the newest
        frame only as far as the first frame already tracked, so a deep stack
        costs nothing per step. Returns (popped, pushed)."""
        known = {uf.key: k for k, uf in enumerate(self.tracked)}
        fresh = []
        keep = 0
        f = gdb.newest_frame()
        while f is not None:
            if self.user_sal(f) is not None:
                key = self.frame_key(f)
                if key in known:
                    keep = known[key] + 1
                    break
                fresh.append((f, key))
            f = f.older()
        popped = self.tracked[keep:]
        del self.tracked[keep:]
        pushed = []
        for f, key in reversed(fresh):
            uf = UserFrame(f, key, self.fn_id(f))
            self.tracked.append(uf)
            pushed.append(uf)
        return popped, pushed

    def make_var(self, frame, sym):
        v = frame.read_var(sym) if frame is not None else sym.value()
        t = sym.type
        if t.strip_typedefs().code in REF_CODES:
            target = v.referenced_value()
            return Var(sym.name, int(target.address), t, ref_type=target.type)
        if v.address is not None:
            return Var(sym.name, int(v.address), t)
        return Var(sym.name, None, t, sym=sym)

    def refresh(self, uf, innermost):
        """Which locals a frame shows at its current line (decisions 1.13)."""
        # A frame that is not innermost is suspended in a call: its line and
        # its locals cannot change shape until it is innermost again. Not
        # touching its gdb.Frame matters: gdb finds a frame by walking the
        # stack, so asking every outer frame would make each step cost
        # depth squared.
        if not innermost and uf.line is not None:
            return
        f = uf.frame
        line = f.find_sal().line
        uf.line = line
        try:
            block = f.block()
        except RuntimeError:
            uf.vars = []
            return
        chain = []
        while block is not None:
            chain.append(block)
            if block.function is not None:
                break
            block = block.superblock
        in_chain = set()
        chosen = []
        names = set()
        for b in chain:                       # innermost block first: it shadows
            for s in b:
                if not (s.is_variable or s.is_argument) or s.name in names:
                    continue
                if getattr(s, "is_artificial", False) and not s.is_argument:
                    continue
                ident = (s.name, s.line)
                in_chain.add(ident)
                # Hidden on the line that declares it, until it has been seen:
                # a loop variable stays visible when its header comes round again.
                if not s.is_argument and s.line >= line and ident not in uf.introduced:
                    continue
                names.add(s.name)
                chosen.append(s)
        uf.introduced = {(s.name, s.line) for s in chosen} | (uf.introduced & in_chain)
        chosen.sort(key=lambda s: (0 if s.is_argument else 1, s.line))
        uf.vars = []
        for s in chosen:
            try:
                uf.vars.append(self.make_var(f, s))
            except gdb.error:
                pass
        uf.memo = None

    def render_frame(self, uf, innermost, R):
        self.refresh(uf, innermost)
        pure = all(v.ref_type is None and v.addr is not None and self.is_pure(v.type)
                   for v in uf.vars)
        span = None
        if pure and uf.vars:
            lo = min(v.addr for v in uf.vars)
            hi = max(v.addr + self.extent(v.type) for v in uf.vars)
            try:
                span = (lo, hi, R.mem.read(lo, hi - lo))
            except gdb.MemoryError:
                span = None
        m = uf.memo
        if (not innermost and span is not None and m is not None and m[0] == uf.line
                and m[1:4] == span and R.budget >= m[5] and not m[6]):
            R.budget -= m[5]
            R.sightings.extend(m[7])
            return m[4]
        b0, s0, st0 = R.budget, len(R.sightings), R.starved
        loc = [[v.name, R.var(uf.frame, v)] for v in uf.vars]
        fid = self.tables.intern("frm", {"fn": uf.fn, "line": uf.line, "loc": loc,
                                          "at": self.at_of(uf.vars)})
        if span is not None:
            uf.memo = (uf.line,) + span + (fid, b0 - R.budget, R.starved != st0,
                                           R.sightings[s0:])
        return fid

    @staticmethod
    def at_of(vs):
        return [[hexaddr(v.addr), v.type.strip_typedefs().sizeof]
                if v.ref_type is None and v.addr is not None else None for v in vs]

    # -- one step

    def drain_output(self):
        data = self.term.take()
        if not data:
            return
        room = LIMITS["outputBytes"] - self.out_bytes
        if len(data) > room:
            data = data[:max(room, 0)]
            self.out_over = True
        if not data:
            return
        self.out_bytes += len(data)
        s = self.decoder.decode(data)
        if s:
            self.W.w({"t": "out", "s": s})

    def input_state(self):
        """decisions 3.8 / 1.19: (bytes consumed, end of input seen)."""
        if self.stdin_file is None:
            return None, False
        try:
            raw = gdb.selected_inferior().read_memory(self.stdin_file, 24).tobytes()
            flags, rptr, rend = struct.unpack("<i4xQQ", raw)
            with open("/proc/%d/fdinfo/0" % self.pid) as f:
                pos = int(re.search(r"pos:\s*(\d+)", f.read()).group(1))
        except (gdb.error, OSError, AttributeError):
            return None, False
        buffered = rend - rptr if rptr and rend >= rptr else 0
        consumed = max(pos - buffered, 0)
        if self.input_text is not None:
            consumed = min(consumed, len(self.input_bytes))
        return consumed, bool(flags & 0x10)

    def render_heap(self, R):
        blocks = self.heap.blocks
        rendered = {}
        progress = True
        while progress:
            progress = False
            first_seen = {}
            for addr, typ in R.sightings:
                first_seen.setdefault(addr, typ)
            for addr, b in blocks.items():
                if b.vtype is None and addr in first_seen:
                    t = first_seen[addr]
                    size = t.strip_typedefs().sizeof
                    if size > 0 and b.size >= size:
                        n = b.size // size
                        b.vtype = t.array(n - 1) if n >= 2 and b.size % size == 0 else t
                if b.vtype is not None and addr not in rendered:
                    rendered[addr] = R.at(addr, b.vtype)
                    progress = True
        cur = {}
        for addr, b in blocks.items():
            vid = rendered.get(addr)
            if vid is None:
                vid = R.opaque("", "%d bytes" % b.size)
            cur[hexaddr(addr)] = vid
        if self.hp_id is not None and cur == self.hp_map and self.heap.omitted == self.hp_omitted:
            return self.hp_id
        if self.hp_id is None or self.hp_since_full >= 255:
            rec = {"base": None, "add": [[a, v] for a, v in cur.items()]}
            self.hp_since_full = 0
        else:
            rec = {"base": self.hp_id,
                   "add": [[a, v] for a, v in cur.items() if self.hp_map.get(a) != v],
                   "del": [a for a in self.hp_map if a not in cur]}
            self.hp_since_full += 1
        if self.heap.omitted:
            rec["over"] = True
            rec["omitted"] = self.heap.omitted
        out = {"t": "hp", "id": self.hp_count}
        out.update(rec)
        self.W.w(out)
        self.hp_id = self.hp_count
        self.hp_count += 1
        self.hp_map = cur
        self.hp_omitted = self.heap.omitted
        return self.hp_id

    def capture(self, i, ev):
        self.drain_output()
        R = Renderer(self)
        n = len(self.tracked)
        ids = [None] * n
        for k in range(n - 1, -1, -1):         # innermost first: it gets the budget first
            ids[k] = self.render_frame(self.tracked[k], k == n - 1, R)
        stk = self.tables.intern("stk", {"f": ids})
        g = None
        if self.global_vars:
            g = self.tables.intern("frm", {"fn": None, "line": None, "loc": [
                [v.name, R.var(None, v)] for v in self.global_vars],
                "at": self.at_of(self.global_vars)})
        hp = self.render_heap(R)
        line = self.tracked[-1].line if self.tracked else 0
        step = {"t": "step", "i": i, "line": line, "ev": ev, "stk": stk, "hp": hp,
                "o": self.out_bytes}
        if g is not None:
            step["g"] = g
        ic, eof = self.input_state()
        if self.input_text is not None and ic is not None:
            step["ic"] = ic
        if eof:
            step["eof"] = True
        return step

    def check_limits(self, i):
        """decisions 3.14: a fixed precedence, so traces are deterministic."""
        if self.out_over:
            return {"which": "outputBytes", "value": LIMITS["outputBytes"]}
        if i + 1 >= LIMITS["steps"]:
            return {"which": "steps", "value": LIMITS["steps"]}
        if LIMITS["seconds"] and time.time() - self.t0 > LIMITS["seconds"]:
            return {"which": "seconds", "value": LIMITS["seconds"]}
        return None

    # -- crashes

    def classify(self, sig):
        """decisions 3.9, in order."""
        addr = None
        code = None
        try:
            si = gdb.parse_and_eval("$_siginfo")
            code = int(si["si_code"])
            if sig in ("SIGSEGV", "SIGBUS"):        # a data address; SIGILL/SIGFPE give code
                addr = int(si["_sifields"]["_sigfault"]["si_addr"]) & 0xFFFFFFFFFFFFFFFF
        except gdb.error:
            pass
        names = []
        f = gdb.newest_frame()
        while f is not None and len(names) < 64:
            names.append(f.name() or "")
            f = f.older()
        newest_is_user = self.user_sal(gdb.newest_frame()) is not None
        if sig == "SIGILL" and newest_is_user:
            kind, msg = "out_of_bounds", "array index out of bounds"
        elif sig == "SIGABRT" and any("__glibcxx_assert_fail" in n for n in names):
            kind, msg = "out_of_bounds", "standard library bounds check failed"
        elif sig == "SIGFPE" and code == 1:
            kind, msg = "div_by_zero", "integer division by zero"
        elif sig in ("SIGSEGV", "SIGBUS") and addr is not None and addr < NULL_PAGE:
            kind, msg = "null_deref", "memory access through a null pointer"
        elif sig == "SIGSEGV" and addr is not None and abs(addr - reg("sp")) <= STACK_SLACK:
            kind, msg = "stack_overflow", "stack overflow"
        else:
            kind = "other"
            msg = sig + (" at " + hexaddr(addr) if addr is not None else "")
        info = {"kind": kind}
        if addr is not None:
            info["addr"] = hexaddr(addr)
        info["msg"] = msg
        return info

    # -- the loop

    def advance(self, returning):
        """Step to the next stop in user code (decisions 2.2), or to the end.
        On a return step, finish instead, which also yields the value returned.
        Sets self.ret to that value (or None)."""
        self.ret = None
        leaving_main = returning and len(self.tracked) == 1
        if returning:
            before = gdb.history_count()
            outcome = self.resume("finish")
            # finish puts the returned value in gdb's value history; a void
            # function adds nothing
            if outcome is None and gdb.history_count() > before:
                self.ret = gdb.history(0)
        else:
            outcome = self.resume("step")
        if leaving_main and outcome is None:
            # decisions 3.7: after main returns, only how the process ends counts
            for bp in self.user_bps:
                try:
                    bp.delete()
                except Exception:
                    pass
            self.user_bps = []
            while outcome is None:
                outcome = self.resume("continue")
            return outcome + ("after-main",)
        while outcome is None:
            f = gdb.newest_frame()
            sal = self.user_sal(f)
            if sal is not None:
                if f.pc() == sal.pc:
                    return None
                outcome = self.resume("step")     # finish left us mid-line
            elif f.older() is None:
                outcome = self.resume("continue")
            else:
                outcome = self.resume("finish")
        return outcome

    def trace(self):
        self.t0 = time.time()
        W = self.W
        prev = None
        i = 0
        while True:
            popped, pushed = self.sync_frames()
            W.hold()
            ev = "call" if prev is None or pushed else "step"
            step = self.capture(i, ev)
            held = W.release()
            inner = self.tracked[-1]
            returning = ev == "step" and step["line"] in self.ret_lines.get(inner.fn, ())
            if returning:
                step["ev"] = "return"
            limit = self.check_limits(i)
            if prev is not None:
                W.w(prev)
            W.put(held)
            if limit is not None:
                step["ev"] = "limit"
                step["limit"] = limit
                W.w(step)
                W.w({"t": "end", "steps": i + 1, "why": "limit", "limit": limit})
                return
            prev = step
            i += 1

            outcome = self.advance(returning)
            if self.ret is not None:
                prev["ret"] = Renderer(self).value(self.ret)   # written before prev
            if outcome is None:
                continue
            if outcome[0] == "exit":
                self.drain_output()              # what exit flushed belongs to the last step
                prev["o"] = self.out_bytes
                W.w(prev)
                W.w({"t": "end", "steps": i, "why": "exit", "code": outcome[1]})
                return
            info = self.classify(outcome[1])
            if len(outcome) > 2:                 # after main returned: no frames left to show
                W.w(prev)
                self.drain_output()
                crash = dict(prev, i=i, ev="crash", o=self.out_bytes)
                crash.pop("ret", None)
                info["msg"] += " after main returned"
            else:
                self.sync_frames()
                W.hold()
                crash = self.capture(i, "crash")
                held = W.release()
                W.w(prev)
                W.put(held)
            crash["crash"] = info
            W.w(crash)
            W.w({"t": "end", "steps": i + 1, "why": "crash"})
            return


def main():
    path = os.environ.get("CODEVIZ_TRACE")
    if path:
        out = open(path, "w", encoding="utf-8", newline="\n")
    else:
        # gdb prints stop messages that to_string cannot capture, and they
        # would land in the middle of the trace: keep the real stdout for the
        # trace and point gdb's file descriptor 1 at /dev/null.
        out = os.fdopen(os.dup(1), "w", encoding="utf-8", newline="\n")
        devnull = os.open(os.devnull, os.O_WRONLY)
        os.dup2(devnull, 1)
        os.close(devnull)
    tracer = Tracer(out)
    status = 0
    try:
        tracer.start(gdb.current_progspace().filename, os.environ.get("CODEVIZ_INPUT") or None)
        tracer.trace()
    except Exception:
        traceback.print_exc(file=sys.stderr)
        status = 2
    finally:
        out.flush()
        if path:
            out.close()
        try:
            tracer.term.close()
        except AttributeError:
            pass
        try:
            if gdb.selected_inferior().pid:
                run("kill")
        except gdb.error:
            pass
    gdb.execute("quit %d" % status)


main()
