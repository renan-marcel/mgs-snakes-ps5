// r2vk host tests: choosing the engine in a build with both (dispatch.h)
#include "r2vk/dispatch.h"
#include "test.h"

using r2vk::EngineChoice;
using r2vk::parseEngine;

TEST(engine_parse) {
    CHECK_EQ(parseEngine("dawn", 1), 0);
    CHECK_EQ(parseEngine("r2vk", 0), 1);
    CHECK_EQ(parseEngine("vulkan", 0), 1);
    CHECK_EQ(parseEngine("metal", 1), 1);  // (unknown: the fallback)
    CHECK_EQ(parseEngine("", 0), 0);
    CHECK_EQ(parseEngine(nullptr, 1), 1);
}

TEST(engine_selected_once) {
    EngineChoice c([] { return 1; });
    CHECK(c.select(0));
    CHECK_EQ(c.get(), 0);
    CHECK(!c.select(1));  // (a second choice is refused: objects of two engines never mix)
    CHECK_EQ(c.get(), 0);
}

TEST(engine_first_call_fixes_the_default) {
    EngineChoice c([] { return 1; });
    CHECK_EQ(c.get(), 1);  // (a call before the choice: the default, and it stays)
    CHECK(!c.select(0));
    CHECK_EQ(c.get(), 1);
}
