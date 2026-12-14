#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "cvdb/memory.hpp"
#include "cvdb/registers.hpp"
namespace cvdb {
struct FuncInfo;
struct Var {
    std::string name;
    uint64_t addr = 0;
    bool has_addr = false;
    int type = -1;
    int ref_type = -1;
    std::string bytes;
};
struct UserFrame {
    const FuncInfo *fn = nullptr;
    uint64_t cfa = 0;
    uint64_t pc = 0;
    int line = 0;
    bool known_line = false;
    std::set<std::pair<std::string, int>> introduced;
    std::vector<Var> vars;
    struct Memo {
        bool valid = false;
        int line = 0;
        uint64_t lo = 0, hi = 0;
        std::string bytes;
        int frm = -1;
        int used = 0;
        bool starved = false;
        std::vector<std::pair<uint64_t, int>> sightings;
    } memo;
};
class Unwinder {
public:
    static uint64_t cfa(const Registers &r, uint64_t cfa_off = 16) { return r.bp() + cfa_off; }
    static uint64_t return_address(Memory &m, const Registers &r) { return m.u64(r.sp()); }
    void prune(uint64_t sp);
    bool push_if_new(const FuncInfo *fn, uint64_t cfa);
    UserFrame &top() { return frames.back(); }
    bool empty() const { return frames.empty(); }
    std::vector<UserFrame> frames;
};
}