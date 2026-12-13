#!/usr/bin/env bash
# Golden tests: each hand-written trace in fixtures/ is the answer key for
# its program. Trace the program, compare with the key step by step.
#   tools/run_golden_tests.sh
# Addresses are compared by shape, not value, and the clock limit is off,
# so a pass does not depend on the machine (docs/decisions.md 3.2, 3.14).
# Today the tracer is tools/gdb_trace.sh; cvdb will be held to the same keys.
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
pass=0
fail=0
for want in "$root"/fixtures/*.trace.jsonl; do
    name="$(basename "$want" .trace.jsonl)"
    src="$root/fixtures/$name.cpp"
    input=()
    [ -f "$root/fixtures/$name.in" ] && input=("$root/fixtures/$name.in")
    got="$(mktemp)"
    if CODEVIZ_MAX_SECONDS=0 "$here/gdb_trace.sh" "$src" "${input[@]}" >"$got" &&
       "$here/validate_trace.py" "$got" --against "$want" >"$got.report"; then
        printf '  ok    %s\n' "$name"
        pass=$((pass + 1))
    else
        printf '  FAIL  %s\n' "$name"
        sed 's/^/        /' "$got.report" 2>/dev/null
        fail=$((fail + 1))
    fi
    rm -f "$got" "$got.report"
done
echo
echo "golden: $pass passed, $fail failed"
[ "$fail" -eq 0 ]
