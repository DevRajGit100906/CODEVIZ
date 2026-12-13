#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
namespace cvdb {
struct Section {
    std::string name;
    uint32_t type = 0;
    uint64_t flags = 0, addr = 0, offset = 0, size = 0, link = 0, info = 0, entsize = 0;
};
struct Symbol {
    std::string name;
    uint64_t value = 0, size = 0;
    unsigned char info = 0;
    uint16_t shndx = 0;
};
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
