// r2vk: the present options from the port (r2vk/control.h). Pure (host tested, tests/test_present_options.cpp).
#include "r2vk/control.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>

namespace r2vk {
namespace {

std::mutex g_mutex;
R2vkPresentOptions g_options{1, true, 0, false};
std::string g_report;

}  // namespace

R2vkPresentOptions sanitize(R2vkPresentOptions in) {
    R2vkPresentOptions out = in;
    if (out.frameGeneration < 0 || out.frameGeneration > 4) out.frameGeneration = 1;
    out.sharpness = std::clamp((std::clamp(in.sharpness, 0, 100) + 5) / 10 * 10, 0, 100);
    return out;
}

R2vkPresentOptions presentOptions() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_options;
}

void setPresentReport(const std::string& report) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_report = report;
}

}  // namespace r2vk

extern "C" void r2vkSetPresentOptions(const R2vkPresentOptions* options) {
    if (!options) return;
    const R2vkPresentOptions clean = r2vk::sanitize(*options);
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    r2vk::g_options = clean;
}

extern "C" bool r2vkPresentReport(char* out, unsigned long size) {
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    if (r2vk::g_report.empty() || !out || !size) return false;
    std::strncpy(out, r2vk::g_report.c_str(), size - 1);
    out[size - 1] = '\0';
    return true;
}
