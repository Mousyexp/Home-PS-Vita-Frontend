#include "render/async_image_loader.hpp"

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#endif

namespace cocoon {

AsyncImageLoader::~AsyncImageLoader() { stop(); }

#ifdef __vita__

int AsyncImageLoader::vita_thread_entry(unsigned int /*args*/, void* argp) {
    auto* self = *reinterpret_cast<AsyncImageLoader**>(argp);
    if (self) self->worker_loop();
    return 0;
}

bool AsyncImageLoader::start() {
    if (running_) return true;
    mutex_uid_ = sceKernelCreateMutex("cocoon_img_mtx", 0, 0, nullptr);
    sema_uid_ = sceKernelCreateSema("cocoon_img_sema", 0, 0, 256, nullptr);
    if (mutex_uid_ < 0 || sema_uid_ < 0) return false;
    running_ = true;
    // Slightly lower priority than main 60fps UI thread (0x10000100), 128 KiB stack for libpng!
    thread_uid_ = sceKernelCreateThread("cocoon_img_thr", &AsyncImageLoader::vita_thread_entry,
                                        0x10000102, 128 * 1024, 0, 0, nullptr);
    if (thread_uid_ < 0) {
        running_ = false;
        return false;
    }
    AsyncImageLoader* self = this;
    if (sceKernelStartThread(thread_uid_, sizeof(self), &self)<0) {
        running_=false;
        sceKernelDeleteThread(thread_uid_);
        thread_uid_=-1;
        stop();
        return false;
    }
    return true;
}

void AsyncImageLoader::stop() {
    if (running_) {
        running_ = false;
        if (sema_uid_ >= 0) sceKernelSignalSema(sema_uid_, 1);
        if (thread_uid_ >= 0) {
            sceKernelWaitThreadEnd(thread_uid_, nullptr, nullptr);
            sceKernelDeleteThread(thread_uid_);
            thread_uid_ = -1;
        }
    }
    if (sema_uid_ >= 0) {
        sceKernelDeleteSema(sema_uid_);
        sema_uid_ = -1;
    }
    if (mutex_uid_ >= 0) {
        sceKernelDeleteMutex(mutex_uid_);
        mutex_uid_ = -1;
    }
    pending_.clear();
    in_flight_.clear();
    ready_.clear();
}

void AsyncImageLoader::request(const std::string& path) {
    if (!running_ || path.empty() || mutex_uid_ < 0) return;
    if (sceKernelLockMutex(mutex_uid_, 1, nullptr) < 0) return;
    if (in_flight_.count(path) == 0 && in_flight_.size() < max_in_flight) {
        in_flight_.insert(path);
        pending_.push_back(path);
        sceKernelUnlockMutex(mutex_uid_, 1);
        sceKernelSignalSema(sema_uid_, 1);
        return;
    }
    sceKernelUnlockMutex(mutex_uid_, 1);
}

bool AsyncImageLoader::pop_ready(DecodedImageResult& out) {
    if (mutex_uid_ < 0) return false;
    if (sceKernelTryLockMutex(mutex_uid_, 1) < 0) return false;
    if (ready_.empty()) {
        sceKernelUnlockMutex(mutex_uid_, 1);
        return false;
    }
    out = std::move(ready_.front());
    ready_.pop_front();
    in_flight_.erase(out.path);
    sceKernelUnlockMutex(mutex_uid_, 1);
    return true;
}

void AsyncImageLoader::clear_pending() {
    if (mutex_uid_ < 0) return;
    if (sceKernelLockMutex(mutex_uid_, 1, nullptr) < 0) return;
    for (const auto& p : pending_) in_flight_.erase(p);
    pending_.clear();
    sceKernelUnlockMutex(mutex_uid_, 1);
}

void AsyncImageLoader::worker_loop() {
    while (running_) {
        if (sceKernelWaitSema(sema_uid_, 1, nullptr) < 0) break;
        if (!running_) break;

        std::string path;
        if (sceKernelLockMutex(mutex_uid_, 1, nullptr) >= 0) {
            if (!pending_.empty()) {
                path = std::move(pending_.front());
                pending_.pop_front();
            }
            sceKernelUnlockMutex(mutex_uid_, 1);
        }
        if (path.empty()) continue;

        DecodedImageResult res;
        res.path = path;
        res.ok = load_png_rgba(path, res.image);

        if (sceKernelLockMutex(mutex_uid_, 1, nullptr) >= 0) {
            ready_.push_back(std::move(res));
            sceKernelUnlockMutex(mutex_uid_, 1);
        }
    }
}

#else

bool AsyncImageLoader::start() {
    if (running_.load()) return true;
    running_.store(true);
    worker_ = std::thread(&AsyncImageLoader::worker_loop, this);
    return true;
}

void AsyncImageLoader::stop() {
    bool join;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        join=running_.exchange(false);
    }
    if (join) {
        cv_.notify_all();
        if (worker_.joinable()) worker_.join();
    }
    std::lock_guard<std::mutex> lk(mtx_);
    pending_.clear();
    in_flight_.clear();
    ready_.clear();
}

void AsyncImageLoader::request(const std::string& path) {
    if (!running_.load() || path.empty()) return;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (in_flight_.count(path) > 0 || in_flight_.size() >= max_in_flight) return;
        in_flight_.insert(path);
        pending_.push_back(path);
    }
    cv_.notify_one();
}

bool AsyncImageLoader::pop_ready(DecodedImageResult& out) {
    std::lock_guard<std::mutex> lk(mtx_);
    if (ready_.empty()) return false;
    out = std::move(ready_.front());
    ready_.pop_front();
    in_flight_.erase(out.path);
    return true;
}

void AsyncImageLoader::clear_pending() {
    std::lock_guard<std::mutex> lk(mtx_);
    for (const auto& p : pending_) in_flight_.erase(p);
    pending_.clear();
}

void AsyncImageLoader::worker_loop() {
    while (running_.load()) {
        std::string path;
        {
            std::unique_lock<std::mutex> lk(mtx_);
            cv_.wait(lk, [&] { return !running_.load() || !pending_.empty(); });
            if (!running_.load()) break;
            if (!pending_.empty()) {
                path = std::move(pending_.front());
                pending_.pop_front();
            }
        }
        if (path.empty()) continue;

        DecodedImageResult res;
        res.path = path;
        res.ok = load_png_rgba(path, res.image);

        {
            std::lock_guard<std::mutex> lk(mtx_);
            ready_.push_back(std::move(res));
        }
    }
}

#endif

}  // namespace cocoon
