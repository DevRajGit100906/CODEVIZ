#pragma once
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include "cvdb/memory.hpp"
#include "cvdb/platform.hpp"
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
    StopInfo stop_info();
    void kill();
    int64_t pid() const { return pid_; }
    bool alive() const { return alive_; }
    std::string take_output();
    size_t pending_output();
    // Distance between the addresses the debug information uses and the ones
    // the running image actually sits at. Zero unless the loader relocated it.
    uint64_t slide() const { return slide_; }
    void set_slide(uint64_t s) { slide_ = s; }
    Memory mem;
private:
    Event wait_event();
    void stop_reader();
    int64_t pid_ = -1;
    bool alive_ = false;
    bool regs_valid_ = false;
    Registers regs_;
    uint64_t slide_ = 0;
    std::thread reader_;
    std::mutex mu_;
    std::string buf_;
    std::atomic<bool> stop_{false};
#ifdef _WIN32
    void *proc_h_ = nullptr;
    void *thread_h_ = nullptr;
    void *out_read_ = nullptr;
    void *out_write_ = nullptr;
    StopInfo last_stop_{};
    bool pending_event_ = false;
    unsigned long continue_status_ = 0;
    unsigned long thread_id_ = 0;
#else
    int master_ = -1;
    int slave_ = -1;
#endif
};
double now_seconds();
}
