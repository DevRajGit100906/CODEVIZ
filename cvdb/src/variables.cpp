#include "cvdb/variables.hpp"
#include <algorithm>
#include <cmath>
#include <cstring>
namespace cvdb {
namespace {
constexpr int MAX_DEPTH = 6;
constexpr uint64_t CSTRING_SCAN = 65536;
const char *ELLIPSIS = "\xe2\x80\xa6";
int32_t imm32_at(const uint8_t *b) {
    int32_t v;
    memcpy(&v, b, 4);
    return v;
}
// Walks the prologue to the point where rbp becomes the frame pointer, and
// works out how far the call-frame address then sits above rbp. Handles the
// plain `push rbp; mov rsp,rbp` frame and the heavier shape MinGW emits,
// where extra registers are saved and rbp is parked inside the frame with
// `lea d(rsp),rbp`.
uint64_t post_prologue(const Program &p, uint64_t low, uint64_t high, uint64_t &cfa_off) {
    cfa_off = 16;
    uint8_t b[32] = {};
    size_t n = size_t(std::min<uint64_t>(sizeof b, high - low));
    p.code(low, b, n);
    size_t i = 0;
    if (n >= 4 && b[0] == 0xf3 && b[1] == 0x0f && b[2] == 0x1e && b[3] == 0xfa) i = 4;
    if (i >= n || b[i] != 0x55) return low;
    uint64_t pushed = 0, sub = 0;
    int64_t disp = 0;
    bool found = false;
    while (i < n) {
        uint8_t c = b[i];
        if (c == 0x55 || c == 0x53 || c == 0x56 || c == 0x57) {
            pushed += 8;
            i += 1;
        } else if (c == 0x41 && i + 1 < n && b[i + 1] >= 0x54 && b[i + 1] <= 0x57) {
            pushed += 8;
            i += 2;
        } else if (c == 0x48 && i + 6 < n && b[i + 1] == 0x81 && b[i + 2] == 0xec) {
            sub += uint64_t(imm32_at(b + i + 3));
            i += 7;
        } else if (c == 0x48 && i + 3 < n && b[i + 1] == 0x83 && b[i + 2] == 0xec) {
            sub += uint64_t(int8_t(b[i + 3]));
            i += 4;
        } else if (c == 0x48 && i + 2 < n && (b[i + 1] == 0x89 || b[i + 1] == 0x8b) && (b[i + 2] == 0xe5 || b[i + 2] == 0xec)) {
            i += 3;
            found = true;
            break;
        } else if (c == 0x48 && i + 4 < n && b[i + 1] == 0x8d && b[i + 2] == 0x6c && b[i + 3] == 0x24) {
            disp = int8_t(b[i + 4]);
            i += 5;
            found = true;
            break;
        } else if (c == 0x48 && i + 7 < n && b[i + 1] == 0x8d && b[i + 2] == 0xac && b[i + 3] == 0x24) {
            disp = imm32_at(b + i + 4);
            i += 8;
            found = true;
            break;
        } else break;
    }
    if (!found) return low;
    cfa_off = pushed + sub - uint64_t(disp) + 8;
    uint64_t pc = low + i;
    const LineRow *r = p.lines.row_at(pc);
    if (r && r->addr != pc) {
        uint64_t nx = p.lines.next_row_addr(pc);
        if (nx > pc && nx < high) pc = nx;
    }
    return pc;
}
}
std::string char_repr(int64_t n) {
    switch (n) {
    case 0: return "'\\0'";
    case 9: return "'\\t'";
    case 10: return "'\\n'";
    case 13: return "'\\r'";
    case 39: return "'\\''";
    case 92: return "'\\\\'";
    default: break;
    }
    if (n >= 32 && n < 127) return std::string("'") + char(n) + "'";
    return std::to_string(n);
}
uint8_t Program::code_byte(uint64_t addr) const {
    uint8_t b = 0;
    image.read_vaddr(addr, &b, 1);
    return b;
}
bool Program::in_rodata(uint64_t addr) const {
    for (auto &r : image.rodata())
        if (addr >= r.first && addr < r.second) return true;
    return false;
}
VarDecl Program::make_decl(uint32_t die, bool param) {
    VarDecl v;
    v.die = die;
    if (const char *n = dwarf.name(die)) v.name = n;
    v.param = param;
    const Attr *art = dwarf.attr_follow(die, dw::AT_artificial);
    if (art && art->u && !(param && v.name == "this")) {
        v.name.clear();
        return v;
    }
    v.type = types->from_die(dwarf.ref_follow(die, dw::AT_type));
    if (const Attr *l = dwarf.attr_follow(die, dw::AT_decl_line)) v.line = int(dwarf.constant(*l));
    v.loc = dwarf.attr(die, dw::AT_location);
    if (v.loc && v.loc->form != dw::FORM_exprloc && v.loc->form != dw::FORM_block1 && v.loc->form != dw::FORM_block2 && v.loc->form != dw::FORM_block4 && v.loc->form != dw::FORM_block) v.loc = nullptr;
    v.cval = dwarf.attr_follow(die, dw::AT_const_value);
    v.is_static = v.loc && v.loc->len > 0 && v.loc->blk[0] == dw::OP_addr;
    return v;
}
void Program::build_scope(FuncInfo &f, uint32_t die, int parent) {
    int idx = int(f.scopes.size());
    f.scopes.emplace_back();
    if (parent >= 0) {
        std::vector<std::pair<uint64_t, uint64_t>> rg;
        dwarf.ranges(die, rg);
        f.scopes[size_t(idx)].ranges = rg;
        f.scopes[size_t(parent)].kids.push_back(idx);
    } else f.scopes[size_t(idx)].ranges = {{f.low, f.high}};
    std::vector<uint32_t> blocks;
    std::vector<VarDecl> vars;
    dwarf.children(die, [&](uint32_t c) {
        uint16_t tag = dwarf.dies[c].tag;
        if (tag == dw::TAG_formal_parameter || tag == dw::TAG_variable) {
            VarDecl v = make_decl(c, tag == dw::TAG_formal_parameter);
            if (!v.name.empty() && (v.loc || v.cval)) vars.push_back(v);
        } else if (tag == dw::TAG_lexical_block) blocks.push_back(c);
    });
    f.scopes[size_t(idx)].vars = std::move(vars);
    for (uint32_t b : blocks) build_scope(f, b, idx);
}
bool Program::load(const std::string &exe, std::string &err) {
    if (!image.load(exe, err)) return false;
    if (!dwarf.load(image, err)) return false;
    uint32_t main_die = NONE;
    for (uint32_t i = 0; i < dwarf.dies.size(); ++i) {
        const Die &d = dwarf.dies[i];
        if (d.tag != dw::TAG_subprogram || !dwarf.has(i, dw::AT_low_pc) || d.parent == NONE) continue;
        if (dwarf.dies[d.parent].tag != dw::TAG_compile_unit) continue;
        const char *n = dwarf.name(i);
        if (n && std::string(n) == "main") {
            main_die = i;
            break;
        }
    }
    if (main_die == NONE) {
        err = "cannot find main in the debugging information";
        return false;
    }
    user_cu_ = dwarf.dies[main_die].cu;
    const Cu &cu = dwarf.cus[user_cu_];
    if (!lines.load(dwarf, cu, err)) return false;
    const Attr *df = dwarf.attr_follow(main_die, dw::AT_decl_file);
    source = df ? lines.file_path(uint32_t(dwarf.constant(*df))) : "";
    if (source.empty()) source = join_path(cu.comp_dir, cu.name);
    lines.set_user_file(source);
    types = std::make_unique<TypeTable>(dwarf);
    uint32_t first = cu.root, last = uint32_t(dwarf.dies.size());
    if (user_cu_ + 1 < dwarf.cus.size()) last = dwarf.cus[user_cu_ + 1].root;
    auto user_file = [&](uint32_t die) {
        const Attr *a = dwarf.attr_follow(die, dw::AT_decl_file);
        return a && lines.file_path(uint32_t(dwarf.constant(*a))) == source;
    };
    for (uint32_t i = first; i < last; ++i) {
        const Die &d = dwarf.dies[i];
        if (d.tag == dw::TAG_subprogram && dwarf.has(i, dw::AT_low_pc)) {
            std::vector<std::pair<uint64_t, uint64_t>> rg;
            if (!dwarf.ranges(i, rg) || rg.empty()) continue;
            bool mine = dwarf.attr_follow(i, dw::AT_decl_file) ? user_file(i) : lines.is_user(lines.row_at(rg[0].first));
            if (!mine) continue;
            FuncInfo f;
            f.die = i;
            f.name = types->qualified(i);
            f.low = rg[0].first;
            f.high = rg[0].second;
            for (auto &r : rg) {
                f.low = std::min(f.low, r.first);
                f.high = std::max(f.high, r.second);
            }
            if (f.high <= f.low) continue;
            f.entry = post_prologue(*this, f.low, f.high, f.cfa_off);
            uint32_t rt = dwarf.ref_follow(i, dw::AT_type);
            f.ret_type = rt == NONE ? -1 : types->from_die(rt);
            f.frame_base = dwarf.attr(i, dw::AT_frame_base);
            build_scope(f, i, -1);
            for (auto &v : f.scopes[0].vars)
                if (v.param) f.params.push_back(v.name);
            std::vector<uint8_t> code_bytes(size_t(f.high - f.low));
            if (code(f.low, code_bytes.data(), code_bytes.size())) {
                for (size_t k = 1; k < code_bytes.size(); ++k)
                    if (code_bytes[k] == 0xc3 && (code_bytes[k - 1] == 0xc9 || code_bytes[k - 1] == 0x5d))
                        if (const LineRow *r = lines.row_at(f.low + k)) f.ret_lines.insert(int(r->line));
            }
            std::set<std::pair<int, std::string>> bare;
            for (auto &sc : f.scopes)
                for (auto &v : sc.vars)
                    if (!v.param && !v.is_static && !lines.has_user_line(uint32_t(v.line))) bare.insert({v.line, v.name});
            for (auto &b : bare) f.bare.push_back(b.second);
            funcs.push_back(std::move(f));
        } else if (d.tag == dw::TAG_variable && d.parent != NONE) {
            uint16_t pt = dwarf.dies[d.parent].tag;
            if (pt != dw::TAG_compile_unit && pt != dw::TAG_namespace) continue;
            const Attr *loc = dwarf.attr(i, dw::AT_location);
            if (!loc || loc->form != dw::FORM_exprloc || loc->len == 0 || loc->blk[0] != dw::OP_addr) continue;
            if (!user_file(i)) continue;
            VarDecl v = make_decl(i, false);
            if (v.name.empty()) continue;
            std::string q = types->qualified(i);
            if (!q.empty()) v.name = q;
            globals.push_back(v);
        }
    }
    std::stable_sort(globals.begin(), globals.end(), [](const VarDecl &a, const VarDecl &b) {
        if (a.line != b.line) return a.line < b.line;
        return a.name < b.name;
    });
    std::sort(funcs.begin(), funcs.end(), [](const FuncInfo &a, const FuncInfo &b) { return a.low < b.low; });
    for (auto &f : funcs)
        if (f.die == main_die) main = &f;
    if (!main) {
        err = "main is not in the program's own source file";
        return false;
    }
    return true;
}
const FuncInfo *Program::func_at(uint64_t pc) const {
    auto it = std::upper_bound(funcs.begin(), funcs.end(), pc, [](uint64_t a, const FuncInfo &f) { return a < f.low; });
    if (it == funcs.begin()) return nullptr;
    --it;
    return pc < it->high ? &*it : nullptr;
}
bool Program::is_user_pc(uint64_t pc) const {
    return func_at(pc) != nullptr;
}
std::vector<VarDecl> Program::scope_chain_vars(const FuncInfo &f, uint64_t pc, std::vector<int> &chain) const {
    chain.clear();
    int cur = 0;
    chain.push_back(0);
    bool moved = true;
    while (moved) {
        moved = false;
        for (int k : f.scopes[size_t(cur)].kids) {
            for (auto &r : f.scopes[size_t(k)].ranges)
                if (pc >= r.first && pc < r.second) {
                    cur = k;
                    chain.push_back(k);
                    moved = true;
                    break;
                }
            if (moved) break;
        }
    }
    std::reverse(chain.begin(), chain.end());
    std::vector<VarDecl> out;
    for (int k : chain)
        for (auto &v : f.scopes[size_t(k)].vars) out.push_back(v);
    return out;
}
bool eval_location(const Attr &loc, const Registers *regs, uint64_t cfa, Memory &mem, uint64_t &out) {
    std::vector<uint64_t> st;
    ByteReader r(loc.blk, loc.blk + loc.len);
    try {
        while (r.p < r.end) {
            uint8_t op = r.u8();
            if (op >= dw::OP_lit0 && op <= dw::OP_lit31) st.push_back(op - dw::OP_lit0);
            else if (op >= dw::OP_breg0 && op <= dw::OP_breg31) {
                int64_t off = r.sleb();
                uint64_t v;
                if (op - dw::OP_breg0 == 6 && !regs) v = cfa - 16;
                else if (!regs || !regs->dwarf(op - dw::OP_breg0, v)) return false;
                st.push_back(v + uint64_t(off));
            } else switch (op) {
                case dw::OP_addr: st.push_back(r.u64()); break;
                case dw::OP_fbreg: st.push_back(cfa + uint64_t(r.sleb())); break;
                case dw::OP_call_frame_cfa: st.push_back(cfa); break;
                case dw::OP_deref:
                    if (st.empty()) return false;
                    st.back() = mem.u64(st.back());
                    break;
                case dw::OP_plus_uconst:
                    if (st.empty()) return false;
                    st.back() += r.uleb();
                    break;
                case dw::OP_const1u: st.push_back(r.u8()); break;
                case dw::OP_const1s: st.push_back(uint64_t(int64_t(int8_t(r.u8())))); break;
                case dw::OP_const2u: st.push_back(r.u16()); break;
                case dw::OP_const2s: st.push_back(uint64_t(int64_t(int16_t(r.u16())))); break;
                case dw::OP_const4u: st.push_back(r.u32()); break;
                case dw::OP_const4s: st.push_back(uint64_t(int64_t(int32_t(r.u32())))); break;
                case dw::OP_const8u: case dw::OP_const8s: st.push_back(r.u64()); break;
                case dw::OP_constu: st.push_back(r.uleb()); break;
                case dw::OP_consts: st.push_back(uint64_t(r.sleb())); break;
                case dw::OP_dup:
                    if (st.empty()) return false;
                    st.push_back(st.back());
                    break;
                case dw::OP_drop:
                    if (st.empty()) return false;
                    st.pop_back();
                    break;
                case dw::OP_plus: case dw::OP_minus: {
                    if (st.size() < 2) return false;
                    uint64_t b = st.back();
                    st.pop_back();
                    st.back() = op == dw::OP_plus ? st.back() + b : st.back() - b;
                    break;
                }
                case dw::OP_nop: break;
                default: return false;
                }
        }
    } catch (const DwarfError &) {
        return false;
    }
    if (st.empty()) return false;
    out = st.back();
    return true;
}
bool RenderCtx::is_pure(int t) {
    auto it = pure_.find(t);
    if (it != pure_.end()) return it->second;
    pure_[t] = false;
    int s = T.strip(t);
    Type ty = T.at(s);
    bool ok = false;
    switch (ty.kind) {
    case TK::Base: case TK::Enum: ok = true; break;
    case TK::Pointer: ok = !T.is_charlike(ty.target); break;
    case TK::Array: ok = T.is_charlike(ty.target) || is_pure(ty.target); break;
    case TK::Struct: case TK::Union:
        ok = !T.is_std(s);
        for (auto &f : ty.fields)
            if (ok && !(f.artificial)) ok = is_pure(f.type);
        break;
    default: ok = false;
    }
    pure_[t] = ok;
    return ok;
}
uint64_t RenderCtx::extent(int t) {
    auto it = extent_.find(t);
    if (it != extent_.end()) return it->second;
    int s = T.strip(t);
    Type ty = T.at(s);
    uint64_t ext;
    if (ty.kind == TK::Array) {
        int64_t n = ty.count;
        if (n <= 0) ext = 0;
        else if (T.is_charlike(ty.target)) ext = std::min<uint64_t>(uint64_t(n), CSTRING_SCAN);
        else {
            int64_t m = std::min<int64_t>(n, lim.array_elems);
            ext = uint64_t(m - 1) * T.size(ty.target) + extent(ty.target);
        }
    } else ext = T.size(s);
    extent_[t] = ext;
    return ext;
}
int Renderer::opaque(const std::string &ty, const std::string &r) {
    return c_.I.val("\"k\":\"opaque\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(utf8_sanitize(r)));
}
int64_t Renderer::take(int64_t n) {
    int64_t cap = std::min<int64_t>(n, c_.lim.array_elems);
    int64_t shown = std::min<int64_t>(cap, budget);
    if (shown < 0) shown = 0;
    if (shown < cap) ++starved;
    budget -= shown;
    return shown;
}
int Renderer::at(uint64_t addr, int type) {
    if (!c_.is_pure(type)) return value(addr, type, 0);
    uint64_t ext = c_.extent(type);
    std::string raw;
    try {
        raw = c_.mem.bytes(addr, size_t(ext));
    } catch (const MemoryError &) {
        return opaque(T.name(type), "<unreadable>");
    }
    auto key = std::make_pair(addr, type);
    auto it = c_.vmemo.find(key);
    if (it != c_.vmemo.end() && it->second.raw == raw && budget >= it->second.used && !it->second.starved) {
        budget -= it->second.used;
        sightings.insert(sightings.end(), it->second.sightings.begin(), it->second.sightings.end());
        return it->second.vid;
    }
    int64_t b0 = budget;
    size_t s0 = sightings.size();
    int st0 = starved;
    int vid = value(addr, type, 0);
    RenderCtx::VMemo m;
    m.raw = std::move(raw);
    m.vid = vid;
    m.used = b0 - budget;
    m.starved = starved != st0;
    m.sightings.assign(sightings.begin() + long(s0), sightings.end());
    c_.vmemo[key] = std::move(m);
    return vid;
}
int Renderer::var(const Var &v) {
    try {
        if (v.ref_type >= 0) {
            int inner = at(v.addr, v.ref_type);
            return c_.I.val("\"k\":\"ref\",\"ty\":" + json_str(T.name(v.type)) + ",\"addr\":" + json_str(hex_addr(v.addr)) + ",\"v\":" + std::to_string(inner));
        }
        if (v.has_addr) return at(v.addr, v.type);
        c_.mem.overlay(Memory::OVERLAY, v.bytes);
        int id = value(Memory::OVERLAY, v.type, 0);
        c_.mem.clear_overlay();
        return id;
    } catch (const MemoryError &) {
        c_.mem.clear_overlay();
        return opaque(T.name(v.type), "<unreadable>");
    }
}
std::string Renderer::scalar_text(const std::string &raw, int t) {
    int s = T.strip(t);
    const Type ty = T.at(s);
    uint64_t u = 0;
    for (size_t i = 0; i < raw.size() && i < 8; ++i) u |= uint64_t(uint8_t(raw[i])) << (8 * i);
    size_t n = std::min<size_t>(raw.size(), 8);
    auto sext = [&](uint64_t v) -> int64_t {
        if (n >= 8 || n == 0) return int64_t(v);
        uint64_t sign = uint64_t(1) << (8 * n - 1);
        return int64_t((v ^ sign) - sign);
    };
    if (ty.kind == TK::Enum) {
        uint64_t mask = n >= 8 ? ~uint64_t(0) : ((uint64_t(1) << (8 * n)) - 1);
        for (auto &e : ty.enums)
            if ((e.second & mask) == (u & mask)) return ty.enum_class ? ty.name + "::" + e.first : e.first;
        return std::to_string(sext(u));
    }
    if (ty.enc == dw::ATE_boolean) return u ? "true" : "false";
    if (ty.enc == dw::ATE_float) {
        double d = 0;
        if (raw.size() == 4) {
            float f;
            memcpy(&f, raw.data(), 4);
            d = double(f);
        } else if (raw.size() == 8) memcpy(&d, raw.data(), 8);
        else if (raw.size() >= 10) {
            long double ld = 0;
            memcpy(&ld, raw.data(), std::min<size_t>(raw.size(), sizeof ld));
            d = double(ld);
        }
        return fmt_double(d);
    }
    bool is_signed = ty.enc == dw::ATE_signed || ty.enc == dw::ATE_signed_char;
    if (T.is_charlike(s)) return char_repr(is_signed ? sext(u) : int64_t(u));
    if (raw.size() == 16) {
        unsigned __int128 v = 0;
        for (int i = 15; i >= 0; --i) v = (v << 8) | uint8_t(raw[size_t(i)]);
        bool neg = is_signed && (uint8_t(raw[15]) & 0x80);
        if (neg) v = ~v + 1;
        std::string digits;
        do {
            digits += char('0' + int(v % 10));
            v /= 10;
        } while (v);
        if (neg) digits += '-';
        std::reverse(digits.begin(), digits.end());
        return digits;
    }
    return is_signed ? std::to_string(sext(u)) : std::to_string(u);
}
int Renderer::scalar(uint64_t addr, int type, const std::string &ty) {
    int s = T.strip(type);
    const Type st = T.at(s);
    std::string raw = c_.mem.bytes(addr, size_t(st.size));
    std::string k = "int";
    if (st.kind == TK::Enum) k = "enum";
    else if (st.enc == dw::ATE_boolean) k = "bool";
    else if (st.enc == dw::ATE_float) k = "float";
    else if (T.is_charlike(s)) k = "char";
    return c_.I.val("\"k\":\"" + k + "\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(scalar_text(raw, s)));
}
int Renderer::bitfield(uint64_t addr, const Field &f, const std::string &ty) {
    size_t nb = size_t((f.bit_offset + f.bit_size + 7) / 8);
    std::string raw = c_.mem.bytes(addr, nb);
    unsigned __int128 bits = 0;
    for (size_t i = nb; i-- > 0;) bits = (bits << 8) | uint8_t(raw[i]);
    uint64_t v = uint64_t(bits >> f.bit_offset);
    if (f.bit_size < 64) v &= (uint64_t(1) << f.bit_size) - 1;
    int s = T.strip(f.type);
    const Type st = T.at(s);
    bool is_signed = st.kind == TK::Base && (st.enc == dw::ATE_signed || st.enc == dw::ATE_signed_char);
    if (is_signed && f.bit_size < 64 && (v >> (f.bit_size - 1)) & 1) v |= ~uint64_t(0) << f.bit_size;
    std::string bytes(std::max<size_t>(size_t(st.size), 1), '\0');
    for (size_t i = 0; i < bytes.size() && i < 8; ++i) bytes[i] = char((v >> (8 * i)) & 0xff);
    std::string k = st.kind == TK::Enum ? "enum" : st.enc == dw::ATE_boolean ? "bool" : T.is_charlike(s) ? "char" : "int";
    return c_.I.val("\"k\":\"" + k + "\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(scalar_text(bytes, s)));
}
std::string Renderer::cstring(uint64_t addr, bool &ok) {
    size_t cap = size_t(c_.lim.array_elems);
    std::string raw(cap + 1, '\0');
    if (!c_.mem.read(addr, &raw[0], cap + 1)) {
        raw.clear();
        for (size_t i = 0; i <= cap; ++i) {
            char ch;
            if (!c_.mem.read(addr + i, &ch, 1)) break;
            raw += ch;
        }
        if (raw.empty()) {
            ok = false;
            return "";
        }
    }
    ok = true;
    size_t nul = raw.find('\0');
    std::string text = nul == std::string::npos ? raw : raw.substr(0, nul);
    return utf8_sanitize(text.substr(0, cap));
}
int Renderer::pointer_value(uint64_t v, int ptype, const std::string &ty) {
    std::string body = "\"k\":\"ptr\",\"ty\":" + json_str(ty) + ",\"addr\":" + json_str(hex_addr(v));
    int target = T.at(T.strip(ptype)).target;
    if (v != 0) {
        if (T.is_charlike(target)) {
            bool ok;
            std::string s = cstring(v, ok);
            if (ok) body += ",\"s\":" + json_str(s);
            if (c_.prog.in_rodata(v)) body += ",\"ro\":true";
        } else {
            TK tk = T.at(T.strip(target)).kind;
            if (tk != TK::Void && tk != TK::Func) sightings.push_back({v, target});
        }
    }
    return c_.I.val(body);
}
int Renderer::char_array(uint64_t addr, int64_t n, const std::string &ty) {
    size_t scan = size_t(std::min<int64_t>(std::max<int64_t>(n, 0), int64_t(CSTRING_SCAN)));
    std::string raw = scan ? c_.mem.bytes(addr, scan) : std::string();
    size_t nul = raw.find('\0');
    std::string text = nul == std::string::npos ? raw : raw.substr(0, nul);
    size_t cap = size_t(c_.lim.array_elems);
    std::string body = "\"k\":\"str\",\"ty\":" + json_str(ty) + ",\"r\":" + json_str(utf8_sanitize(text.substr(0, cap))) + ",\"len\":" + std::to_string(text.size()) + ",\"cap\":" + std::to_string(n);
    if (nul == std::string::npos) body += ",\"unterminated\":true";
    if (text.size() > cap) body += ",\"trunc\":{\"shown\":" + std::to_string(cap) + ",\"total\":" + std::to_string(text.size()) + "}";
    return c_.I.val(body);
}
int Renderer::array(uint64_t addr, int s, const std::string &ty, int depth) {
    const Type at_ = T.at(s);
    int64_t n = std::max<int64_t>(at_.count, 0);
    int elem = at_.target;
    if (T.is_charlike(elem)) return char_array(addr, at_.count, ty);
    int64_t shown = take(n);
    uint64_t esz = T.size(elem);
    std::string e = "[";
    for (int64_t i = 0; i < shown; ++i) {
        if (i) e += ",";
        e += std::to_string(value(addr + uint64_t(i) * esz, elem, depth + 1));
    }
    std::string body = "\"k\":\"arr\",\"ty\":" + json_str(ty);
    if (shown < n) {
        e += std::string(shown ? "," : "") + json_str(ELLIPSIS) + "]";
        body += ",\"e\":" + e + ",\"trunc\":{\"shown\":" + std::to_string(shown) + ",\"total\":" + std::to_string(n) + "}";
    } else body += ",\"e\":" + e + "]";
    return c_.I.val(body);
}
bool Renderer::empty_struct(int t) {
    int s = T.strip(t);
    const Type st = T.at(s);
    if (st.kind != TK::Struct && st.kind != TK::Union) return false;
    for (auto &f : st.fields) {
        if (f.artificial) continue;
        if (!f.base) return false;
        if (!empty_struct(f.type)) return false;
    }
    return true;
}
int Renderer::structure(uint64_t addr, int s, const std::string &ty, int depth) {
    const Type st = T.at(s);
    std::string f = "[";
    bool first = true;
    for (auto &fd : st.fields) {
        if (fd.artificial) continue;
        if (fd.base && empty_struct(fd.type)) continue;
        int id = fd.bit_size ? bitfield(addr + fd.offset, fd, T.name(fd.type)) : value(addr + fd.offset, fd.type, depth + 1);
        if (!first) f += ",";
        first = false;
        f += "[" + json_str(fd.base ? T.name(fd.type) : fd.name) + "," + std::to_string(id) + "]";
    }
    f += "]";
    return c_.I.val("\"k\":\"struct\",\"ty\":" + json_str(ty) + ",\"f\":" + f);
}
int Renderer::value(uint64_t addr, int type, int depth) {
    std::string ty = T.name(type);
    try {
        int s = T.strip(type);
        TK k = T.at(s).kind;
        if (k == TK::LRef || k == TK::RRef) {
            uint64_t target = c_.mem.u64(addr);
            int inner = value(target, T.at(s).target, depth + 1);
            return c_.I.val("\"k\":\"ref\",\"ty\":" + json_str(ty) + ",\"addr\":" + json_str(hex_addr(target)) + ",\"v\":" + std::to_string(inner));
        }
        if (depth >= MAX_DEPTH) return opaque(ty, ELLIPSIS);
        switch (k) {
        case TK::Struct: case TK::Union: {
            int out;
            if (T.is_std(s) && std_value(addr, s, ty, depth, out)) return out;
            return structure(addr, s, ty, depth);
        }
        case TK::Base: case TK::Enum: return scalar(addr, type, ty);
        case TK::Pointer: return pointer_value(c_.mem.u64(addr), s, ty);
        case TK::Array: return array(addr, s, ty, depth);
        case TK::Other:
            if (T.at(s).name == "std::nullptr_t") return opaque(ty, "0x0");
            return opaque(ty, "?");
        case TK::MemberPtr: return opaque(ty, hex_addr(c_.mem.u64(addr)));
        default: return opaque(ty, "?");
        }
    } catch (const MemoryError &) {
        return opaque(ty, "<unreadable>");
    }
}
std::string Renderer::summary(uint64_t addr, int type, int depth) {
    if (depth > 3) return "...";
    try {
        int s = T.strip(type);
        const Type st = T.at(s);
        switch (st.kind) {
        case TK::Base: case TK::Enum: return scalar_text(c_.mem.bytes(addr, size_t(st.size)), s);
        case TK::Pointer: return hex_addr(c_.mem.u64(addr));
        case TK::LRef: case TK::RRef: return summary(c_.mem.u64(addr), st.target, depth + 1);
        case TK::Array: {
            std::string out = "{";
            int64_t n = std::min<int64_t>(st.count, 10);
            uint64_t esz = T.size(st.target);
            for (int64_t i = 0; i < n; ++i) {
                if (i) out += ", ";
                out += summary(addr + uint64_t(i) * esz, st.target, depth + 1);
            }
            if (st.count > n) out += "...";
            return out + "}";
        }
        case TK::Struct: case TK::Union: {
            std::string base = T.template_base(s);
            if (base == "std::__cxx11::basic_string" || base == "std::basic_string") {
                uint64_t o1, o2, ol;
                int t1, t2, tl;
                if (T.find_field(s, "_M_dataplus", o1, t1) && T.find_field(t1, "_M_p", o2, t2) && T.find_field(s, "_M_string_length", ol, tl)) {
                    uint64_t p = c_.mem.u64(addr + o1 + o2), len = c_.mem.u64(addr + ol);
                    if (len > 100) len = 100;
                    return json_str(utf8_sanitize(c_.mem.bytes(p, size_t(len))));
                }
                return "\"?\"";
            }
            if (T.is_std(s) && base != "std::pair") return "{...}";
            std::string out = "{";
            bool first = true;
            for (auto &f : st.fields) {
                if (f.artificial || f.base) continue;
                if (!first) out += ", ";
                first = false;
                out += f.name + " = " + summary(addr + f.offset, f.type, depth + 1);
            }
            return out + "}";
        }
        default: return "?";
        }
    } catch (const MemoryError &) {
        return "<unreadable>";
    }
}
}
