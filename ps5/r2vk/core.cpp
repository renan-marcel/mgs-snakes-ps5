// r2vk: what every part shares (core.h).
#include "core.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace r2vk {

void log(const char* format, ...) {
    char line[1024];
    va_list args;
    va_start(args, format);
    std::vsnprintf(line, sizeof line, format, args);
    va_end(args);
    std::fprintf(stderr, "r2vk: %s\n", line);
}

void unimplemented(const char* name) {
    log("unimplemented %s", name);
    std::fflush(stderr);
    std::abort();
}

}  // namespace r2vk
