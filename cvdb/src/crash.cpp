#include "cvdb/crash.hpp"
#include <cstdlib>
#include "cvdb/trace_writer.hpp"
namespace cvdb {
std::string signal_name(int sig) {
    switch (sig) {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGABRT: return "SIGABRT";
    case SIGTRAP: return "SIGTRAP";
    case SIGPIPE: return "SIGPIPE";
    case SIGKILL: return "SIGKILL";
    case SIGTERM: return "SIGTERM";
    case SIGINT: return "SIGINT";
    case SIGHUP: return "SIGHUP";
    case SIGALRM: return "SIGALRM";
    case SIGUSR1: return "SIGUSR1";
    case SIGUSR2: return "SIGUSR2";
    case SIGCHLD: return "SIGCHLD";
    case SIGSYS: return "SIGSYS";
    case SIGXCPU: return "SIGXCPU";
    case SIGXFSZ: return "SIGXFSZ";
    default: return "SIG" + std::to_string(sig);
    }
}
CrashInfo classify_crash(int sig, const siginfo_t &si, bool newest_is_user, bool assert_seen, uint64_t sp) {
    CrashInfo c;
    if (sig == SIGSEGV || sig == SIGBUS) {
        c.has_addr = true;
        c.addr = reinterpret_cast<uint64_t>(si.si_addr);
    }
    if (sig == SIGILL && newest_is_user) {
        c.kind = "out_of_bounds";
        c.msg = "array index out of bounds";
    } else if (sig == SIGABRT && assert_seen) {
        c.kind = "out_of_bounds";
        c.msg = "standard library bounds check failed";
    } else if (sig == SIGFPE && si.si_code == FPE_INTDIV) {
        c.kind = "div_by_zero";
        c.msg = "integer division by zero";
    } else if ((sig == SIGSEGV || sig == SIGBUS) && c.addr < 65536) {
        c.kind = "null_deref";
        c.msg = "memory access through a null pointer";
    } else if (sig == SIGSEGV && (c.addr > sp ? c.addr - sp : sp - c.addr) <= 65536) {
        c.kind = "stack_overflow";
        c.msg = "stack overflow";
    } else {
        c.kind = "other";
        c.msg = signal_name(sig) + (c.has_addr ? " at " + hex_addr(c.addr) : "");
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
