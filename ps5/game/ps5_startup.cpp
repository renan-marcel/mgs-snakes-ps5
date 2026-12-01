// PS5: what the console does not give a title at launch, before main's first line (main.cpp calls it).
//
// The title folder is /data/homebrew/PPSA99203/ (ps5/tools: deploy uploads there):
//   logs/            one log per launch, launch_<date>_<time>.txt (the last 10): this file's lines, then
//                    everything the game writes to stderr (its session log), on disk line by line
//   r2_env.txt       optional, NAME=VALUE per line (# comments): the environment a desktop run would have.
//                    Only R2_*, HOS_* and SDL_* names are taken.
//   disc1.rvz        the owner's disc 1 image (any of disc1.rvz, disc1.iso, disc1.gcm): --disc
// The runtime's user folder (mods::userDir: settings, saves, cheats, textures) is the title folder,
// R2_USER_DIR (a title may not chdir: "Operation not permitted").
// Until main installs its own crash report, a crash writes its signal, address and call stack here.
// Defaults (an r2_env.txt line wins): R2_LAUNCHER=0 (the disc comes from the title folder; the launcher would
// wait for a controller). R2_NO_GFX=1 in r2_env.txt runs without a picture (M4's boot).
#include <sys/cdefs.h>  // (the SDK's execinfo.h needs it first)
#include <execinfo.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "logfile.h"
#include "platform.h"

extern "C" void catchReturnFromMain(int status);
// SQLite (in the title through Aurora): a check at start that a database opens in the cache folder, as Aurora's
// shader and pipeline caches must, with SQLite's error and the system's errno when it does not
extern "C" {
struct sqlite3;
int sqlite3_open(const char* filename, sqlite3** db);
int sqlite3_close(sqlite3* db);
int sqlite3_exec(sqlite3* db, const char* sql, int (*callback)(void*, int, char**, char**), void* arg, char** err);
const char* sqlite3_errmsg(sqlite3* db);
int sqlite3_extended_errcode(sqlite3* db);
int sqlite3_system_errno(sqlite3* db);
}  // platform.c: closes the title through the shell

namespace ps5 {

void startup(int& argc, char**& argv);
void heartbeatStart();  // ps5_heartbeat.cpp: a line every 10 s

// Early crashes (before main's own handler): the signal, the faulting address, where (rip), the call stack.
// startup's own address is logged first, so an address maps to the link map (mgs_snakes.ps5link/link/title.map).
static void onEarlyCrash(int sig, siginfo_t* si, void* ucv) {
    const auto* uc = static_cast<const ucontext_t*>(ucv);
    logfile_line("ps5_startup: CRASH signal %d at address %p, rip %p (ps5::startup at %p)", sig, si ? si->si_addr : nullptr,
                 reinterpret_cast<void*>(uc ? uc->uc_mcontext.mc_rip : 0), reinterpret_cast<void*>(&startup));
    void* frames[32];
    const int n = backtrace(frames, 32);
    for (int i = 0; i < n; i++) logfile_line("ps5_startup:   #%d %p", i, frames[i]);
    catchReturnFromMain(128 + sig);
}

static void installEarlyCrashLog() {
    struct sigaction sa{};
    sa.sa_sigaction = onEarlyCrash;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT}) sigaction(sig, &sa, nullptr);
}

static constexpr const char* kTitleId = "PPSA99203";

static void readEnvironment(const std::string& path) {
    FILE* f = fopen(path.c_str(), "r");
    if (!f) {
        logfile_line("ps5_startup: no %s (defaults only)", path.c_str());
        return;
    }
    char line[1024];
    int taken = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0] == '#' || !strchr(line, '=')) continue;
        char* eq = strchr(line, '=');
        *eq = 0;
        const char* name = line;
        if (strncmp(name, "R2_", 3) && strncmp(name, "HOS_", 4) && strncmp(name, "SDL_", 4)) {
            logfile_line("ps5_startup: %s: %s ignored (not R2_/HOS_/SDL_)", path.c_str(), name);
            continue;
        }
        setenv(name, eq + 1, 1);
        logfile_line("ps5_startup: %s=%s", name, eq + 1);
        taken++;
    }
    fclose(f);
    logfile_line("ps5_startup: %d settings from %s", taken, path.c_str());
}

