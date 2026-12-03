// PS5: a system library loaded at run time (ps5_modules.cpp), for the ones the payload SDK has no stubs for or that
// are only needed sometimes (HTTP, the trophy system).
#pragma once

namespace ps5 {

// The library's module handle (for sceKernelDlsym), or below 0. A title runs in a sandbox: the system's libraries
// are at /<the sandbox's random word>/common/lib/, not /system/common/lib/ (that one: 0x80020002, no such file).
int loadSystemModule(const char* name);

}  // namespace ps5
