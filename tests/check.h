// A very small test harness: TEST(name) { CHECK(x); CHECK_EQ(a, b); }
#pragma once
#include <cstdio>
#include <exception>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace check {
struct Case { const char* name; void (*fn)(); };
inline std::vector<Case>& cases() { static std::vector<Case> all; return all; }
struct Add { Add(const char* name, void (*fn)()) { cases().push_back({ name, fn }); } };

[[noreturn]] inline void Fail(const char* file, int line, const std::string& what)
{
    throw std::runtime_error(std::string(file) + ":" + std::to_string(line) + ": " + what);
}

template <class A, class B>
void Equal(const A& a, const B& b, const char* text, const char* file, int line)
{
    if (a == b) return;
    std::ostringstream s;
    s << text << " (got " << a << ", want " << b << ")";
    Fail(file, line, s.str());
}

inline int RunAll()
{
    int failed = 0;
    for (auto& c : cases()) {
        try {
            c.fn();
            std::printf("ok    %s\n", c.name);
        } catch (const std::exception& e) {
            ++failed;
            std::printf("FAIL  %s\n      %s\n", c.name, e.what());
        }
        std::fflush(stdout);
    }
    std::printf("%zu tests, %d failed\n", cases().size(), failed);
    return failed ? 1 : 0;
}
}

#define TEST(name) static void name(); static check::Add add_##name(#name, name); static void name()
#define CHECK(x) do { if (!(x)) check::Fail(__FILE__, __LINE__, #x); } while (0)
#define CHECK_EQ(a, b) check::Equal((a), (b), #a " == " #b, __FILE__, __LINE__)
