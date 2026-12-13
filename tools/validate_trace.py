#!/usr/bin/env python3
"""Check a CP Iterator trace, and optionally compare it with another.

    tools/validate_trace.py TRACE [--source SRC]
    tools/validate_trace.py TRACE --against EXPECTED

The first form checks every structural rule in docs/trace-format.md: record
order, ids, references, step numbering, output and input accounting, and how
the trace ends. With --source it also checks that the header's sha256 is that
file's.

The second form is the golden test. Both traces are read in full, every step
is rebuilt into plain data (stack, locals, globals, heap, output, input), and
the two are compared step by step. Addresses are renamed #0, #1, ... in the
order they are first seen, so only the shape of memory is compared, not where
it happened to be (docs/decisions.md 3.2). The header's tool, source path and
seconds limit are not compared: they say how a trace was made, not what it
contains (3.14).

Exit status: 0 valid (and equal), 1 not.
"""

import argparse
import hashlib
import json
import sys

EVENTS = ("step", "call", "return", "crash", "limit")
CRASH_KINDS = ("null_deref", "out_of_bounds", "stack_overflow", "div_by_zero", "other")
LIMIT_NAMES = ("steps", "seconds", "outputBytes")
LIMIT_KEYS = ("steps", "seconds", "heapObjects", "arrayElems", "stepElems", "outputBytes")
ELLIPSIS = "\u2026"


class Invalid(Exception):
    pass


