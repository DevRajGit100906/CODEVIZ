// Counting words with std::map, then the same keys in an unordered_map
// and a set.
// Exercises: key-value pairs, map kept in sorted order, a set of keys,
// a pair returned from insert.
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

int main() {
    std::vector<std::string> words = {
        "the", "quick", "brown", "fox", "the", "lazy", "dog", "the", "fox"};

    std::map<std::string, int> counts;
    for (size_t i = 0; i < words.size(); ++i)
        counts[words[i]] += 1;

    int distinct = static_cast<int>(counts.size());
    int the_count = counts["the"];

    std::string most_common;
    int best = 0;
    for (std::map<std::string, int>::iterator it = counts.begin();
         it != counts.end(); ++it) {
        if (it->second > best) {
            best = it->second;
            most_common = it->first;
        }
    }

    std::unordered_map<std::string, int> lengths;
    for (size_t i = 0; i < words.size(); ++i)
        lengths[words[i]] = static_cast<int>(words[i].size());

    std::set<std::string> unique_words(words.begin(), words.end());
    bool had_fox = unique_words.count("fox") > 0;

    printf("distinct=%d the=%d most_common=%s best=%d unique=%zu fox=%d\n",
           distinct, the_count, most_common.c_str(), best,
           unique_words.size(), had_fox ? 1 : 0);
    return 0;
}
