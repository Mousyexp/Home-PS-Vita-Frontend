#pragma once

#include <deque>
#include <string>
#include <unordered_set>
#include <vector>

#include "render/image_loader.hpp"

#include <atomic>
#ifndef __vita__
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

namespace cocoon {

struct DecodedImageResult {
    std::string path;
    bool ok = false;
    ImageRGBA image;
};

// Off-thread PNG reader + libpng decoder + downsampler so the 60 FPS render loop
// NEVER stalls on disk I/O or CPU PNG decompression while scrolling or opening folders!
class AsyncImageLoader {
public:
    AsyncImageLoader() = default;
    ~AsyncImageLoader();

    bool start();
    void stop();

    // Queue a PNG file for background decoding (non-blocking, O(1) dedup).
    void request(const std::string& path);

    // Pop one finished RGBA buffer (non-blocking). Returns false if none ready yet.
    bool pop_ready(DecodedImageResult& out);

    // Discard queued (not yet started) requests when switching folders/views.
    void clear_pending();

private:
    void worker_loop();
#ifdef __vita__
    static int vita_thread_entry(unsigned int args, void* argp);
    int thread_uid_ = -1;
    int mutex_uid_ = -1;
    int sema_uid_ = -1;
    std::atomic<bool> running_{false};
#else
    std::thread worker_;
    std::mutex mtx_;
    std::condition_variable cv_;
    std::atomic<bool> running_{false};
#endif

    // Bound the entire pipeline, including decoded images waiting for the GPU.
    static constexpr size_t max_in_flight = 3;
    std::deque<std::string> pending_;
    std::unordered_set<std::string> in_flight_;
    std::deque<DecodedImageResult> ready_;
};

}  // namespace cocoon
