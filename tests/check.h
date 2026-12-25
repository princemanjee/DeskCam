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

// For a speed that is promised. Other programs can spoil any one stretch of time, so `measure` gets three, and one
// has to keep the whole promise. What is too slow by itself fails all three.
template <class F>
bool OneOfThree(F&& measure)
{
    for (int i = 0; i < 3; ++i)
        if (measure()) return true;
    return false;
}

// With a part of a name, only the tests that have it in theirs. With "2/3", every third test from the second on.
inline int RunAll(const std::string& part = "")
{
    int failed = 0, run = 0, first = 0, of = 0, at = 0;
    char slash = 0;
    std::istringstream words(part);
    const bool share = (words >> first >> slash >> of) && slash == '/' && of > 0;
    for (auto& c : cases()) {
        if (share ? at++ % of != first - 1 : std::string(c.name).find(part) == std::string::npos) continue;
        ++run;
        try {
            c.fn();
            std::printf("ok    %s\n", c.name);
        } catch (const std::exception& e) {
            ++failed;
            std::printf("FAIL  %s\n      %s\n", c.name, e.what());
#ifdef CPPWINRT_VERSION // Include this header after winrt/base.h to see these messages.
        } catch (const winrt::hresult_error& e) {
            ++failed;
            std::printf("FAIL  %s\n      0x%08X %s\n", c.name, unsigned(e.code()), winrt::to_string(e.message()).c_str());
#endif
        } catch (...) {
            ++failed;
            std::printf("FAIL  %s\n      unknown exception\n", c.name);
        }
        std::fflush(stdout);
    }
    std::printf("%d tests, %d failed\n", run, failed);
    return failed || !run ? 1 : 0;
}
}

#define TEST(name) static void name(); static check::Add add_##name(#name, name); static void name()
#define CHECK(x) do { if (!(x)) check::Fail(__FILE__, __LINE__, #x); } while (0)
#define CHECK_EQ(a, b) check::Equal((a), (b), #a " == " #b, __FILE__, __LINE__)
