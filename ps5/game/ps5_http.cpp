// PS5: rt::http::fetch (src/runtime/http.h) through the console's own HTTP library (libSceHttp, with libSceSsl for
// HTTPS and the system's certificates), and the system web browser for a page (ps5_http.h). Imported like the
// title's other system libraries (the payload SDK's stubs): a title may not look functions up by name
// (sceKernelDlsym finds none, console log 2026-12-03).
#include "ps5_http.h"
#include "ps5_http_util.h"

#include <cstdint>
#include <cstring>

#include "http.h"

extern "C" {
int sceSystemServiceLaunchWebBrowser(const char* uri, void* param);
int sceNetInit();
int sceNetPoolCreate(const char* name, int size, int flags);
int sceSslInit(size_t pool);
int sceHttpInit(int netPool, int ssl, size_t pool);
int sceHttpCreateTemplate(int http, const char* userAgent, int version, int autoProxy);
int sceHttpCreateConnectionWithURL(int tmpl, const char* url, int keepAlive);
int sceHttpCreateRequestWithURL(int conn, int method, const char* url, uint64_t contentLength);
int sceHttpAddRequestHeader(int id, const char* name, const char* value, uint32_t mode);
int sceHttpSetConnectTimeOut(int id, uint32_t usec);
int sceHttpSetRecvTimeOut(int id, uint32_t usec);
int sceHttpSetAutoRedirect(int id, int enable);
int sceHttpSendRequest(int req, const void* data, size_t size);
int sceHttpGetStatusCode(int req, int* status);
int sceHttpGetResponseContentLength(int req, int* result, uint64_t* length);
int sceHttpReadData(int req, void* data, size_t size);
int sceHttpDeleteRequest(int id);
int sceHttpDeleteConnection(int id);
int sceHttpDeleteTemplate(int id);
}

namespace {

constexpr int kGet = 0, kPost = 1;   // the request methods
constexpr int kHttp11 = 2;           // HTTP/1.1
constexpr uint32_t kHeaderOverwrite = 0;

// The library's context, made when first needed (below 0: none, no internet requests)
int httpContext() {
    static const int http = [] {
        sceNetInit();  // (already done by the system for the title's sockets: an error then is fine)
        const int pool = sceNetPoolCreate("r2http", 64 * 1024, 0);
        const int ssl = sceSslInit(256 * 1024);
        const int h = pool < 0 || ssl < 0 ? -1 : sceHttpInit(pool, ssl, 256 * 1024);
        rt::logf("http", "libSceHttp: net pool 0x%x, ssl 0x%x, http 0x%x", unsigned(pool), unsigned(ssl), unsigned(h));
        return h;
    }();
    return http;
}

}  // namespace

namespace rt::http {

Response fetch(const Request& r) {
    Response out;
    const int http = httpContext();
    if (http < 0) return out;
    const int tmpl = sceHttpCreateTemplate(http, r.userAgent.empty() ? "TwinSnakesRecomp/1.0 (PS5)" : r.userAgent.c_str(),
                                      kHttp11, 1);
    if (tmpl < 0) {
        logf("http", "template 0x%08x", unsigned(tmpl));
        return out;
    }
    const int conn = sceHttpCreateConnectionWithURL(tmpl, r.url.c_str(), 1);
    const bool post = !r.post.empty();
    const int req = conn < 0 ? conn : sceHttpCreateRequestWithURL(conn, post ? kPost : kGet, r.url.c_str(), post ? r.post.size() : 0);
    if (req >= 0) {
        sceHttpSetConnectTimeOut(req, 10u * 1000000u);
        sceHttpSetRecvTimeOut(req, uint32_t(r.timeoutSeconds > 0 ? r.timeoutSeconds : 30) * 1000000u);
        sceHttpSetAutoRedirect(req, 1);
        if (post) {
            const std::string type =
                r.contentType.empty() ? std::string("application/x-www-form-urlencoded") : r.contentType;
            sceHttpAddRequestHeader(req, "Content-Type", type.c_str(), kHeaderOverwrite);
        }
        for (const std::string& line : r.headers) {
            std::string name, value;
            if (ps5::http::splitHeader(line, name, value)) sceHttpAddRequestHeader(req, name.c_str(), value.c_str(), kHeaderOverwrite);
        }
        int rc = sceHttpSendRequest(req, post ? r.post.data() : nullptr, post ? r.post.size() : 0);
        int status = 0;
        if (rc >= 0) rc = sceHttpGetStatusCode(req, &status);
        if (rc >= 0) {
            int known = -1;
            uint64_t total = 0;
            if (sceHttpGetResponseContentLength(req, &known, &total) < 0 || known != 0) total = 0;
            u64 got = 0;
            char buf[16384];
            bool fine = true;
            for (int n; (n = sceHttpReadData(req, buf, sizeof buf)) != 0;) {
                if (n < 0) {
                    logf("http", "read 0x%08x", unsigned(n));
                    fine = false;
                    break;
                }
                if (!r.file) {
                    out.body.append(buf, size_t(n));
                } else if (fwrite(buf, 1, size_t(n), r.file) != size_t(n)) {
                    fine = false;
                    break;
                }
                got += u64(n);
                if (r.progress && !r.progress(got, total)) {
                    fine = false;
                    break;
                }
            }
            out.ok = fine;
            out.status = status;
        } else {
            logf("http", "%s: 0x%08x", r.url.substr(0, r.url.find('?')).c_str(), unsigned(rc));
        }
        sceHttpDeleteRequest(req);
    } else {
        logf("http", "connection/request 0x%08x", unsigned(req));
    }
    if (conn >= 0) sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tmpl);
    return out;
}

}  // namespace rt::http

namespace ps5 {

bool openBrowser(const std::string& url) {
    const int rc = sceSystemServiceLaunchWebBrowser(url.c_str(), nullptr);
    rt::logf("http", "web browser for %s: 0x%08x", url.c_str(), unsigned(rc));
    return rc >= 0;
}

}  // namespace ps5
