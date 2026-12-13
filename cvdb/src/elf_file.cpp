#include "cvdb/elf_file.hpp"
#include <elf.h>
#include <cstring>
#include <fstream>
#include <iterator>
namespace cvdb {
bool ElfFile::load(const std::string &path, std::string &err) {
    path_ = path;
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open " + path;
        return false;
    }
    buf_.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    if (buf_.size() < sizeof(Elf64_Ehdr) || memcmp(buf_.data(), ELFMAG, SELFMAG) != 0 || buf_[EI_CLASS] != ELFCLASS64) {
        err = path + " is not a 64-bit ELF file";
        return false;
    }
    Elf64_Ehdr eh;
    memcpy(&eh, buf_.data(), sizeof eh);
    if (eh.e_machine != EM_X86_64) {
        err = path + " is not an x86-64 program";
        return false;
    }
    for (int i = 0; i < eh.e_phnum; ++i) {
        size_t off = eh.e_phoff + size_t(i) * eh.e_phentsize;
        if (off + sizeof(Elf64_Phdr) > buf_.size()) break;
        Elf64_Phdr ph;
        memcpy(&ph, buf_.data() + off, sizeof ph);
        if (ph.p_type == PT_LOAD) segs_.push_back({ph.p_vaddr, ph.p_offset, ph.p_filesz, ph.p_memsz});
    }
    std::vector<Elf64_Shdr> sh(eh.e_shnum);
    for (int i = 0; i < eh.e_shnum; ++i) {
        size_t off = eh.e_shoff + size_t(i) * eh.e_shentsize;
        if (off + sizeof(Elf64_Shdr) > buf_.size()) {
            err = path + " has a truncated section table";
            return false;
        }
        memcpy(&sh[i], buf_.data() + off, sizeof(Elf64_Shdr));
    }
    const char *names = nullptr;
    size_t names_size = 0;
    if (eh.e_shstrndx < sh.size() && sh[eh.e_shstrndx].sh_offset + sh[eh.e_shstrndx].sh_size <= buf_.size()) {
        names = reinterpret_cast<const char *>(buf_.data() + sh[eh.e_shstrndx].sh_offset);
        names_size = sh[eh.e_shstrndx].sh_size;
    }
    for (auto &h : sh) {
        Section s;
        if (names && h.sh_name < names_size) s.name = names + h.sh_name;
        s.type = h.sh_type;
        s.flags = h.sh_flags;
        s.addr = h.sh_addr;
        s.offset = h.sh_offset;
        s.size = h.sh_type == SHT_NOBITS ? 0 : h.sh_size;
        s.link = h.sh_link;
        s.info = h.sh_info;
        s.entsize = h.sh_entsize;
        if (s.offset + s.size > buf_.size()) s.size = 0;
        secs_.push_back(s);
        if (s.name == ".rodata" || s.name.rfind(".rodata.", 0) == 0) rodata_.push_back({h.sh_addr, h.sh_addr + h.sh_size});
    }
    for (auto &s : secs_) {
        if (s.type == SHT_SYMTAB) load_symbols(s, syms_);
        else if (s.type == SHT_DYNSYM) load_symbols(s, dynsyms_);
    }
    for (auto *tab : {&dynsyms_, &syms_})
        for (auto &sym : *tab)
            if (!sym.name.empty() && sym.shndx != SHN_UNDEF) by_name_[sym.name] = &sym;
    load_plt();
    return true;
}
void ElfFile::load_symbols(const Section &tab, std::vector<Symbol> &out) {
    if (tab.link >= secs_.size()) return;
    std::string_view strs = contents(secs_[tab.link]);
    std::string_view data = contents(tab);
    size_t n = data.size() / sizeof(Elf64_Sym);
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        Elf64_Sym s;
        memcpy(&s, data.data() + i * sizeof(Elf64_Sym), sizeof s);
        Symbol sym;
        if (s.st_name < strs.size()) sym.name = std::string(strs.data() + s.st_name);
        sym.value = s.st_value;
        sym.size = s.st_size;
        sym.info = s.st_info;
        sym.shndx = s.st_shndx;
        out.push_back(std::move(sym));
    }
}
void ElfFile::load_plt() {
    std::map<uint64_t, std::string> slots;
    for (auto &s : secs_) {
        if (s.type != SHT_RELA) continue;
        std::string_view data = contents(s);
        size_t n = data.size() / sizeof(Elf64_Rela);
        for (size_t i = 0; i < n; ++i) {
            Elf64_Rela r;
            memcpy(&r, data.data() + i * sizeof(Elf64_Rela), sizeof r);
            uint32_t type = ELF64_R_TYPE(r.r_info);
            uint32_t si = ELF64_R_SYM(r.r_info);
            if ((type == R_X86_64_JUMP_SLOT || type == R_X86_64_GLOB_DAT) && si > 0 && si < dynsyms_.size()) slots[r.r_offset] = dynsyms_[si].name;
        }
    }
    for (auto &s : secs_) {
        if (s.name != ".plt" && s.name != ".plt.sec" && s.name != ".plt.got") continue;
        uint64_t es = s.entsize ? s.entsize : 16;
        std::string_view d = contents(s);
        const uint8_t *p = reinterpret_cast<const uint8_t *>(d.data());
        for (size_t i = 0; i + 6 <= d.size(); ++i) {
            if (p[i] != 0xff || p[i + 1] != 0x25) continue;
            int32_t disp;
            memcpy(&disp, p + i + 2, 4);
            uint64_t slot = s.addr + i + 6 + int64_t(disp);
            auto it = slots.find(slot);
            if (it == slots.end()) continue;
            uint64_t stub = s.addr + (i / es) * es;
            if (!plt_.count(stub)) plt_[stub] = it->second;
        }
    }
}
const Section *ElfFile::section(std::string_view name) const {
    for (auto &s : secs_)
        if (s.name == name) return &s;
    return nullptr;
}
std::string_view ElfFile::contents(const Section &s) const {
    if (s.size == 0) return {};
    return std::string_view(reinterpret_cast<const char *>(buf_.data() + s.offset), s.size);
}
std::string_view ElfFile::contents(std::string_view name) const {
    const Section *s = section(name);
    return s ? contents(*s) : std::string_view();
}
const Symbol *ElfFile::find_symbol(std::string_view name) const {
    auto it = by_name_.find(std::string(name));
    return it == by_name_.end() ? nullptr : it->second;
}
bool ElfFile::read_vaddr(uint64_t addr, void *out, size_t n) const {
    for (auto &g : segs_) {
        if (addr >= g.vaddr && addr + n <= g.vaddr + g.filesz) {
            memcpy(out, buf_.data() + g.offset + (addr - g.vaddr), n);
            return true;
        }
    }
    return false;
}
}
