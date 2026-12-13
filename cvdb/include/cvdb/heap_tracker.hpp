#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>
namespace cvdb {
struct HeapBlock {
    uint64_t addr = 0;
    uint64_t size = 0;
    int type = -1;
};
class HeapTracker {
public:
    explicit HeapTracker(size_t limit) : limit_(limit) {}
    void alloc(uint64_t addr, uint64_t size);
    void free(uint64_t addr);
    std::vector<HeapBlock> blocks;
    size_t omitted = 0;
private:
    size_t limit_;
};
}
