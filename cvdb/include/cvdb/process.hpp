#pragma once
#include <signal.h>
#include <sys/types.h>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include "cvdb/memory.hpp"
#include "cvdb/registers.hpp"
namespace cvdb {
enum class Ev { Stopped, Exited, Signaled, TimedOut };
struct Event {
    Ev kind = Ev::Stopped;
    int sig = 0;
    int code = 0;
};
class Process {
public:
    Process() = default;
    Process(const Process &) = delete;
    Process &operator=(const Process &) = delete;
    ~Process();
    bool spawn(const std::string &exe, const std::string &input_path, std::string &err);
    Event step();
    Event cont(double deadline);
    Registers &regs();
    void set_pc(uint64_t pc);
    siginfo_t siginfo();
    void kill();
    pid_t pid() const { return pid_; }
    bool alive() const { return alive_; }
    std::string take_output();
    size_t pending_output();
    Memory mem;
private:
    Event wait_event();
    void stop_reader();
    pid_t pid_ = -1;
    bool alive_ = false;
    bool regs_valid_ = false;
    Registers regs_;
    int master_ = -1;
    int slave_ = -1;
    std::thread reader_;
    std::mutex mu_;
    std::string buf_;
    std::atomic<bool> stop_{false};
};
double now_seconds();
}
