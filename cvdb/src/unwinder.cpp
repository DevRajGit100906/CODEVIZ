#include "cvdb/unwinder.hpp"
namespace cvdb {
void Unwinder::prune(uint64_t sp) {
    while (!frames.empty() && frames.back().cfa <= sp) frames.pop_back();
}
bool Unwinder::push_if_new(const FuncInfo *fn, uint64_t cfa) {
    if (!frames.empty() && frames.back().cfa == cfa && frames.back().fn == fn) return false;
    while (!frames.empty() && frames.back().cfa <= cfa) frames.pop_back();
    UserFrame f;
    f.fn = fn;
    f.cfa = cfa;
    frames.push_back(std::move(f));
    return true;
}
}
