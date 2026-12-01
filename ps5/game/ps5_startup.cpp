// PS5: what the console does not give a title at launch, before main's first line (main.cpp calls it).
//
// The title folder is /data/homebrew/PPSA99203/ (ps5/tools: deploy uploads there):
//   logs/            the session log (R2_LOG_DIR) and ps5_startup.txt (this file's lines)
//   r2_env.txt       optional, NAME=VALUE per line (# comments): the environment a desktop run would have.
//                    Only R2_*, HOS_* and SDL_* names are taken.
//   disc1.rvz        the owner's disc 1 image (any of disc1.rvz, disc1.iso, disc1.gcm): --disc
// The working folder becomes the title folder (saves/, settings, the cheats file go there).
// Defaults (an r2_env.txt line wins): R2_NO_GFX=1 until the picture works on the console (M5).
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

namespace ps5 {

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

void startup(int& argc, char**& argv) {
    platform_init("mgs_snakes");
    const int logError = logfile_open(kTitleId, "ps5_startup");
    const std::string folder = logfile_title_folder();  // "/data/homebrew/PPSA99203/"
    logfile_line("ps5_startup: title folder %s (log: %s)", folder.c_str(), logError ? strerror(logError) : "open");
    if (chdir(folder.c_str()) != 0) logfile_line("ps5_startup: chdir %s: %s", folder.c_str(), strerror(errno));
    readEnvironment(folder + "r2_env.txt");
    setenv("R2_LOG_DIR", (folder + "logs").c_str(), 0);
    setenv("R2_NO_GFX", "1", 0);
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
    logfile_line("ps5_startup: main starts (R2_NO_GFX=%s, R2_LOG_DIR=%s)", getenv("R2_NO_GFX"), getenv("R2_LOG_DIR"));
}

}  // namespace ps5
