#!/usr/bin/env bash
# The one compile command CodeViz uses, and the only place it is written.
# Everything that builds a program for cvdb to trace must use these
# flags: the golden tests, the sample build, and the extension. If two
# places disagree, cvdb reads addresses and variable locations that do
# not match the binary it is tracing, and the symptom is wrong values
# rather than an error.
#   -std=c++17                 fixed standard; the STL decoders are
#                              written against this libstdc++ layout
#   -g                         emit DWARF, the map from machine code
#                              back to names, types and line numbers
#   -O0                        no optimisation, so every local lives in
#                              a real stack slot and lines run in order
#   -fno-omit-frame-pointer    keep RBP as a frame pointer, so the call
#                              stack is a linked list we can walk
#   -no-pie                    fixed load address, so DWARF addresses
#                              equal run-time addresses (drop this once
#                              cvdb learns to add the load base)
#   -fsanitize=bounds          check every index into an array whose size
#   -fsanitize-undefined-trap-on-error
#                              is in its type; a bad index executes ud2,
#                              so the program stops with SIGILL on the
#                              offending line. No runtime library, no
#                              change to memory layout.
#   -D_GLIBCXX_ASSERTIONS      std::vector::operator[] and friends check
#                              their index and abort on a bad one.
#                              These three are how an off-by-one that
#                              would otherwise corrupt memory silently
#                              becomes a crash on its own line; see
#                              docs/decisions.md 1.16 and 3.4.
# Usage:
#   source tools/compile_flags.sh
#   "$CODEVIZ_CXX" $CODEVIZ_FLAGS prog.cpp -o prog
#   tools/compile_flags.sh --print     show the command
#   tools/compile_flags.sh --flags     show just the flags
CODEVIZ_CXX="${CODEVIZ_CXX:-g++}"
CODEVIZ_STD="${CODEVIZ_STD:-c++17}"
CODEVIZ_FLAGS="-std=${CODEVIZ_STD} -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS"
export CODEVIZ_CXX CODEVIZ_STD CODEVIZ_FLAGS
case "${1:-}" in
    --print) echo "${CODEVIZ_CXX} ${CODEVIZ_FLAGS} main.cpp -o main" ;;
    --flags) echo "${CODEVIZ_FLAGS}" ;;
esac
