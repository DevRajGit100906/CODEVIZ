#pragma once
#include <cstdint>
namespace cvdb {
namespace sig {
constexpr int Trap = 5;
constexpr int Ill = 4;
constexpr int Abrt = 6;
constexpr int Fpe = 8;
constexpr int Segv = 11;
constexpr int Bus = 7;
}
// What the child was stopped by, in terms both ptrace and the Windows debug
// API can describe: a signal number plus the fault address when there is one.
struct StopInfo {
    uint64_t addr = 0;
    bool has_addr = false;
    bool int_div_zero = false;
    uint32_t native = 0;  // Windows exception code; unused on Linux
};
}
