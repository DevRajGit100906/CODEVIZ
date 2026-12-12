// CRASHES OR CORRUPTS ON PURPOSE: writes past the end of an array.
// Expected: a red banner saying out of bounds. The loop uses <= where
// it should use <, so it touches one element too many -- the classic
// off-by-one.
#include <cstdio>

int main() {
    const int n = 5;
    int small[n] = {1, 2, 3, 4, 5};
    int guard = 1234;

    int total = 0;
    // Bug: i == n is one past the last valid index.
    for (int i = 0; i <= n; ++i) {
        total += small[i];
        small[i] = small[i] * 2;
    }

    // A much larger overrun, far enough to leave the stack frame.
    int *wild = small;
    for (int i = 0; i < 100000; ++i)
        wild[i] = i;

    printf("total=%d guard=%d\n", total, guard);
    return 0;
}
