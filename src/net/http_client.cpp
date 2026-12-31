#include "net/http_client.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/libssl.h>
#include <psp2/net/http.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#include <cstdlib>
#else
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace cocoon {

namespace {

std::mutex g_http_init_mu;
bool g_http_initialized = false;

#ifdef __vita__
void* g_net_mem = nullptr;

int vita_ssl_cb(unsigned int /*verify_err*/, SceSslCert* const /*ssl_cert*/[], int /*cert_num*/, void* /*user_arg*/) {
    // PS Vita's system CA bundle predates modern Cloudflare/Let's Encrypt roots; allow TLS handshake cleanly.
    return 0;
}

bool ensure_parent_dirs(const std::string& path) {
    size_t pos = path.find(':');
    size_t start = (pos != std::string::npos) ? pos + 1 : 0;
    for (size_t i = start + 1; i < path.size(); ++i) {
        if (path[i] == '/') {
            std::string sub = path.substr(0, i);
            sceIoMkdir(sub.c_str(), 0777);
        }
    }
    return true;
}

HttpResponse vita_http_request(
    SceHttpMethods method,
    const std::string& url,
    const std::string* post_body,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms,
    size_t max_bytes) {
    HttpResponse res;
    http_global_init();

    int tmpl = sceHttpCreateTemplate("Cocoon/2.0", SCE_HTTP_VERSION_1_1, SCE_TRUE);
    if (tmpl < 0) {
        res.error = "sceHttpCreateTemplate failed";
        return res;
    }

    int timeout_us = std::max(2000, timeout_ms) * 1000;
    sceHttpSetResolveTimeOut(tmpl, timeout_us);
    sceHttpSetConnectTimeOut(tmpl, timeout_us);
    sceHttpSetSendTimeOut(tmpl, timeout_us);
    sceHttpSetRecvTimeOut(tmpl, timeout_us);
    sceHttpsDisableOption(SCE_HTTPS_FLAG_SERVER_VERIFY);
    sceHttpsSetSslCallback(tmpl, vita_ssl_cb, nullptr);

    int conn = sceHttpCreateConnectionWithURL(tmpl, url.c_str(), SCE_TRUE);
    if (conn < 0) {
        sceHttpDeleteTemplate(tmpl);
        res.error = "sceHttpCreateConnectionWithURL failed";
        return res;
    }

    SceULong64 content_len = post_body ? static_cast<SceULong64>(post_body->size()) : 0;
    int req = sceHttpCreateRequestWithURL(conn, method, url.c_str(), content_len);
    if (req < 0) {
        sceHttpDeleteConnection(conn);
        sceHttpDeleteTemplate(tmpl);
        res.error = "sceHttpCreateRequestWithURL failed";
        return res;
    }

    for (const auto& kv : headers) {
        sceHttpAddRequestHeader(req, kv.first.c_str(), kv.second.c_str(), SCE_HTTP_HEADER_OVERWRITE);
    }

    int err = sceHttpSendRequest(req, post_body ? post_body->data() : nullptr,
                                 post_body ? post_body->size() : 0);
    if (err < 0) {
        res.error = "sceHttpSendRequest failed";
    } else {
        int status = 0;
        if (sceHttpGetStatusCode(req, &status) >= 0) {
            res.status_code = status;
        }
        uint8_t buf[16384];
        for (;;) {
            int n = sceHttpReadData(req, buf, sizeof(buf));
            if (n <= 0) break;
            if (res.body.size() + static_cast<size_t>(n) > max_bytes) {
                size_t keep = max_bytes - res.body.size();
                if (keep > 0) res.body.append(reinterpret_cast<const char*>(buf), keep);
                break;
            }
            res.body.append(reinterpret_cast<const char*>(buf), static_cast<size_t>(n));
        }
    }

    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tmpl);
    return res;
}
#else

HttpResponse desktop_curl_request(
    const std::string& method,
    const std::string& url,
    const std::string* post_body,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms,
    size_t max_bytes) {
    HttpResponse res;

    int out_pipe[2]{-1, -1};
    int in_pipe[2]{-1, -1};
    if (pipe(out_pipe) != 0) {
        res.error = "pipe failed";
        return res;
    }
    if (post_body && pipe(in_pipe) != 0) {
        close(out_pipe[0]);
        close(out_pipe[1]);
        res.error = "stdin pipe failed";
        return res;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(out_pipe[0]);
        close(out_pipe[1]);
        if (post_body) {
            close(in_pipe[0]);
            close(in_pipe[1]);
        }
        res.error = "fork failed";
        return res;
    }

    if (pid == 0) {
        dup2(out_pipe[1], STDOUT_FILENO);
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        close(out_pipe[0]);
        close(out_pipe[1]);
        if (post_body) {
            dup2(in_pipe[0], STDIN_FILENO);
            close(in_pipe[0]);
            close(in_pipe[1]);
        }

        std::vector<std::string> args = {
            "curl", "-sS", "-L",
            "--connect-timeout", std::to_string(std::max(3, timeout_ms / 1000)),
            "--max-time", std::to_string(std::max(5, timeout_ms / 1000)),
            "-A", "Cocoon/2.0",
            "-X", method,
            "-w", "\n__HTTP_STATUS__:%{http_code}"
        };
        for (const auto& kv : headers) {
            args.push_back("-H");
            args.push_back(kv.first + ": " + kv.second);
        }
        if (post_body) {
            args.push_back("--data-binary");
            args.push_back("@-");
        }
        args.push_back(url);

        std::vector<char*> argv;
        argv.reserve(args.size() + 1);
        for (auto& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        execvp("curl", argv.data());
        _exit(127);
    }

    close(out_pipe[1]);
    if (post_body) {
        close(in_pipe[0]);
        size_t written = 0;
        while (written < post_body->size()) {
            ssize_t w = write(in_pipe[1], post_body->data() + written, post_body->size() - written);
            if (w <= 0) break;
            written += static_cast<size_t>(w);
        }
        close(in_pipe[1]);
    }

    std::string raw;
    char buf[16384];
    for (;;) {
        ssize_t n = read(out_pipe[0], buf, sizeof(buf));
        if (n <= 0) break;
        if (raw.size() + static_cast<size_t>(n) <= max_bytes + 64) {
            raw.append(buf, static_cast<size_t>(n));
        }
    }
    close(out_pipe[0]);

    int wstatus = 0;
    waitpid(pid, &wstatus, 0);

    const std::string marker = "\n__HTTP_STATUS__:";
    size_t pos = raw.rfind(marker);
    if (pos != std::string::npos) {
        std::string code_str = raw.substr(pos + marker.size());
        res.status_code = std::atoi(code_str.c_str());
        res.body = raw.substr(0, pos);
    } else {
        res.error = "curl failed or no HTTP status";
    }
    return res;
}

#endif

}  // namespace

void http_global_init() {
    std::lock_guard<std::mutex> lk(g_http_init_mu);
    if (g_http_initialized) return;
#ifdef __vita__
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_NET) != SCE_SYSMODULE_LOADED) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
    }
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_SSL) != SCE_SYSMODULE_LOADED) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_SSL);
    }
    if (sceSysmoduleIsLoaded(SCE_SYSMODULE_HTTP) != SCE_SYSMODULE_LOADED) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_HTTP);
    }
    SceNetInitParam net_param{};
    g_net_mem = std::malloc(128 * 1024);
    if (g_net_mem) {
        net_param.memory = g_net_mem;
        net_param.size = 128 * 1024;
        net_param.flags = 0;
        sceNetInit(&net_param);
        sceNetCtlInit();
    }
    sceSslInit(1024 * 1024);
    sceHttpInit(1024 * 1024);
