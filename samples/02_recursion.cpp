// Recursion: factorial builds a deep stack and unwinds; fibonacci
// branches into two calls per level.
// Exercises: one stack frame per call, the newest call highlighted.
#include <cstdio>

long long factorial(int n) {
    if (n <= 1)
        return 1;
    return n * factorial(n - 1);
}

int fibonacci(int n) {
    if (n < 2)
        return n;
    int left = fibonacci(n - 1);
    int right = fibonacci(n - 2);
    return left + right;
}

int main() {
    long long f = factorial(6);
    int fib = fibonacci(7);
    printf("factorial=%lld fibonacci=%d\n", f, fib);
    return 0;
}
