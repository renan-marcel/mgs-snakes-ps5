// PS5 HTTP (ps5_http.cpp): its pure parts (host test ps5/r2vk/tests/test_trophy_list.cpp).
#pragma once

#include <string>

namespace ps5::http {

// "Name: value" -> name, value (spaces around the value gone); false without a name or a colon
bool splitHeader(const std::string& line, std::string& name, std::string& value);

}  // namespace ps5::http
