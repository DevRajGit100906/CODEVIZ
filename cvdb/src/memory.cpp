#include "cvdb/memory.hpp"
#include <fcntl.h>
#include <sys/ptrace.h>
#include <sys/uio.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
namespace cvdb {
Memory::~Memory() {
    if (fd_ >= 0) close(fd_);
}
void Memory::attach(pid_t pid) {
    pid_ = pid;
    if (fd_ >= 0) close(fd_);
    fd_ = open(("/proc/" + std::to_string(pid) + "/mem").c_str(), O_RDWR | O_CLOEXEC);
    if (fd_ < 0) fd_ = open(("/proc/" + std::to_string(pid) + "/mem").c_str(), O_RDONLY | O_CLOEXEC);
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
    if (pid_ <= 0) return false;
    iovec local{out, n};
    iovec remote{reinterpret_cast<void *>(addr), n};
    ssize_t got = process_vm_readv(pid_, &local, 1, &remote, 1, 0);
    if (got == ssize_t(n)) return true;
    if (fd_ >= 0) {
        ssize_t r = pread(fd_, out, n, off_t(addr));
        if (r == ssize_t(n)) return true;
    }
    return false;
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
    const uint8_t *src = static_cast<const uint8_t *>(in);
    for (size_t i = 0; i < n;) {
        uint64_t word_addr = (addr + i) & ~uint64_t(7);
        errno = 0;
        long word = ptrace(PTRACE_PEEKDATA, pid_, reinterpret_cast<void *>(word_addr), nullptr);
        if (errno) return false;
        uint8_t buf[8];
        memcpy(buf, &word, 8);
        while (i < n && ((addr + i) & ~uint64_t(7)) == word_addr) {
            buf[(addr + i) - word_addr] = src[i];
            ++i;
        }
        memcpy(&word, buf, 8);
        if (ptrace(PTRACE_POKEDATA, pid_, reinterpret_cast<void *>(word_addr), reinterpret_cast<void *>(word)) != 0) return false;
    }
    pages_.erase(addr / PAGE);
    pages_.erase((addr + n) / PAGE);
    return true;
}
}
