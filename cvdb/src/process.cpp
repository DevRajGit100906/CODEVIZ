#include "cvdb/process.hpp"
#include <fcntl.h>
#include <poll.h>
#include <sys/personality.h>
#include <sys/ptrace.h>
#include <sys/time.h>
#include <sys/user.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <vector>
extern char **environ;
namespace cvdb {
namespace {
void on_alarm(int) {}
void install_alarm() {
    static bool done = false;
    if (done) return;
    done = true;
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_alarm;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGALRM, &sa, nullptr);
}
void arm(double seconds) {
    itimerval it;
    memset(&it, 0, sizeof it);
    if (seconds > 0) {
        it.it_value.tv_sec = time_t(seconds);
        it.it_value.tv_usec = suseconds_t((seconds - double(it.it_value.tv_sec)) * 1e6);
        if (it.it_value.tv_sec == 0 && it.it_value.tv_usec == 0) it.it_value.tv_usec = 1;
    }
    setitimer(ITIMER_REAL, &it, nullptr);
}
}
double now_seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}
Process::~Process() {
    kill();
    stop_reader();
    if (master_ >= 0) close(master_);
    if (slave_ >= 0) close(slave_);
}
void Process::stop_reader() {
    stop_ = true;
    if (reader_.joinable()) reader_.join();
}
bool Process::spawn(const std::string &exe, const std::string &input_path, std::string &err) {
    install_alarm();
    master_ = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
    if (master_ < 0 || grantpt(master_) != 0 || unlockpt(master_) != 0) {
        err = "cannot create a pseudo-terminal";
        return false;
    }
    const char *sn = ptsname(master_);
    slave_ = sn ? open(sn, O_RDWR | O_NOCTTY | O_CLOEXEC) : -1;
    if (slave_ < 0) {
        err = "cannot open the pseudo-terminal";
        return false;
    }
    termios t;
    if (tcgetattr(slave_, &t) == 0) {
        cfmakeraw(&t);
        tcsetattr(slave_, TCSANOW, &t);
    }
    int in = open(input_path.empty() ? "/dev/null" : input_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (in < 0) {
        err = "cannot open the input file " + input_path;
        return false;
    }
    pid_t pid = fork();
    if (pid < 0) {
        err = "fork failed";
        close(in);
        return false;
    }
    if (pid == 0) {
        ptrace(PTRACE_TRACEME, 0, nullptr, nullptr);
        personality(ADDR_NO_RANDOMIZE);
        dup2(in, 0);
        dup2(slave_, 1);
        dup2(slave_, 2);
        unsetenv("LINES");
        unsetenv("COLUMNS");
        std::vector<std::string> drop;
        for (char **e = environ; e && *e; ++e)
            if (std::strncmp(*e, "CPI_", 4) == 0) drop.push_back(std::string(*e).substr(0, std::string(*e).find('=')));
        for (auto &d : drop) unsetenv(d.c_str());
        char *argv[] = {const_cast<char *>(exe.c_str()), nullptr};
        execv(exe.c_str(), argv);
        _exit(127);
    }
    close(in);
    pid_ = pid;
    alive_ = true;
    Event e = wait_event();
    if (e.kind != Ev::Stopped || e.sig != SIGTRAP) {
        err = "cannot start " + exe;
        return false;
    }
    ptrace(PTRACE_SETOPTIONS, pid_t(pid_), nullptr, reinterpret_cast<void *>(long(PTRACE_O_EXITKILL)));
    mem.attach(int(pid_));
    int fl = fcntl(master_, F_GETFL);
    fcntl(master_, F_SETFL, fl | O_NONBLOCK);
    sigset_t block, old;
    sigemptyset(&block);
    sigaddset(&block, SIGALRM);
    pthread_sigmask(SIG_BLOCK, &block, &old);
    reader_ = std::thread([this] {
        char chunk[65536];
        while (!stop_) {
            pollfd p{master_, POLLIN, 0};
            int r = poll(&p, 1, 50);
            if (r <= 0) continue;
            std::lock_guard<std::mutex> lk(mu_);
            while (true) {
                ssize_t n = read(master_, chunk, sizeof chunk);
                if (n <= 0) break;
                buf_.append(chunk, size_t(n));
            }
        }
    });
    pthread_sigmask(SIG_SETMASK, &old, nullptr);
    return true;
}
Event Process::wait_event() {
    regs_valid_ = false;
    mem.clear();
    int status = 0;
    while (true) {
        pid_t r = waitpid(pid_t(pid_), &status, __WALL);
        if (r == pid_t(pid_)) break;
        if (r < 0 && errno == EINTR) continue;
        alive_ = false;
        return {Ev::Exited, 0, 0};
    }
    if (WIFEXITED(status)) {
        alive_ = false;
        return {Ev::Exited, 0, WEXITSTATUS(status)};
    }
    if (WIFSIGNALED(status)) {
        alive_ = false;
        return {Ev::Signaled, WTERMSIG(status), 0};
    }
    return {Ev::Stopped, WSTOPSIG(status), 0};
}
Event Process::step() {
    if (!alive_) return {Ev::Exited, 0, 0};
    if (ptrace(PTRACE_SINGLESTEP, pid_t(pid_), nullptr, nullptr) != 0) {
        alive_ = false;
        return {Ev::Exited, 0, 0};
    }
    return wait_event();
}
Event Process::cont(double deadline) {
    if (!alive_) return {Ev::Exited, 0, 0};
    if (deadline > 0 && now_seconds() >= deadline) return {Ev::TimedOut, 0, 0};
    if (ptrace(PTRACE_CONT, pid_t(pid_), nullptr, nullptr) != 0) {
        alive_ = false;
        return {Ev::Exited, 0, 0};
    }
    regs_valid_ = false;
    mem.clear();
    if (deadline > 0) arm(deadline - now_seconds());
    int status = 0;
    bool timed_out = false;
    while (true) {
        pid_t r = waitpid(pid_t(pid_), &status, __WALL);
        if (r == pid_t(pid_)) break;
        if (r < 0 && errno == EINTR) {
            if (deadline > 0 && now_seconds() >= deadline && !timed_out) {
                timed_out = true;
                ::kill(pid_t(pid_), SIGSTOP);
            }
            continue;
        }
        arm(0);
        alive_ = false;
        return {Ev::Exited, 0, 0};
    }
    arm(0);
    if (WIFEXITED(status)) {
        alive_ = false;
        return {Ev::Exited, 0, WEXITSTATUS(status)};
    }
    if (WIFSIGNALED(status)) {
        alive_ = false;
        return {Ev::Signaled, WTERMSIG(status), 0};
    }
    if (timed_out) return {Ev::TimedOut, 0, 0};
    return {Ev::Stopped, WSTOPSIG(status), 0};
}
namespace {
void to_gp(const user_regs_struct &u, GpRegs &g) {
    g.rax = u.rax;
    g.rbx = u.rbx;
    g.rcx = u.rcx;
    g.rdx = u.rdx;
    g.rsi = u.rsi;
    g.rdi = u.rdi;
    g.rbp = u.rbp;
    g.rsp = u.rsp;
    g.r8 = u.r8;
    g.r9 = u.r9;
    g.r10 = u.r10;
    g.r11 = u.r11;
    g.r12 = u.r12;
    g.r13 = u.r13;
    g.r14 = u.r14;
    g.r15 = u.r15;
    g.rip = u.rip;
    g.eflags = u.eflags;
}
}
Registers &Process::regs() {
    if (!regs_valid_ && alive_) {
        user_regs_struct u{};
        if (ptrace(PTRACE_GETREGS, pid_t(pid_), nullptr, &u) == 0) to_gp(u, regs_.gp);
        user_fpregs_struct f{};
        regs_.have_fp = ptrace(PTRACE_GETFPREGS, pid_t(pid_), nullptr, &f) == 0;
        if (regs_.have_fp) {
            memcpy(regs_.fp.st_space, f.st_space, sizeof regs_.fp.st_space);
            memcpy(regs_.fp.xmm_space, f.xmm_space, sizeof regs_.fp.xmm_space);
        }
        regs_valid_ = true;
    }
    return regs_;
}
void Process::set_pc(uint64_t pc) {
    Registers &r = regs();
    r.gp.rip = pc;
    user_regs_struct u{};
    if (ptrace(PTRACE_GETREGS, pid_t(pid_), nullptr, &u) != 0) return;
    u.rip = pc;
    ptrace(PTRACE_SETREGS, pid_t(pid_), nullptr, &u);
}
StopInfo Process::stop_info() {
    siginfo_t si;
    memset(&si, 0, sizeof si);
    ptrace(PTRACE_GETSIGINFO, pid_t(pid_), nullptr, &si);
    StopInfo s;
    s.addr = reinterpret_cast<uint64_t>(si.si_addr);
    s.has_addr = si.si_addr != nullptr || si.si_signo == SIGSEGV || si.si_signo == SIGBUS;
    s.int_div_zero = si.si_signo == SIGFPE && si.si_code == FPE_INTDIV;
    return s;
}
void Process::kill() {
    if (alive_ && pid_ > 0) {
        ::kill(pid_t(pid_), SIGKILL);
        int status;
        waitpid(pid_t(pid_), &status, __WALL);
        alive_ = false;
    }
}
size_t Process::pending_output() {
    std::lock_guard<std::mutex> lk(mu_);
    return buf_.size();
}
std::string Process::take_output() {
    if (slave_ >= 0) tcdrain(slave_);
    std::lock_guard<std::mutex> lk(mu_);
    char chunk[65536];
    while (master_ >= 0) {
        ssize_t n = read(master_, chunk, sizeof chunk);
        if (n <= 0) break;
        buf_.append(chunk, size_t(n));
    }
    std::string out;
    out.swap(buf_);
    return out;
}
}
