#include "data/adrenaline_boot.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace cocoon {

namespace {

void write_le32(std::vector<uint8_t>& buf, size_t off, uint32_t v) {
    if (off + 4 > buf.size()) return;
    buf[off + 0] = static_cast<uint8_t>(v & 0xFF);
    buf[off + 1] = static_cast<uint8_t>((v >> 8) & 0xFF);
    buf[off + 2] = static_cast<uint8_t>((v >> 16) & 0xFF);
    buf[off + 3] = static_cast<uint8_t>((v >> 24) & 0xFF);
}

}  // namespace

std::string normalize_adrenaline_path(const std::string& path) {
    std::string out = path;
    // Normalize "ux0:/pspemu/" -> "ux0:pspemu/"
    auto pos = out.find(":/pspemu/");
    if (pos != std::string::npos) {
        out.erase(pos + 1, 1);
    }
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::vector<uint8_t> build_adrenaline_boot_bin(const AdrenalineBootConfig& cfg) {
    // 0x00..0x3F header (64 bytes) + 0x40..0x13F null-padded path (256 bytes) = 320 bytes
    std::vector<uint8_t> buf(0x140, 0);

    write_le32(buf, 0x04, static_cast<uint32_t>(cfg.driver));
    write_le32(buf, 0x08, static_cast<uint32_t>(cfg.bin_type));
    write_le32(buf, 0x18, cfg.suspend);
    write_le32(buf, 0x1C, cfg.cpu_speed);
    write_le32(buf, 0x20, cfg.plugins);
    write_le32(buf, 0x24, cfg.nonpdrm);
    write_le32(buf, 0x28, cfg.high_memory);

    // "BBD1" fixed-driver marker for Adrenaline v7 / Isage v8 compatibility
    buf[0x2C] = 'B';
    buf[0x2D] = 'B';
    buf[0x2E] = 'D';
    buf[0x2F] = '1';

    std::string norm = normalize_adrenaline_path(cfg.rom_path);
    size_t copy_len = std::min<size_t>(norm.size(), 255);
    if (copy_len > 0) {
        std::memcpy(buf.data() + 0x40, norm.data(), copy_len);
    }
    return buf;
}

bool write_adrenaline_boot_bin(const std::string& launcher_data_dir, const AdrenalineBootConfig& cfg) {
    std::error_code ec;
    if (!std::filesystem::exists(launcher_data_dir, ec)) return false;

    // Clean stale files (Isage config.bin can break Adrenaline v7)
    std::remove((launcher_data_dir + "/boot.inf").c_str());
    std::remove((launcher_data_dir + "/boot.bin").c_str());
    std::remove((launcher_data_dir + "/config.bin").c_str());

    auto payload = build_adrenaline_boot_bin(cfg);
    std::ofstream ofs(launcher_data_dir + "/boot.bin", std::ios::binary | std::ios::trunc);
    if (!ofs) return false;
    ofs.write(reinterpret_cast<const char*>(payload.data()), static_cast<std::streamsize>(payload.size()));
    ofs.flush();
    return ofs.good();
}

}  // namespace cocoon
