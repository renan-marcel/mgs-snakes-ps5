// r2vk: what every part shares (log, the unimplemented-function stop).
#pragma once

namespace r2vk {

// "r2vk: <message>" on stderr (the PS5 log file), one line
void log(const char* format, ...) __attribute__((format(printf, 1, 2)));

// A webgpu.h function r2vk does not implement yet was called (stubs.gen.cpp): says which, then aborts, so a gap
// shows up as a named stop instead of a wrong picture.
[[noreturn]] void unimplemented(const char* name);

}  // namespace r2vk
