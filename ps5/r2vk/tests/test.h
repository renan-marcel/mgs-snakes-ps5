// r2vk host tests: a minimal harness (WSL has no network for a framework). TEST(name) registers a test;
// CHECK / CHECK_EQ record a failure with its line and go on.
#pragma once

#include <cstdio>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace r2test {
struct Test {
    const char* name;
    void (*run)();
};
inline std::vector<Test>& tests() {
    static std::vector<Test> all;
    return all;
}
inline int& failures() {
    static int count = 0;
    return count;
}
struct Register {
    Register(const char* name, void (*run)()) { tests().push_back({name, run}); }
};
template <class T> std::string show(const T& value) {
    std::ostringstream s;
    if constexpr (std::is_enum_v<T>) {
        s << static_cast<long long>(value);
    } else if constexpr (std::is_pointer_v<T>) {
        s << reinterpret_cast<const void*>(value);
    } else {
        s << value;
    }
    return s.str();
}
inline void fail(const char* file, int line, const std::string& what) {
    std::printf("    %s:%d: %s\n", file, line, what.c_str());
    failures()++;
}
}  // namespace r2test

#define TEST(name)                                               \
    static void test_##name();                                   \
    static r2test::Register register_##name(#name, test_##name); \
    static void test_##name()
#define CHECK(expr)                                                       \
    do {                                                                  \
        if (!(expr)) r2test::fail(__FILE__, __LINE__, "CHECK(" #expr ")"); \
    } while (0)
#define CHECK_EQ(a, b)                                                                                  \
    do {                                                                                                \
        const auto& va_ = (a);                                                                          \
        const auto& vb_ = (b);                                                                          \
        if (!(va_ == vb_))                                                                              \
            r2test::fail(__FILE__, __LINE__,                                                            \
                         "CHECK_EQ(" #a ", " #b "): " + r2test::show(va_) + " != " + r2test::show(vb_)); \
    } while (0)
