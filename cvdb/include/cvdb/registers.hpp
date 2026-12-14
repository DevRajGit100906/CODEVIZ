#pragma once
#include <cstdint>
#include <cstring>
#include <string>
namespace cvdb {
struct GpRegs {
    uint64_t rax = 0, rbx = 0, rcx = 0, rdx = 0, rsi = 0, rdi = 0, rbp = 0, rsp = 0;
    uint64_t r8 = 0, r9 = 0, r10 = 0, r11 = 0, r12 = 0, r13 = 0, r14 = 0, r15 = 0;
    uint64_t rip = 0, eflags = 0;
};
struct FpRegs {
    uint8_t st_space[128] = {};
    uint8_t xmm_space[256] = {};
};
struct Registers {
    GpRegs gp{};
    FpRegs fp{};
    bool have_fp = false;
    uint64_t pc() const { return gp.rip; }
    uint64_t sp() const { return gp.rsp; }
    uint64_t bp() const { return gp.rbp; }
    bool dwarf(int regno, uint64_t &out) const;
    // Integer argument i of the platform's calling convention.
    uint64_t arg(int i) const;
    std::string xmm(int i) const;
    std::string st0() const;
};
}
