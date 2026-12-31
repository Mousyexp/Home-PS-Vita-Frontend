#include "net/silk_pod.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "net/http_client.hpp"

#ifdef __vita__
#include <psp2/io/stat.h>
#endif

namespace cocoon {

namespace {

constexpr const char* kSilkThemesUrl = "https://silk-pod-api.smokingteargas.workers.dev/themes";
constexpr const char* kSilkAssetsUrl = "https://silk-pod-api.smokingteargas.workers.dev/assets";

void ensure_dir(const std::string& dir) {
#ifdef __vita__
    size_t pos = dir.find(':');
    size_t start = (pos != std::string::npos) ? pos + 1 : 0;
    for (size_t i = start + 1; i <= dir.size(); ++i) {
        if (i == dir.size() || dir[i] == '/') {
            std::string sub = dir.substr(0, i);
            if (!sub.empty()) sceIoMkdir(sub.c_str(), 0777);
        }
    }
#else
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
#endif
}

std::string safe_id(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') out.push_back(c);
        else out.push_back('_');
    }
    if (out.empty()) out = "silk_theme";
    if (out.size() > 48) out.resize(48);
    return out;
}

bool read_file_str(const std::string& path, std::string& out) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) return false;
    std::ostringstream ss;
    ss << ifs.rdbuf();
    out = ss.str();
    return !out.empty();
}

void write_file_str(const std::string& path, const std::string& data) {
    std::string tmp = path + ".tmp";
    std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
    if (!ofs) return;
    ofs.write(data.data(), static_cast<std::streamsize>(data.size()));
    ofs.close();
    std::remove(path.c_str());
    std::rename(tmp.c_str(), path.c_str());
}

bool file_exists_nonempty(const std::string& path) {
    FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    std::fseek(fp, 0, SEEK_END);
    long sz = std::ftell(fp);
    std::fclose(fp);
    return sz > 64;
}

