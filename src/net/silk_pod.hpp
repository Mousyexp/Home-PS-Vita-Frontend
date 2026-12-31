#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <thread>
#endif

namespace cocoon {

struct SilkItem {
    std::string id;
    std::string name;
    std::string author;
    std::string description;
    std::string category;
    std::string version;
    std::string date_added;
    std::string preview_url;
    std::string preview_local_path;
    std::string download_url;
    bool is_asset = false;
    bool featured = false;
    bool installed = false;
    int downloads = 0;
    int likes = 0;
    int64_t size_bytes = 0;
};

// Pure JSON parser (unit-tested in test_core.cpp)
std::vector<SilkItem> parse_silk_catalog_json(const std::string& json, bool is_asset);

// Built-in offline fallback items (real Cocoon community palettes/presets)
std::vector<SilkItem> builtin_silk_fallback_items();

struct SilkWorkerSnapshot {
    bool loading_catalog = false;
    bool downloading_item = false;
    bool catalog_ready = false;
    bool using_live_api = false;
    float download_progress = 0.0f;
    std::string status_text;
    std::string last_installed_theme_id;
    std::vector<SilkItem> themes;
    std::vector<SilkItem> assets;
};

class SilkPodWorker {
public:
    SilkPodWorker() = default;
    ~SilkPodWorker();

    void fetch_catalog_async(const std::string& data_root, bool force_refresh = false);
    void download_and_install_async(const std::string& data_root, const SilkItem& item);
    void stop_and_join();

    SilkWorkerSnapshot snapshot() const;
    std::string consume_installed_theme_id();

private:
    enum class TaskKind { FetchCatalog, InstallItem };
    void run_task();
#ifdef __vita__
    static int vita_thread_entry(SceSize args, void* argp);
    SceUID thread_id_ = -1;
#else
    std::thread worker_;
#endif

    std::atomic<bool> busy_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<float> dl_progress_{0.0f};

    TaskKind task_kind_ = TaskKind::FetchCatalog;
    std::string data_root_;
    bool force_refresh_ = false;
    SilkItem install_target_;

    mutable std::mutex mu_;
    SilkWorkerSnapshot state_;
};

}  // namespace cocoon
