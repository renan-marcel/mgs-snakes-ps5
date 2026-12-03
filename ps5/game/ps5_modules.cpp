// PS5: system libraries loaded at run time (ps5_modules.h).
#include "ps5_modules.h"

#include <cstddef>
#include <cstdint>
#include <string>

#include "runtime.h"

extern "C" {
int sceKernelLoadStartModule(const char* path, size_t argc, const void* argv, uint32_t flags, void* opt, int* res);
const char* sceKernelGetFsSandboxRandomWord();
}

namespace ps5 {

int loadSystemModule(const char* name) {
    const char* word = sceKernelGetFsSandboxRandomWord();
    int handle = -1;
    for (const std::string dir : {word && *word ? "/" + std::string(word) + "/common/lib/" : std::string(),
                                  std::string("/system/common/lib/")}) {
        if (dir.empty()) continue;
        int result = 0;
        handle = sceKernelLoadStartModule((dir + name).c_str(), 0, nullptr, 0, nullptr, &result);
        if (handle >= 0) {
            rt::logf("ps5", "%s loaded from %s (module 0x%x)", name, dir.c_str(), unsigned(handle));
            return handle;
        }
    }
    rt::logf("ps5", "%s not loaded (0x%08x)", name, unsigned(handle));
    return handle;
}

}  // namespace ps5
