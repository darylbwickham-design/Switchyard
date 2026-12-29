#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace sy {

enum class WorldStyle : std::uint8_t { harbour, plain, desert, alpine };
enum class LookPreset { storm_industrial, sunlit_quarry, cold_dusk, neutral_plain, desert_mesa, alpine_pass };

// Percentages use 100 for the initial storm scene. Colours are 0xRRGGBB.
// Lighting and surface colours never enter the map, orders or simulation.
struct SceneLook {
    int ambient{100}, saturation{100}, rain{100}, fog{100}, lamp_glow{100};
    std::uint32_t tint{0xffffff}, shadows{0x041628}, soil{0x575349}, grass{0x485348};
    std::uint32_t road{0x515d64}, concrete{0x68757c}, water{0x274455};
    std::uint32_t haze{0x416582}, lamp{0xffb44b};
    WorldStyle style{WorldStyle::harbour};
    friend bool operator==(const SceneLook&, const SceneLook&) = default;
};

SceneLook look_preset(LookPreset) noexcept;
bool validate_look(const SceneLook&, std::string& error);
bool load_look(const std::filesystem::path&, SceneLook&, std::string& error);
bool save_look(const std::filesystem::path&, const SceneLook&, std::string& error);

} // namespace sy