#endif
    g_http_initialized = true;
}

void http_global_shutdown() {
    std::lock_guard<std::mutex> lk(g_http_init_mu);
    if (!g_http_initialized) return;
#ifdef __vita__
    sceHttpTerm();
    sceSslTerm();
    sceNetCtlTerm();
    sceNetTerm();
    if (g_net_mem) {
        std::free(g_net_mem);
        g_net_mem = nullptr;
    }
#endif
    g_http_initialized = false;
}

HttpResponse http_get(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms,
    size_t max_bytes) {
#ifdef __vita__
    return vita_http_request(SCE_HTTP_METHOD_GET, url, nullptr, headers, timeout_ms, max_bytes);
#else
    return desktop_curl_request("GET", url, nullptr, headers, timeout_ms, max_bytes);
#endif
}

HttpResponse http_post_json(
    const std::string& url,
    const std::string& json_body,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms,
    size_t max_bytes) {
    auto all_headers = headers;
    all_headers.emplace_back("Content-Type", "application/json");
    all_headers.emplace_back("Accept", "application/json");
#ifdef __vita__
    return vita_http_request(SCE_HTTP_METHOD_POST, url, &json_body, all_headers, timeout_ms, max_bytes);
#else
    return desktop_curl_request("POST", url, &json_body, all_headers, timeout_ms, max_bytes);
#endif
}

