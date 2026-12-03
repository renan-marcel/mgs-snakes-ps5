// PS5 trophies: the title folder's lists (pure; host test ps5/r2vk/tests/test_trophy_list.cpp).
//   trophies.txt            one line per trophy, tab-separated: RetroAchievements ID, trophy ID, the trigger (MemAddr);
//                           '#' comments (ps5/tools/ra-trophies.py build writes it)
//   trophies_unlocked.txt   one RetroAchievements ID per line: the ones already unlocked (ps5_trophies.cpp appends)
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ps5::trophies {

struct Entry {
    uint32_t raId = 0;
    int trophyId = 0;
    std::string memaddr;
};

// The usable lines: an ID, a trophy above 0 (0 is the platinum, which the system unlocks), a trigger
std::vector<Entry> parseList(const std::string& text);
std::set<uint32_t> parseUnlocked(const std::string& text);
// RetroAchievements ID -> trophy ID of every line with both (with or without a trigger)
std::map<uint32_t, int> parseMap(const std::string& text);

}  // namespace ps5::trophies
