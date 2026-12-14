#pragma once
#ifdef _WIN32
#include "cvdb/pe_file.hpp"
namespace cvdb {
using BinaryFile = PeFile;
}
#else
#include "cvdb/elf_file.hpp"
namespace cvdb {
using BinaryFile = ElfFile;
}
#endif
