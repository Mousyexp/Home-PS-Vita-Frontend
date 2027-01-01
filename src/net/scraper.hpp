#pragma once

#include <atomic>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <thread>
#endif

#include "core/types.hpp"

namespace cocoon {

enum class ScrapeSourceMode {
    IgdbAndLaunchBox = 0,  // Best of both: LaunchBox Clear Logos/Fanart + IGDB instant cloud lookup
    IgdbOnly = 1,          // Instant cloud lookup via Cocoon IGDB proxy (no DB download)
    LaunchBoxOnly = 2,     // LaunchBox Games Database (Metadata.zip + images.launchbox-app.com)
};

inline const char* scrape_source_name(ScrapeSourceMode m) {
    switch (m) {
        case ScrapeSourceMode::IgdbAndLaunchBox: return "iiDB + Steam / IGDB / LaunchBox";
        case ScrapeSourceMode::IgdbOnly:         return "IGDB Only (Instant)";
        case ScrapeSourceMode::LaunchBoxOnly:    return "LaunchBox Games DB";
    }
    return "iiDB + Steam / IGDB / LaunchBox";
}

struct ScrapedMetadata {
    std::string box, frames, gallery, sound;
    std::string game_id;
    std::string title;
    std::string summary;
    std::string developer;
    std::string publisher;
    std::string release_year;
    std::string cover_path;
    std::string hero_path;
    std::string logo_path;
    std::string screenshot_path;
    std::string genre;
    std::string source;  // "IGDB", "LaunchBox", "IGDB+LaunchBox"
};

struct IgdbResult {
    bool found = false;
    int64_t igdb_id = 0;
    std::string name;
    std::string summary;
    std::string developer;
    std::string publisher;
    std::string release_year;
    std::string cover_url;
    std::string banner_url;
    std::string screenshot_url;
};

struct LaunchBoxEntry {
    std::string db_id;
    std::string platform;
    std::string norm_name;
    std::string display_name;
    std::string release_year;
    std::string developer;
    std::string publisher;
    std::string overview;
    std::string box_front_file;
    std::string fanart_bg_file;
    std::string banner_file;
    std::string clear_logo_file;
    std::string screenshot_file;
    std::string genre;
};

struct LaunchBoxIndex {
    std::vector<LaunchBoxEntry> entries;
    // Key: lowercase platform + "|" + norm_name -> index into entries
    std::unordered_map<std::string, size_t> lookup;
    bool loaded = false;
};

// Pure helpers (unit-tested in test_core.cpp)
std::string clean_game_title_for_scrape(const std::string& raw_title);
std::string normalize_match_key(const std::string& text);
int igdb_platform_id(PlatformKind platform);
const char* launchbox_platform_name(PlatformKind platform);

// Parse raw IGDB proxy JSON into IgdbResult
IgdbResult parse_igdb_json(const std::string& json);

// Query Cocoon's IGDB proxy live over HTTPS
IgdbResult query_igdb_game(const std::string& title, PlatformKind platform);

// LaunchBox Games Database streaming index (Metadata.zip -> compact launchbox_index.tsv)
bool load_launchbox_index(const std::string& data_root, LaunchBoxIndex& out);
bool sync_launchbox_database(const std::string& data_root,
                             std::atomic<float>* progress_out = nullptr,
                             const std::atomic<bool>* cancel_flag = nullptr,
                             std::string* status_out = nullptr);
const LaunchBoxEntry* find_launchbox_match(const LaunchBoxIndex& idx,
                                           const std::string& title,
                                           PlatformKind platform);

// Persistence for scraped game art & metadata (<data_root>/scraped_meta.tsv)
std::unordered_map<std::string, ScrapedMetadata> load_scraped_meta(const std::string& data_root);
bool save_scraped_meta(const std::string& data_root,
                       const std::unordered_map<std::string, ScrapedMetadata>& meta);

struct ScrapeJobItem {
    std::string game_id;
    std::string title;
    PlatformKind platform = PlatformKind::PsVita;
    std::string existing_cover;
    std::string existing_hero;
};

struct ScrapeProgressSnapshot {
    bool active = false;
    bool syncing_launchbox = false;
    bool finished = false;
    bool cancelled = false;
    int done_count = 0;
    int total_count = 0;
    int succeeded_count = 0;
    float sub_progress = 0.0f;
    std::string status_text;
    ScrapedMetadata last_scraped;
};

// Background threaded artwork + banner + metadata scraper (safe for 60fps Vita UI).
class ScrapeWorker {
public:
    ScrapeWorker() = default;
    ~ScrapeWorker();

    void start_batch(const std::string& data_root,
                     std::vector<ScrapeJobItem> jobs,
                     ScrapeSourceMode source_mode,
                     bool overwrite_existing,
                     bool sync_launchbox_first);

    void start_launchbox_sync_only(const std::string& data_root);

    void request_cancel();
    void stop_and_join();

    bool is_running() const { return running_.load(); }
    ScrapeProgressSnapshot snapshot() const;

    // Drain newly completed metadata items on the UI thread to update library live!
    std::vector<ScrapedMetadata> drain_completed();

private:
    void worker_main();
#ifdef __vita__
    static int vita_thread_entry(SceSize args, void* argp);
    SceUID thread_id_ = -1;
#else
    std::thread worker_;
#endif

    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_{false};
    std::atomic<float> sub_progress_{0.0f};

    std::string data_root_;
    std::vector<ScrapeJobItem> jobs_;
    ScrapeSourceMode source_mode_ = ScrapeSourceMode::IgdbAndLaunchBox;
    bool overwrite_existing_ = false;
    bool sync_launchbox_first_ = false;
    bool sync_only_ = false;

    mutable std::mutex mu_;
    ScrapeProgressSnapshot state_;
    std::vector<ScrapedMetadata> newly_completed_;
};

}  // namespace cocoon
