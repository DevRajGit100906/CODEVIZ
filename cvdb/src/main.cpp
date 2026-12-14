#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#endif
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "cvdb/stepper.hpp"
namespace {
int usage() {
    std::fprintf(stderr,
                 "usage: cvdb trace PROGRAM [--input FILE] [--max-steps N] [--max-seconds S]\n"
                 "                          [--compile COMMAND] [--out FILE]\n"
                 "       cvdb --version\n");
    return 64;
}
std::string absolute(const std::string &p) {
#ifdef _WIN32
    char buf[4096];
    if (GetFullPathNameA(p.c_str(), DWORD(sizeof buf), buf, nullptr)) return buf;
    return p;
#else
    char buf[PATH_MAX];
    if (realpath(p.c_str(), buf)) return buf;
    return p;
#endif
}
}
int main(int argc, char **argv) {
#ifdef _WIN32
    // Keep the JSONL stream byte-for-byte what the tracer wrote, with no
    // newline translation on the way out.
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (argc >= 2 && (std::strcmp(argv[1], "--version") == 0 || std::strcmp(argv[1], "version") == 0)) {
        std::printf("cvdb %s\n", CVDB_VERSION);
        return 0;
    }
    if (argc < 3 || std::strcmp(argv[1], "trace") != 0) return usage();
    cvdb::Options o;
    if (const char *e = std::getenv("CPI_MAX_STEPS")) o.limits.steps = std::atoll(e);
    if (const char *e = std::getenv("CPI_MAX_SECONDS")) o.limits.seconds = std::atof(e);
    if (const char *e = std::getenv("CPI_INPUT")) o.input = e;
    o.program = argv[2];
    for (int i = 3; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "cvdb: %s needs a value\n", a.c_str());
                std::exit(64);
            }
            return argv[++i];
        };
        if (a == "--input") o.input = next();
        else if (a == "--max-steps") o.limits.steps = std::atoll(next().c_str());
        else if (a == "--max-seconds") o.limits.seconds = std::atof(next().c_str());
        else if (a == "--compile") o.compile = next();
        else if (a == "--out") o.out = next();
        else return usage();
    }
    if (o.limits.steps < 1) o.limits.steps = 1;
    if (o.limits.seconds < 0) o.limits.seconds = 0;
    o.program = absolute(o.program);
    if (!o.input.empty()) o.input = absolute(o.input);
    cvdb::Tracer t(o);
    return t.run();
}
