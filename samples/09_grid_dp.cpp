// A 2-D dynamic programming table: smallest path sum from the top-left
// to the bottom-right of a grid, moving only right or down.
// Exercises: a 2-D grid filling in cell by cell, two tables side by
// side, a value read from the cell above and the cell to the left.
#include <cstdio>
#include <vector>

int main() {
    const int rows = 4;
    const int cols = 5;

    int cost[rows][cols] = {
        {1, 3, 1, 2, 9},
        {1, 5, 1, 3, 2},
        {4, 2, 1, 8, 1},
        {7, 6, 3, 2, 1},
    };

    std::vector<std::vector<int>> best(rows, std::vector<int>(cols, 0));

    best[0][0] = cost[0][0];

    for (int c = 1; c < cols; ++c)
        best[0][c] = best[0][c - 1] + cost[0][c];

    for (int r = 1; r < rows; ++r)
        best[r][0] = best[r - 1][0] + cost[r][0];

    for (int r = 1; r < rows; ++r) {
        for (int c = 1; c < cols; ++c) {
            int from_above = best[r - 1][c];
            int from_left = best[r][c - 1];
            int smaller = from_above < from_left ? from_above : from_left;
            best[r][c] = smaller + cost[r][c];
        }
    }

    int answer = best[rows - 1][cols - 1];
    printf("best path sum = %d\n", answer);
    return 0;
}
