#include "cvdb/pe_file.hpp"
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
namespace cvdb {
namespace {
constexpr uint16_t DOS_MAGIC = 0x5a4d;
constexpr uint32_t PE_MAGIC = 0x00004550;
constexpr uint16_t MACHINE_AMD64 = 0x8664;
constexpr uint16_t OPT_PE32PLUS = 0x20b;
constexpr size_t COFF_SYM_SIZE = 18;
template <typename T>
T rd(const std::vector<uint8_t> &b, size_t off) {
    T v{};
    if (off + sizeof(T) <= b.size()) memcpy(&v, b.data() + off, sizeof(T));
    return v;
}
// Names the stepper matches on to follow heap traffic. With a statically
// linked libstdc++ these are ordinary calls rather than import thunks, so they
// are resolved from the COFF symbol table and folded into the same map.
const char *const ALLOC_SYMBOLS[] = {"malloc",  "calloc", "realloc", "free",    "_Znwm",
                                     "_Znam",   "_ZdlPv", "_ZdlPvm", "_ZdaPv",  "_ZdaPvm",
                                     "__glibcxx_assert_fail"};
}
bool PeFile::load(const std::string &path, std::string &err) {
    path_ = path;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open " + path;
        return false;
    }
    buf_.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (buf_.size() < 0x40 || rd<uint16_t>(buf_, 0) != DOS_MAGIC) {
        err = path + " is not a Windows executable";
        return false;
    }
    size_t pe = rd<uint32_t>(buf_, 0x3c);
    if (pe + 24 > buf_.size() || rd<uint32_t>(buf_, pe) != PE_MAGIC) {
        err = path + " is not a Windows executable";
        return false;
    }
    size_t coff = pe + 4;
    if (rd<uint16_t>(buf_, coff) != MACHINE_AMD64) {
        err = path + " is not an x86-64 program";
        return false;
    }
    uint16_t nsec = rd<uint16_t>(buf_, coff + 2);
    uint32_t sym_off = rd<uint32_t>(buf_, coff + 8);
    uint32_t sym_count = rd<uint32_t>(buf_, coff + 12);
    uint16_t opt_size = rd<uint16_t>(buf_, coff + 16);
    size_t opt = coff + 20;
    if (opt_size < 112 || rd<uint16_t>(buf_, opt) != OPT_PE32PLUS) {
        err = path + " is not a 64-bit Windows executable";
        return false;
    }
    entry_rva_ = rd<uint32_t>(buf_, opt + 16);
    image_base_ = rd<uint64_t>(buf_, opt + 24);
    uint32_t ndir = rd<uint32_t>(buf_, opt + 108);
    uint32_t import_rva = 0, import_size = 0;
    if (ndir > 1) {
        import_rva = rd<uint32_t>(buf_, opt + 112 + 8);
        import_size = rd<uint32_t>(buf_, opt + 112 + 12);
    }
    // The COFF string table sits just past the symbol table and holds every
    // section name longer than eight bytes, which is most of the .debug_* set.
    size_t strtab = sym_off && sym_count ? sym_off + size_t(sym_count) * COFF_SYM_SIZE : 0;
    size_t strtab_size = strtab && strtab + 4 <= buf_.size() ? rd<uint32_t>(buf_, strtab) : 0;
    if (strtab + strtab_size > buf_.size()) strtab_size = buf_.size() > strtab ? buf_.size() - strtab : 0;
    size_t sh = opt + opt_size;
    for (uint16_t i = 0; i < nsec; ++i) {
        size_t off = sh + size_t(i) * 40;
        if (off + 40 > buf_.size()) {
            err = path + " has a truncated section table";
            return false;
        }
        char raw_name[9] = {};
        memcpy(raw_name, buf_.data() + off, 8);
        Section s;
        if (raw_name[0] == '/' && strtab) {
            size_t at = strtab + size_t(std::strtoul(raw_name + 1, nullptr, 10));
            if (at < buf_.size()) s.name = reinterpret_cast<const char *>(buf_.data() + at);
        } else {
            s.name = raw_name;
        }
        uint32_t vsize = rd<uint32_t>(buf_, off + 8);
        uint32_t rva = rd<uint32_t>(buf_, off + 12);
        uint32_t rawsize = rd<uint32_t>(buf_, off + 16);
        uint32_t rawptr = rd<uint32_t>(buf_, off + 20);
        s.addr = rva ? image_base_ + rva : 0;
        s.offset = rawptr;
        s.size = vsize && vsize < rawsize ? vsize : rawsize;
        s.flags = rd<uint32_t>(buf_, off + 36);
        if (s.offset + s.size > buf_.size()) s.size = 0;
        secs_.push_back(s);
        if (rva && rawptr) segs_.push_back({image_base_ + rva, rawptr, rawsize, vsize ? vsize : rawsize});
        if (s.name == ".rdata" || s.name == ".rodata") rodata_.push_back({s.addr, s.addr + (vsize ? vsize : rawsize)});
    }
    if (sym_off && sym_count) load_symbols(sym_off, sym_count);
    if (import_rva) load_imports(import_rva, import_size);
    load_thunks();
    note_alloc_symbols();
    return true;
}
void PeFile::load_symbols(uint32_t sym_off, uint32_t sym_count) {
    size_t strtab = sym_off + size_t(sym_count) * COFF_SYM_SIZE;
    syms_.reserve(sym_count);
    for (uint32_t i = 0; i < sym_count; ++i) {
        size_t off = sym_off + size_t(i) * COFF_SYM_SIZE;
        if (off + COFF_SYM_SIZE > buf_.size()) break;
        Symbol s;
        if (rd<uint32_t>(buf_, off) == 0) {
            size_t at = strtab + rd<uint32_t>(buf_, off + 4);
            if (at < buf_.size()) s.name = reinterpret_cast<const char *>(buf_.data() + at);
        } else {
            char n[9] = {};
            memcpy(n, buf_.data() + off, 8);
            s.name = n;
        }
        int16_t sec = rd<int16_t>(buf_, off + 12);
        s.shndx = uint16_t(sec);
        s.info = buf_[off + 16];
        // In a linked image a defined symbol's value is its RVA.
        s.value = sec > 0 ? image_base_ + rd<uint32_t>(buf_, off + 8) : 0;
        uint8_t aux = buf_[off + 17];
        syms_.push_back(std::move(s));
        i += aux;
        for (uint8_t k = 0; k < aux; ++k) syms_.push_back(Symbol{});
    }
    for (auto &s : syms_)
        if (!s.name.empty() && s.value) by_name_.emplace(s.name, &s);
}
const uint8_t *PeFile::at_rva(uint64_t rva, size_t n) const {
    uint64_t va = image_base_ + rva;
    for (auto &g : segs_)
        if (va >= g.vaddr && va + n <= g.vaddr + g.filesz) return buf_.data() + g.offset + (va - g.vaddr);
    return nullptr;
}
std::string PeFile::cstr_at_rva(uint64_t rva) const {
    const uint8_t *p = at_rva(rva, 1);
    if (!p) return {};
    size_t max = buf_.data() + buf_.size() - p;
    size_t len = 0;
    while (len < max && p[len]) ++len;
    return std::string(reinterpret_cast<const char *>(p), len);
}
void PeFile::load_imports(uint32_t dir_rva, uint32_t dir_size) {
    for (uint32_t off = 0; dir_size == 0 || off + 20 <= dir_size; off += 20) {
        const uint8_t *d = at_rva(dir_rva + off, 20);
        if (!d) break;
        uint32_t ilt, iat;
        memcpy(&ilt, d, 4);
        memcpy(&iat, d + 16, 4);
        if (!ilt && !iat) break;
        uint32_t names = ilt ? ilt : iat;
        for (uint32_t k = 0;; ++k) {
            const uint8_t *ne = at_rva(names + uint64_t(k) * 8, 8);
            if (!ne) break;
            uint64_t ent;
            memcpy(&ent, ne, 8);
            if (!ent) break;
            // The IAT slot is what a thunk jumps through, so key on its address.
            uint64_t slot = image_base_ + iat + uint64_t(k) * 8;
            if (ent & (1ull << 63)) {
                iat_[slot] = "ordinal#" + std::to_string(ent & 0xffff);
            } else {
                std::string nm = cstr_at_rva((ent & 0x7fffffffull) + 2);
                if (!nm.empty()) iat_[slot] = nm;
            }
        }
    }
}
void PeFile::load_thunks() {
    // MinGW reaches an imported function through `jmp *__imp_name(%rip)`.
    // Map each such stub to the name its IAT slot carries.
    for (auto &s : secs_) {
        if (!(s.flags & 0x20000000u) || s.size == 0) continue;  // executable sections only
        const uint8_t *p = buf_.data() + s.offset;
        for (size_t i = 0; i + 6 <= s.size; ++i) {
            if (p[i] != 0xff || p[i + 1] != 0x25) continue;
            int32_t disp;
            memcpy(&disp, p + i + 2, 4);
            uint64_t slot = s.addr + i + 6 + int64_t(disp);
            auto it = iat_.find(slot);
            if (it == iat_.end()) continue;
            plt_.emplace(s.addr + i, it->second);
        }
    }
}
void PeFile::note_alloc_symbols() {
    for (const char *nm : ALLOC_SYMBOLS) {
        auto it = by_name_.find(nm);
        if (it != by_name_.end() && it->second->value) plt_.emplace(it->second->value, nm);
        // MinGW also exposes the C runtime entries with a leading underscore.
        auto alt = by_name_.find(std::string("_") + nm);
        if (alt != by_name_.end() && alt->second->value) plt_.emplace(alt->second->value, nm);
    }
}
const Section *PeFile::section(std::string_view name) const {
    for (auto &s : secs_)
        if (s.name == name) return &s;
    return nullptr;
}
std::string_view PeFile::contents(const Section &s) const {
    if (s.size == 0) return {};
    return std::string_view(reinterpret_cast<const char *>(buf_.data() + s.offset), s.size);
}
std::string_view PeFile::contents(std::string_view name) const {
    const Section *s = section(name);
    return s ? contents(*s) : std::string_view();
}
const Symbol *PeFile::find_symbol(std::string_view name) const {
    auto it = by_name_.find(std::string(name));
    return it == by_name_.end() ? nullptr : it->second;
}
bool PeFile::read_vaddr(uint64_t addr, void *out, size_t n) const {
    for (auto &g : segs_) {
        if (addr >= g.vaddr && addr + n <= g.vaddr + g.filesz) {
            memcpy(out, buf_.data() + g.offset + (addr - g.vaddr), n);
            return true;
        }
    }
    return false;
}
}
