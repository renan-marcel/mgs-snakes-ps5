// PS5 trophies: the title folder's lists (ps5_trophy_list.h). Pure: the host tests build it too.
#include "ps5_trophy_list.h"

#include <cstdlib>
#include <sstream>

namespace ps5::trophies {

namespace {

std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        if (!line.empty() && line[0] != '#') out.push_back(line);
    }
    return out;
}

bool number(const std::string& s, unsigned long& v) {
    if (s.empty() || s.find_first_not_of("0123456789") != std::string::npos) return false;
    v = std::strtoul(s.c_str(), nullptr, 10);
    return true;
}

}  // namespace

std::vector<Entry> parseList(const std::string& text) {
    std::vector<Entry> out;
    for (const std::string& line : lines(text)) {
        const size_t a = line.find('\t'), b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos) continue;
        unsigned long ra = 0, trophy = 0;
        if (!number(line.substr(0, a), ra) || !number(line.substr(a + 1, b - a - 1), trophy)) continue;
        Entry e{uint32_t(ra), int(trophy), line.substr(b + 1)};
        if (e.raId == 0 || e.trophyId <= 0 || e.memaddr.empty()) continue;
        out.push_back(std::move(e));
    }
    return out;
}

std::map<uint32_t, int> parseMap(const std::string& text) {
    std::map<uint32_t, int> out;
    for (const std::string& line : lines(text)) {
        const size_t a = line.find('\t');
        if (a == std::string::npos) continue;
        const size_t b = line.find('\t', a + 1);
        unsigned long ra = 0, trophy = 0;
        if (!number(line.substr(0, a), ra) ||
            !number(line.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1), trophy))
            continue;
        if (ra && trophy) out[uint32_t(ra)] = int(trophy);
    }
    return out;
}

std::set<uint32_t> parseUnlocked(const std::string& text) {
    std::set<uint32_t> out;
    for (const std::string& line : lines(text)) {
        unsigned long v = 0;
        if (number(line, v) && v) out.insert(uint32_t(v));
    }
    return out;
}

}  // namespace ps5::trophies
