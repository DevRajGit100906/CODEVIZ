#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
namespace cvdb {
struct MemoryError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
class Memory {
public:
    ~Memory();
#ifdef _WIN32
    void attach(void *process_handle);
#else
    void attach(int pid);
#endif
    void clear();
    bool read(uint64_t addr, void *out, size_t n);
    std::string bytes(uint64_t addr, size_t n);
    uint64_t u64(uint64_t addr);
    bool poke(uint64_t addr, const void *in, size_t n);
    void overlay(uint64_t base, const std::string &data);
    void clear_overlay();
    static constexpr uint64_t OVERLAY = 0xffff800000000000ull;
private:
    bool raw(uint64_t addr, void *out, size_t n);
    static constexpr uint64_t PAGE = 4096;
#ifdef _WIN32
    void *proc_ = nullptr;
#else
    int pid_ = -1;
    int fd_ = -1;
#endif
    std::unordered_map<uint64_t, std::shared_ptr<std::string>> pages_;
    uint64_t ov_base_ = 0;
    std::string ov_;
};
}
