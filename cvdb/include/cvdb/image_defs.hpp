#pragma once
#include <cstdint>
#include <string>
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
}
