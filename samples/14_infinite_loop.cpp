// RUNS FOREVER ON PURPOSE: the loop counter never reaches the end.
// Expected: recording stops at the step limit, and the last step says
// so rather than reporting a crash.
#include <cstdio>

int main() {
    int i = 0;
    long long spins = 0;

    // Bug: i is reset inside the loop, so the condition never fails.
    while (i < 10) {
        spins += 1;
        i += 1;
        if (i == 10)
            i = 0;
    }

    printf("unreachable: %lld\n", spins);
    return 0;
}
