#!/usr/bin/env bash
# Run every built sample and report what it did.
# Samples 01-10 and 15 are expected to finish cleanly. Samples 11-13 are expected to crash, and 14 is expected to be killed by the
# timeout: those are what they are for, so "crashed" is a pass there. tools/run_samples.sh        run them all
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
cd "$root/samples" || exit 1
TIMEOUT="${TIMEOUT:-5}"
pass=0
unexpected=0
expect_for() {
    case "$1" in
        11_*|12_*|13_*) echo crash ;;
        14_*)           echo hang ;;
        *)              echo clean ;;
    esac
}
describe() {
    case "$1" in
        0)   echo "exit 0" ;;
        124) echo "still running at ${TIMEOUT}s" ;;
        13[0-9]|1[4-9][0-9]) echo "killed by signal $(($1 - 128))" ;;
        *)   echo "exit $1" ;;
    esac
}
for bin in [0-9][0-9]_*; do
    [ -x "$bin" ] || continue
    [ -f "$bin" ] || continue
    input=""
    [ -f "$bin.in" ] && input="$bin.in"
    if [ -n "$input" ]; then
        out="$(timeout "$TIMEOUT" "./$bin" < "$input" 2>&1)"
    else
        out="$(timeout "$TIMEOUT" "./$bin" < /dev/null 2>&1)"
    fi
    rc=$?
    want="$(expect_for "$bin")"
    case "$want" in
        clean) [ "$rc" -eq 0 ] && ok=yes || ok=no ;;
        crash) [ "$rc" -gt 128 ] && ok=yes || ok=no ;;
        hang)  [ "$rc" -eq 124 ] && ok=yes || ok=no ;;
    esac
    if [ "$ok" = yes ]; then
        pass=$((pass + 1));  mark="ok  "
    else
        unexpected=$((unexpected + 1)); mark="????"
    fi
    printf '  %s %-18s want %-5s got %s\n' "$mark" "$bin" "$want" "$(describe $rc)"
    first_line="$(printf '%s' "$out" | head -1)"
    [ -n "$first_line" ] && printf '         %s\n' "$first_line"
done
echo
echo "as expected: $pass, surprising: $unexpected"
[ "$unexpected" -eq 0 ]
