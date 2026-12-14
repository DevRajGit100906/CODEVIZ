#include "cvdb/stepper.hpp"
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <unordered_map>
namespace cvdb {
namespace {
std::string read_file(const std::string &path, bool &ok) {
    std::ifstream f(path, std::ios::binary);
    ok = bool(f);
    std::stringstream ss;
    if (f) ss << f.rdbuf();
    return ss.str();
}
std::string basename_of(const std::string &p) {
    size_t s = p.find_last_of("/\\");
    return s == std::string::npos ? p : p.substr(s + 1);
}
#ifdef _WIN32
// --disable-dynamicbase is the Windows counterpart of -no-pie: it keeps the
// image at the base the debug information was written against.
const char *DEFAULT_FLAGS = "-std=c++17 -g -O0 -fno-omit-frame-pointer -Wl,--disable-dynamicbase -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS";
#else
const char *DEFAULT_FLAGS = "-std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS";
#endif
}
std::string Tracer::Step::json() const {
    std::string s = "{\"t\":\"step\",\"i\":" + std::to_string(i) + ",\"line\":" + std::to_string(line) + ",\"ev\":" + json_str(ev) + ",\"stk\":" + std::to_string(stk) + ",\"hp\":" + std::to_string(hp) + ",\"o\":" + std::to_string(o);
    if (g >= 0) s += ",\"g\":" + std::to_string(g);
    if (ic >= 0) s += ",\"ic\":" + std::to_string(ic);
    if (eof) s += ",\"eof\":true";
    if (ret >= 0) s += ",\"ret\":" + std::to_string(ret);
    if (!crash.empty()) s += ",\"crash\":" + crash;
    if (!limit.empty()) s += ",\"limit\":" + limit;
    return s + "}";
}
int Tracer::run() {
    std::FILE *out = stdout;
    if (!opt_.out.empty()) {
        out = std::fopen(opt_.out.c_str(), "w");
        if (!out) {
            std::fprintf(stderr, "cvdb: cannot write %s\n", opt_.out.c_str());
            return 2;
        }
    }
    writer_ = std::make_unique<Writer>(out);
    interner_ = std::make_unique<Interner>(*writer_);
    int status = 0;
    try {
        std::string err;
        if (!start(err)) {
            std::fprintf(stderr, "cvdb: %s\n", err.c_str());
            status = 2;
        } else trace();
    } catch (const std::exception &e) {
        std::fprintf(stderr, "cvdb: %s\n", e.what());
        status = 2;
    }
    writer_->flush();
    if (bps_) bps_->remove_all();
    proc_.kill();
    if (out != stdout) std::fclose(out);
    return status;
}
bool Tracer::start(std::string &err) {
    if (!prog_.load(opt_.program, err)) return false;
    if (!opt_.input.empty()) {
        bool ok;
        input_bytes_ = read_file(opt_.input, ok);
        if (!ok) {
            err = "cannot read the input file " + opt_.input;
            return false;
        }
        has_input_ = true;
    }
    if (!proc_.spawn(opt_.program, opt_.input, err)) return false;
    bps_ = std::make_unique<Breakpoints>(proc_);
    bps_->insert({prog_.main->entry});
    Event e = proc_.cont(0);
    if (e.kind != Ev::Stopped || e.sig != sig::Trap || proc_.regs().pc() - 1 != prog_.main->entry) {
        err = "the program ended before reaching main";
        return false;
    }
    bps_->remove_all();
    proc_.set_pc(prog_.main->entry);
    for (auto &f : prog_.funcs)
        if (&f != prog_.main) callbacks_.insert(f.entry);
    for (auto &kv : prog_.image.plt())
        if (kv.second.find("__glibcxx_assert_fail") != std::string::npos) assert_stubs_.insert(kv.first);
    find_stdin();
    ctx_ = std::make_unique<RenderCtx>(prog_, proc_.mem, *interner_, opt_.limits);
    for (auto &g : prog_.globals) {
        try {
            globals_.push_back(make_var(g, 0));
        } catch (const std::exception &) {
        }
    }
    bool ok;
    std::string src = read_file(prog_.source, ok);
    std::string compile = opt_.compile;
    if (compile.empty()) {
        const char *env = std::getenv("CPI_COMPILE");
        if (env && *env) compile = env;
    }
    if (compile.empty()) compile = std::string("g++ ") + DEFAULT_FLAGS + " " + basename_of(prog_.source) + " -o " + basename_of(opt_.program);
    const Limits &L = opt_.limits;
    writer_->write("{\"t\":\"hdr\",\"v\":1,\"tool\":" + json_str(std::string("cvdb ") + CVDB_VERSION) + ",\"source\":" + json_str(prog_.source) + ",\"sha256\":" + json_str(sha256_hex(src)) + ",\"compile\":" + json_str(compile) + ",\"limits\":{\"steps\":" + std::to_string(L.steps) + ",\"seconds\":" + fmt_seconds(L.seconds) + ",\"heapObjects\":" + std::to_string(L.heap_objects) + ",\"arrayElems\":" + std::to_string(L.array_elems) + ",\"stepElems\":" + std::to_string(L.step_elems) + ",\"outputBytes\":" + std::to_string(L.output_bytes) + "}}");
    if (has_input_) writer_->write("{\"t\":\"inp\",\"s\":" + json_str(utf8_sanitize(input_bytes_)) + ",\"sha256\":" + json_str(sha256_hex(utf8_sanitize(input_bytes_))) + "}");
    Registers &r = proc_.regs();
    frames_.push_if_new(prog_.main, Unwinder::cfa(r, prog_.main->cfa_off));
    const LineRow *row = prog_.lines.row_at(r.pc());
    frames_.top().line = row ? int(row->line) : 0;
    frames_.top().pc = r.pc();
    pushed_ = true;
    t0_ = now_seconds();
    deadline_ = L.seconds > 0 ? t0_ + L.seconds : 0;
    return true;
}
void Tracer::find_stdin() {
#ifdef _WIN32
    // The C runtime keeps no stable, documented stdin layout to read a
    // consumed-byte count out of, so input position is simply not reported.
    stdin_addr_ = 0;
#else
    std::ifstream maps("/proc/" + std::to_string(proc_.pid()) + "/maps");
    std::string line;
    uint64_t base = 0;
    std::string path;
    while (std::getline(maps, line)) {
        std::istringstream ls(line);
        std::string range, perms, off, dev, inode, p;
        ls >> range >> perms >> off >> dev >> inode >> p;
        if (p.find("/libc.so") == std::string::npos && p.find("/libc-") == std::string::npos) continue;
        uint64_t start = std::strtoull(range.c_str(), nullptr, 16);
        uint64_t offset = std::strtoull(off.c_str(), nullptr, 16);
        if (path.empty()) {
            path = p;
            base = start - offset;
        }
    }
    if (path.empty()) return;
    ElfFile libc;
    std::string err;
    if (!libc.load(path, err)) return;
    const Symbol *s = libc.find_symbol("_IO_2_1_stdin_");
    if (s) stdin_addr_ = base + s->value;
#endif
}
Var Tracer::make_var(const VarDecl &d, uint64_t cfa) {
    Var v;
    v.name = d.name;
    v.type = d.type;
    TypeTable &T = *prog_.types;
    if (d.loc) {
        uint64_t addr;
        if (!eval_location(*d.loc, nullptr, cfa, proc_.mem, addr)) throw MemoryError("location");
        int s = T.strip(d.type);
        if (T.at(s).kind == TK::LRef || T.at(s).kind == TK::RRef) {
            v.addr = proc_.mem.u64(addr);
            v.ref_type = T.at(s).target;
        } else v.addr = addr;
        v.has_addr = true;
    } else if (d.cval) {
        uint64_t sz = std::max<uint64_t>(T.size(d.type), 1);
        if (d.cval->blk) v.bytes.assign(reinterpret_cast<const char *>(d.cval->blk), size_t(d.cval->len));
        else {
            int64_t c = prog_.dwarf.signed_constant(*d.cval);
            for (uint64_t k = 0; k < sz && k < 8; ++k) v.bytes += char((uint64_t(c) >> (8 * k)) & 0xff);
        }
        v.bytes.resize(size_t(sz), '\0');
    } else throw MemoryError("no location");
    return v;
}
bool Tracer::is_user(uint64_t pc, bool finish_main) const {
    if (!prog_.is_user_pc(pc)) return false;
    return !finish_main || prog_.func_at(pc) == prog_.main;
}
void Tracer::emit_new_fns() {
    for (auto &f : frames_.frames) {
        if (f.fn->trace_id >= 0) continue;
        f.fn->trace_id = next_fn_++;
        std::string params = "[";
        for (size_t k = 0; k < f.fn->params.size(); ++k) params += (k ? "," : "") + json_str(f.fn->params[k]);
        params += "]";
        std::string rec = "{\"t\":\"fn\",\"id\":" + std::to_string(f.fn->trace_id) + ",\"name\":" + json_str(f.fn->name) + ",\"file\":" + json_str(basename_of(prog_.source)) + ",\"params\":" + params;
        if (!f.fn->bare.empty()) {
            rec += ",\"bare\":[";
            for (size_t k = 0; k < f.fn->bare.size(); ++k) rec += (k ? "," : "") + json_str(f.fn->bare[k]);
            rec += "]";
        }
        writer_->write(rec + "}");
    }
}
void Tracer::refresh(UserFrame &uf, bool innermost) {
    if (!innermost && uf.known_line) return;
    int line = uf.line;
    std::vector<int> chain;
    std::vector<VarDecl> decls = prog_.scope_chain_vars(*uf.fn, uf.pc, chain);
    std::set<std::string> names;
    std::set<std::pair<std::string, int>> in_chain;
    std::vector<VarDecl> chosen;
    for (auto &d : decls) {
        if (names.count(d.name)) continue;
        auto ident = std::make_pair(d.name, d.line);
        in_chain.insert(ident);
        if (!d.param && d.line >= line && !uf.introduced.count(ident)) continue;
        names.insert(d.name);
        chosen.push_back(d);
    }
    std::set<std::pair<std::string, int>> intro;
    for (auto &d : chosen) intro.insert({d.name, d.line});
    for (auto &x : uf.introduced)
        if (in_chain.count(x)) intro.insert(x);
    uf.introduced = std::move(intro);
    std::stable_sort(chosen.begin(), chosen.end(), [](const VarDecl &a, const VarDecl &b) {
        int ka = a.param ? 0 : 1, kb = b.param ? 0 : 1;
        if (ka != kb) return ka < kb;
        return a.line < b.line;
    });
    uf.vars.clear();
    for (auto &d : chosen) {
        try {
            uf.vars.push_back(make_var(d, uf.cfa));
        } catch (const std::exception &) {
        }
    }
    uf.memo.valid = false;
    uf.known_line = true;
}
std::string Tracer::at_json(const std::vector<Var> &vars) {
    std::string at = "[";
    for (size_t k = 0; k < vars.size(); ++k) {
        if (k) at += ",";
        const Var &v = vars[k];
        if (v.ref_type >= 0 || !v.has_addr) at += "null";
        else at += "[" + json_str(hex_addr(v.addr)) + "," + std::to_string(prog_.types->size(v.type)) + "]";
    }
    return at + "]";
}
int Tracer::render_frame(UserFrame &uf, bool innermost, Renderer &R) {
    refresh(uf, innermost);
    bool pure = !uf.vars.empty();
    for (auto &v : uf.vars)
        if (v.ref_type >= 0 || !v.has_addr || !ctx_->is_pure(v.type)) pure = false;
    bool have_span = false;
    uint64_t lo = 0, hi = 0;
    std::string bytes;
    if (pure) {
        lo = UINT64_MAX;
        for (auto &v : uf.vars) {
            lo = std::min(lo, v.addr);
            hi = std::max(hi, v.addr + ctx_->extent(v.type));
        }
        if (hi >= lo && hi - lo < (64u << 20)) {
            bytes.resize(size_t(hi - lo));
            have_span = proc_.mem.read(lo, &bytes[0], bytes.size());
        }
    }
    auto &m = uf.memo;
    if (!innermost && have_span && m.valid && m.line == uf.line && m.lo == lo && m.hi == hi && m.bytes == bytes && R.budget >= m.used && !m.starved) {
        R.budget -= m.used;
        R.sightings.insert(R.sightings.end(), m.sightings.begin(), m.sightings.end());
        return m.frm;
    }
    int64_t b0 = R.budget;
    size_t s0 = R.sightings.size();
    int st0 = R.starved;
    std::string loc = "[";
    for (size_t k = 0; k < uf.vars.size(); ++k) loc += (k ? ",[" : "[") + json_str(uf.vars[k].name) + "," + std::to_string(R.var(uf.vars[k])) + "]";
    loc += "]";
    int fid = interner_->frm("\"fn\":" + std::to_string(uf.fn->trace_id) + ",\"line\":" + std::to_string(uf.line) + ",\"loc\":" + loc + ",\"at\":" + at_json(uf.vars));
    if (have_span) {
        m.valid = true;
        m.line = uf.line;
        m.lo = lo;
        m.hi = hi;
        m.bytes = std::move(bytes);
        m.frm = fid;
        m.used = int(b0 - R.budget);
        m.starved = R.starved != st0;
        m.sightings.assign(R.sightings.begin() + long(s0), R.sightings.end());
    }
    return fid;
}
int Tracer::render_heap(Renderer &R) {
    TypeTable &T = *prog_.types;
    std::unordered_map<uint64_t, int> rendered;
    bool progress = true;
    while (progress) {
        progress = false;
        std::unordered_map<uint64_t, int> first_seen;
        for (auto &s : R.sightings) first_seen.emplace(s.first, s.second);
        for (auto &b : heap_.blocks) {
            if (b.type < 0) {
                auto it = first_seen.find(b.addr);
                if (it != first_seen.end()) {
                    uint64_t size = T.size(it->second);
                    if (size > 0 && b.size >= size) {
                        uint64_t n = b.size / size;
                        b.type = n >= 2 && b.size % size == 0 ? T.array_of(it->second, int64_t(n)) : it->second;
                    }
                }
            }
            if (b.type >= 0 && !rendered.count(b.addr)) {
                rendered[b.addr] = R.at(b.addr, b.type);
                progress = true;
            }
        }
    }
    std::vector<std::pair<std::string, int>> cur;
    for (auto &b : heap_.blocks) {
        auto it = rendered.find(b.addr);
        int vid = it != rendered.end() ? it->second : R.opaque("", std::to_string(b.size) + " bytes");
        cur.push_back({hex_addr(b.addr), vid});
    }
    if (hp_id_ >= 0 && cur == hp_map_ && heap_.omitted == hp_omitted_) return hp_id_;
    std::string rec = "{\"t\":\"hp\",\"id\":" + std::to_string(hp_count_);
    if (hp_id_ < 0 || hp_since_full_ >= 255) {
        rec += ",\"base\":null,\"add\":[";
        for (size_t k = 0; k < cur.size(); ++k) rec += (k ? ",[" : "[") + json_str(cur[k].first) + "," + std::to_string(cur[k].second) + "]";
        rec += "]";
        hp_since_full_ = 0;
    } else {
        std::map<std::string, int> old(hp_map_.begin(), hp_map_.end());
        std::set<std::string> now;
        rec += ",\"base\":" + std::to_string(hp_id_) + ",\"add\":[";
        bool first = true;
        for (auto &kv : cur) {
            now.insert(kv.first);
            auto it = old.find(kv.first);
            if (it != old.end() && it->second == kv.second) continue;
            rec += (first ? "[" : ",[") + json_str(kv.first) + "," + std::to_string(kv.second) + "]";
            first = false;
        }
        rec += "],\"del\":[";
        first = true;
        for (auto &kv : hp_map_) {
            if (now.count(kv.first)) continue;
            rec += (first ? "" : ",") + json_str(kv.first);
            first = false;
        }
        rec += "]";
        ++hp_since_full_;
    }
    if (heap_.omitted) rec += ",\"over\":true,\"omitted\":" + std::to_string(heap_.omitted);
    writer_->write(rec + "}");
    hp_id_ = hp_count_++;
    hp_map_ = std::move(cur);
    hp_omitted_ = heap_.omitted;
    return hp_id_;
}
void Tracer::drain_output() {
    std::string data = proc_.take_output();
    if (data.empty()) return;
    int64_t room = opt_.limits.output_bytes - out_bytes_;
    if (int64_t(data.size()) > room) {
        data = data.substr(0, size_t(std::max<int64_t>(room, 0)));
        out_over_ = true;
    }
    if (data.empty()) return;
    out_bytes_ += int64_t(data.size());
    std::string s = decoder_.feed(data);
    if (!s.empty()) writer_->write("{\"t\":\"out\",\"s\":" + json_str(s) + "}");
}
void Tracer::input_state(Step &s) {
    if (!stdin_addr_ || !proc_.alive()) return;
    uint8_t raw[24];
    if (!proc_.mem.read(stdin_addr_, raw, sizeof raw)) return;
    int32_t flags;
    uint64_t rptr, rend;
    memcpy(&flags, raw, 4);
    memcpy(&rptr, raw + 8, 8);
    memcpy(&rend, raw + 16, 8);
    std::ifstream f("/proc/" + std::to_string(proc_.pid()) + "/fdinfo/0");
    std::string key;
    int64_t pos = -1;
    while (f >> key) {
        if (key == "pos:") {
            f >> pos;
            break;
        }
    }
    if (pos < 0) return;
    int64_t buffered = rptr && rend >= rptr ? int64_t(rend - rptr) : 0;
    int64_t consumed = std::max<int64_t>(pos - buffered, 0);
    if (has_input_) {
        consumed = std::min<int64_t>(consumed, int64_t(input_bytes_.size()));
        s.ic = consumed;
    }
    if (flags & 0x10) s.eof = true;
}
Tracer::Step Tracer::capture(int64_t i, const std::string &ev) {
    pushed_ = false;
    emit_new_fns();
    drain_output();
    Renderer R(*ctx_);
    size_t n = frames_.frames.size();
    std::vector<int> ids(n);
    for (size_t k = n; k-- > 0;) ids[k] = render_frame(frames_.frames[k], k == n - 1, R);
    std::string f = "[";
    for (size_t k = 0; k < n; ++k) f += (k ? "," : "") + std::to_string(ids[k]);
    int stk = interner_->stk("\"f\":" + f + "]");
    Step s;
    if (!globals_.empty()) {
        std::string loc = "[";
        for (size_t k = 0; k < globals_.size(); ++k) loc += (k ? ",[" : "[") + json_str(globals_[k].name) + "," + std::to_string(R.var(globals_[k])) + "]";
        s.g = interner_->frm("\"fn\":null,\"line\":null,\"loc\":" + loc + "],\"at\":" + at_json(globals_));
    }
    s.hp = render_heap(R);
    s.i = i;
    s.line = n ? frames_.top().line : 0;
    s.ev = ev;
    s.stk = stk;
    s.o = out_bytes_;
    input_state(s);
    return s;
}
std::string Tracer::limit_json(const std::string &which) {
    std::string value;
    if (which == "outputBytes") value = std::to_string(opt_.limits.output_bytes);
    else if (which == "steps") value = std::to_string(opt_.limits.steps);
    else value = fmt_seconds(opt_.limits.seconds);
    return "{\"which\":" + json_str(which) + ",\"value\":" + value + "}";
}
std::string Tracer::check_limits(int64_t i) {
    if (out_over_) return "outputBytes";
    if (i + 1 >= opt_.limits.steps) return "steps";
    if (opt_.limits.seconds > 0 && now_seconds() - t0_ > opt_.limits.seconds) return "seconds";
    return "";
}
void Tracer::set_limit_line() {
    if (frames_.empty() || !proc_.alive()) return;
    uint64_t pc = proc_.regs().pc();
    if (is_user(pc, false) && prog_.func_at(pc) == frames_.top().fn) {
        const LineRow *row = prog_.lines.row_at(pc);
        if (row && prog_.lines.is_user(row)) frames_.top().line = int(row->line);
        frames_.top().pc = pc;
    }
}
void Tracer::trace() {
    Writer &W = *writer_;
    bool have_prev = false;
    Step prev;
    int64_t i = 0;
    while (true) {
        W.hold();
        std::string ev = !have_prev || pushed_ ? "call" : "step";
        Step st = capture(i, ev);
        auto held = W.release();
        bool returning = ev == "step" && frames_.top().fn->ret_lines.count(st.line);
        if (returning) st.ev = "return";
        std::string limit = check_limits(i);
        if (have_prev) W.write(prev.json());
        W.put(held);
        if (!limit.empty()) {
            st.ev = "limit";
            st.limit = limit_json(limit);
            W.write(st.json());
            W.write("{\"t\":\"end\",\"steps\":" + std::to_string(i + 1) + ",\"why\":\"limit\",\"limit\":" + st.limit + "}");
            return;
        }
        prev = st;
        have_prev = true;
        ++i;
        Outcome oc = advance(returning);
        if (ret_vid_ >= 0) prev.ret = ret_vid_;
        if (oc.kind == Out::None) continue;
        if (oc.kind == Out::Exit) {
            drain_output();
            prev.o = out_bytes_;
            W.write(prev.json());
            W.write("{\"t\":\"end\",\"steps\":" + std::to_string(i) + ",\"why\":\"exit\",\"code\":" + std::to_string(oc.code) + "}");
            return;
        }
        if (oc.kind == Out::Limit) {
            set_limit_line();
            W.hold();
            Step ls = capture(i, "limit");
            auto lh = W.release();
            W.write(prev.json());
            W.put(lh);
            ls.limit = limit_json(out_over_ ? "outputBytes" : limit_which_.empty() ? "seconds" : limit_which_);
            W.write(ls.json());
            W.write("{\"t\":\"end\",\"steps\":" + std::to_string(i + 1) + ",\"why\":\"limit\",\"limit\":" + ls.limit + "}");
            return;
        }
        Step c;
        if (oc.after_main) {
            W.write(prev.json());
            drain_output();
            c = prev;
            c.i = i;
            c.ev = "crash";
            c.o = out_bytes_;
            c.ret = -1;
            crash_.msg += " after main returned";
        } else {
            W.hold();
            c = capture(i, "crash");
            auto ch = W.release();
            W.write(prev.json());
            W.put(ch);
        }
        c.crash = crash_.json();
        W.write(c.json());
        W.write("{\"t\":\"end\",\"steps\":" + std::to_string(i + 1) + ",\"why\":\"crash\"}");
        return;
    }
}
Tracer::Outcome Tracer::event_outcome(const Event &e) {
    Outcome o;
    if (e.kind == Ev::Exited) {
        o.kind = Out::Exit;
        o.code = e.code;
        return o;
    }
    if (e.kind == Ev::TimedOut) {
        o.kind = Out::Limit;
        limit_which_ = "seconds";
        return o;
    }
    o.kind = Out::Crash;
    if (e.kind == Ev::Signaled) {
        crash_ = CrashInfo();
        crash_.kind = "other";
        crash_.msg = signal_name(e.sig);
        return o;
    }
    StopInfo si = proc_.stop_info();
    Registers &r = proc_.regs();
    uint64_t pc = r.pc();
    bool user = prog_.is_user_pc(pc);
    crash_ = classify_crash(e.sig, si, user, assert_seen_, r.sp());
    if (user && !frames_.empty() && prog_.func_at(pc) == frames_.top().fn) {
        const LineRow *row = prog_.lines.row_at(pc);
        if (row && prog_.lines.is_user(row)) frames_.top().line = int(row->line);
        frames_.top().pc = pc;
    }
    return o;
}
bool Tracer::match_return() {
    Registers &r = proc_.regs();
    uint64_t pc = r.pc(), sp = r.sp();
    for (size_t k = lib_.size(); k-- > 0;) {
        if (lib_[k].ret == pc && lib_[k].sp == sp) {
            if (lib_[k].alloc) heap_.alloc(r.gp.rax, lib_[k].size);
            lib_.resize(k);
            frames_.prune(sp);
            return true;
        }
    }
    return false;
}
bool Tracer::check_stop(uint64_t pc, int &cur_line) {
    const FuncInfo *f = prog_.func_at(pc);
    if (!f || pc < f->entry) return false;
    Registers &r = proc_.regs();
    uint64_t cfa = Unwinder::cfa(r, f->cfa_off);
    if (pc == f->entry && (frames_.empty() || cfa < frames_.top().cfa)) {
        frames_.push_if_new(f, cfa);
        const LineRow *row = prog_.lines.row_at(pc);
        frames_.top().line = row ? int(row->line) : 0;
        frames_.top().pc = pc;
        pushed_ = true;
        return true;
    }
    const LineRow *row = prog_.lines.row_at(pc);
    if (!row || !prog_.lines.is_user(row)) return false;
    if (row->addr == pc) {
        if (row->stmt && int(row->line) != cur_line) {
            frames_.top().line = int(row->line);
            frames_.top().pc = pc;
            return true;
        }
        return false;
    }
    if (int(row->line) != cur_line) cur_line = int(row->line);
    return false;
}
Tracer::Outcome Tracer::run_library(bool finish_main, Lib &how) {
    while (true) {
        Event e = proc_.step();
        if (e.kind != Ev::Stopped || e.sig != sig::Trap) {
            how = Lib::Event;
            return event_outcome(e);
        }
        if (match_return()) {
            how = Lib::Returned;
            return {};
        }
        std::set<uint64_t> addrs = assert_stubs_;
        for (auto &l : lib_) addrs.insert(l.ret);
        if (!finish_main) addrs.insert(callbacks_.begin(), callbacks_.end());
        bps_->insert(addrs);
        e = proc_.cont(deadline_);
        bps_->remove_all();
        if (e.kind == Ev::Stopped && e.sig == sig::Trap) {
            uint64_t pc = proc_.regs().pc() - 1;
            if (!addrs.count(pc)) {
                how = Lib::Event;
                return event_outcome(e);
            }
            proc_.set_pc(pc);
            if (assert_stubs_.count(pc)) {
                assert_seen_ = true;
                continue;
            }
            if (match_return()) {
                how = Lib::Returned;
                return {};
            }
            if (!finish_main && callbacks_.count(pc)) {
                how = Lib::Callback;
                callback_fn_ = prog_.func_at(pc);
                return {};
            }
            continue;
        }
        how = Lib::Event;
        return event_outcome(e);
    }
}
void Tracer::capture_return(const FuncInfo &fn) {
    if (fn.ret_type < 0) return;
    TypeTable &T = *prog_.types;
    int rt = fn.ret_type;
    int s = T.strip(rt);
    const Type st = T.at(s);
    if (st.kind == TK::Void) return;
    Registers &r = proc_.regs();
    Renderer R(*ctx_);
    std::string raw;
    auto le = [](uint64_t v) {
        std::string b(8, '\0');
        memcpy(&b[0], &v, 8);
        return b;
    };
    uint64_t size = T.size(rt);
    if (st.kind == TK::Struct || st.kind == TK::Union || st.kind == TK::Array) {
        if (st.by_ref || size > 16) {
            ret_vid_ = R.value(r.gp.rax, rt, 0);
            return;
        }
        std::vector<int> cls(size_t((size + 7) / 8), 0);
        std::function<void(int, uint64_t)> classify = [&](int t, uint64_t off) {
            int ss = T.strip(t);
            const Type tt = T.at(ss);
            if (tt.kind == TK::Struct || tt.kind == TK::Union) {
                for (auto &f : tt.fields) classify(f.type, off + f.offset);
            } else if (tt.kind == TK::Array) {
                uint64_t esz = T.size(tt.target);
                for (int64_t k = 0; k < tt.count; ++k) classify(tt.target, off + uint64_t(k) * esz);
            } else {
                size_t slot = size_t(off / 8);
                if (slot >= cls.size()) return;
                bool sse = tt.kind == TK::Base && tt.enc == dw::ATE_float && tt.size <= 8;
                if (!sse) cls[slot] = 1;
                else if (cls[slot] == 0) cls[slot] = 2;
            }
        };
        classify(rt, 0);
        uint64_t ints[2] = {r.gp.rax, r.gp.rdx};
        int ni = 0, nx = 0;
        for (size_t k = 0; k < cls.size(); ++k) {
            if (cls[k] == 2) raw += r.xmm(nx++).substr(0, 8);
            else raw += le(ints[ni < 2 ? ni++ : 1]);
        }
        raw.resize(size_t(size), '\0');
    } else if (st.kind == TK::Base && st.enc == dw::ATE_float) {
        raw = st.size > 8 ? r.st0() : r.xmm(0);
        raw.resize(size_t(std::max<uint64_t>(size, 1)), '\0');
    } else {
        raw = le(r.gp.rax) + le(r.gp.rdx);
        raw.resize(size_t(std::max<uint64_t>(size, 1)), '\0');
    }
    proc_.mem.overlay(Memory::OVERLAY, raw);
    ret_vid_ = R.value(Memory::OVERLAY, rt, 0);
    proc_.mem.clear_overlay();
}
Tracer::Outcome Tracer::machine(bool returning, bool finish_main) {
    uint64_t ret_cfa = frames_.top().cfa;
    int cur_line = frames_.top().line;
    uint64_t n = 0;
    while (true) {
        Registers &r = proc_.regs();
        uint64_t pc = r.pc();
        if (!is_user(pc, finish_main)) {
            if (lib_.empty()) return finish_process();
            Lib how;
            Outcome o = run_library(finish_main, how);
            if (how == Lib::Event) return o;
            if (how == Lib::Callback) {
                Registers &rc = proc_.regs();
                frames_.push_if_new(callback_fn_, Unwinder::cfa(rc, callback_fn_->cfa_off));
                const LineRow *row = prog_.lines.row_at(rc.pc());
                frames_.top().line = row ? int(row->line) : 0;
                frames_.top().pc = rc.pc();
                pushed_ = true;
                return {};
            }
            if (frames_.empty()) return finish_process();
            cur_line = frames_.top().line;
            uint64_t npc = proc_.regs().pc();
            if (!finish_main && is_user(npc, false) && check_stop(npc, cur_line)) return {};
            continue;
        }
        if ((++n & 1023) == 0) {
            if (opt_.limits.seconds > 0 && now_seconds() >= deadline_) {
                limit_which_ = "seconds";
                return {Out::Limit, 0, false};
            }
            if (out_bytes_ + int64_t(proc_.pending_output()) > opt_.limits.output_bytes) {
                limit_which_ = "outputBytes";
                return {Out::Limit, 0, false};
            }
        }
        const FuncInfo *fn = prog_.func_at(pc);
        uint64_t old_sp = r.sp();
        bool ret_insn = prog_.code_byte(pc) == 0xc3 && !frames_.empty() && frames_.top().fn == fn && old_sp + 8 == frames_.top().cfa;
        Event e = proc_.step();
        if (e.kind != Ev::Stopped || e.sig != sig::Trap) return event_outcome(e);
        Registers &r2 = proc_.regs();
        uint64_t npc = r2.pc();
        if (ret_insn) {
            if (returning && frames_.top().cfa == ret_cfa) capture_return(*frames_.top().fn);
            frames_.frames.pop_back();
            if (frames_.empty()) return finish_main ? Outcome{Out::MainReturned, 0, false} : finish_process();
            cur_line = frames_.top().line;
            if (!finish_main && is_user(npc, false) && check_stop(npc, cur_line)) return {};
            continue;
        }
        if (!is_user(npc, finish_main)) {
            uint64_t ra = 0;
            bool is_call = r2.sp() + 8 == old_sp && proc_.mem.read(r2.sp(), &ra, 8) && fn && ra > pc && ra <= pc + 16;
            if (!is_call) {
                frames_.prune(r2.sp());
                if (frames_.empty()) return finish_main ? Outcome{Out::MainReturned, 0, false} : finish_process();
                continue;
            }
            LibCall lc;
            lc.ret = ra;
            lc.sp = r2.sp() + 8;
            auto it = prog_.image.plt().find(npc);
            if (it != prog_.image.plt().end()) {
                const std::string &nm = it->second;
                if (nm == "malloc" || nm == "_Znwm" || nm == "_Znam") {
                    lc.alloc = true;
                    lc.size = r2.arg(0);
                } else if (nm == "calloc") {
                    lc.alloc = true;
                    lc.size = r2.arg(0) * r2.arg(1);
                } else if (nm == "realloc") {
                    heap_.free(r2.arg(0));
                    lc.alloc = true;
                    lc.size = r2.arg(1);
                } else if (nm == "free" || nm == "_ZdlPv" || nm == "_ZdlPvm" || nm == "_ZdaPv" || nm == "_ZdaPvm") heap_.free(r2.arg(0));
            }
            lib_.push_back(lc);
            continue;
        }
        if (!finish_main && check_stop(npc, cur_line)) return {};
    }
}
Tracer::Outcome Tracer::finish_process() {
    bps_->remove_all();
    lib_.clear();
    double dl = now_seconds() + std::max(opt_.limits.seconds, 0.0) + 5;
    while (true) {
        Event e = proc_.cont(dl);
        if (e.kind == Ev::Exited) return {Out::Exit, e.code, false};
        if (e.kind == Ev::TimedOut) {
            proc_.kill();
            return {Out::Exit, 137, false};
        }
        if (e.kind == Ev::Stopped && e.sig == sig::Trap) continue;
        Outcome o = event_outcome(e);
        o.after_main = true;
        return o;
    }
}
Tracer::Outcome Tracer::advance(bool returning) {
    ret_vid_ = -1;
    bool leaving_main = returning && frames_.frames.size() == 1;
    if (leaving_main) {
        Outcome o = machine(true, true);
        if (o.kind == Out::MainReturned) return finish_process();
        if (o.kind == Out::Crash && frames_.empty()) o.after_main = true;
        return o;
    }
    Outcome o = machine(returning, false);
    if (o.kind == Out::MainReturned) return finish_process();
    return o;
}
}