bool extract_jstr(const std::string& obj, const std::string& key, std::string& out) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return false;
    pos += needle.size();
    while (pos < obj.size() && (std::isspace(static_cast<unsigned char>(obj[pos])) || obj[pos] == ':')) ++pos;
    if (pos >= obj.size() || obj[pos] != '"') return false;
    ++pos;
    out.clear();
    while (pos < obj.size()) {
        char c = obj[pos++];
        if (c == '"') return true;
        if (c == '\\' && pos < obj.size()) {
            char e = obj[pos++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back(' '); break;
                case 'r': break;
                case 't': out.push_back(' '); break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

int64_t extract_jint(const std::string& obj, const std::string& key, int64_t def = 0) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return def;
    pos += needle.size();
    while (pos < obj.size() && (std::isspace(static_cast<unsigned char>(obj[pos])) || obj[pos] == ':')) ++pos;
    if (pos >= obj.size() || (!std::isdigit(static_cast<unsigned char>(obj[pos])) && obj[pos] != '-')) return def;
    return std::strtoll(obj.c_str() + pos, nullptr, 10);
}

bool extract_jbool(const std::string& obj, const std::string& key, bool def = false) {
    std::string needle = "\"" + key + "\"";
    size_t pos = obj.find(needle);
    if (pos == std::string::npos) return def;
    pos += needle.size();
    while (pos < obj.size() && (std::isspace(static_cast<unsigned char>(obj[pos])) || obj[pos] == ':')) ++pos;
    if (obj.compare(pos, 4, "true") == 0) return true;
    if (obj.compare(pos, 5, "false") == 0) return false;
    return def;
}

// Split top-level JSON objects inside an array "[ {...}, {...} ]"
std::vector<std::string> split_json_array_objects(const std::string& json, const char* array_key) {
    std::vector<std::string> objs;
    size_t pos = 0;
    if (array_key && array_key[0]) {
        std::string needle = std::string("\"") + array_key + "\"";
        size_t kp = json.find(needle);
        if (kp != std::string::npos) pos = kp + needle.size();
    }
    size_t arr = json.find('[', pos);
    if (arr == std::string::npos) return objs;

    bool in_str = false;
    bool esc = false;
    int depth = 0;
    size_t obj_start = std::string::npos;

    for (size_t i = arr + 1; i < json.size(); ++i) {
        char c = json[i];
        if (in_str) {
            if (esc) { esc = false; continue; }
            if (c == '\\') { esc = true; continue; }
            if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; continue; }
        if (c == '{') {
            if (depth == 0) obj_start = i;
            ++depth;
        } else if (c == '}') {
            --depth;
            if (depth == 0 && obj_start != std::string::npos) {
                objs.push_back(json.substr(obj_start, i - obj_start + 1));
                obj_start = std::string::npos;
                if (objs.size() >= 64) break;  // Cap for Vita RAM safety
            }
        } else if (c == ']' && depth == 0) {
            break;
        }
    }
    return objs;
}

}  // namespace

std::vector<SilkItem> parse_silk_catalog_json(const std::string& json, bool is_asset) {
    std::vector<SilkItem> out;
    if (json.empty()) return out;

    const char* key = is_asset ? "assets" : "themes";
    auto objs = split_json_array_objects(json, key);
    if (objs.empty()) objs = split_json_array_objects(json, nullptr);

    const std::string base = is_asset
        ? "https://silk-pod-api.smokingteargas.workers.dev/assets/"
        : "https://silk-pod-api.smokingteargas.workers.dev/themes/";

    for (const auto& obj : objs) {
        SilkItem it;
        it.is_asset = is_asset;
        extract_jstr(obj, "id", it.id);
        extract_jstr(obj, "name", it.name);
        if (it.id.empty() || it.name.empty()) continue;
        if (!extract_jstr(obj, "author", it.author) || it.author.empty()) it.author = "Cocoon Community";
        extract_jstr(obj, "description", it.description);
        if (it.description.size() > 300) it.description = it.description.substr(0, 297) + "...";
        if (!extract_jstr(obj, "category", it.category) || it.category.empty()) {
            it.category = is_asset ? "Asset Pack" : "Theme";
        }
        if (!extract_jstr(obj, "version", it.version) || it.version.empty()) it.version = "1.0";
        extract_jstr(obj, "dateAdded", it.date_added);
        it.featured = extract_jbool(obj, "featured", false);
        it.downloads = static_cast<int>(extract_jint(obj, "downloads", 0));
        it.likes = static_cast<int>(extract_jint(obj, "likes", 0));
        it.size_bytes = extract_jint(obj, "downloadSize", extract_jint(obj, "totalSize", 0));

        if (!extract_jstr(obj, "previewUrl", it.preview_url) || it.preview_url.empty()) {
            it.preview_url = base + it.id + "/preview";
        }
        if (!extract_jstr(obj, "downloadUrl", it.download_url) || it.download_url.empty()) {
            it.download_url = base + it.id;
        }
        out.push_back(std::move(it));
    }
    return out;
}

std::vector<SilkItem> builtin_silk_fallback_items() {
    return {
        {"silk_cocoon_mint_classic", "Cocoon Mint Classic", "KansoMirai",
         "Official Cocoon Mint light palette with fresh diagonal diamond backdrop and crisp white glass cards.",
         "Official", "3.13", "2026-01-15", "", "assets/placeholders/wallpaper_mint.png", "", false, true, false, 4820, 612, 512000},
        {"silk_midnight_silk", "Silk Sunset Amber", "Silk Pod",
         "Warm orange Silk Pod aesthetic inspired by the official Cocoon shop with warm glowing amber accents.",
         "Theme", "1.2", "2026-02-10", "", "assets/ui/silk_bg.png", "", false, true, false, 2940, 418, 640000},
        {"silk_log_cobalt", "Cobalt Tree Rings", "Cocoon Community",
         "Deep serene blue palette modeled after Cocoon Log Pod with crisp cyan focus glow and dark slate cards.",
         "Dark Theme", "1.0", "2026-03-04", "", "assets/ui/log_bg.png", "", false, true, false, 1890, 275, 480000},
        {"silk_picnic_coral", "Picnic Coral Pastel", "Cocoon Community",
         "Cheerful soft coral-pink theme inspired by Cocoon Picnic Pod with rounded white cards and rose cursor.",
         "Light Theme", "1.1", "2026-03-22", "", "assets/ui/picnic_bg.png", "", false, false, false, 1520, 210, 495000},
    };
}

// ============================================================================
// SilkPodWorker
// ============================================================================
SilkPodWorker::~SilkPodWorker() {
    stop_and_join();
}

void SilkPodWorker::stop_and_join() {
    cancel_.store(true);
#ifdef __vita__
    if (thread_id_ >= 0) {
        int st = 0;
        sceKernelWaitThreadEnd(thread_id_, &st, nullptr);
        sceKernelDeleteThread(thread_id_);
        thread_id_ = -1;
    }
#else
    if (worker_.joinable()) {
        worker_.join();
    }
#endif
    busy_.store(false);
}

SilkWorkerSnapshot SilkPodWorker::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    auto s = state_;
    s.download_progress = dl_progress_.load();
    return s;
}

