#include "cvdb/dwarf_info.hpp"
#include <algorithm>
namespace cvdb {
namespace {
const uint8_t *bytes(std::string_view s) { return reinterpret_cast<const uint8_t *>(s.data()); }
}
const std::unordered_map<uint64_t, DwarfInfo::Abbrev> &DwarfInfo::abbrevs(uint64_t off) {
    auto it = abbrev_cache_.find(off);
    if (it != abbrev_cache_.end()) return it->second;
    auto &table = abbrev_cache_[off];
    if (off >= abbrev_.size()) throw DwarfError("abbreviation offset out of range");
    ByteReader r(bytes(abbrev_) + off, bytes(abbrev_) + abbrev_.size());
    while (r.p < r.end) {
        uint64_t code = r.uleb();
        if (code == 0) break;
        Abbrev a;
        a.tag = uint16_t(r.uleb());
        a.children = r.u8() != 0;
        while (true) {
            uint16_t at = uint16_t(r.uleb());
            uint16_t form = uint16_t(r.uleb());
            int64_t imp = 0;
            if (form == dw::FORM_implicit_const) imp = r.sleb();
            if (at == 0 && form == 0) break;
            a.attrs.push_back({at, form, imp});
        }
        table.emplace(code, std::move(a));
    }
    return table;
}
bool DwarfInfo::load(const BinaryFile &elf, std::string &err) {
    info_ = elf.contents(".debug_info");
    abbrev_ = elf.contents(".debug_abbrev");
    str_section = elf.contents(".debug_str");
    line_str_section = elf.contents(".debug_line_str");
    line_section = elf.contents(".debug_line");
    str_offsets_ = elf.contents(".debug_str_offsets");
    addr_ = elf.contents(".debug_addr");
    rnglists_ = elf.contents(".debug_rnglists");
    ranges_ = elf.contents(".debug_ranges");
    if (info_.empty()) {
        err = elf.path() + " has no debugging information (compile with -g)";
        return false;
    }
    try {
        size_t pos = 0;
        const uint8_t *base = bytes(info_);
        while (pos + 11 <= info_.size()) {
            ByteReader r(base + pos, base + info_.size());
            Cu cu;
            cu.off = pos;
            uint64_t len = r.u32();
            if (len == 0xffffffffu) {
                len = r.u64();
                cu.dwarf64 = true;
            }
            r.need(len);
            const uint8_t *unit_end = r.p + len;
            cu.version = r.u16();
            uint8_t unit_type = 1;
            uint64_t aoff;
            if (cu.version >= 5) {
                unit_type = r.u8();
                cu.addr_size = r.u8();
                aoff = r.offset(cu.dwarf64);
                if (unit_type == 4 || unit_type == 5) r.u64();
                else if (unit_type == 2 || unit_type == 6) {
                    r.u64();
                    r.offset(cu.dwarf64);
                }
            } else {
                aoff = r.offset(cu.dwarf64);
                cu.addr_size = r.u8();
            }
            const auto &table = abbrevs(aoff);
            uint32_t cu_index = uint32_t(cus.size());
            cus.push_back(cu);
            std::vector<uint32_t> stack;
            std::vector<uint32_t> last_child;
            ByteReader d(r.p, unit_end);
            while (d.p < d.end) {
                uint64_t off = uint64_t(d.p - base);
                uint64_t code = d.uleb();
                if (code == 0) {
                    if (stack.empty()) continue;
                    stack.pop_back();
                    last_child.pop_back();
                    continue;
                }
                auto ai = table.find(code);
                if (ai == table.end()) throw DwarfError("unknown abbreviation code");
                const Abbrev &ab = ai->second;
                Die die;
                die.off = off;
                die.tag = ab.tag;
                die.cu = cu_index;
                die.attr_begin = uint32_t(attrs.size());
                die.attr_count = uint16_t(ab.attrs.size());
                for (auto &spec : ab.attrs) {
                    Attr a;
                    a.at = spec.at;
                    uint16_t form = spec.form;
                    while (form == dw::FORM_indirect) form = uint16_t(d.uleb());
                    a.form = form;
                    switch (form) {
                    case dw::FORM_addr: a.u = d.le(cus[cu_index].addr_size); break;
                    case dw::FORM_addrx: case dw::FORM_GNU_addr_index: a.u = d.uleb(); break;
                    case dw::FORM_addrx1: a.u = d.le(1); break;
                    case dw::FORM_addrx2: a.u = d.le(2); break;
                    case dw::FORM_addrx3: a.u = d.le(3); break;
                    case dw::FORM_addrx4: a.u = d.le(4); break;
                    case dw::FORM_block1: a.len = d.u8(); a.blk = d.p; d.skip(a.len); break;
                    case dw::FORM_block2: a.len = d.u16(); a.blk = d.p; d.skip(a.len); break;
                    case dw::FORM_block4: a.len = d.u32(); a.blk = d.p; d.skip(a.len); break;
                    case dw::FORM_block: case dw::FORM_exprloc: a.len = d.uleb(); a.blk = d.p; d.skip(a.len); break;
                    case dw::FORM_data1: case dw::FORM_ref1: case dw::FORM_flag: case dw::FORM_strx1: a.u = d.le(1); break;
                    case dw::FORM_data2: case dw::FORM_ref2: case dw::FORM_strx2: a.u = d.le(2); break;
                    case dw::FORM_strx3: a.u = d.le(3); break;
                    case dw::FORM_data4: case dw::FORM_ref4: case dw::FORM_strx4: case dw::FORM_ref_sup4: a.u = d.le(4); break;
                    case dw::FORM_data8: case dw::FORM_ref8: case dw::FORM_ref_sig8: case dw::FORM_ref_sup8: a.u = d.le(8); break;
                    case dw::FORM_data16: a.blk = d.p; a.len = 16; d.skip(16); break;
                    case dw::FORM_sdata: a.u = uint64_t(d.sleb()); break;
                    case dw::FORM_udata: case dw::FORM_ref_udata: case dw::FORM_strx: case dw::FORM_GNU_str_index:
                    case dw::FORM_loclistx: case dw::FORM_rnglistx: a.u = d.uleb(); break;
                    case dw::FORM_string: a.blk = d.p; d.cstr(); a.len = uint64_t(d.p - a.blk - 1); break;
                    case dw::FORM_strp: case dw::FORM_line_strp: case dw::FORM_sec_offset: case dw::FORM_strp_sup:
                    case dw::FORM_GNU_strp_alt: case dw::FORM_GNU_ref_alt: a.u = d.offset(cus[cu_index].dwarf64); break;
                    case dw::FORM_ref_addr: a.u = cus[cu_index].version <= 2 ? d.le(cus[cu_index].addr_size) : d.offset(cus[cu_index].dwarf64); break;
                    case dw::FORM_flag_present: a.u = 1; break;
                    case dw::FORM_implicit_const: a.u = uint64_t(spec.implicit); break;
                    default: throw DwarfError("unsupported DWARF form " + std::to_string(form));
                    }
                    if (form == dw::FORM_ref1 || form == dw::FORM_ref2 || form == dw::FORM_ref4 || form == dw::FORM_ref8 || form == dw::FORM_ref_udata) a.u += cus[cu_index].off;
                    attrs.push_back(a);
                }
                uint32_t idx = uint32_t(dies.size());
                if (!stack.empty()) {
                    die.parent = stack.back();
                    if (last_child.back() == NONE) dies[stack.back()].first_child = idx;
                    else dies[last_child.back()].next_sibling = idx;
                    last_child.back() = idx;
                }
                dies.push_back(die);
                if (cus[cu_index].root == NONE) cus[cu_index].root = idx;
                if (ab.children) {
                    stack.push_back(idx);
                    last_child.push_back(NONE);
                }
            }
            Cu &c = cus[cu_index];
            if (c.root != NONE) {
                uint32_t root = c.root;
                if (auto *a = attr(root, dw::AT_str_offsets_base)) c.str_offsets_base = a->u;
                if (auto *a = attr(root, dw::AT_addr_base)) c.addr_base = a->u;
                if (auto *a = attr(root, dw::AT_rnglists_base)) c.rnglists_base = a->u;
                if (auto *a = attr(root, dw::AT_low_pc)) c.low_pc = addr_value(root, *a);
                if (auto *a = attr(root, dw::AT_stmt_list)) {
                    c.stmt_list = a->u;
                    c.has_stmt = true;
                }
                if (const char *s = str(root, dw::AT_name)) c.name = s;
                if (const char *s = str(root, dw::AT_comp_dir)) c.comp_dir = s;
            }
            pos = size_t(unit_end - base);
        }
    } catch (const DwarfError &e) {
        err = std::string("cannot read the debugging information: ") + e.what();
        return false;
    }
    return true;
}
const Attr *DwarfInfo::attr(uint32_t die, uint16_t at) const {
    if (die == NONE || die >= dies.size()) return nullptr;
    const Die &d = dies[die];
    for (uint32_t i = 0; i < d.attr_count; ++i)
        if (attrs[d.attr_begin + i].at == at) return &attrs[d.attr_begin + i];
    return nullptr;
}
const Attr *DwarfInfo::attr_follow(uint32_t die, uint16_t at) const {
    for (int hop = 0; hop < 8 && die != NONE; ++hop) {
        if (const Attr *a = attr(die, at)) return a;
        uint32_t next = ref(die, dw::AT_specification);
        if (next == NONE) next = ref(die, dw::AT_abstract_origin);
        die = next;
    }
    return nullptr;
}
bool DwarfInfo::flag(uint32_t die, uint16_t at) const {
    const Attr *a = attr(die, at);
    return a && a->u != 0;
}
uint64_t DwarfInfo::constant(const Attr &a) const {
    if (a.form == dw::FORM_data16 && a.blk) {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(a.blk[i]) << (8 * i);
        return v;
    }
    if ((a.form == dw::FORM_block1 || a.form == dw::FORM_block2 || a.form == dw::FORM_block4 || a.form == dw::FORM_block) && a.blk) {
        uint64_t v = 0;
        for (uint64_t i = 0; i < a.len && i < 8; ++i) v |= uint64_t(a.blk[i]) << (8 * i);
        return v;
    }
    return a.u;
}
int64_t DwarfInfo::signed_constant(const Attr &a) const {
    switch (a.form) {
    case dw::FORM_data1: return int8_t(a.u);
    case dw::FORM_data2: return int16_t(a.u);
    case dw::FORM_data4: return int32_t(a.u);
    default: return int64_t(constant(a));
    }
}
uint64_t DwarfInfo::udata(uint32_t die, uint16_t at, uint64_t def) const {
    const Attr *a = attr(die, at);
    return a ? constant(*a) : def;
}
int64_t DwarfInfo::sdata(uint32_t die, uint16_t at, int64_t def) const {
    const Attr *a = attr(die, at);
    return a ? signed_constant(*a) : def;
}
const char *DwarfInfo::string_of(uint32_t die, const Attr &a) const {
    switch (a.form) {
    case dw::FORM_string: return reinterpret_cast<const char *>(a.blk);
    case dw::FORM_strp: return a.u < str_section.size() ? str_section.data() + a.u : nullptr;
    case dw::FORM_line_strp: return a.u < line_str_section.size() ? line_str_section.data() + a.u : nullptr;
    case dw::FORM_strx: case dw::FORM_strx1: case dw::FORM_strx2: case dw::FORM_strx3: case dw::FORM_strx4: case dw::FORM_GNU_str_index: {
        const Cu &cu = cus[dies[die].cu];
        size_t w = cu.dwarf64 ? 8 : 4;
        uint64_t at = cu.str_offsets_base + a.u * w;
        if (at + w > str_offsets_.size()) return nullptr;
        ByteReader r(bytes(str_offsets_) + at, bytes(str_offsets_) + str_offsets_.size());
        uint64_t off = r.offset(cu.dwarf64);
        return off < str_section.size() ? str_section.data() + off : nullptr;
    }
    default: return nullptr;
    }
}
const char *DwarfInfo::str(uint32_t die, uint16_t at) const {
    const Attr *a = attr(die, at);
    return a ? string_of(die, *a) : nullptr;
}
const char *DwarfInfo::name(uint32_t die) const {
    for (int hop = 0; hop < 8 && die != NONE; ++hop) {
        if (const char *s = str(die, dw::AT_name)) return s;
        uint32_t next = ref(die, dw::AT_specification);
        if (next == NONE) next = ref(die, dw::AT_abstract_origin);
        die = next;
    }
    return nullptr;
}
uint32_t DwarfInfo::by_offset(uint64_t off) const {
    auto it = std::lower_bound(dies.begin(), dies.end(), off, [](const Die &d, uint64_t o) { return d.off < o; });
    if (it == dies.end() || it->off != off) return NONE;
    return uint32_t(it - dies.begin());
}
uint32_t DwarfInfo::ref(uint32_t die, uint16_t at) const {
    const Attr *a = attr(die, at);
    if (!a) return NONE;
    if (a->form == dw::FORM_ref_sig8 || a->form == dw::FORM_GNU_ref_alt || a->form == dw::FORM_ref_sup4 || a->form == dw::FORM_ref_sup8) return NONE;
    return by_offset(a->u);
}
uint32_t DwarfInfo::ref_follow(uint32_t die, uint16_t at) const {
    const Attr *a = attr_follow(die, at);
    if (!a) return NONE;
    return by_offset(a->u);
}
uint64_t DwarfInfo::addr_value(uint32_t die, const Attr &a) const {
    switch (a.form) {
    case dw::FORM_addrx: case dw::FORM_addrx1: case dw::FORM_addrx2: case dw::FORM_addrx3: case dw::FORM_addrx4: case dw::FORM_GNU_addr_index: {
        const Cu &cu = cus[dies[die].cu];
        uint64_t at = cu.addr_base + a.u * cu.addr_size;
        if (at + cu.addr_size > addr_.size()) return 0;
        ByteReader r(bytes(addr_) + at, bytes(addr_) + addr_.size());
        return r.le(cu.addr_size);
    }
    default: return a.u;
    }
}
bool DwarfInfo::ranges(uint32_t die, std::vector<std::pair<uint64_t, uint64_t>> &out) const {
    out.clear();
    const Attr *lo = attr(die, dw::AT_low_pc);
    const Attr *hi = attr(die, dw::AT_high_pc);
    if (lo && hi) {
        uint64_t l = addr_value(die, *lo);
        uint64_t h = (hi->form == dw::FORM_addr || hi->form == dw::FORM_addrx || (hi->form >= dw::FORM_addrx1 && hi->form <= dw::FORM_addrx4)) ? addr_value(die, *hi) : l + constant(*hi);
        out.push_back({l, h});
        return true;
    }
    const Attr *rg = attr(die, dw::AT_ranges);
    if (!rg) return false;
    const Cu &cu = cus[dies[die].cu];
    uint64_t base = cu.low_pc;
    try {
        if (cu.version >= 5) {
            uint64_t off = rg->u;
            if (rg->form == dw::FORM_rnglistx) {
                size_t w = cu.dwarf64 ? 8 : 4;
                uint64_t at = cu.rnglists_base + rg->u * w;
                if (at + w > rnglists_.size()) return false;
                ByteReader ir(bytes(rnglists_) + at, bytes(rnglists_) + rnglists_.size());
                off = cu.rnglists_base + ir.offset(cu.dwarf64);
            }
            if (off >= rnglists_.size()) return false;
            ByteReader r(bytes(rnglists_) + off, bytes(rnglists_) + rnglists_.size());
            auto addrx = [&](uint64_t i) {
                uint64_t at = cu.addr_base + i * cu.addr_size;
                if (at + cu.addr_size > addr_.size()) return uint64_t(0);
                ByteReader ar(bytes(addr_) + at, bytes(addr_) + addr_.size());
                return ar.le(cu.addr_size);
            };
            while (true) {
                uint8_t kind = r.u8();
                if (kind == 0) break;
                if (kind == 1) base = addrx(r.uleb());
                else if (kind == 2) {
                    uint64_t a = addrx(r.uleb()), b = addrx(r.uleb());
                    out.push_back({a, b});
                } else if (kind == 3) {
                    uint64_t a = addrx(r.uleb());
                    out.push_back({a, a + r.uleb()});
                } else if (kind == 4) {
                    uint64_t a = r.uleb(), b = r.uleb();
                    out.push_back({base + a, base + b});
                } else if (kind == 5) base = r.le(cu.addr_size);
                else if (kind == 6) {
                    uint64_t a = r.le(cu.addr_size), b = r.le(cu.addr_size);
                    out.push_back({a, b});
                } else if (kind == 7) {
                    uint64_t a = r.le(cu.addr_size);
                    out.push_back({a, a + r.uleb()});
                } else break;
            }
        } else {
            if (rg->u >= ranges_.size()) return false;
            ByteReader r(bytes(ranges_) + rg->u, bytes(ranges_) + ranges_.size());
            while (true) {
                uint64_t a = r.le(cu.addr_size), b = r.le(cu.addr_size);
                if (a == 0 && b == 0) break;
                if (a == ~uint64_t(0)) base = b;
                else out.push_back({base + a, base + b});
            }
        }
    } catch (const DwarfError &) {
    }
    return !out.empty();
}
}
