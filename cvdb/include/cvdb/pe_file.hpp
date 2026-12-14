#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "cvdb/image_defs.hpp"
namespace cvdb {
// Reads the PE/COFF container that MinGW-w64 g++ produces. The debug
// information inside is plain DWARF, so everything above this layer is shared
// with the ELF build.
class PeFile {
public:
    bool load(const std::string &path, std::string &err);
    const Section *section(std::string_view name) const;
    std::string_view contents(std::string_view name) const;
    std::string_view contents(const Section &s) const;
    const Symbol *find_symbol(std::string_view name) const;
    bool read_vaddr(uint64_t addr, void *out, size_t n) const;
    const std::map<uint64_t, std::string> &plt() const { return plt_; }
    const std::vector<std::pair<uint64_t, uint64_t>> &rodata() const { return rodata_; }
    const std::string &path() const { return path_; }
    uint64_t image_base() const { return image_base_; }
    uint64_t entry_point() const { return image_base_ + entry_rva_; }
private:
    void load_symbols(uint32_t sym_off, uint32_t sym_count);
    void load_imports(uint32_t dir_rva, uint32_t dir_size);
    void load_thunks();
    void note_alloc_symbols();
    const uint8_t *at_rva(uint64_t rva, size_t n) const;
    std::string cstr_at_rva(uint64_t rva) const;
    struct Seg {
        uint64_t vaddr, offset, filesz, memsz;
    };
    std::string path_;
    std::vector<uint8_t> buf_;
    std::vector<Section> secs_;
    std::vector<Symbol> syms_;
    std::unordered_map<std::string, const Symbol *> by_name_;
    std::map<uint64_t, std::string> plt_;
    std::map<uint64_t, std::string> iat_;
    std::vector<std::pair<uint64_t, uint64_t>> rodata_;
    std::vector<Seg> segs_;
    uint64_t image_base_ = 0;
    uint32_t entry_rva_ = 0;
};
}
