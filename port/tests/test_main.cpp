#include "test.h"

// quar_tests [substring]: only the tests whose name contains it.
int main(int argc, char** argv) {
    const std::string filter = argc > 1 ? argv[1] : "";
    int passed = 0, failed = 0, skipped = 0;
    for (const auto& c : qtest::registry()) {
        if (!filter.empty() && std::string(c.name).find(filter) == std::string::npos) continue;
        try {
            c.fn();
            ++passed;
            std::cout << "PASS  " << c.name << "\n";
        } catch (const qtest::Skipped& s) {
            ++skipped;
            std::cout << "SKIP  " << c.name << " (" << s.why << ")\n";
        } catch (const qtest::Failure& f) {
            ++failed;
            std::cout << "FAIL  " << c.name << "\n      " << f.msg << "\n";
        } catch (const std::exception& e) {
            ++failed;
            std::cout << "FAIL  " << c.name << "\n      exception: " << e.what() << "\n";
        }
    }
    std::cout << "\n" << passed << " passed, " << failed << " failed, " << skipped << " skipped\n";
    return failed ? 1 : 0;
}