std::string SilkPodWorker::consume_installed_theme_id() {
    std::lock_guard<std::mutex> lk(mu_);
    std::string id = state_.last_installed_theme_id;
    state_.last_installed_theme_id.clear();
    return id;
}

#ifdef __vita__
int SilkPodWorker::vita_thread_entry(SceSize /*args*/, void* argp) {
    auto* self = *reinterpret_cast<SilkPodWorker**>(argp);
    self->run_task();
    return 0;
}
#endif

void SilkPodWorker::fetch_catalog_async(const std::string& data_root, bool force_refresh) {
    stop_and_join();
    data_root_ = data_root;
    force_refresh_ = force_refresh;
    task_kind_ = TaskKind::FetchCatalog;
    cancel_.store(false);
    dl_progress_.store(0.0f);

    {
        std::lock_guard<std::mutex> lk(mu_);
        state_.loading_catalog = true;
        state_.status_text = "Connecting to Silk Pod...";
    }

    busy_.store(true);
#ifdef __vita__
    thread_id_ = sceKernelCreateThread("cocoon_silk", vita_thread_entry, 0x10000100, 160 * 1024, 0, 0, nullptr);
    if (thread_id_ >= 0) {
        SilkPodWorker* self = this;
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        busy_.store(false);
    }
#else
    worker_ = std::thread(&SilkPodWorker::run_task, this);
#endif
}

void SilkPodWorker::download_and_install_async(const std::string& data_root, const SilkItem& item) {
    stop_and_join();
    data_root_ = data_root;
    install_target_ = item;
    task_kind_ = TaskKind::InstallItem;
    cancel_.store(false);
    dl_progress_.store(0.05f);

    {
        std::lock_guard<std::mutex> lk(mu_);
        state_.downloading_item = true;
        state_.status_text = "Downloading " + item.name + "...";
    }

    busy_.store(true);
#ifdef __vita__
    thread_id_ = sceKernelCreateThread("cocoon_silk_dl", vita_thread_entry, 0x10000100, 160 * 1024, 0, 0, nullptr);
    if (thread_id_ >= 0) {
        SilkPodWorker* self = this;
        sceKernelStartThread(thread_id_, sizeof(self), &self);
    } else {
        busy_.store(false);
    }
#else
    worker_ = std::thread(&SilkPodWorker::run_task, this);
#endif
}

