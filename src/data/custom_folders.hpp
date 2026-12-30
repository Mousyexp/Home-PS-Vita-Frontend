#pragma once

#include <string>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

enum class LibrarySortMode {
    Manual = 0,
    TitleAZ = 1,
    MostPlayed = 2,
    Platform = 3,
};

const char* sort_mode_name(LibrarySortMode mode);

// Persist user-created custom manual folders (<data_root>/folders.ini).
std::vector<FolderItem> load_custom_folders(const std::string& data_root);
bool save_custom_folders(const std::string& data_root, const std::vector<FolderItem>& folders);

// Sort items in-place (preserving folders first when sorting by Title/Playtime/Platform).
void sort_game_items(std::vector<GameItem>& items, LibrarySortMode mode);

// Case-insensitive substring search + optional platform filter (-1 = All).
std::vector<const GameItem*> filter_game_items(const std::vector<GameItem>& games,
                                               const std::string& query,
                                               int platform_filter);

}  // namespace cocoon
