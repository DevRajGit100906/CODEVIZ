// Swapping through pointers, and a pointer walked along an array.
// Exercises: arrows from a pointer to what it points at, null as a
// special case, values changing behind a pointer.
#include <cstdio>

void swap_ints(int *x, int *y) {
    int held = *x;
    *x = *y;
    *y = held;
}

int main() {
    int a = 3;
    int b = 9;

    int *pa = &a;
    int *pb = &b;
    swap_ints(pa, pb);

    int values[4] = {10, 20, 30, 40};
    int *cursor = values;
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        total += *cursor;
        ++cursor;
    }

    int *nothing = nullptr;
    bool is_null = (nothing == nullptr);

    printf("a=%d b=%d total=%d is_null=%d\n", a, b, total, is_null ? 1 : 0);
    return 0;
}
