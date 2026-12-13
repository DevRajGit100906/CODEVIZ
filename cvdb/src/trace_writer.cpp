#include "cvdb/trace_writer.hpp"
#include <cmath>
#include <cstdlib>
#include <cstring>
namespace cvdb {
std::string json_str(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 2);
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else out += char(c);
        }
    }
    out += '"';
    return out;
}
namespace {
int seq_len(const unsigned char *p, size_t n, size_t &valid) {
    unsigned char c = p[0];
    valid = 0;
    int len;
    unsigned char lo = 0x80, hi = 0xbf;
    if (c < 0x80) {
        valid = 1;
        return 1;
    }
    if (c >= 0xc2 && c <= 0xdf) len = 2;
    else if (c == 0xe0) { len = 3; lo = 0xa0; }
    else if (c >= 0xe1 && c <= 0xec) len = 3;
    else if (c == 0xed) { len = 3; hi = 0x9f; }
    else if (c >= 0xee && c <= 0xef) len = 3;
    else if (c == 0xf0) { len = 4; lo = 0x90; }
    else if (c >= 0xf1 && c <= 0xf3) len = 4;
    else if (c == 0xf4) { len = 4; hi = 0x8f; }
    else return -1;
    valid = 1;
    for (int k = 1; k < len; ++k) {
        if (size_t(k) >= n) return 0;
        unsigned char b = p[k];
        unsigned char l = k == 1 ? lo : 0x80, h = k == 1 ? hi : 0xbf;
        if (b < l || b > h) return -1;
        valid = size_t(k) + 1;
    }
    return len;
}
const char REPLACEMENT[] = "\xef\xbf\xbd";
}
std::string utf8_sanitize(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    const unsigned char *p = reinterpret_cast<const unsigned char *>(s.data());
    size_t i = 0, n = s.size();
    while (i < n) {
        size_t valid;
        int len = seq_len(p + i, n - i, valid);
        if (len > 0) {
            out.append(s.data() + i, size_t(len));
            i += size_t(len);
        } else {
            out += REPLACEMENT;
            i += valid ? valid : 1;
        }
    }
    return out;
}
std::string Utf8Decoder::feed(std::string_view data) {
    std::string buf = pending_ + std::string(data);
    pending_.clear();
    std::string out;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(buf.data());
    size_t i = 0, n = buf.size();
    while (i < n) {
        size_t valid;
        int len = seq_len(p + i, n - i, valid);
        if (len > 0) {
            out.append(buf.data() + i, size_t(len));
            i += size_t(len);
        } else if (len == 0) {
            pending_ = buf.substr(i);
            break;
        } else {
            out += REPLACEMENT;
            i += valid ? valid : 1;
        }
    }
    return out;
}
std::string hex_addr(uint64_t a) {
    char buf[24];
    snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(a));
    return buf;
}
std::string fmt_double(double x) {
    if (std::isnan(x)) return "nan";
    if (std::isinf(x)) return x > 0 ? "inf" : "-inf";
    char buf[40];
    snprintf(buf, sizeof buf, "%.17g", x);
    return buf;
}
std::string fmt_seconds(double x) {
    if (x == std::floor(x) && std::fabs(x) < 1e15) return std::to_string(static_cast<long long>(x));
    char buf[40];
    snprintf(buf, sizeof buf, "%.17g", x);
    std::string s = buf;
    for (int digits = 1; digits <= 17; ++digits) {
        snprintf(buf, sizeof buf, "%.*g", digits, x);
        if (std::strtod(buf, nullptr) == x) return buf;
    }
    return s;
}
void Writer::write(const std::string &line) {
    if (holding_) pending_.push_back(line);
    else {
        std::fwrite(line.data(), 1, line.size(), f_);
        std::fputc('\n', f_);
    }
}
void Writer::hold() {
    holding_ = true;
    pending_.clear();
}
std::vector<std::string> Writer::release() {
    holding_ = false;
    std::vector<std::string> out;
    out.swap(pending_);
    return out;
}
void Writer::put(const std::vector<std::string> &lines) {
    for (auto &l : lines) {
        std::fwrite(l.data(), 1, l.size(), f_);
        std::fputc('\n', f_);
    }
}
void Writer::flush() { std::fflush(f_); }
int Interner::intern(int table, const char *kind, const std::string &body) {
    auto &t = tables_[table];
    auto it = t.find(body);
    if (it != t.end()) return it->second;
    int id = int(t.size());
    t.emplace(body, id);
    w_.write(std::string("{\"t\":\"") + kind + "\",\"id\":" + std::to_string(id) + (body.empty() ? "" : ",") + body + "}");
    return id;
}
namespace {
struct Sha256 {
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    static uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }
    void block(const unsigned char *p) {
        static const uint32_t k[64] = {
            0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
            0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
            0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
            0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
            0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
            0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
            0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
            0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) w[i] = uint32_t(p[4 * i]) << 24 | uint32_t(p[4 * i + 1]) << 16 | uint32_t(p[4 * i + 2]) << 8 | uint32_t(p[4 * i + 3]);
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
            uint32_t ch = (e & f) ^ (~e & g);
            uint32_t t1 = hh + S1 + ch + k[i] + w[i];
            uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
            uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t t2 = S0 + mj;
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
    }
};
}
std::string sha256_hex(std::string_view data) {
    Sha256 s;
    size_t n = data.size();
    size_t full = n / 64;
    const unsigned char *p = reinterpret_cast<const unsigned char *>(data.data());
    for (size_t i = 0; i < full; ++i) s.block(p + 64 * i);
    unsigned char tail[128];
    memset(tail, 0, sizeof tail);
    size_t rest = n % 64;
    memcpy(tail, p + 64 * full, rest);
    tail[rest] = 0x80;
    size_t total = rest + 1 + 8 <= 64 ? 64 : 128;
    uint64_t bits = uint64_t(n) * 8;
    for (int i = 0; i < 8; ++i) tail[total - 1 - i] = static_cast<unsigned char>(bits >> (8 * i));
    s.block(tail);
    if (total == 128) s.block(tail + 64);
    char out[65];
    for (int i = 0; i < 8; ++i) snprintf(out + 8 * i, 9, "%08x", s.h[i]);
    return std::string(out, 64);
}
}
