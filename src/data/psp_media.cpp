#include "data/psp_media.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <vector>

namespace cocoon {

namespace {

uint32_t rd32_le(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string upper_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

bool write_if_png(const std::string& out_path, const std::vector<uint8_t>& buf) {
    if (buf.size() < 8) return false;
    static constexpr uint8_t kPngSig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    for (int i = 0; i < 8; ++i) {
        if (buf[static_cast<size_t>(i)] != kPngSig[i]) return false;
    }
    std::ofstream ofs(out_path, std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return ofs.good();
}

struct IsoDirEntry {
    uint32_t lba = 0;
    uint32_t size = 0;
    bool is_dir = false;
};

bool find_iso_child(std::ifstream& ifs, uint32_t dir_lba, uint32_t dir_size,
                    const std::string& target_upper, IsoDirEntry& out) {
    if (dir_size == 0 || dir_size > 1024 * 1024) return false;
    std::vector<uint8_t> buf(dir_size);
    ifs.seekg(static_cast<std::streamoff>(dir_lba) * 2048, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(dir_size))) {
        return false;
    }

    size_t pos = 0;
    while (pos < dir_size) {
        uint8_t rec_len = buf[pos];
        if (rec_len == 0) {
            // Advance to next 2048-byte sector boundary
            pos = ((pos / 2048) + 1) * 2048;
            continue;
        }
        if (pos + rec_len > dir_size || rec_len < 34) break;
        uint32_t extent_lba = rd32_le(&buf[pos + 2]);
        uint32_t data_len = rd32_le(&buf[pos + 10]);
        uint8_t flags = buf[pos + 25];
        uint8_t id_len = buf[pos + 32];
        if (pos + 33 + id_len <= dir_size && id_len > 0) {
            std::string name(reinterpret_cast<const char*>(&buf[pos + 33]), id_len);
            auto semi = name.find(';');
            if (semi != std::string::npos) name.resize(semi);
            if (upper_ascii(name) == target_upper) {
                out.lba = extent_lba;
                out.size = data_len;
                out.is_dir = (flags & 0x02) != 0;
                return true;
            }
        }
        pos += rec_len;
    }
    return false;
}

bool read_iso_file(std::ifstream& ifs, const IsoDirEntry& e, size_t max_bytes, std::vector<uint8_t>& out) {
    if (e.is_dir || e.size == 0 || e.size > max_bytes) return false;
    out.resize(e.size);
    ifs.seekg(static_cast<std::streamoff>(e.lba) * 2048, std::ios::beg);
    return static_cast<bool>(ifs.read(reinterpret_cast<char*>(out.data()),
                                      static_cast<std::streamsize>(e.size)));
}

}  // namespace

bool extract_iso_psp_media(const std::string& iso_path,
                           const std::string& cache_dir,
                           const std::string& cache_key,
                           ExtractedPspMedia& out) {
    std::ifstream ifs(iso_path, std::ios::binary);
    if (!ifs) return false;

    // Sector 16 = Primary Volume Descriptor
    uint8_t pvd[2048]{};
    ifs.seekg(16 * 2048, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(pvd), sizeof(pvd))) return false;
    if (pvd[0] != 1 || pvd[1] != 'C' || pvd[2] != 'D' || pvd[3] != '0' || pvd[4] != '0' || pvd[5] != '1') {
        return false;
    }

    uint32_t root_lba = rd32_le(&pvd[156 + 2]);
    uint32_t root_size = rd32_le(&pvd[156 + 10]);

    IsoDirEntry psp_game{};
    if (!find_iso_child(ifs, root_lba, root_size, "PSP_GAME", psp_game) || !psp_game.is_dir) {
        return false;
    }

