// Editing std::string in place: append, insert, erase, replace, reverse.
// Exercises: a string shown as characters with its size, characters
// shifting when something is inserted in the middle.
#include <cstdio>
#include <string>

std::string reversed(const std::string &s) {
    std::string out;
    for (int i = static_cast<int>(s.size()) - 1; i >= 0; --i)
        out += s[i];
    return out;
}

int vowels_in(const std::string &s) {
    int count = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u')
            ++count;
    }
    return count;
}

int main() {
    std::string s = "visual";

    s += "ize";
    s.insert(0, "re");
    size_t where = s.find("al");
    s.replace(where, 2, "AL");
    s.erase(0, 2);

    std::string back = reversed(s);
    int v = vowels_in(s);

    bool palindrome = (s == back);

    printf("s=%s reversed=%s vowels=%d palindrome=%d len=%zu\n",
           s.c_str(), back.c_str(), v, palindrome ? 1 : 0, s.size());
    return 0;
}