class Trace:
    """A trace read in one forward pass, as a reader would (trace-format.md,
    Reading a trace)."""

    def __init__(self, path):
        self.path = path
        self.hdr = None
        self.inp = None
        self.end = None
        self.fn, self.val, self.frm, self.stk, self.hp = {}, {}, {}, {}, {}
        self.out = ""
        self.out_bytes = 0
        self.steps = []
        self.errors = []
        self.read()

    def err(self, where, msg):
        self.errors.append("%s:%s: %s" % (self.path, where, msg))

    def need(self, cond, where, msg):
        if not cond:
            self.err(where, msg)
        return cond

    # -- reading

    def read(self):
        with open(self.path, encoding="utf-8") as f:
            lines = f.read().split("\n")
        recs = []
        for n, line in enumerate(lines, 1):
            if not line.strip():
                continue                       # readers skip blank lines
            try:
                recs.append((n, json.loads(line)))
            except json.JSONDecodeError as e:
                self.err(n, "not JSON: %s" % e)
        if not recs:
            self.err(1, "empty trace")
            return
        n0, first = recs[0]
        self.need(first.get("t") == "hdr", n0, "the first record must be hdr")
        for n, rec in recs:
            t = rec.get("t")
            handler = getattr(self, "on_" + str(t), None)
            if handler is None:
                continue                       # unknown records are ignored
            if self.end is not None:
                self.err(n, "record after end")
            handler(n, rec)
        if self.end is None:
            self.err(recs[-1][0], "no end record: the trace is truncated")
        self.check_end()

    def on_hdr(self, n, r):
        if not self.need(self.hdr is None, n, "a second hdr"):
            return
        self.hdr = r
        self.need(r.get("v") == 1, n, "unknown version %r" % r.get("v"))
        for k in ("tool", "source", "sha256", "compile", "limits"):
            self.need(k in r, n, "hdr has no %s" % k)
        limits = r.get("limits", {})
        self.need(list(limits) == list(LIMIT_KEYS), n,
                  "hdr.limits keys %s, expected %s" % (list(limits), list(LIMIT_KEYS)))

    def on_inp(self, n, r):
        self.need(self.inp is None and not self.steps and not self.fn, n,
                  "inp must come once, right after hdr")
        self.inp = r
        data = r.get("s", "").encode("utf-8")
        if "sha256" in r:
            self.need(hashlib.sha256(data).hexdigest() == r["sha256"], n,
                      "inp.sha256 does not match inp.s")

    def dense(self, table, n, r, kind):
        i = r.get("id")
        ok = self.need(i == len(table), n, "%s id %r out of order (expected %d)" % (kind, i, len(table)))
        if ok:
            table[i] = r
        return ok

    def ref(self, table, i, n, what):
        return self.need(isinstance(i, int) and i in table, n,
                         "%s refers to %r, not defined above" % (what, i))

    def on_fn(self, n, r):
        if self.dense(self.fn, n, r, "fn"):
            self.need(isinstance(r.get("params"), list), n, "fn.params must be a list")

    def on_val(self, n, r):
        if not self.dense(self.val, n, r, "val"):
            return
        k = r.get("k")
        for e in r.get("e", []):
            if e != ELLIPSIS:
                self.ref(self.val, e, n, "val.e")
        for f in r.get("f", []):
            self.ref(self.val, f[1], n, "val.f")
        for kv in r.get("kv", []):
            if kv != ELLIPSIS:
                self.ref(self.val, kv[0], n, "val.kv")
                self.ref(self.val, kv[1], n, "val.kv")
        if k == "ref":
            self.ref(self.val, r.get("v"), n, "val.v")
        if k == "ptr":
            self.need(str(r.get("addr", "")).startswith("0x"), n, "ptr.addr must be hex")
        if "trunc" in r:
            t = r["trunc"]
            self.need(t.get("shown", 0) < t.get("total", 0), n, "trunc must hide something")

    def on_frm(self, n, r):
        if not self.dense(self.frm, n, r, "frm"):
            return
        if r.get("fn") is not None:
            self.ref(self.fn, r.get("fn"), n, "frm.fn")
        else:
            self.need(r.get("line") is None, n, "the globals frame has no line")
        names = [x[0] for x in r.get("loc", [])]
        self.need(len(names) == len(set(names)), n, "a frame shows one name twice")
        for name, v in r.get("loc", []):
            self.ref(self.val, v, n, "frm.loc[%s]" % name)

    def on_stk(self, n, r):
        if self.dense(self.stk, n, r, "stk"):
            for f in r.get("f", []):
                if self.ref(self.frm, f, n, "stk.f"):
                    self.need(self.frm[f].get("fn") is not None, n, "the globals frame is never in a stack")

    def on_hp(self, n, r):
        if not self.dense(self.hp, n, r, "hp"):
            return
        base = r.get("base")
        if base is not None:
            self.ref(self.hp, base, n, "hp.base")
            self.need("del" in r, n, "a delta hp needs del")
        for a, v in r.get("add", []):
            self.ref(self.val, v, n, "hp.add[%s]" % a)

    def on_out(self, n, r):
        self.out += r.get("s", "")
        self.out_bytes = len(self.out.encode("utf-8"))

    def on_step(self, n, r):
        i = r.get("i")
        self.need(i == len(self.steps), n, "step i=%r, expected %d" % (i, len(self.steps)))
        self.need(r.get("ev") in EVENTS, n, "unknown ev %r" % r.get("ev"))
        self.ref(self.stk, r.get("stk"), n, "step.stk")
        self.ref(self.hp, r.get("hp"), n, "step.hp")
        if "g" in r and self.ref(self.frm, r["g"], n, "step.g"):
            self.need(self.frm[r["g"]].get("fn") is None, n, "step.g must be the globals frame")
        o = r.get("o")
        self.need(isinstance(o, int) and 0 <= o <= self.out_bytes, n,
                  "o=%r but only %d bytes of output so far" % (o, self.out_bytes))
        if self.steps:
            p = self.steps[-1][1]
            self.need(o >= p.get("o", 0), n, "o went down")
            self.need(p.get("ev") not in ("crash", "limit"), n, "a step after a crash or limit step")
            if "ic" in r and "ic" in p:
                self.need(r["ic"] >= p["ic"], n, "ic went down")
            if p.get("eof"):
                self.need(r.get("eof") is True, n, "eof went away")
        if "ic" in r:
            self.need(self.inp is not None, n, "ic without an inp record")
            if self.inp is not None:
                self.need(0 <= r["ic"] <= len(self.inp["s"].encode("utf-8")), n, "ic beyond the input")
        if "ret" in r:
            self.need(r.get("ev") == "return", n, "ret on a step that is not a return")
            self.ref(self.val, r["ret"], n, "step.ret")
        if r.get("ev") == "crash":
            c = r.get("crash", {})
            self.need(c.get("kind") in CRASH_KINDS, n, "crash.kind %r" % c.get("kind"))
            self.need(bool(c.get("msg")), n, "crash.msg is empty")
        if r.get("ev") == "limit":
            lim = r.get("limit", {})
            self.need(lim.get("which") in LIMIT_NAMES, n, "limit.which %r" % lim.get("which"))
        line = r.get("line")
        stk = self.stk.get(r.get("stk"))
        if stk and stk["f"]:
            inner = self.frm.get(stk["f"][-1], {})
            self.need(inner.get("line") == line, n,
                      "step line %r is not its innermost frame's line %r" % (line, inner.get("line")))
        self.steps.append((n, r))

    def on_end(self, n, r):
        self.end = (n, r)

    def check_end(self):
        if self.end is None:
            return
        n, r = self.end
        self.need(r.get("steps") == len(self.steps), n,
                  "end.steps=%r but there are %d steps" % (r.get("steps"), len(self.steps)))
        last = self.steps[-1][1] if self.steps else {}
        why = r.get("why")
        want = {"crash": "crash", "limit": "limit"}.get(last.get("ev"), "exit")
        self.need(why == want, n, "end.why=%r but the last step's ev is %r" % (why, last.get("ev")))
        if why == "exit":
            self.need(isinstance(r.get("code"), int), n, "end.code missing")
        if why == "limit":
            self.need(r.get("limit") == last.get("limit"), n, "end.limit differs from the last step's")

    # -- rebuilding a step as plain data

    def heap_at(self, i):
        chain = []
        while i is not None:
            chain.append(self.hp[i])
            i = self.hp[i].get("base")
        m = {}
        for rec in reversed(chain):
            for a, v in rec.get("add", []):
                m[a] = v
            for a in rec.get("del", []):
                m.pop(a, None)
        return m


