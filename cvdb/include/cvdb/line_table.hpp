#pragma once
#include <cstdint>
#include <set>
#include <string>
#include <vector>
#include "cvdb/dwarf_info.hpp"
namespace cvdb {
struct LineRow {
    uint64_t addr = 0;
    uint32_t line = 0;
    uint32_t file = 0;
    bool stmt = true;
    bool end = false;
};
class LineTable {
public:
    bool load(const DwarfInfo &d, const Cu &cu, std::string &err);
    void set_user_file(const std::string &path);
    const LineRow *row_at(uint64_t pc) const;
    const LineRow *row_starting(uint64_t pc) const;
    uint64_t next_row_addr(uint64_t pc) const;
    bool is_user(const LineRow *r) const { return r && r->file < user_.size() && user_[r->file]; }
    bool has_user_line(uint32_t line) const { return user_lines_.count(line) != 0; }
    const std::string &file_path(uint32_t i) const;
    std::vector<LineRow> rows;
    std::vector<std::string> files;
private:
    std::vector<bool> user_;
    std::set<uint32_t> user_lines_;
};
std::string normalize_path(const std::string &path);
std::string join_path(const std::string &dir, const std::string &name);
}
