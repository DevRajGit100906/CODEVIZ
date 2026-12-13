#pragma once
#include <cstdint>
#include <map>
#include <set>
#include "cvdb/process.hpp"
namespace cvdb {
class Breakpoints {
public:
    explicit Breakpoints(Process &p) : p_(p) {}
    bool insert(const std::set<uint64_t> &addrs);
    void remove_all();
    bool hit(uint64_t addr) const { return saved_.count(addr) != 0; }
    bool any() const { return !saved_.empty(); }
private:
    Process &p_;
    std::map<uint64_t, uint8_t> saved_;
};
}
