// PS5: rt::http::fetch (src/runtime/http.h) through the console's own HTTP library (libSceHttp, with libSceSsl for
// HTTPS and the system's certificates), and the system web browser for a page (ps5_http.h). The libraries are
// loaded when first needed and their functions looked up (sceKernelLoadStartModule + sceKernelDlsym): a console
// where one does not load keeps running, with no internet requests (RetroAchievements), and says why in the log.
#include "ps5_http.h"
#include "ps5_http_util.h"

#include <cstdint>
#include <cstring>
#include <mutex>
#include <type_traits>

#include "http.h"

extern "C" {
int sceKernelLoadStartModule(const char* path, size_t argc, const void* argv, uint32_t flags, void* opt, int* res);
int sceKernelDlsym(int handle, const char* symbol, void** address);
int sceSystemServiceLaunchWebBrowser(const char* uri, void* param);
}

namespace {

constexpr int kGet = 0, kPost = 1;   // the request methods
constexpr int kHttp11 = 2;           // HTTP/1.1
constexpr uint32_t kHeaderOverwrite = 0;

struct Lib {
    int (*netInit)();
    int (*netPoolCreate)(const char* name, int size, int flags);
    int (*sslInit)(size_t pool);
    int (*httpInit)(int netPool, int ssl, size_t pool);
    int (*createTemplate)(int http, const char* userAgent, int version, int autoProxy);
    int (*createConnection)(int tmpl, const char* url, int keepAlive);
    int (*createRequest)(int conn, int method, const char* url, uint64_t contentLength);
    int (*addHeader)(int id, const char* name, const char* value, uint32_t mode);
    int (*setConnectTimeout)(int id, uint32_t usec);
    int (*setRecvTimeout)(int id, uint32_t usec);
    int (*setAutoRedirect)(int id, int enable);
    int (*sendRequest)(int req, const void* data, size_t size);
    int (*getStatusCode)(int req, int* status);
    int (*getContentLength)(int req, int* result, uint64_t* length);
    int (*readData)(int req, void* data, size_t size);
    int (*deleteRequest)(int id);
    int (*deleteConnection)(int id);
    int (*deleteTemplate)(int id);
    int http = -1;
    bool ok = false;
};

int load(const char* name) {
    const std::string path = std::string("/system/common/lib/") + name;
    int result = 0;
    const int h = sceKernelLoadStartModule(path.c_str(), 0, nullptr, 0, nullptr, &result);
    if (h < 0) rt::logf("http", "%s not loaded (0x%08x)", name, unsigned(h));
    return h;
}

template <class F>
bool find(int module, const char* name, F& fn) {
    void* p = nullptr;
    if (module < 0 || sceKernelDlsym(module, name, &p) < 0 || !p) {
        rt::logf("http", "%s not found", name);
        return false;
    }
    fn = reinterpret_cast<F>(p);
    return true;
}

Lib& lib() {
    static Lib l = [] {
        Lib l{};
        const int net = load("libSceNet.sprx"), ssl = load("libSceSsl.sprx"), http = load("libSceHttp.sprx");
        bool ok = find(net, "sceNetInit", l.netInit) && find(net, "sceNetPoolCreate", l.netPoolCreate) &&
                  find(ssl, "sceSslInit", l.sslInit) && find(http, "sceHttpInit", l.httpInit) &&
                  find(http, "sceHttpCreateTemplate", l.createTemplate) &&
                  find(http, "sceHttpCreateConnectionWithURL", l.createConnection) &&
                  find(http, "sceHttpCreateRequestWithURL", l.createRequest) &&
                  find(http, "sceHttpAddRequestHeader", l.addHeader) &&
                  find(http, "sceHttpSetConnectTimeOut", l.setConnectTimeout) &&
                  find(http, "sceHttpSetRecvTimeOut", l.setRecvTimeout) &&
                  find(http, "sceHttpSetAutoRedirect", l.setAutoRedirect) &&
                  find(http, "sceHttpSendRequest", l.sendRequest) &&
                  find(http, "sceHttpGetStatusCode", l.getStatusCode) &&
                  find(http, "sceHttpGetResponseContentLength", l.getContentLength) &&
                  find(http, "sceHttpReadData", l.readData) && find(http, "sceHttpDeleteRequest", l.deleteRequest) &&
                  find(http, "sceHttpDeleteConnection", l.deleteConnection) &&
                  find(http, "sceHttpDeleteTemplate", l.deleteTemplate);
        if (!ok) return l;
        l.netInit();  // (already done by the system for the title's sockets: an error then is fine)
        const int pool = l.netPoolCreate("r2http", 64 * 1024, 0);
        const int sslCtx = l.sslInit(256 * 1024);
        l.http = pool < 0 || sslCtx < 0 ? -1 : l.httpInit(pool, sslCtx, 256 * 1024);
        rt::logf("http", "libSceHttp: net pool 0x%x, ssl 0x%x, http 0x%x", unsigned(pool), unsigned(sslCtx),
                 unsigned(l.http));
        l.ok = l.http >= 0;
        return l;
    }();
    return l;
}

}  // namespace

namespace rt::http {

Response fetch(const Request& r) {
    Response out;
    Lib& l = lib();
    if (!l.ok) return out;
    const int tmpl = l.createTemplate(l.http, r.userAgent.empty() ? "TwinSnakesRecomp/1.0 (PS5)" : r.userAgent.c_str(),
                                      kHttp11, 1);
    if (tmpl < 0) {
        logf("http", "template 0x%08x", unsigned(tmpl));
        return out;
    }
    const int conn = l.createConnection(tmpl, r.url.c_str(), 1);
    const bool post = !r.post.empty();
    const int req = conn < 0 ? conn : l.createRequest(conn, post ? kPost : kGet, r.url.c_str(), post ? r.post.size() : 0);
    if (req >= 0) {
        l.setConnectTimeout(req, 10u * 1000000u);
        l.setRecvTimeout(req, uint32_t(r.timeoutSeconds > 0 ? r.timeoutSeconds : 30) * 1000000u);
        l.setAutoRedirect(req, 1);
        if (post) {
            const std::string type =
                r.contentType.empty() ? std::string("application/x-www-form-urlencoded") : r.contentType;
            l.addHeader(req, "Content-Type", type.c_str(), kHeaderOverwrite);
        }
        for (const std::string& line : r.headers) {
            std::string name, value;
            if (ps5::http::splitHeader(line, name, value)) l.addHeader(req, name.c_str(), value.c_str(), kHeaderOverwrite);
        }
        int rc = l.sendRequest(req, post ? r.post.data() : nullptr, post ? r.post.size() : 0);
        int status = 0;
        if (rc >= 0) rc = l.getStatusCode(req, &status);
        if (rc >= 0) {
            int known = -1;
            uint64_t total = 0;
            if (l.getContentLength(req, &known, &total) < 0 || known != 0) total = 0;
            u64 got = 0;
            char buf[16384];
            bool fine = true;
            for (int n; (n = l.readData(req, buf, sizeof buf)) != 0;) {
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
        l.deleteRequest(req);
    } else {
        logf("http", "connection/request 0x%08x", unsigned(req));
    }
    if (conn >= 0) l.deleteConnection(conn);
    l.deleteTemplate(tmpl);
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
