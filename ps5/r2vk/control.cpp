// r2vk: the present options from the port (r2vk/control.h). Pure (host tested, tests/test_present_options.cpp).
#include "r2vk/control.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace r2vk {
namespace {

std::mutex g_mutex;
R2vkPresentOptions g_options{1, true, 0, false, 0};
std::string g_report;
std::vector<int> g_rates;

}  // namespace

R2vkPresentOptions sanitize(R2vkPresentOptions in) {
    R2vkPresentOptions out = in;
    if (out.frameGeneration < 0 || out.frameGeneration > 4) out.frameGeneration = 1;
    out.sharpness = std::clamp((std::clamp(in.sharpness, 0, 100) + 5) / 10 * 10, 0, 100);
    if (out.outputHz < 0 || out.outputHz > 1000) out.outputHz = 0;
    return out;
}

int wantedHz(const R2vkPresentOptions& options, const int* rates, int count) {
    if (options.frameGeneration == 0 || options.outputHz <= 60) return 60;
    for (int i = 0; i < count; i++) {
        if (rates[i] == options.outputHz) return options.outputHz;
    }
    return 60;
}

void setDisplayRates(const std::vector<int>& rates) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_rates = rates;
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

extern "C" int r2vkDisplayRates(int* hz, int max) {
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    for (int i = 0; hz && i < max && i < int(r2vk::g_rates.size()); i++) hz[i] = r2vk::g_rates[size_t(i)];
    return int(r2vk::g_rates.size());
}

extern "C" bool r2vkPresentReport(char* out, unsigned long size) {
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    if (r2vk::g_report.empty() || !out || !size) return false;
    std::strncpy(out, r2vk::g_report.c_str(), size - 1);
    out[size - 1] = '\0';
    return true;
}
