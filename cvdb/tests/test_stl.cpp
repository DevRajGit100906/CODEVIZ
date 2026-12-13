#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
namespace {
int failures = 0;
void check(bool ok, const std::string &what) {
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
std::string run(const std::string &cvdb, const std::string &src_text, const std::string &name) {
    std::string src = "/tmp/cvdb_stl_" + name + ".cpp";
    std::string exe = "/tmp/cvdb_stl_" + name;
    std::string out = "/tmp/cvdb_stl_" + name + ".jsonl";
    std::ofstream(src) << src_text;
    std::string cmd = "g++ -std=c++17 -g -O0 -fno-omit-frame-pointer -no-pie -fsanitize=bounds -fsanitize-undefined-trap-on-error -D_GLIBCXX_ASSERTIONS " + src + " -o " + exe;
    if (std::system(cmd.c_str()) != 0) return "";
    cmd = cvdb + " trace " + exe + " --max-seconds 0 --out " + out;
    if (std::system(cmd.c_str()) != 0) return "";
    std::ifstream f(out);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
bool has(const std::string &hay, const std::string &needle) { return hay.find(needle) != std::string::npos; }
}
int main(int argc, char **argv) {
    std::string cvdb = argc > 1 ? argv[1] : "./cvdb";
    std::string t = run(cvdb,
                        "#include <vector>\n#include <string>\n#include <map>\n#include <set>\n#include <deque>\n#include <list>\n#include <stack>\n#include <queue>\n#include <array>\n#include <unordered_map>\n"
                        "int main() {\n"
                        "    std::vector<int> v{1, 2, 3};\n"
                        "    std::string s = \"hello\";\n"
                        "    std::map<int, int> m{{1, 10}, {2, 20}};\n"
                        "    std::set<int> st{5, 3};\n"
                        "    std::deque<int> dq{7, 8};\n"
                        "    std::list<int> li{4};\n"
                        "    std::stack<int> sk;\n"
                        "    sk.push(9);\n"
                        "    std::array<int, 2> ar{6, 5};\n"
                        "    std::unordered_map<int, int> um{{3, 30}};\n"
                        "    std::vector<bool> vb{true, false};\n"
                        "    return 0;\n"
                        "}\n",
                        "containers");
    check(!t.empty(), "the container program is traced");
    check(has(t, "\"k\":\"vector\",\"ty\":\"std::vector<int, std::allocator<int> >\""), "a vector is a vector");
    check(has(t, "\"cap\":3"), "the vector's capacity is recorded");
    check(has(t, "\"k\":\"str\",\"ty\":\"std::string\",\"r\":\"hello\",\"len\":5"), "a std::string is a str");
    check(has(t, "\"k\":\"map\""), "a map is a map");
    check(has(t, "\"k\":\"set\""), "a set is a set");
    check(has(t, "\"k\":\"seq\""), "a deque is a seq");
    check(has(t, "\"r\":\"false\""), "a vector<bool> holds bools");
    check(has(t, "\"why\":\"exit\",\"code\":0"), "the run ends with exit 0");
    std::string c = run(cvdb, "#include <vector>\nint main() {\n    std::vector<int> v(3);\n    int x = v[3];\n    return x;\n}\n", "assert");
    check(has(c, "\"kind\":\"out_of_bounds\"") && has(c, "standard library bounds check failed"), "a bad vector index is caught as out of bounds");
    std::string d = run(cvdb, "int main() {\n    int a = 5;\n    int b = 0;\n    int c = a / b;\n    return c;\n}\n", "div");
    check(has(d, "\"kind\":\"div_by_zero\""), "division by zero is classified");
    std::printf("\nstl: %d failed\n", failures);
    return failures ? 1 : 0;
}
