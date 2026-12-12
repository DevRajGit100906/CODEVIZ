#!/usr/bin/env bash
# Build every program in samples/ with the one compile command.
#   tools/build_samples.sh          build all
#   tools/build_samples.sh 07       build only samples starting with 07
# Binaries land next to their source and are ignored by .gitignore.
set -u
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
root="$(dirname "$here")"
# shellcheck source=compile_flags.sh
source "$here/compile_flags.sh"
pattern="${1:-}"
built=0
failed=0
echo "using: ${CODEVIZ_CXX} ${CODEVIZ_FLAGS}"
echo
for src in "$root"/samples/*.cpp; do
    name="$(basename "$src" .cpp)"
    if [ -n "$pattern" ] && [[ "$name" != "$pattern"* ]]; then
        continue
    fi
    if "$CODEVIZ_CXX" $CODEVIZ_FLAGS "$src" -o "$root/samples/$name" 2>"/tmp/codeviz_$name.err"; then
        printf '  ok    %s\n' "$name"
        built=$((built + 1))
    else
        printf '  FAIL  %s\n' "$name"
        sed 's/^/        /' "/tmp/codeviz_$name.err"
        failed=$((failed + 1))
    fi
    rm -f "/tmp/codeviz_$name.err"
done
echo
echo "built $built, failed $failed"
[ "$failed" -eq 0 ]
