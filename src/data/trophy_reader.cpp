#include "data/trophy_reader.hpp"

#include <algorithm>
#include <cstdio>

#ifdef __vita__
#include <cstdlib>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/sqlite.h>
#include <psp2/sysmodule.h>

extern "C" {
struct sqlite3;
struct sqlite3_stmt;
using sqlite3_destructor_type = void (*)(void*);
inline constexpr int SQLITE_OK = 0;
inline constexpr int SQLITE_ROW = 100;
inline constexpr int SQLITE_OPEN_READONLY = 0x00000001;
#define SQLITE_TRANSIENT ((sqlite3_destructor_type)-1)

int sqlite3_open_v2(const char* filename, sqlite3** ppDb, int flags, const char* zVfs);
int sqlite3_close(sqlite3* db);
int sqlite3_prepare_v2(sqlite3* db, const char* zSql, int nByte, sqlite3_stmt** ppStmt, const char** pzTail);
int sqlite3_bind_text(sqlite3_stmt* stmt, int idx, const char* val, int n, sqlite3_destructor_type dtor);
int sqlite3_bind_int(sqlite3_stmt* stmt, int idx, int val);
int sqlite3_step(sqlite3_stmt* stmt);
int sqlite3_column_int(sqlite3_stmt* stmt, int col);
const unsigned char* sqlite3_column_text(sqlite3_stmt* stmt, int col);
int sqlite3_finalize(sqlite3_stmt* stmt);
}

static void* vita_sql_malloc(int sz) { return std::malloc(static_cast<size_t>(sz)); }
static void* vita_sql_realloc(void* p, int sz) { return std::realloc(p, static_cast<size_t>(sz)); }
static void vita_sql_free(void* p) { std::free(p); }
#endif

