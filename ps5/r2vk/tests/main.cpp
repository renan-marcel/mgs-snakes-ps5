// r2vk host tests: runs every TEST, prints "N passed, M failed".
#include "test.h"

int main() {
    int passed = 0, failed = 0;
    for (const auto& test : r2test::tests()) {
        const int before = r2test::failures();
        test.run();
        if (r2test::failures() == before) {
            passed++;
        } else {
            failed++;
            std::printf("FAIL %s\n", test.name);
        }
    }
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
