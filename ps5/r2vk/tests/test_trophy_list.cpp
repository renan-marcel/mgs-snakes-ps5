// PS5 host tests (in the r2vk runner): the title's trophy list and the unlocked list (ps5/game/ps5_trophy_list.h)
#include "../../game/ps5_http_util.h"
#include "../../game/ps5_trophy_list.h"
#include "test.h"

using ps5::trophies::parseList;
using ps5::trophies::parseUnlocked;

TEST(trophy_list_lines) {
    const auto list = parseList("# ra_id\ttrophy_id\tmemaddr\n"
                                "429664\t1\t0xH001234=1_0xH001235=2\n"
                                "\n"
                                "429665\t2\tR:0xX00abcd>0\r\n"
                                "bad line\n"
                                "429666\t0\t0xH1=1\n"         // trophy 0 is the platinum: never posted
                                "429667\t3\t\n");             // no trigger
    CHECK_EQ(list.size(), size_t(2));
    CHECK_EQ(list[0].raId, 429664u);
    CHECK_EQ(list[0].trophyId, 1);
    CHECK(list[0].memaddr == "0xH001234=1_0xH001235=2");
    CHECK_EQ(list[1].raId, 429665u);
    CHECK_EQ(list[1].trophyId, 2);
    CHECK(list[1].memaddr == "R:0xX00abcd>0");  // (the \r gone)
}

TEST(trophy_unlocked_ids) {
    const auto done = parseUnlocked("429664\n\n429665\r\nxyz\n429664\n");
    CHECK_EQ(done.size(), size_t(2));
    CHECK(done.count(429664) == 1 && done.count(429665) == 1);
}

// trophies.txt read for the RA ID -> trophy map alone (the build writes the lines without triggers when it had no
// login: the console fetches them itself then)
TEST(trophy_list_map_without_triggers) {
    const auto map = ps5::trophies::parseMap("# x\n429664\t1\t\n429665\t2\t0xH1=1\n429666\t0\t\nbad\n");
    CHECK_EQ(map.size(), size_t(2));
    CHECK_EQ(map.at(429664), 1);
    CHECK_EQ(map.at(429665), 2);
}

TEST(http_header_split) {
    std::string name, value;
    CHECK(ps5::http::splitHeader("Content-Type:  text/plain ", name, value));
    CHECK(name == "Content-Type" && value == "text/plain");
    CHECK(!ps5::http::splitHeader("no colon", name, value));
    CHECK(!ps5::http::splitHeader(": empty name", name, value));
}
