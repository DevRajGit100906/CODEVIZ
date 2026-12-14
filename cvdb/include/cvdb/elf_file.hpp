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
class ElfFile {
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
private:
    void load_symbols(const Section &tab, std::vector<Symbol> &out);
    void load_plt();
    struct Seg {
        uint64_t vaddr, offset, filesz, memsz;
    };
    std::string path_;
    std::vector<uint8_t> buf_;
    std::vector<Section> secs_;
    std::vector<Symbol> syms_, dynsyms_;
    std::unordered_map<std::string, const Symbol *> by_name_;
    std::map<uint64_t, std::string> plt_;
    std::vector<std::pair<uint64_t, uint64_t>> rodata_;
    std::vector<Seg> segs_;
};
}
