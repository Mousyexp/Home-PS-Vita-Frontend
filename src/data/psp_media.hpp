#pragma once

#include <string>

#include "data/sfo_parser.hpp"

namespace cocoon {

struct ExtractedPspMedia {
    SfoInfo sfo;
    std::string icon0_path;  // Cached ICON0.PNG path (empty if not present)
    std::string pic1_path;   // Cached PIC1.PNG path (empty if not present)
};

// Clean-room ISO-9660 extractor: reads PSP_GAME/PARAM.SFO, ICON0.PNG, and PIC1.PNG
// directly from an uncompressed PSP .iso without loading the full image into RAM.
bool extract_iso_psp_media(const std::string& iso_path,
                           const std::string& cache_dir,
                           const std::string& cache_key,
                           ExtractedPspMedia& out);

// Clean-room EBOOT.PBP extractor: parses PARAM.SFO and caches embedded ICON0.PNG / PIC1.PNG.
bool extract_pbp_media(const std::string& pbp_path,
                       const std::string& cache_dir,
                       const std::string& cache_key,
                       ExtractedPspMedia& out);

}  // namespace cocoon