class Normaliser:
    """Plain data for comparison, with addresses renamed in first-seen order."""

    def __init__(self, trace):
        self.t = trace
        self.names = {}

    def addr(self, a):
        if a in (None, "0x0"):
            return a
        if a not in self.names:
            self.names[a] = "#%d" % len(self.names)
        return self.names[a]

    def value(self, i):
        if i == ELLIPSIS:
            return ELLIPSIS
        r = dict(self.t.val[i])
        r.pop("t", None)
        r.pop("id", None)
        if "addr" in r:
            r["addr"] = self.addr(r["addr"])
        if "e" in r:
            r["e"] = [self.value(x) for x in r["e"]]
        if "f" in r:
            r["f"] = [[k, self.value(x)] for k, x in r["f"]]
        if "kv" in r:
            r["kv"] = [kv if kv == ELLIPSIS else [self.value(kv[0]), self.value(kv[1])]
                       for kv in r["kv"]]
        if "v" in r:
            r["v"] = self.value(r["v"])
        return r

    def frame(self, i):
        f = self.t.frm[i]
        fn = self.t.fn[f["fn"]]["name"] if f.get("fn") is not None else None
        return {"fn": fn, "line": f.get("line"),
                "loc": [[name, self.value(v)] for name, v in f.get("loc", [])]}

    def step(self, r):
        d = {"line": r.get("line"), "ev": r.get("ev")}
        if "g" in r:
            d["globals"] = self.frame(r["g"])["loc"]
        d["stack"] = [self.frame(f) for f in self.t.stk[r["stk"]]["f"]]
        heap = self.t.heap_at(r["hp"])
        for a in sorted(heap, key=lambda a: int(a, 16)):
            self.addr(a)                       # unreferenced blocks still get stable names
        d["heap"] = {self.addr(a): self.value(v) for a, v in sorted(
            heap.items(), key=lambda kv: int(self.names[kv[0]][1:]))}
        d["output"] = self.t.out.encode("utf-8")[:r.get("o", 0)].decode("utf-8", "replace")
        for k in ("ic", "eof"):
            if k in r:
                d[k] = r[k]
        if "ret" in r:
            d["ret"] = self.value(r["ret"])
        if "crash" in r:
            c = dict(r["crash"])
            if "addr" in c:
                c["addr"] = self.addr(c["addr"])
            d["crash"] = c
        if "limit" in r:
            d["limit"] = r["limit"]
        return d


