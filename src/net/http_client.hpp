#pragma once

#include <atomic>
#include <string>
#include <utility>
#include <vector>

namespace cocoon {

struct HttpResponse {
    int status_code = 0;
    std::string body;
    std::string error;

    bool ok() const { return status_code >= 200 && status_code < 300; }
};

// Idempotent network stack lifecycle (safe to call on Vita or Desktop).
void http_global_init();
void http_global_shutdown();

// Perform an HTTPS/HTTP GET returning the response body in memory (bounded to max_bytes).
HttpResponse http_get(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers = {},
    int timeout_ms = 12000,
    size_t max_bytes = 4 * 1024 * 1024);

// Perform an HTTPS/HTTP POST with application/json body.
HttpResponse http_post_json(
    const std::string& url,
    const std::string& json_body,
    const std::vector<std::pair<std::string, std::string>>& headers = {},
    int timeout_ms = 15000,
    size_t max_bytes = 2 * 1024 * 1024);

// Stream an HTTPS/HTTP file atomically to dst_path (.tmp -> rename).
bool http_download_file(
    const std::string& url,
    const std::string& dst_path,
    std::atomic<float>* progress_out = nullptr,
    const std::atomic<bool>* cancel_flag = nullptr,
    int timeout_ms = 30000);

}  // namespace cocoon
