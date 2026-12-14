#include "cvdb/registers.hpp"
#include <cstring>
namespace cvdb {
bool Registers::dwarf(int regno, uint64_t &out) const {
    switch (regno) {
    case 0: out = gp.rax; return true;
    case 1: out = gp.rdx; return true;
    case 2: out = gp.rcx; return true;
    case 3: out = gp.rbx; return true;
    case 4: out = gp.rsi; return true;
    case 5: out = gp.rdi; return true;
    case 6: out = gp.rbp; return true;
    case 7: out = gp.rsp; return true;
    case 8: out = gp.r8; return true;
    case 9: out = gp.r9; return true;
    case 10: out = gp.r10; return true;
    case 11: out = gp.r11; return true;
    case 12: out = gp.r12; return true;
    case 13: out = gp.r13; return true;
    case 14: out = gp.r14; return true;
    case 15: out = gp.r15; return true;
    case 16: out = gp.rip; return true;
    default: return false;
    }
}
uint64_t Registers::arg(int i) const {
#ifdef _WIN32
    switch (i) {
    case 0: return gp.rcx;
    case 1: return gp.rdx;
    case 2: return gp.r8;
    case 3: return gp.r9;
    default: return 0;
    }
#else
    switch (i) {
    case 0: return gp.rdi;
    case 1: return gp.rsi;
    case 2: return gp.rdx;
    case 3: return gp.rcx;
    case 4: return gp.r8;
    case 5: return gp.r9;
    default: return 0;
    }
#endif
}
std::string Registers::xmm(int i) const {
    std::string s(16, '\0');
    if (have_fp && i >= 0 && i < 16) memcpy(&s[0], reinterpret_cast<const char *>(fp.xmm_space) + 16 * i, 16);
    return s;
}
std::string Registers::st0() const {
    std::string s(16, '\0');
    if (have_fp) memcpy(&s[0], reinterpret_cast<const char *>(fp.st_space), 10);
    return s;
}
}
