#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "data/library.hpp"

namespace cocoon {

struct UserLibraryMeta {
    std::unordered_set<std::string> favorited_ids;
    std::unordered_set<std::string> unfavorited_ids;
    std::unordered_map<std::string, int> playtime_seconds;
    std::unordered_map<std::string, int64_t> last_played_epoch;
    std::unordered_map<std::string, std::vector<std::string>> folder_order;
    std::vector<std::string> home_order;  // Ordered item IDs from Edit Grid
};

// Atomic persistence for user favorites, accumulated playtime, recents, and manual Edit Grid order.
UserLibraryMeta load_user_meta(const std::string& data_root);
bool save_user_meta(const std::string& data_root, const UserLibraryMeta& meta);

// Apply persisted favorites, playtime, and manual Home tile order onto a scanned library.
void apply_user_meta_to_library(LibraryData& lib, const UserLibraryMeta& meta);

}  // namespace cocoon
