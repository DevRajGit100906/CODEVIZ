#!/usr/bin/env bash
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
cvdb="${CVDB:-$root/cvdb/build/cvdb}"
pattern="${1:-}"
work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
same=0
differ=0
for src in "$root"/samples/*.cpp; do
    name="$(basename "$src" .cpp)"
    if [ -n "$pattern" ] && [[ "$name" != "$pattern"* ]]; then
        continue
    fi
    input=()
    [ -f "$root/samples/$name.in" ] && input=("$root/samples/$name.in")
    CODEVIZ_MAX_SECONDS=0 CVDB="$cvdb" "$here/cvdb_trace.sh" "$src" "${input[@]}" >"$work/$name.cvdb" 2>"$work/$name.err"
    CODEVIZ_MAX_SECONDS=0 "$here/gdb_trace.sh" "$src" "${input[@]}" >"$work/$name.gdb" 2>>"$work/$name.err"
    if python3 "$here/validate_trace.py" "$work/$name.cvdb" --against "$work/$name.gdb" >"$work/$name.report" 2>&1; then
        printf '  same    %s\n' "$name"
        same=$((same + 1))
    else
        printf '  differ  %s\n' "$name"
        sed 's/^/          /' "$work/$name.report" | head -8
        differ=$((differ + 1))
    fi
done
echo
echo "tracers agree on $same, differ on $differ"
[ "$differ" -eq 0 ]
