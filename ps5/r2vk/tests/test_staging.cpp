// r2vk host tests: the upload ring (staging.h)
#include "staging.h"
#include "test.h"

using r2vk::Ring;

TEST(ring_wraps_after_retire) {
    Ring r(1024);
    CHECK(r.alloc(600, 16, 1));
    CHECK(!r.alloc(600, 16, 2));
    r.retire(1);
    CHECK(r.alloc(600, 16, 2));
}

TEST(ring_alignment) {
    Ring r(1024);
    r.alloc(3, 1, 1);
    auto o = r.alloc(8, 256, 1);
    CHECK(o && *o % 256 == 0);
}

TEST(ring_too_big) {
    Ring r(1024);
    CHECK(!r.alloc(2048, 16, 1));
}
