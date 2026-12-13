#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
namespace cvdb {
std::string json_str(std::string_view s);
std::string utf8_sanitize(std::string_view s);
std::string sha256_hex(std::string_view data);
std::string hex_addr(uint64_t a);
std::string fmt_double(double x);
std::string fmt_seconds(double x);
class Utf8Decoder {
public:
    std::string feed(std::string_view data);
private:
    std::string pending_;
};
class Writer {
public:
    explicit Writer(std::FILE *f) : f_(f) {}
    void write(const std::string &line);
    void hold();
    std::vector<std::string> release();
    void put(const std::vector<std::string> &lines);
    void flush();
private:
    std::FILE *f_;
    bool holding_ = false;
    std::vector<std::string> pending_;
};
class Interner {
public:
    explicit Interner(Writer &w) : w_(w) {}
    int val(const std::string &body) { return intern(0, "val", body); }
    int frm(const std::string &body) { return intern(1, "frm", body); }
    int stk(const std::string &body) { return intern(2, "stk", body); }
private:
    int intern(int table, const char *kind, const std::string &body);
    Writer &w_;
    std::unordered_map<std::string, int> tables_[3];
};
}