def first_difference(a, b, path=""):
    if type(a) is not type(b):
        return path or "/", a, b
    if isinstance(a, dict):
        for k in list(a) + [k for k in b if k not in a]:
            if k not in a or k not in b:
                return "%s/%s" % (path, k), a.get(k, "<absent>"), b.get(k, "<absent>")
            d = first_difference(a[k], b[k], "%s/%s" % (path, k))
            if d:
                return d
        return None
    if isinstance(a, list):
        for k, (x, y) in enumerate(zip(a, b)):
            d = first_difference(x, y, "%s[%d]" % (path, k))
            if d:
                return d
        if len(a) != len(b):
            return "%s (length)" % path, len(a), len(b)
        return None
    return None if a == b else (path or "/", a, b)


def compare(got, want):
    problems = []
    for key in ("sha256", "compile"):
        if got.hdr.get(key) != want.hdr.get(key):
            problems.append("hdr.%s: %r != %r" % (key, got.hdr.get(key), want.hdr.get(key)))
    gl = {k: v for k, v in got.hdr.get("limits", {}).items() if k != "seconds"}
    wl = {k: v for k, v in want.hdr.get("limits", {}).items() if k != "seconds"}
    if gl != wl:
        problems.append("hdr.limits: %r != %r" % (gl, wl))
    if (got.inp or {}).get("s") != (want.inp or {}).get("s"):
        problems.append("inp differs")
    G, E = Normaliser(got), Normaliser(want)
    for k, ((gn, g), (wn, w)) in enumerate(zip(got.steps, want.steps)):
        d = first_difference(G.step(g), E.step(w))
        if d:
            where, x, y = d
            problems.append("step %d (%s:%d vs %s:%d) differs at %s:\n    got:  %s\n    want: %s"
                            % (k, got.path, gn, want.path, wn, where,
                               json.dumps(x, ensure_ascii=False)[:300],
                               json.dumps(y, ensure_ascii=False)[:300]))
            break
    if len(got.steps) != len(want.steps):
        problems.append("%d steps, expected %d" % (len(got.steps), len(want.steps)))
    ge, we = got.end[1] if got.end else {}, want.end[1] if want.end else {}
    if {k: v for k, v in ge.items()} != {k: v for k, v in we.items()}:
        problems.append("end: %r != %r" % (ge, we))
    return problems


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("trace")
    ap.add_argument("--source", help="check hdr.sha256 against this file")
    ap.add_argument("--against", help="compare with this trace, step by step")
    args = ap.parse_args()

    t = Trace(args.trace)
    errors = list(t.errors)
    if args.source and t.hdr:
        with open(args.source, "rb") as f:
            if hashlib.sha256(f.read()).hexdigest() != t.hdr.get("sha256"):
                errors.append("%s: hdr.sha256 is not the sha256 of %s" % (args.trace, args.source))
    if args.against:
        w = Trace(args.against)
        errors += w.errors
        if not t.errors and not w.errors:
            errors += compare(t, w)
    for e in errors:
        print(e)
    ending = t.end[1] if t.end else {}
    print("%s: %d steps, ends %s%s -- %s" % (
        args.trace, len(t.steps), ending.get("why", "?"),
        " (%s)" % ending.get("code", ending.get("limit", {}).get("which", "")) if ending else "",
        "INVALID" if errors else ("valid, equal to " + args.against if args.against else "valid")))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
