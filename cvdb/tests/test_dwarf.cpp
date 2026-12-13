#include <cstdio>
#include <cstdlib>
#include <string>
#include "cvdb/stl_decoders.hpp"
#include "cvdb/trace_writer.hpp"
#include "cvdb/types.hpp"
#include "cvdb/variables.hpp"
namespace {
int failures = 0;
void check(bool ok, const std::string &what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
std::string build(const std::string &name) {
    std::string src = std::string(CVDB_SOURCE_DIR) + "/../fixtures/" + name + ".cpp";
    std::string exe = "/tmp/cvdb_test_" + name;
    std::string cmd = "g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS " + src + " -o " + exe;
    if (std::system(cmd.c_str()) != 0) return "";
    return exe;
}
}
int main() {
    check(cvdb::sha256_hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of the empty string");
    check(cvdb::sha256_hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc");
    check(cvdb::json_str("a\"b\\\n\x01") == "\"a\\\"b\\\\\\n\\u0001\"", "json escaping");
    check(cvdb::utf8_sanitize("ok\xff") == "ok\xef\xbf\xbd", "invalid utf-8 is replaced");
    check(cvdb::hex_addr(0x4172b0) == "0x4172b0", "hex addresses");
    check(cvdb::fmt_double(0.1) == "0.10000000000000001", "doubles print with 17 digits");
    check(cvdb::canonical_type_name("long unsigned int") == "unsigned long", "base type names follow gdb");
    check(cvdb::canonical_type_name("pair<const int, int>") == "pair<int const, int>", "const moves after the type in template arguments");
    check(cvdb::std_kind("std::vector") == cvdb::StdKind::Vector, "std::vector is decoded");
    std::string exe = build("tiny");
    check(!exe.empty(), "fixtures/tiny.cpp compiles");
    if (exe.empty()) return 1;
    cvdb::Program p;
    std::string err;
    bool loaded = p.load(exe, err);
    check(loaded, "the program loads: " + err);
    if (!loaded) return 1;
    check(p.main != nullptr && p.main->name == "main", "main is found");
    check(p.source.size() > 8 && p.source.substr(p.source.size() - 8) == "tiny.cpp", "the source file is tiny.cpp");
    const cvdb::LineRow *first = p.lines.row_at(p.main->entry);
    check(first && first->line == 5, "main's first stop is line 5, the opening brace");
    check(p.main->ret_lines.count(11) == 1, "main returns on line 11");
    std::vector<int> chain;
    auto vars = p.scope_chain_vars(*p.main, p.main->entry, chain);
    bool has_a = false, has_p = false;
    for (auto &v : vars) {
        if (v.name == "a") has_a = p.types->name(v.type) == "int [3]";
        if (v.name == "p") has_p = p.types->name(v.type) == "int *";
    }
    check(has_a, "a is an int [3]");
    check(has_p, "p is an int *");
    std::string exe2 = build("call_crash");
    cvdb::Program q;
    check(!exe2.empty() && q.load(exe2, err), "fixtures/call_crash.cpp loads");
    bool found = false;
    for (auto &f : q.funcs)
        if (f.name == "value_of") {
            found = true;
            check(f.params.size() == 1 && f.params[0] == "n", "value_of has one parameter, n");
            const cvdb::LineRow *r = q.lines.row_at(f.entry);
            check(r && r->line == 10, "value_of stops first on line 10");
        }
    check(found, "value_of is a user function");
    std::printf("\ndwarf: %d failed\n", failures);
    return failures ? 1 : 0;
}
