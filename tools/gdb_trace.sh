#!/usr/bin/env bash
# Compile a program with the one compile command and trace it with gdb.
#   tools/gdb_trace.sh prog.cpp [input.txt] > prog.trace.jsonl
# Environment, passed through to tools/gdb_trace.py:
#   CODEVIZ_MAX_STEPS    steps limit   (default 5000)
#   CODEVIZ_MAX_SECONDS  seconds limit (default 10; 0 turns it off, as the
#                        golden tests do: docs/decisions.md 3.14)
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=compile_flags.sh
source "$here/compile_flags.sh"

if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 prog.cpp [input.txt]" >&2
    exit 64
fi
src="$(realpath "$1")"
input=""
[ $# -eq 2 ] && input="$(realpath "$2")"
name="$(basename "$src" .cpp)"

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT

if ! "$CODEVIZ_CXX" $CODEVIZ_FLAGS "$src" -o "$work/$name" 2>"$work/compile.err"; then
    cat "$work/compile.err" >&2
    exit 1
fi

CODEVIZ_COMPILE="$CODEVIZ_CXX $CODEVIZ_FLAGS $(basename "$src") -o $name" \
CODEVIZ_INPUT="$input" \
CODEVIZ_TRACE="$work/trace" \
    gdb -batch -nx -x "$here/gdb_trace.py" --args "$work/$name" >"$work/gdb.log" 2>&1
status=$?
if [ $status -ne 0 ] || [ ! -s "$work/trace" ]; then
    echo "gdb_trace.py failed (status $status):" >&2
    cat "$work/gdb.log" >&2
    exit 2
fi
cat "$work/trace"
