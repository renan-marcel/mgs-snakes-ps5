// PS5 trophies from the game's RetroAchievements set, offline: rcheevos' runtime evaluates each achievement's
// trigger against the game's memory every retrace (as RetroAchievements and Dolphin do) and a trigger that fires
// unlocks its trophy on the console. The title folder holds trophies.txt (ps5/tools/ra-trophies.py build) and
// trophies_unlocked.txt (kept here). The trophy set itself is in sce_sys (trophy2/, uds/: link.sh).
#pragma once

namespace ps5 {

// Every retrace (hw.cpp onVi, after ra::frame): loads the list the first time, then checks the triggers
void trophiesFrame();

// The console's trophy system: the title's local file ps5/local/ps5_trophy_system.cpp defines these when it is
// there (git-ignored; it calls the system's Universal Data System). Without it: weak no-ops (nothing unlocks).
bool trophySystemStart();               // once, from the game's thread; false: no trophy system
void trophySystemUnlock(int trophyId);  // queued: returns at once

}  // namespace ps5
