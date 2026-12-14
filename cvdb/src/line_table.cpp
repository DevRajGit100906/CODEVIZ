#include "cvdb/line_table.hpp"
#include <algorithm>
namespace cvdb {
namespace {
bool drive_prefixed(const std::string &p) {
    return p.size() > 1 && p[1] == ':' && ((p[0] >= 'A' && p[0] <= 'Z') || (p[0] >= 'a' && p[0] <= 'z'));
}
bool absolute_path(const std::string &p) {
    if (p.empty()) return false;
    if (p[0] == '/' || p[0] == '\\') return true;
    return drive_prefixed(p) && (p[2] == '/' || p[2] == '\\');
}
}
std::string normalize_path(const std::string &raw) {
    std::string path = raw;
    for (char &c : path)
        if (c == '\\') c = '/';
    std::string drive;
    if (drive_prefixed(path)) {
        drive = path.substr(0, 2);
        path.erase(0, 2);
    }
    std::vector<std::string> parts;
    bool abs = !path.empty() && path[0] == '/';
    size_t i = 0;
    while (i <= path.size()) {
        size_t j = path.find('/', i);
        if (j == std::string::npos) j = path.size();
        std::string part = path.substr(i, j - i);
        if (part == "..") {
            if (!parts.empty() && parts.back() != "..") parts.pop_back();
            else if (!abs) parts.push_back(part);
        } else if (!part.empty() && part != ".") parts.push_back(part);
        i = j + 1;
    }
    std::string out = drive;
    if (abs) out += "/";
    for (size_t k = 0; k < parts.size(); ++k) {
        if (k) out += "/";
        out += parts[k];
    }
    return out.empty() ? "." : out;
}
std::string join_path(const std::string &dir, const std::string &name) {
    if (name.empty()) return dir;
    if (absolute_path(name) || dir.empty()) return normalize_path(name);
    return normalize_path(dir + "/" + name);
}
namespace {
const uint8_t *bytes(std::string_view s) { return reinterpret_cast<const uint8_t *>(s.data()); }
}
bool LineTable::load(const DwarfInfo &d, const Cu &cu, std::string &err) {
    if (!cu.has_stmt || cu.stmt_list >= d.line_section.size()) {
        err = "the program has no line table";
        return false;
    }
    try {
        const uint8_t *base = bytes(d.line_section);
        ByteReader r(base + cu.stmt_list, base + d.line_section.size());
        uint64_t len = r.u32();
        bool d64 = false;
        if (len == 0xffffffffu) {
            len = r.u64();
            d64 = true;
        }
        r.need(len);
        const uint8_t *unit_end = r.p + len;
        uint16_t version = r.u16();
        uint8_t addr_size = 8;
        if (version >= 5) {
            addr_size = r.u8();
            r.u8();
        }
        uint64_t header_len = r.offset(d64);
        const uint8_t *program = r.p + header_len;
        uint8_t min_inst = r.u8();
        uint8_t max_ops = version >= 4 ? r.u8() : 1;
        (void)max_ops;
        bool default_stmt = r.u8() != 0;
        int8_t line_base = int8_t(r.u8());
        uint8_t line_range = r.u8();
        uint8_t opcode_base = r.u8();
        std::vector<uint8_t> std_lens(opcode_base ? opcode_base - 1 : 0);
        for (auto &l : std_lens) l = r.u8();
        std::vector<std::string> dirs;
        std::string comp = cu.comp_dir;
        auto read_form = [&](uint16_t form, std::string *s, uint64_t *u) {
            switch (form) {
            case dw::FORM_string: { const char *c = r.cstr(); if (s) *s = c; break; }
            case dw::FORM_line_strp: { uint64_t o = r.offset(d64); if (s && o < d.line_str_section.size()) *s = d.line_str_section.data() + o; break; }
            case dw::FORM_strp: { uint64_t o = r.offset(d64); if (s && o < d.str_section.size()) *s = d.str_section.data() + o; break; }
            case dw::FORM_udata: { uint64_t v = r.uleb(); if (u) *u = v; break; }
            case dw::FORM_data1: { uint64_t v = r.u8(); if (u) *u = v; break; }
            case dw::FORM_data2: { uint64_t v = r.u16(); if (u) *u = v; break; }
            case dw::FORM_data4: { uint64_t v = r.u32(); if (u) *u = v; break; }
            case dw::FORM_data8: { uint64_t v = r.u64(); if (u) *u = v; break; }
            case dw::FORM_data16: r.skip(16); break;
            case dw::FORM_block: r.skip(r.uleb()); break;
            default: throw DwarfError("unsupported line table form");
            }
        };
        if (version >= 5) {
            uint8_t dfc = r.u8();
            std::vector<std::pair<uint64_t, uint64_t>> dfmt(dfc);
            for (auto &f : dfmt) {
                f.first = r.uleb();
                f.second = r.uleb();
            }
            uint64_t ndirs = r.uleb();
            for (uint64_t i = 0; i < ndirs; ++i) {
                std::string path;
                for (auto &f : dfmt) {
                    if (f.first == 1) read_form(uint16_t(f.second), &path, nullptr);
                    else read_form(uint16_t(f.second), nullptr, nullptr);
                }
                dirs.push_back(i == 0 ? (path.empty() ? comp : join_path(comp, path)) : join_path(comp.empty() ? dirs[0] : comp, path));
            }
            uint8_t ffc = r.u8();
            std::vector<std::pair<uint64_t, uint64_t>> ffmt(ffc);
            for (auto &f : ffmt) {
                f.first = r.uleb();
                f.second = r.uleb();
            }
            uint64_t nfiles = r.uleb();
            for (uint64_t i = 0; i < nfiles; ++i) {
                std::string name;
                uint64_t dir = 0;
                for (auto &f : ffmt) {
                    if (f.first == 1) read_form(uint16_t(f.second), &name, nullptr);
                    else if (f.first == 2) read_form(uint16_t(f.second), nullptr, &dir);
                    else read_form(uint16_t(f.second), nullptr, nullptr);
                }
                files.push_back(join_path(dir < dirs.size() ? dirs[dir] : comp, name));
            }
        } else {
            dirs.push_back(comp);
            while (true) {
                const char *s = r.cstr();
                if (!*s) break;
                dirs.push_back(join_path(comp, s));
            }
            files.push_back(join_path(comp, cu.name));
            while (true) {
                const char *s = r.cstr();
                if (!*s) break;
                uint64_t dir = r.uleb();
                r.uleb();
                r.uleb();
                files.push_back(join_path(dir < dirs.size() ? dirs[dir] : comp, s));
            }
        }
        ByteReader p(program, unit_end);
        LineRow st;
        auto reset = [&] {
            st = LineRow();
            st.file = 1;
            st.line = 1;
            st.stmt = default_stmt;
        };
        reset();
        std::vector<LineRow> out;
        while (p.p < p.end) {
            uint8_t op = p.u8();
            if (op >= opcode_base) {
                uint8_t adj = op - opcode_base;
                st.addr += uint64_t(adj / line_range) * min_inst;
                st.line = uint32_t(int64_t(st.line) + line_base + adj % line_range);
                out.push_back(st);
            } else if (op == 0) {
                uint64_t n = p.uleb();
                const uint8_t *next = p.p + n;
                uint8_t sub = p.u8();
                if (sub == 1) {
                    st.end = true;
                    out.push_back(st);
                    reset();
                } else if (sub == 2) st.addr = p.le(addr_size);
                p.p = next;
            } else {
                switch (op) {
                case 1: out.push_back(st); break;
                case 2: st.addr += p.uleb() * min_inst; break;
                case 3: st.line = uint32_t(int64_t(st.line) + p.sleb()); break;
                case 4: st.file = uint32_t(p.uleb()); break;
                case 5: p.uleb(); break;
                case 6: st.stmt = !st.stmt; break;
                case 7: break;
                case 8: st.addr += uint64_t((255 - opcode_base) / line_range) * min_inst; break;
                case 9: st.addr += p.u16(); break;
                case 10: case 11: break;
                case 12: p.uleb(); break;
                default:
                    for (uint8_t k = 0; k < std_lens[op - 1]; ++k) p.uleb();
                }
            }
        }
        std::stable_sort(out.begin(), out.end(), [](const LineRow &a, const LineRow &b) {
            if (a.addr != b.addr) return a.addr < b.addr;
            return a.end && !b.end;
        });
        for (auto &row : out) {
            if (!rows.empty() && rows.back().addr == row.addr) rows.back() = row;
            else rows.push_back(row);
        }
    } catch (const DwarfError &e) {
        err = std::string("cannot read the line table: ") + e.what();
        return false;
    }
    return true;
}
void LineTable::set_user_file(const std::string &path) {
    std::string want = normalize_path(path);
    user_.assign(files.size(), false);
    for (size_t i = 0; i < files.size(); ++i) user_[i] = files[i] == want;
    user_lines_.clear();
    for (auto &r : rows)
        if (!r.end && is_user(&r)) user_lines_.insert(r.line);
}
const LineRow *LineTable::row_at(uint64_t pc) const {
    auto it = std::upper_bound(rows.begin(), rows.end(), pc, [](uint64_t a, const LineRow &r) { return a < r.addr; });
    if (it == rows.begin()) return nullptr;
    --it;
    if (it->end) return nullptr;
    return &*it;
}
const LineRow *LineTable::row_starting(uint64_t pc) const {
    auto it = std::lower_bound(rows.begin(), rows.end(), pc, [](const LineRow &r, uint64_t a) { return r.addr < a; });
    if (it == rows.end() || it->addr != pc || it->end) return nullptr;
    return &*it;
}
uint64_t LineTable::next_row_addr(uint64_t pc) const {
    auto it = std::upper_bound(rows.begin(), rows.end(), pc, [](uint64_t a, const LineRow &r) { return a < r.addr; });
    return it == rows.end() ? pc : it->addr;
}
const std::string &LineTable::file_path(uint32_t i) const {
    static const std::string empty;
    return i < files.size() ? files[i] : empty;
}
}
