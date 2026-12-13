#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "cvdb/dwarf_info.hpp"
namespace cvdb {
enum class TK : uint8_t { Void, Base, Pointer, LRef, RRef, Const, Volatile, Typedef, Array, Struct, Union, Enum, Func, MemberPtr, Other };
struct Field {
    std::string name;
    int type = -1;
    uint64_t offset = 0;
    bool base = false;
    bool artificial = false;
    uint32_t bit_size = 0;
    uint64_t bit_offset = 0;
};
struct Type {
    TK kind = TK::Other;
    std::string name;
    uint64_t size = 0;
    uint8_t enc = 0;
    int target = -1;
    int64_t count = -1;
    bool incomplete = false;
    bool by_ref = false;
    bool enum_class = false;
    bool varargs = false;
    std::vector<Field> fields;
    std::vector<std::pair<std::string, uint64_t>> enums;
    std::vector<std::pair<std::string, int>> tparams;
    std::vector<std::pair<std::string, int64_t>> vparams;
    std::vector<int> params;
    uint32_t die = NONE;
};
class TypeTable {
public:
    explicit TypeTable(const DwarfInfo &d) : d_(d) {}
    int from_die(uint32_t die);
    int void_type();
    int array_of(int elem, int64_t n);
    int pointer_to(int t);
    int synthetic_base(const std::string &name, uint64_t size, uint8_t enc);
    const Type &at(int t) const { return types_[size_t(t)]; }
    int strip(int t);
    int strip_cv(int t);
    std::string name(int t);
    uint64_t size(int t);
    uint64_t align(int t);
    bool is_charlike(int t);
    bool is_std(int t);
    std::string template_base(int t);
    bool find_field(int t, std::string_view name, uint64_t &off, int &type);
    int tparam(int t, std::string_view name);
    bool vparam(int t, std::string_view name, int64_t &v);
    std::string qualified(uint32_t die);
private:
    int complete(int t);
    std::string decl(int t, const std::string &inner);
    const DwarfInfo &d_;
    std::vector<Type> types_;
    std::unordered_map<uint32_t, int> by_die_;
    std::unordered_map<std::string, uint32_t> defs_;
    bool defs_built_ = false;
    std::unordered_map<int, std::string> names_;
    std::map<std::pair<int, int64_t>, int> arrays_;
    std::map<int, int> pointers_;
    std::map<std::string, int> synth_;
    int void_ = -1;
};
std::string canonical_type_name(const std::string &s);
}
