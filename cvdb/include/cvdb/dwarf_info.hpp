#pragma once
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>
#include "cvdb/binary_file.hpp"
namespace cvdb {
namespace dw {
enum Tag : uint16_t {
    TAG_array_type = 0x01, TAG_class_type = 0x02, TAG_enumeration_type = 0x04, TAG_formal_parameter = 0x05,
    TAG_lexical_block = 0x0b, TAG_member = 0x0d, TAG_pointer_type = 0x0f, TAG_reference_type = 0x10,
    TAG_compile_unit = 0x11, TAG_structure_type = 0x13, TAG_subroutine_type = 0x15, TAG_typedef = 0x16,
    TAG_union_type = 0x17, TAG_unspecified_parameters = 0x18, TAG_inheritance = 0x1c, TAG_inlined_subroutine = 0x1d,
    TAG_ptr_to_member_type = 0x1f, TAG_subrange_type = 0x21, TAG_base_type = 0x24, TAG_const_type = 0x26,
    TAG_enumerator = 0x28, TAG_subprogram = 0x2e, TAG_template_type_param = 0x2f, TAG_template_value_param = 0x30,
    TAG_variable = 0x34, TAG_volatile_type = 0x35, TAG_restrict_type = 0x37, TAG_namespace = 0x39,
    TAG_unspecified_type = 0x3b, TAG_rvalue_reference_type = 0x42, TAG_atomic_type = 0x47
};
enum At : uint16_t {
    AT_sibling = 0x01, AT_location = 0x02, AT_name = 0x03, AT_byte_size = 0x0b, AT_bit_offset = 0x0c,
    AT_bit_size = 0x0d, AT_stmt_list = 0x10, AT_low_pc = 0x11, AT_high_pc = 0x12, AT_comp_dir = 0x1b,
    AT_const_value = 0x1c, AT_lower_bound = 0x22, AT_upper_bound = 0x2f, AT_abstract_origin = 0x31,
    AT_artificial = 0x34, AT_calling_convention = 0x36, AT_count = 0x37, AT_data_member_location = 0x38,
    AT_decl_file = 0x3a, AT_decl_line = 0x3b, AT_declaration = 0x3c, AT_encoding = 0x3e, AT_external = 0x3f,
    AT_frame_base = 0x40, AT_specification = 0x47, AT_type = 0x49, AT_ranges = 0x55, AT_data_bit_offset = 0x6b,
    AT_enum_class = 0x6d, AT_linkage_name = 0x6e, AT_str_offsets_base = 0x72, AT_addr_base = 0x73,
    AT_rnglists_base = 0x74
};
enum Form : uint16_t {
    FORM_addr = 0x01, FORM_block2 = 0x03, FORM_block4 = 0x04, FORM_data2 = 0x05, FORM_data4 = 0x06,
    FORM_data8 = 0x07, FORM_string = 0x08, FORM_block = 0x09, FORM_block1 = 0x0a, FORM_data1 = 0x0b,
    FORM_flag = 0x0c, FORM_sdata = 0x0d, FORM_strp = 0x0e, FORM_udata = 0x0f, FORM_ref_addr = 0x10,
    FORM_ref1 = 0x11, FORM_ref2 = 0x12, FORM_ref4 = 0x13, FORM_ref8 = 0x14, FORM_ref_udata = 0x15,
    FORM_indirect = 0x16, FORM_sec_offset = 0x17, FORM_exprloc = 0x18, FORM_flag_present = 0x19,
    FORM_strx = 0x1a, FORM_addrx = 0x1b, FORM_ref_sup4 = 0x1c, FORM_strp_sup = 0x1d, FORM_data16 = 0x1e,
    FORM_line_strp = 0x1f, FORM_ref_sig8 = 0x20, FORM_implicit_const = 0x21, FORM_loclistx = 0x22,
    FORM_rnglistx = 0x23, FORM_ref_sup8 = 0x24, FORM_strx1 = 0x25, FORM_strx2 = 0x26, FORM_strx3 = 0x27,
    FORM_strx4 = 0x28, FORM_addrx1 = 0x29, FORM_addrx2 = 0x2a, FORM_addrx3 = 0x2b, FORM_addrx4 = 0x2c,
    FORM_GNU_addr_index = 0x1f01, FORM_GNU_str_index = 0x1f02, FORM_GNU_ref_alt = 0x1f20, FORM_GNU_strp_alt = 0x1f21
};
enum Op : uint8_t {
    OP_addr = 0x03, OP_deref = 0x06, OP_const1u = 0x08, OP_const1s = 0x09, OP_const2u = 0x0a, OP_const2s = 0x0b,
    OP_const4u = 0x0c, OP_const4s = 0x0d, OP_const8u = 0x0e, OP_const8s = 0x0f, OP_constu = 0x10, OP_consts = 0x11,
    OP_dup = 0x12, OP_drop = 0x13, OP_minus = 0x1c, OP_plus = 0x22, OP_plus_uconst = 0x23, OP_lit0 = 0x30,
    OP_lit31 = 0x4f, OP_reg0 = 0x50, OP_reg31 = 0x6f, OP_breg0 = 0x70, OP_breg31 = 0x8f, OP_regx = 0x90,
    OP_fbreg = 0x91, OP_bregx = 0x92, OP_piece = 0x93, OP_deref_size = 0x94, OP_nop = 0x96,
    OP_implicit_value = 0x9e, OP_stack_value = 0x9f, OP_call_frame_cfa = 0x9c, OP_addrx = 0xa1
};
enum Ate : uint8_t {
    ATE_address = 0x01, ATE_boolean = 0x02, ATE_float = 0x04, ATE_signed = 0x05, ATE_signed_char = 0x06,
    ATE_unsigned = 0x07, ATE_unsigned_char = 0x08, ATE_UTF = 0x10
};
}
struct DwarfError : std::runtime_error {
    using std::runtime_error::runtime_error;
};
constexpr uint32_t NONE = 0xffffffffu;
struct ByteReader {
    const uint8_t *p = nullptr, *end = nullptr;
    ByteReader() = default;
    ByteReader(const uint8_t *b, const uint8_t *e) : p(b), end(e) {}
    void need(size_t n) const {
        if (size_t(end - p) < n) throw DwarfError("truncated DWARF data");
    }
    uint8_t u8() {
        need(1);
        return *p++;
    }
    uint64_t le(int n) {
        need(n);
        uint64_t v = 0;
        for (int i = 0; i < n; ++i) v |= uint64_t(p[i]) << (8 * i);
        p += n;
        return v;
    }
    uint16_t u16() { return uint16_t(le(2)); }
    uint32_t u32() { return uint32_t(le(4)); }
    uint64_t u64() { return le(8); }
    uint64_t uleb() {
        uint64_t v = 0;
        int shift = 0;
        while (true) {
            uint8_t b = u8();
            if (shift < 64) v |= uint64_t(b & 0x7f) << shift;
            shift += 7;
            if (!(b & 0x80)) return v;
        }
    }
    int64_t sleb() {
        int64_t v = 0;
        int shift = 0;
        uint8_t b;
        do {
            b = u8();
            if (shift < 64) v |= int64_t(b & 0x7f) << shift;
            shift += 7;
        } while (b & 0x80);
        if (shift < 64 && (b & 0x40)) v |= -(int64_t(1) << shift);
        return v;
    }
    uint64_t offset(bool d64) { return d64 ? u64() : u32(); }
    const char *cstr() {
        const char *s = reinterpret_cast<const char *>(p);
        while (p < end && *p) ++p;
        need(1);
        ++p;
        return s;
    }
    void skip(uint64_t n) {
        need(n);
        p += n;
    }
};
struct Attr {
    uint16_t at = 0;
    uint16_t form = 0;
    uint64_t u = 0;
    const uint8_t *blk = nullptr;
    uint64_t len = 0;
};
struct Die {
    uint64_t off = 0;
    uint16_t tag = 0;
    uint32_t parent = NONE;
    uint32_t first_child = NONE;
    uint32_t next_sibling = NONE;
    uint32_t attr_begin = 0;
    uint16_t attr_count = 0;
    uint32_t cu = 0;
};
struct Cu {
    uint64_t off = 0;
    uint16_t version = 0;
    uint8_t addr_size = 8;
    bool dwarf64 = false;
    uint32_t root = NONE;
    uint64_t str_offsets_base = 8;
    uint64_t addr_base = 8;
    uint64_t rnglists_base = 0;
    uint64_t low_pc = 0;
    uint64_t stmt_list = 0;
    bool has_stmt = false;
    std::string name, comp_dir;
};
class DwarfInfo {
public:
    bool load(const BinaryFile &image, std::string &err);
    std::vector<Die> dies;
    std::vector<Attr> attrs;
    std::vector<Cu> cus;
    std::string_view line_section, line_str_section, str_section;
    const Attr *attr(uint32_t die, uint16_t at) const;
    const Attr *attr_follow(uint32_t die, uint16_t at) const;
    bool has(uint32_t die, uint16_t at) const { return attr(die, at) != nullptr; }
    bool flag(uint32_t die, uint16_t at) const;
    uint64_t udata(uint32_t die, uint16_t at, uint64_t def = 0) const;
    int64_t sdata(uint32_t die, uint16_t at, int64_t def = 0) const;
    const char *str(uint32_t die, uint16_t at) const;
    const char *name(uint32_t die) const;
    uint32_t ref(uint32_t die, uint16_t at) const;
    uint32_t ref_follow(uint32_t die, uint16_t at) const;
    uint32_t by_offset(uint64_t off) const;
    uint64_t addr_value(uint32_t die, const Attr &a) const;
    uint64_t constant(const Attr &a) const;
    int64_t signed_constant(const Attr &a) const;
    bool ranges(uint32_t die, std::vector<std::pair<uint64_t, uint64_t>> &out) const;
    const char *string_of(uint32_t die, const Attr &a) const;
    template <class F> void children(uint32_t die, F f) const {
        if (die == NONE) return;
        for (uint32_t c = dies[die].first_child; c != NONE; c = dies[c].next_sibling) f(c);
    }
private:
    struct AbbrevAttr {
        uint16_t at, form;
        int64_t implicit;
    };
    struct Abbrev {
        uint16_t tag = 0;
        bool children = false;
        std::vector<AbbrevAttr> attrs;
    };
    const std::unordered_map<uint64_t, Abbrev> &abbrevs(uint64_t off);
    std::unordered_map<uint64_t, std::unordered_map<uint64_t, Abbrev>> abbrev_cache_;
    std::string_view info_, abbrev_, str_offsets_, addr_, rnglists_, ranges_;
};
}
