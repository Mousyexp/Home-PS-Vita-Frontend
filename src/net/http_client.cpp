#include "net/http_client.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <mutex>

#ifdef __vita__
#include <curl/curl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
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

struct MemWriteCtx {
    std::string* out = nullptr;
    size_t max_bytes = 0;
};

size_t curl_mem_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    size_t total = size * nmemb;
    auto* ctx = static_cast<MemWriteCtx*>(userdata);
    if (!ctx || !ctx->out) return 0;
    if (ctx->out->size() >= ctx->max_bytes) return 0;
    size_t take = std::min(total, ctx->max_bytes - ctx->out->size());
    ctx->out->append(ptr, take);
    return total;
}

struct FileWriteCtx {
    FILE* fp = nullptr;
    uint64_t written = 0;
    const std::atomic<bool>* cancel_flag = nullptr;
};

size_t curl_file_write_cb(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* ctx = static_cast<FileWriteCtx*>(userdata);
    if (!ctx || !ctx->fp) return 0;
    if (ctx->cancel_flag && ctx->cancel_flag->load()) return 0;
    size_t total = size * nmemb;
    size_t w = std::fwrite(ptr, 1, total, ctx->fp);
    ctx->written += static_cast<uint64_t>(w);
    return w;
}

struct ProgressCtx {
    std::atomic<float>* progress_out = nullptr;
    const std::atomic<bool>* cancel_flag = nullptr;
};

int curl_xfer_progress_cb(void* clientp, curl_off_t dltotal, curl_off_t dlnow,
                          curl_off_t /*ultotal*/, curl_off_t /*ulnow*/) {
    auto* ctx = static_cast<ProgressCtx*>(clientp);
    if (!ctx) return 0;
    if (ctx->cancel_flag && ctx->cancel_flag->load()) return 1;  // Abort transfer
    if (ctx->progress_out && dltotal > 0) {
        float frac = static_cast<float>(dlnow) / static_cast<float>(dltotal);
        ctx->progress_out->store(std::clamp(frac, 0.0f, 1.0f));
    }
    return 0;
}

void apply_common_vita_curl_opts(CURL* curl, const std::string& url, int timeout_ms) {
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, "Cocoon/2.0");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 6L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // PS Vita lacks system /etc/ssl/certs CA files; OpenSSL TLS 1.2/1.3 still encrypts end-to-end cleanly.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, static_cast<long>(std::max(4000, timeout_ms)));
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, static_cast<long>(std::max(8000, timeout_ms)));
}

HttpResponse vita_curl_request(
    const char* method,
    const std::string& url,
    const std::string* post_body,
    const std::vector<std::pair<std::string, std::string>>& headers,
    int timeout_ms,
    size_t max_bytes) {
    HttpResponse res;
    http_global_init();

    CURL* curl = curl_easy_init();
    if (!curl) {
        res.error = "curl_easy_init failed";
        return res;
    }

    apply_common_vita_curl_opts(curl, url, timeout_ms);
    if (url.find("https://iidb-api.iisu.network/")==0) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, "app0:assets/cacert.pem");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    }
    if (std::strcmp(method, "POST") == 0) {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        if (post_body) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, post_body->data());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(post_body->size()));
        } else {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, 0L);
        }
    }

    struct curl_slist* hdrs = nullptr;
    for (const auto& kv : headers) {
        std::string line = kv.first + ": " + kv.second;
        hdrs = curl_slist_append(hdrs, line.c_str());
    }
    if (hdrs) {
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    }

    MemWriteCtx wctx{&res.body, max_bytes};
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &wctx);

    CURLcode cc = curl_easy_perform(curl);
    if (cc != CURLE_OK) {
        res.error = curl_easy_strerror(cc);
    } else {
        long code = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
        res.status_code = static_cast<int>(code);
    }

    if (hdrs) curl_slist_free_all(hdrs);
    curl_easy_cleanup(curl);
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
    SceNetInitParam net_param{};
    g_net_mem = std::malloc(256 * 1024);
    if (g_net_mem) {
        net_param.memory = g_net_mem;
        net_param.size = 256 * 1024;
        net_param.flags = 0;
        sceNetInit(&net_param);
        sceNetCtlInit();
    }
    curl_global_init(CURL_GLOBAL_ALL);
#endif
    g_http_initialized = true;
}

void http_global_shutdown() {
    std::lock_guard<std::mutex> lk(g_http_init_mu);
    if (!g_http_initialized) return;
#ifdef __vita__
    curl_global_cleanup();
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
    return vita_curl_request("GET", url, nullptr, headers, timeout_ms, max_bytes);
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
    return vita_curl_request("POST", url, &json_body, all_headers, timeout_ms, max_bytes);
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
    if (cancel_flag && cancel_flag->load()) return false;
    std::string tmp_path = dst_path + ".tmp";

#ifdef __vita__
    http_global_init();
    ensure_parent_dirs(dst_path);

    CURL* curl = curl_easy_init();
    if (!curl) return false;

    FILE* fp = std::fopen(tmp_path.c_str(), "wb");
    if (!fp) {
        curl_easy_cleanup(curl);
        return false;
    }

    apply_common_vita_curl_opts(curl, url, timeout_ms);
    if (url.find("https://iidb-api.iisu.network/")==0) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, "app0:assets/cacert.pem");
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
        curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
        curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    }
    FileWriteCtx fctx{fp, 0, cancel_flag};
    ProgressCtx pctx{progress_out, cancel_flag};
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_file_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fctx);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, curl_xfer_progress_cb);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &pctx);

    CURLcode cc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    std::fclose(fp);
    curl_easy_cleanup(curl);

    bool cancelled = (cancel_flag && cancel_flag->load());
    if (cc == CURLE_OK && status >= 200 && status < 300 && !cancelled && fctx.written > 0) {
        std::remove(dst_path.c_str());
        if (std::rename(tmp_path.c_str(), dst_path.c_str()) == 0) {
            if (progress_out) progress_out->store(1.0f);
            return true;
        }
    }
    std::remove(tmp_path.c_str());
    return false;
#else
    // Create parent directory if needed
    size_t slash = dst_path.rfind('/');
    if (slash != std::string::npos) {
        std::string dir = dst_path.substr(0, slash);
        pid_t mpid = fork();
        if (mpid == 0) {
            execlp("mkdir", "mkdir", "-p", dir.c_str(), nullptr);
            _exit(127);
        }
        if (mpid > 0) {
            int ms = 0;
            waitpid(mpid, &ms, 0);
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
        std::string cto = std::to_string(std::max(5, timeout_ms / 1000));
        std::string mto = std::to_string(std::max(15, timeout_ms / 1000));
        execlp("curl", "curl", "-sS", "-L", "-f",
               "--connect-timeout", cto.c_str(),
               "--max-time", mto.c_str(),
               "-A", "Cocoon/2.0",
               "-o", tmp_path.c_str(),
               url.c_str(), nullptr);
        _exit(127);
    }

    int wstatus = 0;
    waitpid(pid, &wstatus, 0);
    if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 0) {
        std::remove(dst_path.c_str());
        if (std::rename(tmp_path.c_str(), dst_path.c_str()) == 0) {
            if (progress_out) progress_out->store(1.0f);
            return true;
        }
    }
    std::remove(tmp_path.c_str());
    return false;
#endif
}

}  // namespace cocoon