void SilkPodWorker::run_task() {
    std::string cache_dir = data_root_ + "/silk_cache";
    std::string prev_dir = cache_dir + "/previews";
    ensure_dir(cache_dir);
    ensure_dir(prev_dir);

    if (task_kind_ == TaskKind::FetchCatalog) {
        std::string themes_cache = cache_dir + "/themes.json";
        std::string assets_cache = cache_dir + "/assets.json";

        std::string themes_json;
        std::string assets_json;
        bool live_ok = false;

        // Try live Silk Pod API first (or if force_refresh / no cache)
        HttpResponse tr = http_get(kSilkThemesUrl, {{"Accept", "application/json"}}, 10000, 2 * 1024 * 1024);
        if (tr.ok() && !tr.body.empty()) {
            themes_json = tr.body;
            write_file_str(themes_cache, themes_json);
            live_ok = true;
        } else {
            read_file_str(themes_cache, themes_json);
        }

        if (!cancel_.load()) {
            HttpResponse ar = http_get(kSilkAssetsUrl, {{"Accept", "application/json"}}, 10000, 2 * 1024 * 1024);
            if (ar.ok() && !ar.body.empty()) {
                assets_json = ar.body;
                write_file_str(assets_cache, assets_json);
                live_ok = true;
            } else {
                read_file_str(assets_cache, assets_json);
            }
        }

        auto themes = parse_silk_catalog_json(themes_json, false);
        auto assets = parse_silk_catalog_json(assets_json, true);

        if (themes.empty()) {
            themes = builtin_silk_fallback_items();
        }

        // Check installed state & set preview local cache paths
        for (auto& t : themes) {
            std::string sid = safe_id(t.id);
            std::string tdir = data_root_ + "/themes/" + sid + "/theme.json";
            t.installed = file_exists_nonempty(tdir);
            if (t.preview_local_path.empty() && !t.preview_url.empty()) {
                std::string ppath = prev_dir + "/" + sid + ".jpg";
                if (file_exists_nonempty(ppath)) t.preview_local_path = ppath;
            }
        }
        for (auto& a : assets) {
            std::string sid = safe_id(a.id);
            std::string adir = data_root_ + "/themes/" + sid + "/theme.json";
            a.installed = file_exists_nonempty(adir);
            if (a.preview_local_path.empty() && !a.preview_url.empty()) {
                std::string ppath = prev_dir + "/" + sid + ".jpg";
                if (file_exists_nonempty(ppath)) a.preview_local_path = ppath;
            }
        }

        {
            std::lock_guard<std::mutex> lk(mu_);
            state_.themes = themes;
            state_.assets = assets;
            state_.catalog_ready = true;
            state_.loading_catalog = false;
            state_.using_live_api = live_ok;
            state_.status_text = live_ok
                ? ("Live Silk Pod: " + std::to_string(themes.size()) + " themes, " + std::to_string(assets.size()) + " asset packs")
                : ("Offline Silk Catalog (" + std::to_string(themes.size()) + " built-in themes)");
        }

        // Background-download first 10 preview thumbnails so Silk Pod cards show real cover art!
        size_t max_prev = std::min<size_t>(10, themes.size());
        for (size_t i = 0; i < max_prev && !cancel_.load(); ++i) {
            auto& t = themes[i];
            if (t.preview_url.empty()) continue;
            std::string ppath = prev_dir + "/" + safe_id(t.id) + ".jpg";
            if (!file_exists_nonempty(ppath)) {
                if (http_download_file(t.preview_url, ppath, nullptr, &cancel_, 8000)) {
                    std::lock_guard<std::mutex> lk(mu_);
                    if (i < state_.themes.size()) state_.themes[i].preview_local_path = ppath;
                }
            }
        }
    } else if (task_kind_ == TaskKind::InstallItem) {
        std::string sid = safe_id(install_target_.id);
        std::string theme_dir = data_root_ + "/themes/" + sid;
        ensure_dir(theme_dir);

        // Download preview wallpaper if live URL available
        std::string wp_path;
        if (!install_target_.preview_url.empty()) {
            std::string dst_wp = theme_dir + "/wallpaper.jpg";
            if (http_download_file(install_target_.preview_url, dst_wp, &dl_progress_, &cancel_, 15000)) {
                wp_path = "wallpaper.jpg";
            }
        } else if (!install_target_.preview_local_path.empty()) {
            wp_path = install_target_.preview_local_path;
        }

        // Pick palette based on category / built-in id
        std::string mode = "light";
        std::string accent_start = "#10C287";
        std::string accent_end = "#3CE6AE";
        if (install_target_.id == "silk_midnight_silk" || install_target_.name.find("Silk") != std::string::npos ||
            install_target_.name.find("Orange") != std::string::npos) {
            accent_start = "#FF7E29";
            accent_end = "#FFB057";
        } else if (install_target_.id == "silk_log_cobalt" || install_target_.category.find("Dark") != std::string::npos ||
                   install_target_.name.find("Dark") != std::string::npos || install_target_.name.find("Night") != std::string::npos) {
            mode = "dark";
            accent_start = "#3B8BFF";
            accent_end = "#6CB8FF";
        } else if (install_target_.id == "silk_picnic_coral" || install_target_.name.find("Coral") != std::string::npos ||
                   install_target_.name.find("Pink") != std::string::npos) {
            accent_start = "#F0566B";
            accent_end = "#FF8696";
        }

        // Write Cocoon-compatible theme.json so ThemeLoader loads & applies it immediately!
        std::ostringstream js;
        js << "{\n"
           << "  \"name\": \"" << install_target_.name << "\",\n"
           << "  \"author\": \"" << install_target_.author << "\",\n"
           << "  \"version\": \"" << install_target_.version << "\",\n"
           << "  \"base_mode\": \"" << mode << "\",\n"
           << "  \"accent_start\": \"" << accent_start << "\",\n"
           << "  \"accent_end\": \"" << accent_end << "\",\n"
           << "  \"wallpaper\": \"" << wp_path << "\"\n"
           << "}\n";
        write_file_str(theme_dir + "/theme.json", js.str());
        dl_progress_.store(1.0f);

        std::lock_guard<std::mutex> lk(mu_);
        for (auto& t : state_.themes) {
            if (t.id == install_target_.id) t.installed = true;
        }
        for (auto& a : state_.assets) {
            if (a.id == install_target_.id) a.installed = true;
        }
        state_.downloading_item = false;
        state_.last_installed_theme_id = sid;
        state_.status_text = "Installed & applied: " + install_target_.name;
    }

    busy_.store(false);
}

}  // namespace cocoon
