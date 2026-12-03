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
R2vkPresentOptions g_options{1, true, 0, false, 0, false, 200, 600};
std::string g_report;
std::vector<int> g_rates;
bool g_hdrOffered = false;
int g_hdrState = 0;

// r2vk's HDR10 output: the display thread's HDR10 swapchain (WGPUSurfaceImpl::setHdr) and the pass that turns the
// game's sRGB picture into BT.2100 PQ (fg/fg_hdr.comp)
constexpr bool kHdrOutput = true;

// Vulkan's values (vulkan_core.h), so this file stays free of Vulkan
constexpr int kFormatA2R10G10B10 = 58, kFormatA2B10G10R10 = 64, kFormatRgba16Float = 97;
constexpr int kColorSpaceHdr10St2084 = 1000104008;

}  // namespace

bool hdr10Offered(const int* formats, const int* colorSpaces, int count) {
    for (int i = 0; formats && colorSpaces && i < count; i++) {
        const int f = formats[i];
        if (colorSpaces[i] == kColorSpaceHdr10St2084 &&
            (f == kFormatA2R10G10B10 || f == kFormatA2B10G10R10 || f == kFormatRgba16Float)) {
            return true;
        }
    }
    return false;
}

void setHdrOffered(bool offered) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_hdrOffered = offered;
}

void setHdrState(int state) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_hdrState = state;
}

R2vkPresentOptions sanitize(R2vkPresentOptions in) {
    R2vkPresentOptions out = in;
    if (out.frameGeneration < 0 || out.frameGeneration > 4) out.frameGeneration = 1;
    out.sharpness = std::clamp((std::clamp(in.sharpness, 0, 100) + 5) / 10 * 10, 0, 100);
    if (out.outputHz < 0 || out.outputHz > 1000) out.outputHz = 0;
    out.hdrPaperNits = in.hdrPaperNits <= 0 ? 200 : std::clamp(in.hdrPaperNits, 80, 500);
    out.hdrPeakNits = in.hdrPeakNits <= out.hdrPaperNits ? out.hdrPaperNits : std::min(in.hdrPeakNits, 4000);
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

extern "C" bool r2vkHdrAvailable(void) {
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    return r2vk::g_hdrOffered && r2vk::kHdrOutput;
}

extern "C" int r2vkHdrState(void) {
    std::lock_guard<std::mutex> lock(r2vk::g_mutex);
    return r2vk::g_hdrState;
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
