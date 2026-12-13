#!/usr/bin/env bash
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
source "$here/compile_flags.sh"
cvdb="${CVDB:-$root/cvdb/build/cvdb}"
if [ $# -lt 1 ] || [ $# -gt 2 ]; then
    echo "usage: $0 prog.cpp [input.txt]" >&2
    exit 64
fi
if [ ! -x "$cvdb" ]; then
    echo "cvdb is not built: cd cvdb && cmake -B build && cmake --build build" >&2
    exit 2
fi
src="$(realpath "$1")"
input=()
[ $# -eq 2 ] && input=(--input "$(realpath "$2")")
name="$(basename "$src" .cpp)"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
if ! (cd "$(dirname "$src")" && "$CODEVIZ_CXX" $CODEVIZ_FLAGS "$(basename "$src")" -o "$work/$name") 2>"$work/compile.err"; then
    cat "$work/compile.err" >&2
    exit 1
fi
"$cvdb" trace "$work/$name" "${input[@]}" --max-steps "${CODEVIZ_MAX_STEPS:-5000}" --max-seconds "${CODEVIZ_MAX_SECONDS:-10}" --compile "$CODEVIZ_CXX $CODEVIZ_FLAGS $(basename "$src") -o $name"
