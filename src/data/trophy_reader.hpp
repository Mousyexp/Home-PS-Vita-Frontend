#pragma once

#include <array>
#include <string>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

enum class TrophyGrade {
    Platinum = 1,
    Gold = 2,
    Silver = 3,
    Bronze = 4,
};

struct TrophyEntry {
    int id = 0;
    TrophyGrade grade = TrophyGrade::Bronze;
    bool unlocked = false;
    bool hidden = false;
    std::string title;
    std::string description;
    std::string unlock_date;  // YYYY-MM-DD when unlocked
};

struct TrophySetSummary {
    std::string npcommid;
    int progress_percent = 0;
    int unlocked_count = 0;
    int total_count = 0;
    std::array<int, 4> have_grade{};  // [0]=Plat, [1]=Gold, [2]=Silver, [3]=Bronze
    std::array<int, 4> total_grade{};
    std::vector<TrophyEntry> entries;
};

// Loads real PS Vita trophies from ur0:user/00/trophy/db/trophy_local.db (via copy-on-read)
// on Vita hardware, or builds realistic mock trophy entries in Mock Mode / Desktop.
TrophySetSummary load_trophies_for_game(const GameItem& game,
                                        const std::string& data_root,
                                        bool mock_mode);

const char* trophy_grade_name(TrophyGrade g);

}  // namespace cocoon