    bool any_ok = false;
    IsoDirEntry sfo_ent{};
    if (find_iso_child(ifs, psp_game.lba, psp_game.size, "PARAM.SFO", sfo_ent)) {
        std::vector<uint8_t> sfo_buf;
        if (read_iso_file(ifs, sfo_ent, 256 * 1024, sfo_buf)) {
            if (parse_sfo_buffer(sfo_buf.data(), sfo_buf.size(), out.sfo)) any_ok = true;
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(cache_dir, ec);

    std::string icon_dest = cache_dir + "/" + cache_key + "_icon0.png";
    if (std::filesystem::exists(icon_dest, ec)) {
        out.icon0_path = icon_dest;
        any_ok = true;
    } else {
        IsoDirEntry icon_ent{};
        if (find_iso_child(ifs, psp_game.lba, psp_game.size, "ICON0.PNG", icon_ent)) {
            std::vector<uint8_t> buf;
            if (read_iso_file(ifs, icon_ent, 2 * 1024 * 1024, buf) && write_if_png(icon_dest, buf)) {
                out.icon0_path = icon_dest;
                any_ok = true;
            }
        }
    }

    std::string pic1_dest = cache_dir + "/" + cache_key + "_pic1.png";
    if (std::filesystem::exists(pic1_dest, ec)) {
        out.pic1_path = pic1_dest;
        any_ok = true;
    } else {
        IsoDirEntry pic1_ent{};
        if (find_iso_child(ifs, psp_game.lba, psp_game.size, "PIC1.PNG", pic1_ent)) {
            std::vector<uint8_t> buf;
            if (read_iso_file(ifs, pic1_ent, 4 * 1024 * 1024, buf) && write_if_png(pic1_dest, buf)) {
                out.pic1_path = pic1_dest;
                any_ok = true;
            }
        }
    }

    return any_ok;
}

bool extract_pbp_media(const std::string& pbp_path,
                       const std::string& cache_dir,
                       const std::string& cache_key,
                       ExtractedPspMedia& out) {
    std::ifstream ifs(pbp_path, std::ios::binary | std::ios::ate);
    if (!ifs) return false;
    auto file_sz = static_cast<uint64_t>(ifs.tellg());
    if (file_sz < 40) return false;
    ifs.seekg(0, std::ios::beg);

    uint8_t hdr[40]{};
    if (!ifs.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
    if (hdr[0] != 0x00 || hdr[1] != 'P' || hdr[2] != 'B' || hdr[3] != 'P') return false;

    uint32_t offs[8]{};
    for (int i = 0; i < 8; ++i) offs[i] = rd32_le(&hdr[8 + i * 4]);

    auto read_section = [&](int idx, size_t max_bytes, std::vector<uint8_t>& buf) -> bool {
        uint64_t start = offs[idx];
        uint64_t end = (idx < 7) ? offs[idx + 1] : file_sz;
        if (end <= start || end > file_sz || (end - start) > max_bytes) return false;
        buf.resize(static_cast<size_t>(end - start));
        ifs.seekg(static_cast<std::streamoff>(start), std::ios::beg);
        return static_cast<bool>(ifs.read(reinterpret_cast<char*>(buf.data()),
                                          static_cast<std::streamsize>(buf.size())));
    };

    bool any_ok = false;
    // Section 0: PARAM.SFO
    {
        std::vector<uint8_t> sfo_buf;
        if (read_section(0, 256 * 1024, sfo_buf) &&
            parse_sfo_buffer(sfo_buf.data(), sfo_buf.size(), out.sfo)) {
            any_ok = true;
        }
    }

    std::error_code ec;
    std::filesystem::create_directories(cache_dir, ec);

    // Section 1: ICON0.PNG
    std::string icon_dest = cache_dir + "/" + cache_key + "_icon0.png";
    if (std::filesystem::exists(icon_dest, ec)) {
        out.icon0_path = icon_dest;
        any_ok = true;
    } else {
        std::vector<uint8_t> buf;
        if (read_section(1, 2 * 1024 * 1024, buf) && write_if_png(icon_dest, buf)) {
            out.icon0_path = icon_dest;
            any_ok = true;
        }
    }

    // Section 4: PIC1.PNG
    std::string pic1_dest = cache_dir + "/" + cache_key + "_pic1.png";
    if (std::filesystem::exists(pic1_dest, ec)) {
        out.pic1_path = pic1_dest;
        any_ok = true;
    } else {
        std::vector<uint8_t> buf;
        if (read_section(4, 4 * 1024 * 1024, buf) && write_if_png(pic1_dest, buf)) {
            out.pic1_path = pic1_dest;
            any_ok = true;
        }
    }

    return any_ok;
}

}  // namespace cocoon
