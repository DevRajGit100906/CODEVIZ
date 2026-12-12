// Loops and arrays: a 1-D array walked twice, then a small 2-D grid.
// Exercises: indexed cells, 2-D grids, values changing between steps.
#include <cstdio>

int sum_of(const int a[], int n) {
    int total = 0;
    for (int i = 0; i < n; ++i)
        total += a[i];
    return total;
}

int main() {
    int a[6] = {4, 8, 15, 16, 23, 42};

    int largest = a[0];
    for (int i = 1; i < 6; ++i)
        if (a[i] > largest)
            largest = a[i];

    int total = sum_of(a, 6);

    int grid[3][4];
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c)
            grid[r][c] = (r + 1) * (c + 1);

    int diagonal = 0;
    for (int i = 0; i < 3; ++i)
        diagonal += grid[i][i];

    printf("largest=%d total=%d diagonal=%d\n", largest, total, diagonal);
    return 0;
}
