#pragma once
#include <cstdint>
#include <string>
#include "cvdb/platform.hpp"
namespace cvdb {
struct CrashInfo {
    std::string kind;
    std::string msg;
    bool has_addr = false;
    uint64_t addr = 0;
    std::string json() const;
};
std::string signal_name(int sig);
CrashInfo classify_crash(int sig, const StopInfo &si, bool newest_is_user, bool assert_seen, uint64_t sp);
}
