#include "cvdb/heap_tracker.hpp"
#include <algorithm>
namespace cvdb {
void HeapTracker::alloc(uint64_t addr, uint64_t size) {
    if (addr == 0) return;
    for (auto &b : blocks)
        if (b.addr == addr) {
            b.size = size;
            b.type = -1;
            return;
        }
    if (blocks.size() >= limit_) {
        ++omitted;
        return;
    }
    blocks.push_back({addr, size, -1});
}
void HeapTracker::free(uint64_t addr) {
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [&](const HeapBlock &b) { return b.addr == addr; }), blocks.end());
}
}
