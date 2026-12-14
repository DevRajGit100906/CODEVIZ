#pragma once
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "cvdb/binary_file.hpp"
#include "cvdb/dwarf_info.hpp"
#include "cvdb/line_table.hpp"
#include "cvdb/memory.hpp"
#include "cvdb/registers.hpp"
#include "cvdb/trace_writer.hpp"
#include "cvdb/types.hpp"
#include "cvdb/unwinder.hpp"
namespace cvdb {
struct VarDecl {
    std::string name;
    int type = -1;
    int line = 0;
    bool param = false;
    bool is_static = false;
    const Attr *loc = nullptr;
    const Attr *cval = nullptr;
    uint32_t die = NONE;
};
struct Scope {
    std::vector<std::pair<uint64_t, uint64_t>> ranges;
    std::vector<VarDecl> vars;
    std::vector<int> kids;
};
struct FuncInfo {
    uint32_t die = NONE;
    std::string name;
    uint64_t low = 0, high = 0, entry = 0;
    // Distance from the frame pointer to the call-frame address. 16 for the
    // plain `push rbp; mov rsp,rbp` frame; larger when the prologue saves more
    // registers or parks rbp inside the frame with `lea d(rsp),rbp`.
    uint64_t cfa_off = 16;
    int ret_type = -1;
    const Attr *frame_base = nullptr;
    std::vector<Scope> scopes;
    std::vector<std::string> params;
    std::vector<std::string> bare;
    std::set<int> ret_lines;
    mutable int trace_id = -1;
};
struct Limits {
    int64_t steps = 5000;
    double seconds = 10;
    size_t heap_objects = 200;
    int64_t array_elems = 100;
    int64_t step_elems = 10000;
    int64_t output_bytes = 65536;
};
class Program {
public:
    bool load(const std::string &exe, std::string &err);
    const FuncInfo *func_at(uint64_t pc) const;
    bool is_user_pc(uint64_t pc) const;
    bool code(uint64_t addr, void *out, size_t n) const { return image.read_vaddr(addr, out, n); }
    uint8_t code_byte(uint64_t addr) const;
    std::vector<VarDecl> scope_chain_vars(const FuncInfo &f, uint64_t pc, std::vector<int> &chain) const;
    bool in_rodata(uint64_t addr) const;
    BinaryFile image;
    DwarfInfo dwarf;
    LineTable lines;
    std::unique_ptr<TypeTable> types;
    std::vector<FuncInfo> funcs;
    const FuncInfo *main = nullptr;
    std::vector<VarDecl> globals;
    std::string source;
private:
    void build_scope(FuncInfo &f, uint32_t die, int parent);
    VarDecl make_decl(uint32_t die, bool param);
    uint32_t user_cu_ = 0;
};
bool eval_location(const Attr &loc, const Registers *regs, uint64_t cfa, Memory &mem, uint64_t &out);
class RenderCtx {
public:
    RenderCtx(Program &p, Memory &m, Interner &i, const Limits &l) : prog(p), T(*p.types), mem(m), I(i), lim(l) {}
    bool is_pure(int t);
    uint64_t extent(int t);
    Program &prog;
    TypeTable &T;
    Memory &mem;
    Interner &I;
    Limits lim;
    struct VMemo {
        std::string raw;
        int vid = -1;
        int64_t used = 0;
        bool starved = false;
        std::vector<std::pair<uint64_t, int>> sightings;
    };
    std::map<std::pair<uint64_t, int>, VMemo> vmemo;
private:
    std::unordered_map<int, bool> pure_;
    std::unordered_map<int, uint64_t> extent_;
};
class Renderer {
public:
    explicit Renderer(RenderCtx &c) : budget(c.lim.step_elems), c_(c), T(c.T) {}
    int at(uint64_t addr, int type);
    int var(const Var &v);
    int value(uint64_t addr, int type, int depth);
    int opaque(const std::string &ty, const std::string &r);
    int pointer_value(uint64_t target, int ptype, const std::string &ty);
    std::string summary(uint64_t addr, int type, int depth);
    int64_t budget;
    int starved = 0;
    std::vector<std::pair<uint64_t, int>> sightings;
private:
    int scalar(uint64_t addr, int t, const std::string &ty);
    int bitfield(uint64_t addr, const Field &f, const std::string &ty);
    int array(uint64_t addr, int t, const std::string &ty, int depth);
    int char_array(uint64_t addr, int64_t n, const std::string &ty);
    int structure(uint64_t addr, int t, const std::string &ty, int depth);
    bool std_value(uint64_t addr, int t, const std::string &ty, int depth, int &out);
    int64_t take(int64_t n);
    std::string cstring(uint64_t addr, bool &ok);
    std::string scalar_text(const std::string &raw, int t);
    bool empty_struct(int t);
    RenderCtx &c_;
    TypeTable &T;
};
std::string char_repr(int64_t n);
}
