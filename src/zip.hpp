#pragma once

#include <array>
#include <filesystem>
#include <string>

namespace sy::detail {

inline constexpr std::array release_files{
    "Game.exe", "Play.txt", "game.syd", "manifest.json", "game.symenu", "game.sysprites", "game.sylook"
};

// Only these fixed names can enter a release. Sidecars are independent.
bool write_release_zip(const std::filesystem::path& directory, const std::filesystem::path& archive,
                       std::string& error, bool has_menu = false, bool has_sprites = false, bool has_look = false);

} // namespace sy::detail
