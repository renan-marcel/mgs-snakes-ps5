// PS5 HTTP: the pure parts (ps5_http_util.h).
#include "ps5_http_util.h"

namespace ps5::http {

bool splitHeader(const std::string& line, std::string& name, std::string& value) {
    const size_t colon = line.find(':');
    if (colon == std::string::npos || colon == 0) return false;
    name = line.substr(0, colon);
    const size_t first = line.find_first_not_of(" \t", colon + 1);
    const size_t last = line.find_last_not_of(" \t\r\n");
    value = first == std::string::npos || last < first ? "" : line.substr(first, last - first + 1);
    return true;
}

}  // namespace ps5::http
