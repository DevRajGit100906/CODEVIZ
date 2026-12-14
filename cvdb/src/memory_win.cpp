#include "cvdb/memory.hpp"
#include <windows.h>
#include <algorithm>
#include <cstring>
namespace cvdb {
Memory::~Memory() = default;
void Memory::attach(void *process_handle) {
    proc_ = process_handle;
    clear();
}
void Memory::clear() { pages_.clear(); }
void Memory::overlay(uint64_t base, const std::string &data) {
    ov_base_ = base;
    ov_ = data;
}
void Memory::clear_overlay() {
    ov_base_ = 0;
    ov_.clear();
}
bool Memory::raw(uint64_t addr, void *out, size_t n) {
    if (n == 0) return true;
    if (!proc_) return false;
    SIZE_T got = 0;
    if (!ReadProcessMemory(proc_, reinterpret_cast<LPCVOID>(addr), out, n, &got)) return false;
    return got == n;
}
bool Memory::read(uint64_t addr, void *out, size_t n) {
    if (n == 0) return true;
    if (!ov_.empty() && addr >= ov_base_ && addr + n <= ov_base_ + ov_.size()) {
        memcpy(out, ov_.data() + (addr - ov_base_), n);
        return true;
    }
    if (addr + n < addr) return false;
    uint64_t first = addr / PAGE, last = (addr + n - 1) / PAGE;
    if (last - first > 64) return raw(addr, out, n);
    uint64_t p = first;
    while (p <= last) {
        if (pages_.count(p)) {
            ++p;
            continue;
        }
        uint64_t q = p;
        while (q + 1 <= last && !pages_.count(q + 1)) ++q;
        std::string blob((q - p + 1) * PAGE, '\0');
        if (raw(p * PAGE, &blob[0], blob.size())) {
            for (uint64_t k = p; k <= q; ++k) pages_[k] = std::make_shared<std::string>(blob.substr((k - p) * PAGE, PAGE));
        } else {
            for (uint64_t k = p; k <= q; ++k) {
                auto page = std::make_shared<std::string>(PAGE, '\0');
                if (!raw(k * PAGE, &(*page)[0], PAGE)) page->clear();
                pages_[k] = page;
            }
        }
        p = q + 1;
    }
    char *dst = static_cast<char *>(out);
    uint64_t at = addr;
    size_t left = n;
    while (left) {
        auto &page = pages_[at / PAGE];
        if (page->empty()) return false;
        size_t off = at % PAGE;
        size_t take = std::min<size_t>(left, PAGE - off);
        memcpy(dst, page->data() + off, take);
        dst += take;
        at += take;
        left -= take;
    }
    return true;
}
std::string Memory::bytes(uint64_t addr, size_t n) {
    std::string s(n, '\0');
    if (n && !read(addr, &s[0], n)) throw MemoryError("cannot read memory");
    return s;
}
uint64_t Memory::u64(uint64_t addr) {
    uint64_t v = 0;
    if (!read(addr, &v, 8)) throw MemoryError("cannot read memory");
    return v;
}
bool Memory::poke(uint64_t addr, const void *in, size_t n) {
    if (!proc_ || n == 0) return n == 0;
    // Breakpoints land in read-execute pages, so the protection has to come
    // down for the write and go straight back afterwards.
    DWORD old = 0;
    bool unlocked = VirtualProtectEx(proc_, reinterpret_cast<LPVOID>(addr), n, PAGE_EXECUTE_READWRITE, &old) != 0;
    SIZE_T put = 0;
    bool ok = WriteProcessMemory(proc_, reinterpret_cast<LPVOID>(addr), in, n, &put) != 0 && put == n;
    if (ok) FlushInstructionCache(proc_, reinterpret_cast<LPCVOID>(addr), n);
    if (unlocked) {
        DWORD back = 0;
        VirtualProtectEx(proc_, reinterpret_cast<LPVOID>(addr), n, old, &back);
    }
    pages_.erase(addr / PAGE);
    pages_.erase((addr + n) / PAGE);
    return ok;
}
}
