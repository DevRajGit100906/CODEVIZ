#pragma once
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "cvdb/breakpoint.hpp"
#include "cvdb/crash.hpp"
#include "cvdb/heap_tracker.hpp"
#include "cvdb/process.hpp"
#include "cvdb/trace_writer.hpp"
#include "cvdb/unwinder.hpp"
#include "cvdb/variables.hpp"
namespace cvdb {
struct Options {
    std::string program;
    std::string input;
    std::string compile;
    std::string out;
    Limits limits;
};
class Tracer {
public:
    explicit Tracer(const Options &o) : opt_(o), heap_(o.limits.heap_objects) {}
    int run();
private:
    struct LibCall {
        uint64_t ret = 0;
        uint64_t sp = 0;
        bool alloc = false;
        uint64_t size = 0;
    };
    enum class Out { None, Exit, Crash, Limit, MainReturned };
    struct Outcome {
        Out kind = Out::None;
        int code = 0;
        bool after_main = false;
    };
    struct Step {
        int64_t i = 0;
        int line = 0;
        std::string ev;
        int stk = 0, hp = 0;
        int64_t o = 0;
        int g = -1;
        int64_t ic = -1;
        bool eof = false;
        int ret = -1;
        std::string crash, limit;
        std::string json() const;
    };
    enum class Lib { Returned, Callback, Event };
    bool start(std::string &err);
    void trace();
    Outcome advance(bool returning);
    Outcome machine(bool returning, bool finish_main);
    Outcome run_library(bool finish_main, Lib &how);
    Outcome finish_process();
    Outcome event_outcome(const Event &e);
    bool check_stop(uint64_t pc, int &cur_line);
    bool match_return();
    bool is_user(uint64_t pc, bool finish_main) const;
    void capture_return(const FuncInfo &fn);
    Step capture(int64_t i, const std::string &ev);
    void emit_new_fns();
    void refresh(UserFrame &uf, bool innermost);
    int render_frame(UserFrame &uf, bool innermost, Renderer &R);
    int render_heap(Renderer &R);
    void drain_output();
    void input_state(Step &s);
    std::string check_limits(int64_t i);
    void find_stdin();
    Var make_var(const VarDecl &d, uint64_t cfa);
    std::string at_json(const std::vector<Var> &vars);
    std::string limit_json(const std::string &which);
    void set_limit_line();
    Options opt_;
    Program prog_;
    Process proc_;
    std::unique_ptr<Breakpoints> bps_;
    std::unique_ptr<Writer> writer_;
    std::unique_ptr<Interner> interner_;
    std::unique_ptr<RenderCtx> ctx_;
    HeapTracker heap_;
    Unwinder frames_;
    std::vector<LibCall> lib_;
    std::set<uint64_t> callbacks_;
    std::set<uint64_t> assert_stubs_;
    const FuncInfo *callback_fn_ = nullptr;
    std::vector<Var> globals_;
    bool assert_seen_ = false;
    bool pushed_ = false;
    int ret_vid_ = -1;
    CrashInfo crash_;
    std::string limit_which_;
    int next_fn_ = 0;
    int hp_id_ = -1;
    int hp_count_ = 0;
    int hp_since_full_ = 0;
    size_t hp_omitted_ = 0;
    std::vector<std::pair<std::string, int>> hp_map_;
    int64_t out_bytes_ = 0;
    bool out_over_ = false;
    Utf8Decoder decoder_;
    bool has_input_ = false;
    std::string input_bytes_;
    uint64_t stdin_addr_ = 0;
    double t0_ = 0;
    double deadline_ = 0;
};
}
