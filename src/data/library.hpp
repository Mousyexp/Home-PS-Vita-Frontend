#pragma once

#include <string>
#include <vector>

#include "core/types.hpp"

namespace cocoon {

struct LibraryData {
    std::vector<GameItem> games;
    std::vector<FolderItem> folders;
    std::vector<GameItem> home_items;  // Folders + pinned/direct games on Home
    bool using_mock_data = false;

    const GameItem* find_game(const std::string& id) const;
    GameItem* find_game_mut(const std::string& id);
    const FolderItem* find_folder(const std::string& id) const;
    std::vector<const GameItem*> items_in_folder(const std::string& folder_id) const;
};

// Build a rich fake library for Vita3K & Desktop testing (simulated launch/return).
LibraryData build_mock_library(const std::string& asset_root);

// On PS Vita, scans Vita apps (ux0/ur0/gro0), PSP/PS1 (pspemu with ISO/PBP art cache),
// and RetroArch playlists. Falls back to mock library if force_mock is true or no titles exist yet.
LibraryData scan_library(const std::string& asset_root, const std::string& data_root, bool force_mock);

}  // namespace cocoon