static void sqliteCheck(const std::string& folder) {
    const std::string dir = folder + "cache", file = dir + "/ps5_sqlite_check.db";
    mkdir(dir.c_str(), 0777);
    struct stat st{};
    const int ls = lstat(dir.c_str(), &st), lsErr = ls ? errno : 0;
    sqlite3* db = nullptr;
    int rc = sqlite3_open(file.c_str(), &db);
    if (rc == 0) rc = sqlite3_exec(db, "CREATE TABLE IF NOT EXISTS t(x); INSERT INTO t VALUES(1);", nullptr, nullptr, nullptr);
    logfile_line("ps5_startup: SQLite check in %s: %s (code %d, extended %d, errno %d %s); lstat of the folder %d (errno %d)",
                 dir.c_str(), rc == 0 ? "a database opens and takes a write" : sqlite3_errmsg(db), rc,
                 db ? sqlite3_extended_errcode(db) : -1, db ? sqlite3_system_errno(db) : -1,
                 db && sqlite3_system_errno(db) ? strerror(sqlite3_system_errno(db)) : "", ls, lsErr);
    sqlite3_close(db);
    unlink(file.c_str());
    unlink((file + "-journal").c_str());
}

void startup(int& argc, char**& argv) {
    platform_init("mgs_snakes");
    const int logError = logfile_open_launch(kTitleId, "launch", 10);
    const std::string folder = logfile_title_folder();  // "/data/homebrew/PPSA99203/"
    logfile_line("ps5_startup: title folder %s (log: %s); ps5::startup at %p", folder.c_str(),
                 logError ? strerror(logError) : "open", reinterpret_cast<void*>(&startup));
    installEarlyCrashLog();
    setenv("R2_USER_DIR", folder.c_str(), 0);
    readEnvironment(folder + "r2_env.txt");
    sqliteCheck(folder);
    setenv("R2_LOG_DIR", (folder + "logs").c_str(), 0);
    setenv("R2_PS5_LOG", logfile_path(), 1);  // (main.cpp: the session log is this launch log)
    setenv("R2_LAUNCHER", "0", 0);
    // (SDL's audio hints: gfx/gx_bridge.cpp sets them with SDL_SetHint; SDL does not see this environment)
    bool haveDisc = false;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--disc")) haveDisc = true;
    if (!haveDisc) {
        static std::string disc;
        for (const char* name : {"disc1.rvz", "disc1.iso", "disc1.gcm"}) {
            struct stat st{};
            if (stat((folder + name).c_str(), &st) == 0) {
                disc = folder + name;
                logfile_line("ps5_startup: disc %s (%lld MiB)", disc.c_str(), (long long)(st.st_size >> 20));
                break;
            }
        }
        if (disc.empty()) logfile_line("ps5_startup: no disc1.rvz / .iso / .gcm in %s", folder.c_str());
        else {
            static std::vector<char*> args;
            static char program[] = "mgs_snakes", option[] = "--disc";
            args = {program, option, disc.data()};
            for (int i = 1; i < argc; i++) args.push_back(argv[i]);
            args.push_back(nullptr);
            argc = int(args.size()) - 1;
            argv = args.data();
        }
    }
    logfile_line("ps5_startup: main starts (R2_NO_GFX=%s, R2_LAUNCHER=%s, R2_LOG_DIR=%s)", getenv("R2_NO_GFX") ? getenv("R2_NO_GFX") : "-",
                 getenv("R2_LAUNCHER"), getenv("R2_LOG_DIR"));
    heartbeatStart();
}

}  // namespace ps5
