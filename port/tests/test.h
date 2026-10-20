#pragma once
// Minimal dependency-free test harness.

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <span>
#include <sstream>
#include <string>
#include <vector>

namespace qtest {

struct Failure {
    std::string msg;
};
struct Skipped {
    std::string why;
};

struct Case {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

inline uint32_t fnv1a(std::span<const uint8_t> b) {
    uint32_t h = 0x811c9dc5u;
    for (uint8_t x : b) h = (h ^ x) * 0x01000193u;
    return h;
}

// Directory of original game files, or empty if not available.
inline std::string data_dir() {
    const char* d = std::getenv("QUARANTINE_DATA");
    return d ? d : "";
}

}  // namespace qtest

#define QT_CAT2(a, b) a##b
#define QT_CAT(a, b) QT_CAT2(a, b)

#define TEST(name)                                                              \
    static void QT_CAT(test_fn_, __LINE__)();                                   \
    static qtest::Registrar QT_CAT(test_reg_, __LINE__)(name, QT_CAT(test_fn_, __LINE__)); \
    static void QT_CAT(test_fn_, __LINE__)()

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::ostringstream qt_os;                                           \
            qt_os << __FILE__ << ":" << __LINE__ << ": CHECK(" #cond ") failed"; \
            throw qtest::Failure{qt_os.str()};                                  \
        }                                                                       \
    } while (0)

#define CHECK_EQ(a, b)                                                          \
    do {                                                                        \
        auto qt_a = (a);                                                        \
        auto qt_b = (b);                                                        \
        if (!(qt_a == qt_b)) {                                                  \
            std::ostringstream qt_os;                                           \
            qt_os << __FILE__ << ":" << __LINE__ << ": CHECK_EQ(" #a ", " #b ") failed: " \
                  << +qt_a << " != " << +qt_b;                                  \
            throw qtest::Failure{qt_os.str()};                                  \
        }                                                                       \
    } while (0)

#define CHECK_THROWS(expr)                                                      \
    do {                                                                        \
        bool qt_threw = false;                                                  \
        try { (void)(expr); } catch (...) { qt_threw = true; }                  \
        if (!qt_threw) {                                                        \
            std::ostringstream qt_os;                                           \
            qt_os << __FILE__ << ":" << __LINE__ << ": " #expr " did not throw"; \
            throw qtest::Failure{qt_os.str()};                                  \
        }                                                                       \
    } while (0)

#define SKIP(why) throw qtest::Skipped{why}
