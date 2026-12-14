#include "cvdb/process.hpp"
#include <windows.h>
#include <chrono>
#include <cstring>
#include <vector>
namespace cvdb {
namespace {
constexpr DWORD TRAP_FLAG = 0x100;
int signal_for(DWORD code) {
    switch (code) {
    case EXCEPTION_BREAKPOINT:
    case EXCEPTION_SINGLE_STEP: return sig::Trap;
    case EXCEPTION_ACCESS_VIOLATION:
    case EXCEPTION_IN_PAGE_ERROR: return sig::Segv;
    case EXCEPTION_STACK_OVERFLOW: return sig::Segv;
    case EXCEPTION_DATATYPE_MISALIGNMENT: return sig::Bus;
    case EXCEPTION_ILLEGAL_INSTRUCTION:
    case EXCEPTION_PRIV_INSTRUCTION: return sig::Ill;
    case EXCEPTION_INT_DIVIDE_BY_ZERO:
    case EXCEPTION_FLT_DIVIDE_BY_ZERO:
    case EXCEPTION_INT_OVERFLOW:
    case EXCEPTION_FLT_OVERFLOW:
    case EXCEPTION_FLT_UNDERFLOW:
    case EXCEPTION_FLT_INVALID_OPERATION: return sig::Fpe;
    default: return sig::Abrt;
    }
}
bool is_trap(DWORD code) { return code == EXCEPTION_BREAKPOINT || code == EXCEPTION_SINGLE_STEP; }
}
double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
Process::~Process() {
    kill();
    stop_reader();
    if (out_read_) CloseHandle(out_read_);
    if (thread_h_) CloseHandle(thread_h_);
    if (proc_h_) CloseHandle(proc_h_);
}
void Process::stop_reader() {
    stop_ = true;
    if (reader_.joinable()) reader_.join();
}
bool Process::spawn(const std::string &exe, const std::string &input_path, std::string &err) {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 20)) {
        err = "cannot create an output pipe";
        return false;
    }
    // The child must not inherit our end, or the pipe never reports EOF.
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE in = CreateFileA(input_path.empty() ? "NUL" : input_path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (in == INVALID_HANDLE_VALUE) {
        CloseHandle(rd);
        CloseHandle(wr);
        err = "cannot open the input file " + input_path;
        return false;
    }
    STARTUPINFOA si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi{};
    std::string cmd = "\"" + exe + "\"";
    std::vector<char> mutable_cmd(cmd.begin(), cmd.end());
    mutable_cmd.push_back('\0');
    BOOL ok = CreateProcessA(exe.c_str(), mutable_cmd.data(), nullptr, nullptr, TRUE,
                             DEBUG_ONLY_THIS_PROCESS | CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(in);
    CloseHandle(wr);
    if (!ok) {
        CloseHandle(rd);
        err = "cannot start " + exe;
        return false;
    }
    out_read_ = rd;
    proc_h_ = pi.hProcess;
    thread_h_ = pi.hThread;
    pid_ = int64_t(pi.dwProcessId);
    thread_id_ = pi.dwThreadId;
    alive_ = true;
    mem.attach(proc_h_);
    reader_ = std::thread([this] {
        char chunk[65536];
        while (!stop_) {
            DWORD avail = 0;
            if (!PeekNamedPipe(out_read_, nullptr, 0, nullptr, &avail, nullptr)) break;
            if (avail == 0) {
                Sleep(5);
                continue;
            }
            DWORD got = 0;
            if (!ReadFile(out_read_, chunk, DWORD(sizeof chunk) < avail ? DWORD(sizeof chunk) : avail, &got, nullptr) || got == 0) break;
            std::lock_guard<std::mutex> lk(mu_);
            buf_.append(chunk, size_t(got));
        }
    });
    // Run to the loader's initial breakpoint, which is where a freshly
    // ptraced child stops on Linux: loaded, but before any user code.
    Event e = wait_event();
    if (e.kind != Ev::Stopped || e.sig != sig::Trap) {
        err = "cannot start " + exe;
        return false;
    }
    return true;
}
Event Process::wait_event() {
    regs_valid_ = false;
    mem.clear();
    while (true) {
        DEBUG_EVENT de{};
        if (!WaitForDebugEvent(&de, INFINITE)) {
            alive_ = false;
            return {Ev::Exited, 0, 0};
        }
        switch (de.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT: {
            if (de.u.CreateProcessInfo.hFile) CloseHandle(de.u.CreateProcessInfo.hFile);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        }
        case LOAD_DLL_DEBUG_EVENT:
            if (de.u.LoadDll.hFile) CloseHandle(de.u.LoadDll.hFile);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        case EXIT_PROCESS_DEBUG_EVENT: {
            int code = int(de.u.ExitProcess.dwExitCode);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            alive_ = false;
            pending_event_ = false;
            return {Ev::Exited, 0, code};
        }
        case EXCEPTION_DEBUG_EVENT: {
            const EXCEPTION_RECORD &r = de.u.Exception.ExceptionRecord;
            last_stop_ = StopInfo{};
            last_stop_.native = uint32_t(r.ExceptionCode);
            if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) {
                if (r.NumberParameters >= 2) {
                    last_stop_.addr = uint64_t(r.ExceptionInformation[1]);
                    last_stop_.has_addr = true;
                }
            }
            last_stop_.int_div_zero = r.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO;
            pending_event_ = true;
            continue_status_ = is_trap(r.ExceptionCode) ? DBG_CONTINUE : DBG_EXCEPTION_NOT_HANDLED;
            thread_id_ = de.dwThreadId;
            return {Ev::Stopped, signal_for(r.ExceptionCode), 0};
        }
        default:
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        }
    }
}
Event Process::step() {
    if (!alive_) return {Ev::Exited, 0, 0};
    HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, thread_id_);
    if (!th) th = static_cast<HANDLE>(thread_h_);
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_CONTROL;
    if (GetThreadContext(th, &ctx)) {
        ctx.EFlags |= TRAP_FLAG;
        SetThreadContext(th, &ctx);
    }
    if (th != static_cast<HANDLE>(thread_h_)) CloseHandle(th);
    if (pending_event_) {
        pending_event_ = false;
        ContinueDebugEvent(DWORD(pid_), thread_id_, continue_status_);
    }
    return wait_event();
}
Event Process::cont(double deadline) {
    if (!alive_) return {Ev::Exited, 0, 0};
    if (deadline > 0 && now_seconds() >= deadline) return {Ev::TimedOut, 0, 0};
    if (pending_event_) {
        pending_event_ = false;
        ContinueDebugEvent(DWORD(pid_), thread_id_, continue_status_);
    }
    regs_valid_ = false;
    mem.clear();
    if (deadline <= 0) return wait_event();
    // Poll so a runaway program can be cut off at the deadline.
    while (true) {
        double left = deadline - now_seconds();
        if (left <= 0) return {Ev::TimedOut, 0, 0};
        DWORD ms = left > 1.0 ? 1000 : DWORD(left * 1000) + 1;
        DEBUG_EVENT de{};
        if (!WaitForDebugEvent(&de, ms)) {
            if (GetLastError() == ERROR_SEM_TIMEOUT) continue;
            alive_ = false;
            return {Ev::Exited, 0, 0};
        }
        switch (de.dwDebugEventCode) {
        case CREATE_PROCESS_DEBUG_EVENT:
            if (de.u.CreateProcessInfo.hFile) CloseHandle(de.u.CreateProcessInfo.hFile);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        case LOAD_DLL_DEBUG_EVENT:
            if (de.u.LoadDll.hFile) CloseHandle(de.u.LoadDll.hFile);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        case EXIT_PROCESS_DEBUG_EVENT: {
            int code = int(de.u.ExitProcess.dwExitCode);
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            alive_ = false;
            pending_event_ = false;
            return {Ev::Exited, 0, code};
        }
        case EXCEPTION_DEBUG_EVENT: {
            const EXCEPTION_RECORD &r = de.u.Exception.ExceptionRecord;
            last_stop_ = StopInfo{};
            last_stop_.native = uint32_t(r.ExceptionCode);
            if (r.ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) {
                if (r.NumberParameters >= 2) {
                    last_stop_.addr = uint64_t(r.ExceptionInformation[1]);
                    last_stop_.has_addr = true;
                }
            }
            last_stop_.int_div_zero = r.ExceptionCode == EXCEPTION_INT_DIVIDE_BY_ZERO;
            pending_event_ = true;
            continue_status_ = is_trap(r.ExceptionCode) ? DBG_CONTINUE : DBG_EXCEPTION_NOT_HANDLED;
            thread_id_ = de.dwThreadId;
            return {Ev::Stopped, signal_for(r.ExceptionCode), 0};
        }
        default:
            ContinueDebugEvent(de.dwProcessId, de.dwThreadId, DBG_CONTINUE);
            continue;
        }
    }
}
Registers &Process::regs() {
    if (!regs_valid_ && alive_) {
        HANDLE th = OpenThread(THREAD_GET_CONTEXT, FALSE, thread_id_);
        if (!th) th = static_cast<HANDLE>(thread_h_);
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_FULL | CONTEXT_FLOATING_POINT;
        if (GetThreadContext(th, &ctx)) {
            GpRegs &g = regs_.gp;
            g.rax = ctx.Rax;
            g.rbx = ctx.Rbx;
            g.rcx = ctx.Rcx;
            g.rdx = ctx.Rdx;
            g.rsi = ctx.Rsi;
            g.rdi = ctx.Rdi;
            g.rbp = ctx.Rbp;
            g.rsp = ctx.Rsp;
            g.r8 = ctx.R8;
            g.r9 = ctx.R9;
            g.r10 = ctx.R10;
            g.r11 = ctx.R11;
            g.r12 = ctx.R12;
            g.r13 = ctx.R13;
            g.r14 = ctx.R14;
            g.r15 = ctx.R15;
            g.rip = ctx.Rip;
            g.eflags = ctx.EFlags;
            memcpy(regs_.fp.xmm_space, ctx.FltSave.XmmRegisters, sizeof regs_.fp.xmm_space);
            memcpy(regs_.fp.st_space, ctx.FltSave.FloatRegisters, sizeof regs_.fp.st_space);
            regs_.have_fp = true;
            regs_valid_ = true;
        }
        if (th != static_cast<HANDLE>(thread_h_)) CloseHandle(th);
    }
    return regs_;
}
void Process::set_pc(uint64_t pc) {
    Registers &r = regs();
    r.gp.rip = pc;
    HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT, FALSE, thread_id_);
    if (!th) th = static_cast<HANDLE>(thread_h_);
    CONTEXT ctx{};
    ctx.ContextFlags = CONTEXT_CONTROL;
    if (GetThreadContext(th, &ctx)) {
        ctx.Rip = pc;
        SetThreadContext(th, &ctx);
    }
    if (th != static_cast<HANDLE>(thread_h_)) CloseHandle(th);
}
StopInfo Process::stop_info() { return last_stop_; }
void Process::kill() {
    if (alive_ && proc_h_) {
        TerminateProcess(proc_h_, 137);
        if (pending_event_) {
            pending_event_ = false;
            ContinueDebugEvent(DWORD(pid_), thread_id_, DBG_CONTINUE);
        }
        WaitForSingleObject(proc_h_, 2000);
        alive_ = false;
    }
}
size_t Process::pending_output() {
    std::lock_guard<std::mutex> lk(mu_);
    return buf_.size();
}
std::string Process::take_output() {
    std::lock_guard<std::mutex> lk(mu_);
    char chunk[65536];
    while (out_read_) {
        DWORD avail = 0;
        if (!PeekNamedPipe(out_read_, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) break;
        DWORD got = 0;
        if (!ReadFile(out_read_, chunk, DWORD(sizeof chunk) < avail ? DWORD(sizeof chunk) : avail, &got, nullptr) || got == 0) break;
        buf_.append(chunk, size_t(got));
    }
    std::string out;
    out.swap(buf_);
    return out;
}
}