namespace cocoon {

const char* trophy_grade_name(TrophyGrade g) {
    switch (g) {
        case TrophyGrade::Platinum: return "PLAT";
        case TrophyGrade::Gold:     return "GOLD";
        case TrophyGrade::Silver:   return "SILV";
        case TrophyGrade::Bronze:   return "BRNZ";
    }
    return "BRNZ";
}

namespace {

TrophySetSummary build_mock_trophies(const GameItem& game) {
    TrophySetSummary set;
    if (game.trophies_total <= 0) return set;

    set.npcommid = "NPWR00" + (game.title_id.size() >= 4 ? game.title_id.substr(game.title_id.size() - 4) : "0001") + "_00";
    set.unlocked_count = game.trophies_earned;
    set.total_count = game.trophies_total;
    set.progress_percent = (game.trophies_total > 0)
        ? std::clamp((game.trophies_earned * 100) / game.trophies_total, 0, 100)
        : 0;

    set.total_grade = {1, 3, 8, std::max(1, game.trophies_total - 12)};
    set.have_grade = {
        game.completed ? 1 : 0,
        std::min(set.total_grade[1], game.trophies_earned / 10),
        std::min(set.total_grade[2], game.trophies_earned / 4),
        std::max(0, game.trophies_earned - (game.completed ? 1 : 0) -
                    std::min(set.total_grade[1], game.trophies_earned / 10) -
                    std::min(set.total_grade[2], game.trophies_earned / 4)),
    };

    const bool all_done = game.completed || game.trophies_earned >= game.trophies_total;
    set.entries = {
        {0, TrophyGrade::Platinum, all_done, false, "Master of " + game.title,
         "Collect every trophy in " + game.title + ".", all_done ? "2026-11-18" : ""},
        {1, TrophyGrade::Gold, game.trophies_earned >= 15, false, "True Ending",
         "Complete the final chapter without skipping a boss.", game.trophies_earned >= 15 ? "2026-11-14" : ""},
        {2, TrophyGrade::Silver, game.trophies_earned >= 10, false, "Speed Runner",
         "Clear an entire act under par time.", game.trophies_earned >= 10 ? "2026-10-29" : ""},
        {3, TrophyGrade::Silver, game.trophies_earned >= 6, false, "Collector's Eye",
         "Discover 50% of hidden collectibles.", game.trophies_earned >= 6 ? "2026-10-21" : ""},
        {4, TrophyGrade::Bronze, game.trophies_earned >= 2, false, "First Steps",
         "Finish the opening prologue.", game.trophies_earned >= 2 ? "2026-10-12" : ""},
        {5, TrophyGrade::Bronze, false, true, "Hidden Secret",
         "Unlocked by finding the secret room.", ""},
    };
    return set;
}

#ifdef __vita__
std::string find_npcommid_for_title(const std::string& title_id) {
    if (title_id.size() != 9) return {};
    std::string dir = "ux0:app/" + title_id + "/sce_sys/trophy";
    SceUID dfd = sceIoDopen(dir.c_str());
    if (dfd < 0) return {};
    SceIoDirent ent{};
    std::string found;
    while (sceIoDread(dfd, &ent) > 0) {
        std::string name = ent.d_name;
        if (name.rfind("NPWR", 0) == 0) {
            found = name;
            break;
        }
    }
    sceIoDclose(dfd);
    return found;
}

bool copy_file_sce(const char* src, const std::string& dst) {
    SceUID in = sceIoOpen(src, SCE_O_RDONLY, 0);
    if (in < 0) return false;
    SceUID out = sceIoOpen(dst.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (out < 0) {
        sceIoClose(in);
        return false;
    }
    char buf[16384];
    int n = 0;
    while ((n = sceIoRead(in, buf, sizeof(buf))) > 0) {
        sceIoWrite(out, buf, n);
    }
    sceIoClose(out);
    sceIoClose(in);
    return true;
}
#endif

}  // namespace

TrophySetSummary load_trophies_for_game(const GameItem& game,
                                        const std::string& data_root,
                                        bool mock_mode) {
    if (mock_mode) {
        return build_mock_trophies(game);
    }

#ifndef __vita__
    (void)data_root;
    return build_mock_trophies(game);
#else
    TrophySetSummary set;
    if (game.platform != PlatformKind::PsVita || game.title_id.size() != 9) {
        return set;
    }

    std::string npcommid = find_npcommid_for_title(game.title_id);
    if (npcommid.empty()) return set;
    set.npcommid = npcommid;

    static bool sqlite_ready = false;
    if (!sqlite_ready) {
        sceSysmoduleLoadModule(SCE_SYSMODULE_SQLITE);
        SceSqliteMallocMethods m{vita_sql_malloc, vita_sql_realloc, vita_sql_free};
        sceSqliteConfigMallocMethods(&m);
        sqlite_ready = true;
    }

    std::string copy_path = data_root + "/trophy_local_copy.db";
    if (!copy_file_sce("ur0:user/00/trophy/db/trophy_local.db", copy_path)) {
        return set;
    }

    sqlite3* db = nullptr;
    if (sqlite3_open_v2(copy_path.c_str(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return set;
    }

    // 1. Read title summary row
    int title_row_id = -1;
    sqlite3_stmt* st = nullptr;
    const char* q_title =
        "SELECT id, progress, unlocked_trophy_num, trophy_num, "
        "unlocked_platinum_num, unlocked_gold_num, unlocked_silver_num, unlocked_bronze_num, "
        "platinum_num, gold_num, silver_num, bronze_num "
        "FROM tbl_trophy_title WHERE npcommid = ? LIMIT 1;";
    if (sqlite3_prepare_v2(db, q_title, -1, &st, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, npcommid.c_str(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(st) == SQLITE_ROW) {
            title_row_id = sqlite3_column_int(st, 0);
            set.progress_percent = sqlite3_column_int(st, 1);
            set.unlocked_count = sqlite3_column_int(st, 2);
            set.total_count = sqlite3_column_int(st, 3);
            for (int g = 0; g < 4; ++g) {
                set.have_grade[g] = sqlite3_column_int(st, 4 + g);
                set.total_grade[g] = sqlite3_column_int(st, 8 + g);
            }
        }
        sqlite3_finalize(st);
    }

    // 2. Read individual trophy flags
    if (title_row_id >= 0) {
        const char* q_flags =
            "SELECT trophyid, grade, unlocked, hidden, title, description, time_unlocked "
            "FROM tbl_trophy_flag WHERE title_id = ? ORDER BY unlocked DESC, grade ASC, trophyid ASC LIMIT 64;";
        if (sqlite3_prepare_v2(db, q_flags, -1, &st, nullptr) == SQLITE_OK) {
            sqlite3_bind_int(st, 1, title_row_id);
            while (sqlite3_step(st) == SQLITE_ROW) {
                TrophyEntry e;
                e.id = sqlite3_column_int(st, 0);
                int gr = std::clamp(sqlite3_column_int(st, 1), 1, 4);
                e.grade = static_cast<TrophyGrade>(gr);
                e.unlocked = sqlite3_column_int(st, 2) != 0;
                e.hidden = sqlite3_column_int(st, 3) != 0;
                const auto* t = reinterpret_cast<const char*>(sqlite3_column_text(st, 4));
                const auto* d = reinterpret_cast<const char*>(sqlite3_column_text(st, 5));
                const auto* u = reinterpret_cast<const char*>(sqlite3_column_text(st, 6));
                e.title = t ? t : "Trophy";
                e.description = d ? d : "";
                if (e.unlocked && u && std::string(u).size() >= 10) {
                    e.unlock_date = std::string(u).substr(0, 10);
                }
                set.entries.push_back(std::move(e));
            }
            sqlite3_finalize(st);
        }
    }

    sqlite3_close(db);
    return set;
#endif
}

}  // namespace cocoon
