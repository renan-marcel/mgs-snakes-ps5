// PS5 trophies (ps5_trophies.h): RetroAchievements triggers, offline, unlocking console trophies.
#include "ps5_trophies.h"

#include <rc_runtime.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>

#include "ps5_trophy_list.h"
#include "runtime.h"
#include "settings.h"

namespace ps5 {

// Without the local system file: nothing unlocks (the triggers still run and are logged)
__attribute__((weak)) bool trophySystemStart() { return false; }
__attribute__((weak)) void trophySystemUnlock(int) {}

namespace {

rc_runtime_t s_runtime;
std::map<uint32_t, int> s_trophyOf;  // RetroAchievements ID -> trophy ID
std::string s_unlockedPath;
bool s_loaded = false, s_active = false, s_system = false;

std::string readFile(const std::string& path) {
    std::string text;
    if (FILE* f = fopen(path.c_str(), "rb")) {
        char buf[16384];
        for (size_t n; (n = fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
        fclose(f);
    }
    return text;
}

// GameCube MEM1 as RetroAchievements addresses it (0 = guest 0x80000000), the bytes put together the way
// rc_client's own peek does (achievements.cpp readMemory + rc_client_peek)
uint32_t RC_CCONV peek(uint32_t address, uint32_t bytes, void*) {
    if (address >= rt::kMem1Size || bytes == 0 || bytes > 4 || address + bytes > rt::kMem1Size) return 0;
    const uint8_t* p = static_cast<const uint8_t*>(rt::hp(0x80000000u + address));
    uint32_t v = 0;
    for (uint32_t i = 0; i < bytes; i++) v |= uint32_t(p[i]) << (8 * i);
    return v;
}

void RC_CCONV onEvent(const rc_runtime_event_t* e) {
    if (e->type != RC_RUNTIME_EVENT_ACHIEVEMENT_TRIGGERED) return;
    const auto it = s_trophyOf.find(e->id);
    if (it == s_trophyOf.end()) return;
    rt::logf("trophy", "achievement %u triggered: trophy %d%s", e->id, it->second, s_system ? "" : " (no trophy system)");
    if (s_system) trophySystemUnlock(it->second);
    if (FILE* f = fopen(s_unlockedPath.c_str(), "ab")) {
        fprintf(f, "%u\n", e->id);
        fclose(f);
    }
    rc_runtime_deactivate_achievement(&s_runtime, e->id);
}

void load() {
    s_loaded = true;
    const char* folder = getenv("R2_USER_DIR");
    const std::string dir = folder && *folder ? folder : "";
    s_system = trophySystemStart();
    const auto list = trophies::parseList(readFile(dir + "trophies.txt"));
    if (list.empty()) {
        rt::logf("trophy", "no triggers in %strophies.txt (ps5/tools/ra-trophies.py fetch with a login): no trophies; "
                 "trophy system %s", dir.c_str(), s_system ? "ready" : "not there");
        return;
    }
    s_unlockedPath = dir + "trophies_unlocked.txt";
    const auto done = trophies::parseUnlocked(readFile(s_unlockedPath));
    rc_runtime_init(&s_runtime);
    int active = 0, bad = 0;
    for (const auto& e : list) {
        s_trophyOf[e.raId] = e.trophyId;
        if (done.count(e.raId)) continue;
        if (rc_runtime_activate_achievement(&s_runtime, e.raId, e.memaddr.c_str(), nullptr, 0) == RC_OK) active++;
        else bad++;
    }
    s_active = active > 0;
    rt::logf("trophy", "%zu trophies, %zu unlocked before, %d triggers active%s; trophy system %s", list.size(),
             done.size(), active, bad ? (", " + std::to_string(bad) + " triggers not understood").c_str() : "",
             s_system ? "ready" : "not there (ps5/local/ps5_trophy_system.cpp)");
}

// The cheats of the options menu (hle_game.cpp cheatsTick's list): no trophies while one is on
bool cheatsOn() {
    const rt::settings::Settings& s = rt::settings::get();
    return s.invincible || s.passTorture || s.infiniteAmmo || s.infiniteO2 || s.infiniteGrip || s.noReload ||
           s.stealthSuit || s.bandana || s.cheatItems || s.cheatWeapons || s.palKey >= 0 || s.maxGrip ||
           s.radarAlert || s.rankLowTime || s.rankNoSaves || s.rankNoContinues || s.rank999Kills || s.rankNoRations;
}

}  // namespace

void trophiesFrame() {
    if (!s_loaded) load();
    if (!s_active) return;
    static bool cheating = false;
    const bool now = cheatsOn();
    if (now != cheating) {
        cheating = now;
        rt::logf("trophy", "cheats %s: triggers %s", now ? "on" : "off", now ? "paused" : "running");
        if (!now) rc_runtime_reset(&s_runtime);  // (nothing half-counted while cheating carries over)
    }
    if (cheating) return;
    rc_runtime_do_frame(&s_runtime, onEvent, peek, nullptr, nullptr);
}

}  // namespace ps5
