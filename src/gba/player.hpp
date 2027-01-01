#pragma once
#include <string>
#include <cstdint>
namespace cocoon {
class IRenderer;
namespace console {
bool playing();
bool mix(int32_t*, unsigned);
std::string play(IRenderer&, const std::string&, const std::string&, int&);
}
namespace gb {
bool playing();
bool mix(int32_t*, unsigned);
std::string play(IRenderer&, const std::string&, const std::string&, int&);
}
namespace gba {
bool playing();
bool mix(int32_t*, unsigned);
std::string play(IRenderer&, const std::string&, const std::string&, int&);
}
}
