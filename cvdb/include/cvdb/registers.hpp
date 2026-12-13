#pragma once
#include <sys/user.h>
#include <cstdint>
#include <string>
namespace cvdb {
struct Registers {
    user_regs_struct gp{};
    user_fpregs_struct fp{};
    bool have_fp = false;
    uint64_t pc() const { return gp.rip; }
    uint64_t sp() const { return gp.rsp; }
    uint64_t bp() const { return gp.rbp; }
    bool dwarf(int regno, uint64_t &out) const;
    std::string xmm(int i) const;
    std::string st0() const;
};
}
