// PS5 trophies (ps5_trophies.h): RetroAchievements triggers, offline, unlocking console trophies.
#include "ps5_trophies.h"

#include <rc_api_runtime.h>
#include <rc_runtime.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "http.h"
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
std::string s_dir, s_unlockedPath;
bool s_loaded = false, s_active = false, s_system = false;
constexpr uint32_t kGameId = 3535;  // RetroAchievements' Metal Gear Solid: The Twin Snakes
constexpr const char* kFetched = "trophies_triggers.txt";
std::map<uint32_t, int> s_map;  // trophies.txt: RetroAchievements ID -> trophy ID
bool s_waiting = false, s_fetching = false;
std::string s_triedToken;
std::mutex s_fetchMutex;
bool s_fetchDone = false;
std::vector<trophies::Entry> s_fetchedEntries;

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

void activate(const std::vector<trophies::Entry>& list) {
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

void load() {
    s_loaded = true;
    const char* folder = getenv("R2_USER_DIR");
    s_dir = folder && *folder ? folder : "";
    s_unlockedPath = s_dir + "trophies_unlocked.txt";
    s_system = trophySystemStart();
    // R2_TROPHY_TEST=<trophy ID> (r2_env.txt): that trophy unlocked once, at the start, to try the trophy system
    if (const char* test = getenv("R2_TROPHY_TEST"); test && atoi(test) > 0) {
        rt::logf("trophy", "test: trophy %d unlocked at the start (R2_TROPHY_TEST)%s", atoi(test),
                 s_system ? "" : ", but there is no trophy system");
        if (s_system) trophySystemUnlock(atoi(test));
    }
    const std::string list = readFile(s_dir + "trophies.txt");
    s_map = trophies::parseMap(list);
    // the triggers: the ones the console fetched (after a RetroAchievements login), else the build's
    auto entries = trophies::parseList(readFile(s_dir + kFetched));
    if (entries.empty()) entries = trophies::parseList(list);
    if (!entries.empty()) {
        activate(entries);
        return;
    }
    s_waiting = !s_map.empty();
    rt::logf("trophy", "%zu trophies, no triggers yet: they are fetched once you are signed in to RetroAchievements "
             "(ACHIEVEMENTS > Log in in your browser); trophy system %s", s_map.size(), s_system ? "ready" : "not there");
}

// On a worker thread: the set's triggers from RetroAchievements (rcheevos' own game data request, with the login),
// kept in the title folder (kFetched) and handed to the game's thread
void fetchTriggers(std::string user, std::string token) {
    rc_api_fetch_game_data_request_t params{};
    params.username = user.c_str();
    params.api_token = token.c_str();
    params.game_id = kGameId;
    rc_api_request_t request{};
    std::vector<trophies::Entry> entries;
    std::string why;
    if (rc_api_init_fetch_game_data_request(&request, &params) == RC_OK) {
        rt::http::Request req;
        req.url = request.url;
        req.post = request.post_data ? request.post_data : "";
        req.contentType = request.content_type ? request.content_type : "";
        req.userAgent = "TwinSnakesRecomp/1.0 (PS5)";
        const rt::http::Response res = rt::http::fetch(req);
        rc_api_server_response_t server{};
        server.body = res.body.data();
        server.body_length = res.body.size();
        server.http_status_code = res.ok ? res.status : RC_API_SERVER_RESPONSE_RETRYABLE_CLIENT_ERROR;
        rc_api_fetch_game_data_response_t data{};
        const int rc = rc_api_process_fetch_game_data_server_response(&data, &server);
        if (rc == RC_OK && data.response.succeeded) {
            std::string text = "# ra_id\ttrophy_id\tmemaddr (fetched on the console)\n";
            for (uint32_t i = 0; i < data.num_achievements; i++) {
                const auto& a = data.achievements[i];
                const auto it = s_map.find(a.id);
                if (it == s_map.end() || !a.definition || !*a.definition) continue;
                entries.push_back({a.id, it->second, a.definition});
                text += std::to_string(a.id) + "\t" + std::to_string(it->second) + "\t" + a.definition + "\n";
            }
            if (FILE* f = fopen((s_dir + kFetched).c_str(), "wb")) {
                fwrite(text.data(), 1, text.size(), f);
                fclose(f);
            }
        } else {
            why = !res.ok ? "no answer (network)"
                          : "HTTP " + std::to_string(res.status) + ", " +
                                (data.response.error_message ? data.response.error_message : "rc " + std::to_string(rc));
        }
        rc_api_destroy_fetch_game_data_response(&data);
        rc_api_destroy_request(&request);
    } else {
        why = "the request could not be made";
    }
    rt::logf("trophy", "triggers from RetroAchievements: %zu%s%s", entries.size(), why.empty() ? "" : ": ", why.c_str());
    std::lock_guard lk(s_fetchMutex);
    s_fetchedEntries = std::move(entries);
    s_fetchDone = true;
}

// The game's thread, while there are no triggers: fetch them once a login is there (a new login tries again)
void waitForTriggers() {
    {
        std::lock_guard lk(s_fetchMutex);
        if (s_fetchDone) {
            s_fetchDone = false;
            s_fetching = false;
            if (!s_fetchedEntries.empty()) {
                s_waiting = false;
                activate(s_fetchedEntries);
            }
            s_fetchedEntries.clear();
            return;
        }
    }
    const rt::settings::Settings& s = rt::settings::get();
    if (s_fetching || s.raUser.empty() || s.raToken.empty() || s.raToken == s_triedToken) return;
    s_triedToken = s.raToken;
    s_fetching = true;
    std::thread(fetchTriggers, s.raUser, s.raToken).detach();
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
    if (s_waiting) waitForTriggers();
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
