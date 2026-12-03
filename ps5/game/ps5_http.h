// PS5: internet requests (ps5_http.cpp defines rt::http::fetch, src/runtime/http.h, with libSceHttp) and the
// system web browser.
#pragma once

#include <string>

namespace ps5 {

// Opens the system web browser on a page (the RetroAchievements sign-in page the game serves, ra_web_login.cpp)
bool openBrowser(const std::string& url);

}  // namespace ps5
