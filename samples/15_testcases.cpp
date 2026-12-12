// A CodeChef-style program: read T test cases from stdin and answer
// each one. This is the shape most competitive solutions have.
// Exercises: input read step by step, output building up as it goes,
// the same code path repeated with different values.
#include <algorithm>
#include <iostream>
#include <vector>

int main() {
    int t;
    if (!(std::cin >> t))
        return 0;

    while (t--) {
        int n;
        std::cin >> n;

        std::vector<int> a(n);
        for (int i = 0; i < n; ++i)
            std::cin >> a[i];

        long long total = 0;
        int largest = a[0];
        int smallest = a[0];

        for (int i = 0; i < n; ++i) {
            total += a[i];
            if (a[i] > largest)
                largest = a[i];
            if (a[i] < smallest)
                smallest = a[i];
        }

        std::sort(a.begin(), a.end());
        int median = a[n / 2];

        std::cout << total << " " << largest << " " << smallest << " "
                  << median << "\n";
    }

    return 0;
}
