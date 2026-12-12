// std::vector grown by push_back in a loop, so capacity jumps as it
// reallocates. Then erase and a nested vector.
// Exercises: size against spare capacity, elements moving when the
// vector reallocates, a vector of vectors.
#include <cstdio>
#include <vector>

int main() {
    std::vector<int> v;
    for (int i = 1; i <= 9; ++i)
        v.push_back(i * i);

    size_t size_after_fill = v.size();
    size_t capacity_after_fill = v.capacity();

    v.erase(v.begin() + 2);
    v.insert(v.begin(), 0);

    int total = 0;
    for (size_t i = 0; i < v.size(); ++i)
        total += v[i];

    std::vector<std::vector<int>> rows;
    for (int r = 0; r < 3; ++r) {
        std::vector<int> row;
        for (int c = 0; c < 3; ++c)
            row.push_back(r * 3 + c);
        rows.push_back(row);
    }

    int corner = rows[2][2];

    v.clear();
    bool empty_now = v.empty();

    printf("size=%zu capacity=%zu total=%d corner=%d empty=%d\n",
           size_after_fill, capacity_after_fill, total, corner,
           empty_now ? 1 : 0);
    return 0;
}
