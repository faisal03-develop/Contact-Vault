#pragma once

// Minimal self-contained test harness shared by the test executables.

#include <stdlib.h>

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <functional>
#include <iostream>
#include <string>
#include <utility>
#include <vector>

namespace test {

inline int failures = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        if (!(cond)) {                                                                     \
            std::cerr << "  FAILED: " #cond " (" << __FILE__ << ":" << __LINE__ << ")\n"; \
            ++test::failures;                                                              \
        }                                                                                  \
    } while (0)

#define CHECK_THROWS(expr)                                                           \
    do {                                                                             \
        bool thrown_ = false;                                                        \
        try {                                                                        \
            expr;                                                                    \
        } catch (const std::exception&) {                                            \
            thrown_ = true;                                                          \
        }                                                                            \
        if (!thrown_) {                                                              \
            std::cerr << "  FAILED: expected exception from " #expr " (" << __FILE__ \
                      << ":" << __LINE__ << ")\n";                                   \
            ++test::failures;                                                        \
        }                                                                            \
    } while (0)

// Fresh private temp directory per test, removed afterwards.
struct TempDir {
    std::filesystem::path path;
    TempDir() {
        std::string tmpl = (std::filesystem::temp_directory_path() / "cvault-test-XXXXXX").string();
        path = ::mkdtemp(tmpl.data());
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

using TestCase = std::pair<const char*, std::function<void()>>;

inline int run(const std::vector<TestCase>& tests) {
    for (const auto& [name, fn] : tests) {
        const int before = failures;
        try {
            fn();
        } catch (const std::exception& e) {
            std::cerr << "  FAILED: unexpected exception: " << e.what() << "\n";
            ++failures;
        }
        std::cout << (failures == before ? "[ OK ] " : "[FAIL] ") << name << "\n";
    }
    std::cout << (failures ? "FAILURES: " + std::to_string(failures) : std::string("ALL PASSED"))
              << "\n";
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}

} // namespace test
