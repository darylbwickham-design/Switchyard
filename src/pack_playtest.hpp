#pragma once

#include "content.hpp"

namespace sy {

// Stages matching Windows player and dedicated-server builds. No executable
// is launched, no plugin directory is scanned and nothing is uploaded.
bool stage_playtest(const Project& project, const std::filesystem::path& player,
                    const std::filesystem::path& server, const std::filesystem::path& destination,
                    std::string& error, const MenuDocument* menu = nullptr,
                    const SpriteBank* sprites = nullptr, const SceneLook* look = nullptr);

} // namespace sy
