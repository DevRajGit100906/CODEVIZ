#include "cvdb/crash.hpp"
#include <cstdlib>
#include "cvdb/trace_writer.hpp"
namespace cvdb {
namespace {
// Numbered as on Linux x86-64. The Windows backend reports the same numbers
// so a crash reads the same whichever side produced it.
struct Named {
    int sig;
    const char *name;
};
const Named NAMES[] = {{1, "SIGHUP"},  {2, "SIGINT"},  {3, "SIGQUIT"}, {4, "SIGILL"},  {5, "SIGTRAP"},
                       {6, "SIGABRT"}, {7, "SIGBUS"},  {8, "SIGFPE"},  {9, "SIGKILL"}, {10, "SIGUSR1"},
                       {11, "SIGSEGV"},{12, "SIGUSR2"},{13, "SIGPIPE"},{14, "SIGALRM"},{15, "SIGTERM"},
                       {17, "SIGCHLD"},{24, "SIGXCPU"},{25, "SIGXFSZ"},{31, "SIGSYS"}};
std::string native_name(uint32_t code) {
    switch (code) {
    case 0xc0000005u: return "access violation";
    case 0xc000001du: return "illegal instruction";
    case 0xc0000094u: return "integer division by zero";
    case 0xc000008eu: return "floating-point division by zero";
    case 0xc00000fdu: return "stack overflow";
    case 0xc0000096u: return "privileged instruction";
    case 0xc0000409u: return "stack buffer overrun";
    case 0xc0000374u: return "heap corruption";
    default: return {};
    }
}
}
std::string signal_name(int sig) {
    for (const Named &n : NAMES)
        if (n.sig == sig) return n.name;
    return "SIG" + std::to_string(sig);
}
CrashInfo classify_crash(int sig, const StopInfo &si, bool newest_is_user, bool assert_seen, uint64_t sp) {
    CrashInfo c;
    if (sig == sig::Segv || sig == sig::Bus) {
        c.has_addr = si.has_addr;
        c.addr = si.addr;
    }
    if (sig == sig::Ill && newest_is_user) {
        c.kind = "out_of_bounds";
        c.msg = "array index out of bounds";
    } else if (sig == sig::Abrt && assert_seen) {
        c.kind = "out_of_bounds";
        c.msg = "standard library bounds check failed";
    } else if (sig == sig::Fpe && si.int_div_zero) {
        c.kind = "div_by_zero";
        c.msg = "integer division by zero";
    } else if (si.native == 0xc00000fdu) {
        c.kind = "stack_overflow";
        c.msg = "stack overflow";
    } else if ((sig == sig::Segv || sig == sig::Bus) && c.has_addr && c.addr < 65536) {
        c.kind = "null_deref";
        c.msg = "memory access through a null pointer";
    } else if (sig == sig::Segv && c.has_addr && (c.addr > sp ? c.addr - sp : sp - c.addr) <= 65536) {
        c.kind = "stack_overflow";
        c.msg = "stack overflow";
    } else {
        c.kind = "other";
        std::string nat = native_name(si.native);
        c.msg = (nat.empty() ? signal_name(sig) : nat) + (c.has_addr ? " at " + hex_addr(c.addr) : "");
    }
    return c;
}
std::string CrashInfo::json() const {
    std::string s = "{\"kind\":" + json_str(kind);
    if (has_addr) s += ",\"addr\":" + json_str(hex_addr(addr));
    s += ",\"msg\":" + json_str(msg) + "}";
    return s;
}
}