bool http_download_file(
    const std::string& url,
    const std::string& dst_path,
    std::atomic<float>* progress_out,
    const std::atomic<bool>* cancel_flag,
    int timeout_ms) {
    if (url.empty() || dst_path.empty()) return false;
    std::string tmp_path = dst_path + ".tmp";

#ifdef __vita__
    http_global_init();
    ensure_parent_dirs(dst_path);

    int tmpl = sceHttpCreateTemplate("Cocoon/2.0", SCE_HTTP_VERSION_1_1, SCE_TRUE);
    if (tmpl < 0) return false;
    int timeout_us = std::max(3000, timeout_ms) * 1000;
    sceHttpSetResolveTimeOut(tmpl, timeout_us);
    sceHttpSetConnectTimeOut(tmpl, timeout_us);
    sceHttpSetSendTimeOut(tmpl, timeout_us);
    sceHttpSetRecvTimeOut(tmpl, timeout_us);
    sceHttpsDisableOption(SCE_HTTPS_FLAG_SERVER_VERIFY);
    sceHttpsSetSslCallback(tmpl, vita_ssl_cb, nullptr);

    int conn = sceHttpCreateConnectionWithURL(tmpl, url.c_str(), SCE_TRUE);
    if (conn < 0) {
        sceHttpDeleteTemplate(tmpl);
        return false;
    }
    int req = sceHttpCreateRequestWithURL(conn, SCE_HTTP_METHOD_GET, url.c_str(), 0);
    if (req < 0) {
        sceHttpDeleteConnection(conn);
        sceHttpDeleteTemplate(tmpl);
        return false;
    }

    bool ok = false;
    if (sceHttpSendRequest(req, nullptr, 0) >= 0) {
        int status = 0;
        sceHttpGetStatusCode(req, &status);
        SceULong64 total_len = 0;
        sceHttpGetResponseContentLength(req, &total_len);
        if (status >= 200 && status < 300) {
            FILE* fp = std::fopen(tmp_path.c_str(), "wb");
            if (fp) {
                uint8_t buf[32768];
                SceULong64 got = 0;
                bool aborted = false;
                for (;;) {
                    if (cancel_flag && cancel_flag->load()) {
                        aborted = true;
                        break;
                    }
                    int n = sceHttpReadData(req, buf, sizeof(buf));
                    if (n < 0) {
                        aborted = true;
                        break;
                    }
                    if (n == 0) break;
                    if (std::fwrite(buf, 1, static_cast<size_t>(n), fp) != static_cast<size_t>(n)) {
                        aborted = true;
                        break;
                    }
                    got += static_cast<SceULong64>(n);
                    if (progress_out && total_len > 0) {
                        progress_out->store(std::clamp(static_cast<float>(got) / static_cast<float>(total_len), 0.0f, 1.0f));
                    }
                }
                std::fclose(fp);
                if (!aborted && got > 0) {
                    std::remove(dst_path.c_str());
                    ok = (std::rename(tmp_path.c_str(), dst_path.c_str()) == 0);
                    if (ok && progress_out) progress_out->store(1.0f);
                } else {
                    std::remove(tmp_path.c_str());
                }
            }
        }
    }

    sceHttpDeleteRequest(req);
    sceHttpDeleteConnection(conn);
    sceHttpDeleteTemplate(tmpl);
    return ok;
#else
    if (cancel_flag && cancel_flag->load()) return false;
    // Create parent directory if needed
    size_t slash = dst_path.rfind('/');
    if (slash != std::string::npos) {
        std::string dir = dst_path.substr(0, slash);
        pid_t mp = fork();
        if (mp == 0) {
            execlp("mkdir", "mkdir", "-p", dir.c_str(), nullptr);
            _exit(127);
        } else if (mp > 0) {
            int st = 0;
            waitpid(mp, &st, 0);
        }
    }

    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        int devnull = open("/dev/null", O_WRONLY);
        if (devnull >= 0) {
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            close(devnull);
        }
        std::string t_str = std::to_string(std::max(5, timeout_ms / 1000));
        execlp("curl", "curl", "-sS", "-f", "-L",
               "--connect-timeout", t_str.c_str(),
               "--max-time", t_str.c_str(),
               "-A", "Cocoon/2.0",
               "-o", tmp_path.c_str(),
               url.c_str(),
               nullptr);
        _exit(127);
    }

    int st = 0;
    waitpid(pid, &st, 0);
    if (WIFEXITED(st) && WEXITSTATUS(st) == 0) {
        if (progress_out) progress_out->store(1.0f);
        std::remove(dst_path.c_str());
        return std::rename(tmp_path.c_str(), dst_path.c_str()) == 0;
    }
    std::remove(tmp_path.c_str());
    return false;
#endif
}

}  // namespace cocoon
