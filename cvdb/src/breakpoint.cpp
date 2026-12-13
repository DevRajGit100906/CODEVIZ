#include "cvdb/breakpoint.hpp"
namespace cvdb {
bool Breakpoints::insert(const std::set<uint64_t> &addrs) {
    bool ok = true;
    for (uint64_t a : addrs) {
        if (saved_.count(a)) continue;
        uint8_t orig;
        if (!p_.mem.read(a, &orig, 1)) {
            ok = false;
            continue;
        }
        uint8_t trap = 0xcc;
        if (!p_.mem.poke(a, &trap, 1)) {
            ok = false;
            continue;
        }
        saved_[a] = orig;
    }
    return ok;
}
void Breakpoints::remove_all() {
    if (p_.alive())
        for (auto &kv : saved_) p_.mem.poke(kv.first, &kv.second, 1);
    saved_.clear();
}
}
