// CRASHES ON PURPOSE: recursion with no base case that is ever reached,
// so the stack runs out.
// Expected: the step limit comes first, so an amber banner that adds "the stack was still growing: likely unbounded recursion" (docs/decisions.md 3.3), above a very tall stack.
#include <cstdio>

int depth_reached = 0;

int countdown(int n) {
    depth_reached = n;
    int padding[64];
    padding[0] = n;
    // Bug: n never reaches the base case because it grows instead.
    if (n == 0)
        return 0;
    return padding[0] + countdown(n + 1);
}

int main() {
    printf("starting\n");
    int result = countdown(1);
    printf("unreachable: %d depth=%d\n", result, depth_reached);
    return 0;
}
