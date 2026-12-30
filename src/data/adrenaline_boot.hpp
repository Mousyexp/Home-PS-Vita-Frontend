#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cocoon {

enum class AdrenalineDriver : uint32_t {
    Np9660 = 0,
    Inferno = 1,
    March33 = 2,
};

enum class AdrenalineBootBinType : uint32_t {
    EbootBin = 0,
    EbootOld = 1,
    BootBin = 2,
};

struct AdrenalineBootConfig {
    std::string rom_path;  // e.g., "ux0:pspemu/ISO/Game.iso" or "uma0:pspemu/PSP/GAME/SLUS00594/EBOOT.PBP"
    AdrenalineDriver driver = AdrenalineDriver::Np9660;
    AdrenalineBootBinType bin_type = AdrenalineBootBinType::EbootBin;
    uint32_t suspend = 0;      // 0 = default/allow, 1 = disable
    uint32_t cpu_speed = 0;    // 0 = default, 1..14
    uint32_t plugins = 0;      // 0 = default, 1 = enable, 2 = disable
    uint32_t nonpdrm = 0;      // 0 = default, 1 = enable, 2 = disable
    uint32_t high_memory = 0;  // 0 = default, 1 = enable, 2 = disable
};

// Normalize a Vita PSP/PS1 path for Adrenaline Bubble Booter (lowercase, strip leading slash after partition).
std::string normalize_adrenaline_path(const std::string& path);

// Build a 320-byte Adrenaline Bubble Booter boot.bin payload (compatible with Adrenaline v7 & Isage v8,
// including the 0x2C "BBD1" fixed-driver marker).
std::vector<uint8_t> build_adrenaline_boot_bin(const AdrenalineBootConfig& cfg);

// Write boot.bin into an Adrenaline launcher data directory (cleaning stale boot.inf/config.bin).
bool write_adrenaline_boot_bin(const std::string& launcher_data_dir, const AdrenalineBootConfig& cfg);

}  // namespace cocoon
