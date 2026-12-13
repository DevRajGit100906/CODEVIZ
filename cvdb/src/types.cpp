#include "cvdb/types.hpp"
#include <algorithm>
#include <deque>
namespace cvdb {
namespace {
bool ident_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_'; }
std::string replace_words(std::string s, const std::string &from, const std::string &to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        bool left = pos == 0 || !ident_char(s[pos - 1]);
        bool right = pos + from.size() >= s.size() || !ident_char(s[pos + from.size()]);
        if (left && right) {
            s.replace(pos, from.size(), to);
            pos += to.size();
        } else pos += from.size();
    }
    return s;
}
std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(' ');
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(' ');
    return s.substr(a, b - a + 1);
}
std::string canon_args(const std::string &s, size_t &i, bool top);
std::string canon_one(const std::string &s, size_t &i) {
    std::string out;
    while (i < s.size()) {
        char c = s[i];
        if (c == '<') {
            ++i;
            out += canon_args(s, i, false);
            continue;
        }
        if (c == ',' || c == '>') break;
        if (c == '(') {
            int depth = 0;
            while (i < s.size()) {
                if (s[i] == '(') ++depth;
                if (s[i] == ')') --depth;
                out += s[i++];
                if (depth == 0) break;
            }
            continue;
        }
        out += c;
        ++i;
    }
    return out;
}
std::string canon_args(const std::string &s, size_t &i, bool) {
    std::vector<std::string> args;
    while (i < s.size()) {
        std::string a = trim(canon_one(s, i));
        if (a.rfind("const ", 0) == 0 && a.find('*') == std::string::npos && a.find('&') == std::string::npos) a = a.substr(6) + " const";
        args.push_back(a);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        if (i < s.size() && s[i] == '>') ++i;
        break;
    }
    std::string out = "<";
    for (size_t k = 0; k < args.size(); ++k) {
        if (k) out += ", ";
        out += args[k];
    }
    if (!args.empty() && !args.back().empty() && args.back().back() == '>') out += " ";
    return out + ">";
}
}
std::string canonical_type_name(const std::string &raw) {
    std::string s = raw;
    s = replace_words(s, "long long unsigned int", "unsigned long long");
    s = replace_words(s, "long long int", "long long");
    s = replace_words(s, "long unsigned int", "unsigned long");
    s = replace_words(s, "short unsigned int", "unsigned short");
    s = replace_words(s, "long int", "long");
    s = replace_words(s, "short int", "short");
    s = replace_words(s, "__int128 unsigned", "unsigned __int128");
    if (s.find('<') == std::string::npos || s.find("operator") != std::string::npos || s.find("lambda") != std::string::npos) return s;
    size_t i = 0;
    std::string out;
    while (i < s.size()) {
        if (s[i] == '<') {
            ++i;
            out += canon_args(s, i, true);
        } else out += s[i++];
    }
    return out;
}
int TypeTable::void_type() {
    if (void_ < 0) {
        void_ = int(types_.size());
        Type t;
        t.kind = TK::Void;
        t.name = "void";
        types_.push_back(t);
    }
    return void_;
}
int TypeTable::synthetic_base(const std::string &name, uint64_t size, uint8_t enc) {
    auto it = synth_.find(name);
    if (it != synth_.end()) return it->second;
    Type t;
    t.kind = TK::Base;
    t.name = name;
    t.size = size;
    t.enc = enc;
    int id = int(types_.size());
    types_.push_back(t);
    synth_[name] = id;
    return id;
}
int TypeTable::array_of(int elem, int64_t n) {
    auto key = std::make_pair(elem, n);
    auto it = arrays_.find(key);
    if (it != arrays_.end()) return it->second;
    Type t;
    t.kind = TK::Array;
    t.target = elem;
    t.count = n;
    int id = int(types_.size());
    types_.push_back(t);
    types_[size_t(id)].size = n > 0 ? uint64_t(n) * size(elem) : 0;
    arrays_[key] = id;
    return id;
}
int TypeTable::pointer_to(int target) {
    auto it = pointers_.find(target);
    if (it != pointers_.end()) return it->second;
    Type t;
    t.kind = TK::Pointer;
    t.target = target;
    t.size = 8;
    int id = int(types_.size());
    types_.push_back(t);
    pointers_[target] = id;
    return id;
}
std::string TypeTable::qualified(uint32_t die) {
    if (die == NONE) return "";
    std::vector<std::string> parts;
    uint32_t cur = die;
    const char *own = d_.name(die);
    parts.push_back(own ? own : "");
    uint32_t spec = d_.ref(die, dw::AT_specification);
    if (spec == NONE) {
        uint32_t org = d_.ref(die, dw::AT_abstract_origin);
        if (org != NONE) {
            uint32_t s2 = d_.ref(org, dw::AT_specification);
            spec = s2 != NONE ? s2 : org;
        }
    }
    if (spec != NONE) cur = spec;
    uint32_t p = d_.dies[cur].parent;
    while (p != NONE) {
        uint16_t tag = d_.dies[p].tag;
        if (tag == dw::TAG_namespace) {
            const char *n = d_.str(p, dw::AT_name);
            parts.push_back(n ? n : "(anonymous namespace)");
        } else if (tag == dw::TAG_structure_type || tag == dw::TAG_class_type || tag == dw::TAG_union_type) {
            const char *n = d_.str(p, dw::AT_name);
            if (n) parts.push_back(n);
        } else break;
        p = d_.dies[p].parent;
    }
    std::string out;
    for (size_t k = parts.size(); k-- > 0;) {
        if (!out.empty()) out += "::";
        out += parts[k];
    }
    return canonical_type_name(out);
}
int TypeTable::from_die(uint32_t die) {
    if (die == NONE) return void_type();
    auto it = by_die_.find(die);
    if (it != by_die_.end()) return it->second;
    int id = int(types_.size());
    types_.emplace_back();
    types_[size_t(id)].die = die;
    by_die_[die] = id;
    uint16_t tag = d_.dies[die].tag;
    auto target_of = [&](uint32_t x) { return from_die(d_.ref(x, dw::AT_type)); };
    switch (tag) {
    case dw::TAG_base_type: {
        Type &t = types_[size_t(id)];
        t.kind = TK::Base;
        const char *n = d_.str(die, dw::AT_name);
        t.name = canonical_type_name(n ? n : "?");
        t.size = d_.udata(die, dw::AT_byte_size);
        t.enc = uint8_t(d_.udata(die, dw::AT_encoding));
        break;
    }
    case dw::TAG_unspecified_type: {
        Type &t = types_[size_t(id)];
        t.kind = TK::Other;
        const char *n = d_.str(die, dw::AT_name);
        t.name = n && std::string(n) == "decltype(nullptr)" ? "std::nullptr_t" : (n ? n : "?");
        t.size = 8;
        break;
    }
    case dw::TAG_pointer_type: case dw::TAG_reference_type: case dw::TAG_rvalue_reference_type: {
        int tg = target_of(die);
        Type &t = types_[size_t(id)];
        t.kind = tag == dw::TAG_pointer_type ? TK::Pointer : tag == dw::TAG_reference_type ? TK::LRef : TK::RRef;
        t.target = tg;
        t.size = 8;
        break;
    }
    case dw::TAG_const_type: case dw::TAG_volatile_type: {
        int tg = target_of(die);
        Type &t = types_[size_t(id)];
        t.kind = tag == dw::TAG_const_type ? TK::Const : TK::Volatile;
        t.target = tg;
        break;
    }
    case dw::TAG_restrict_type: case dw::TAG_atomic_type: {
        int tg = target_of(die);
        Type &t = types_[size_t(id)];
        t.kind = TK::Typedef;
        t.target = tg;
        break;
    }
    case dw::TAG_typedef: {
        std::string q = qualified(die);
        int tg = target_of(die);
        Type &t = types_[size_t(id)];
        t.kind = TK::Typedef;
        t.name = q;
        t.target = tg;
        break;
    }
    case dw::TAG_array_type: {
        int elem = target_of(die);
        std::vector<int64_t> dims;
        d_.children(die, [&](uint32_t c) {
            if (d_.dies[c].tag != dw::TAG_subrange_type) return;
            int64_t n = -1;
            if (const Attr *a = d_.attr(c, dw::AT_count)) n = int64_t(d_.constant(*a));
            else if (const Attr *u = d_.attr(c, dw::AT_upper_bound)) {
                if (u->form == dw::FORM_exprloc || u->form == dw::FORM_ref4) n = -1;
                else n = d_.signed_constant(*u) - d_.sdata(c, dw::AT_lower_bound, 0) + 1;
            }
            dims.push_back(n);
        });
        if (dims.empty()) dims.push_back(-1);
        int cur = elem;
        for (size_t k = dims.size(); k-- > 0;) cur = array_of(cur, dims[k]);
        by_die_[die] = cur;
        return cur;
    }
    case dw::TAG_structure_type: case dw::TAG_class_type: case dw::TAG_union_type: {
        std::string q = qualified(die);
        std::vector<Field> fields;
        std::vector<std::pair<std::string, int>> tps;
        std::vector<std::pair<std::string, int64_t>> vps;
        d_.children(die, [&](uint32_t c) {
            uint16_t ct = d_.dies[c].tag;
            if (ct == dw::TAG_member || ct == dw::TAG_inheritance) {
                if (ct == dw::TAG_member && (d_.flag(c, dw::AT_declaration) || d_.flag(c, dw::AT_external))) return;
                Field f;
                f.type = from_die(d_.ref(c, dw::AT_type));
                f.base = ct == dw::TAG_inheritance;
                f.artificial = d_.flag(c, dw::AT_artificial);
                const char *n = d_.str(c, dw::AT_name);
                if (f.base) f.name = name(f.type);
                else f.name = n ? n : "<anon>";
                if (const Attr *a = d_.attr(c, dw::AT_data_member_location)) {
                    if (a->form == dw::FORM_exprloc || a->form == dw::FORM_block1) {
                        ByteReader r(a->blk, a->blk + a->len);
                        try {
                            if (r.p < r.end && r.u8() == dw::OP_plus_uconst) f.offset = r.uleb();
                            else return;
                        } catch (const DwarfError &) {
                            return;
                        }
                    } else f.offset = d_.constant(*a);
                }
                if (const Attr *bs = d_.attr(c, dw::AT_bit_size)) {
                    f.bit_size = uint32_t(d_.constant(*bs));
                    if (const Attr *bo = d_.attr(c, dw::AT_data_bit_offset)) {
                        uint64_t bits = d_.constant(*bo);
                        f.offset = bits / 8;
                        f.bit_offset = bits % 8;
                    }
                }
                fields.push_back(f);
            } else if (ct == dw::TAG_template_type_param) {
                const char *n = d_.str(c, dw::AT_name);
                tps.push_back({n ? n : "", from_die(d_.ref(c, dw::AT_type))});
            } else if (ct == dw::TAG_template_value_param) {
                const char *n = d_.str(c, dw::AT_name);
                int64_t v = 0;
                if (const Attr *a = d_.attr(c, dw::AT_const_value)) v = d_.signed_constant(*a);
                vps.push_back({n ? n : "", v});
            }
        });
        Type &t = types_[size_t(id)];
        t.kind = tag == dw::TAG_union_type ? TK::Union : TK::Struct;
        t.name = q;
        t.size = d_.udata(die, dw::AT_byte_size);
        t.incomplete = d_.flag(die, dw::AT_declaration);
        t.by_ref = d_.udata(die, dw::AT_calling_convention) == 5;
        t.fields = std::move(fields);
        t.tparams = std::move(tps);
        t.vparams = std::move(vps);
        break;
    }
    case dw::TAG_enumeration_type: {
        std::string q = qualified(die);
        uint64_t sz = d_.udata(die, dw::AT_byte_size, 4);
        uint64_t mask = sz >= 8 ? ~uint64_t(0) : ((uint64_t(1) << (sz * 8)) - 1);
        std::vector<std::pair<std::string, uint64_t>> en;
        d_.children(die, [&](uint32_t c) {
            if (d_.dies[c].tag != dw::TAG_enumerator) return;
            const char *n = d_.str(c, dw::AT_name);
            uint64_t v = 0;
            if (const Attr *a = d_.attr(c, dw::AT_const_value)) v = uint64_t(d_.signed_constant(*a)) & mask;
            en.push_back({n ? n : "?", v});
        });
        bool ec = d_.flag(die, dw::AT_enum_class);
        Type &t = types_[size_t(id)];
        t.kind = TK::Enum;
        t.name = q;
        t.size = sz;
        t.enums = std::move(en);
        t.enum_class = ec;
        t.incomplete = d_.flag(die, dw::AT_declaration);
        break;
    }
    case dw::TAG_subroutine_type: {
        int ret = target_of(die);
        std::vector<int> ps;
        bool va = false;
        d_.children(die, [&](uint32_t c) {
            if (d_.dies[c].tag == dw::TAG_formal_parameter) ps.push_back(from_die(d_.ref(c, dw::AT_type)));
            else if (d_.dies[c].tag == dw::TAG_unspecified_parameters) va = true;
        });
        Type &t = types_[size_t(id)];
        t.kind = TK::Func;
        t.target = ret;
        t.params = std::move(ps);
        t.varargs = va;
        t.size = 1;
        break;
    }
    case dw::TAG_ptr_to_member_type: {
        int tg = target_of(die);
        Type &t = types_[size_t(id)];
        t.kind = TK::MemberPtr;
        t.target = tg;
        t.size = types_[size_t(tg)].kind == TK::Func ? 16 : 8;
        break;
    }
    default: {
        Type &t = types_[size_t(id)];
        t.kind = TK::Other;
        const char *n = d_.name(die);
        t.name = n ? n : "?";
        break;
    }
    }
    return id;
}
int TypeTable::complete(int t) {
    const Type &ty = types_[size_t(t)];
    if (!ty.incomplete || ty.die == NONE) return t;
    if (!defs_built_) {
        defs_built_ = true;
        for (uint32_t i = 0; i < d_.dies.size(); ++i) {
            uint16_t tag = d_.dies[i].tag;
            if (tag != dw::TAG_structure_type && tag != dw::TAG_class_type && tag != dw::TAG_union_type && tag != dw::TAG_enumeration_type) continue;
            if (d_.flag(i, dw::AT_declaration) || !d_.has(i, dw::AT_byte_size) || !d_.has(i, dw::AT_name)) continue;
            std::string q = qualified(i);
            if (!defs_.count(q)) defs_[q] = i;
        }
    }
    std::string q = types_[size_t(t)].name;
    auto it = defs_.find(q);
    if (it == defs_.end()) return t;
    return from_die(it->second);
}
int TypeTable::strip_cv(int t) {
    for (int hop = 0; hop < 64 && t >= 0; ++hop) {
        TK k = types_[size_t(t)].kind;
        if (k == TK::Const || k == TK::Volatile) t = types_[size_t(t)].target;
        else break;
    }
    return t;
}
int TypeTable::strip(int t) {
    for (int hop = 0; hop < 64 && t >= 0; ++hop) {
        TK k = types_[size_t(t)].kind;
        if (k == TK::Const || k == TK::Volatile || k == TK::Typedef) t = types_[size_t(t)].target;
        else break;
    }
    if (t < 0) return void_type();
    if (types_[size_t(t)].incomplete) t = complete(t);
    return t;
}
uint64_t TypeTable::size(int t) {
    t = strip(t);
    const Type &ty = types_[size_t(t)];
    if (ty.kind == TK::Array) return ty.count > 0 ? uint64_t(ty.count) * size(ty.target) : 0;
    if (ty.kind == TK::Pointer || ty.kind == TK::LRef || ty.kind == TK::RRef) return 8;
    return ty.size;
}
uint64_t TypeTable::align(int t) {
    t = strip(t);
    const Type &ty = types_[size_t(t)];
    switch (ty.kind) {
    case TK::Base: case TK::Enum: return std::max<uint64_t>(1, std::min<uint64_t>(ty.size, 16));
    case TK::Pointer: case TK::LRef: case TK::RRef: case TK::MemberPtr: return 8;
    case TK::Array: return align(ty.target);
    case TK::Struct: case TK::Union: {
        uint64_t a = 1;
        std::vector<int> fts;
        for (auto &f : ty.fields) fts.push_back(f.type);
        for (int ft : fts) a = std::max(a, align(ft));
        return a;
    }
    default: return 1;
    }
}
bool TypeTable::is_charlike(int t) {
    t = strip(t);
    const Type &ty = types_[size_t(t)];
    if (ty.kind != TK::Base) return false;
    if (ty.enc == dw::ATE_UTF) return true;
    return ty.size == 1 && (ty.name == "char" || ty.name == "signed char" || ty.name == "unsigned char" || ty.name == "char8_t");
}
bool TypeTable::is_std(int t) {
    t = strip(t);
    const std::string &n = types_[size_t(t)].name;
    return n.rfind("std::", 0) == 0 || n.rfind("__gnu_cxx::", 0) == 0 || n.rfind("__gnu_debug::", 0) == 0;
}
std::string TypeTable::template_base(int t) {
    t = strip(t);
    const std::string &n = types_[size_t(t)].name;
    size_t lt = n.find('<');
    return lt == std::string::npos ? n : n.substr(0, lt);
}
bool TypeTable::find_field(int t, std::string_view fname, uint64_t &off, int &type) {
    std::deque<std::pair<int, uint64_t>> q;
    q.push_back({strip(t), 0});
    int guard = 0;
    while (!q.empty() && guard++ < 256) {
        auto [cur, base] = q.front();
        q.pop_front();
        cur = strip(cur);
        std::vector<Field> fs = types_[size_t(cur)].fields;
        for (auto &f : fs)
            if (!f.base && f.name == fname) {
                off = base + f.offset;
                type = f.type;
                return true;
            }
        for (auto &f : fs)
            if (f.base) q.push_back({f.type, base + f.offset});
    }
    return false;
}
int TypeTable::tparam(int t, std::string_view pname) {
    t = strip(t);
    for (auto &p : types_[size_t(t)].tparams)
        if (p.first == pname) return p.second;
    return -1;
}
bool TypeTable::vparam(int t, std::string_view pname, int64_t &v) {
    t = strip(t);
    for (auto &p : types_[size_t(t)].vparams)
        if (p.first == pname) {
            v = p.second;
            return true;
        }
    return false;
}
std::string TypeTable::decl(int t, const std::string &inner) {
    auto sp = [](const std::string &s) { return s.empty() ? std::string() : " " + s; };
    if (t < 0) return "void" + sp(inner);
    const Type ty = types_[size_t(t)];
    switch (ty.kind) {
    case TK::Void: return "void" + sp(inner);
    case TK::Base: case TK::Struct: case TK::Union: case TK::Enum: case TK::Other: return ty.name + sp(inner);
    case TK::Typedef: return ty.name.empty() ? decl(ty.target, inner) : ty.name + sp(inner);
    case TK::Pointer: case TK::LRef: case TK::RRef: {
        std::string sym = ty.kind == TK::Pointer ? "*" : ty.kind == TK::LRef ? "&" : "&&";
        int tg = ty.target;
        TK tk = tg >= 0 ? types_[size_t(tg)].kind : TK::Void;
        if (tk == TK::Array || tk == TK::Func) return decl(tg, "(" + sym + inner + ")");
        return decl(tg, sym + inner);
    }
    case TK::Const: case TK::Volatile: {
        std::string q = ty.kind == TK::Const ? "const" : "volatile";
        int tg = ty.target;
        TK tk = tg >= 0 ? types_[size_t(tg)].kind : TK::Void;
        if (tk == TK::Pointer || tk == TK::LRef || tk == TK::RRef) {
            const Type pt = types_[size_t(tg)];
            std::string sym = pt.kind == TK::Pointer ? "*" : "&";
            return decl(pt.target, sym + " " + q + sp(inner));
        }
        return q + " " + decl(tg, inner);
    }
    case TK::Array: return decl(ty.target, inner + "[" + (ty.count >= 0 ? std::to_string(ty.count) : "") + "]");
    case TK::Func: {
        std::string ps;
        for (size_t k = 0; k < ty.params.size(); ++k) {
            if (k) ps += ", ";
            ps += name(ty.params[k]);
        }
        if (ty.varargs) ps += ty.params.empty() ? "..." : ", ...";
        if (ps.empty()) ps = "void";
        return decl(ty.target, inner + "(" + ps + ")");
    }
    case TK::MemberPtr: return decl(ty.target, "*" + inner);
    }
    return "?";
}
std::string TypeTable::name(int t) {
    auto it = names_.find(t);
    if (it != names_.end()) return it->second;
    std::string n = decl(t, "");
    names_[t] = n;
    return n;
}
}
