#pragma once

#include "model.hpp"
#include "sprite.hpp"

#include <filesystem>
#include <string>
#include <string_view>

namespace sy {
struct MenuDocument;
struct SceneLook;

// The same stable identifiers are used in game.syd and release metadata.
constexpr std::string_view objective_code(ObjectiveMode objective) noexcept {
    switch (objective) {
    case ObjectiveMode::evacuation: return "evacuation";
    case ObjectiveMode::elimination: return "elimination";
    case ObjectiveMode::survival: return "survival";
    }
    return {};
}

// Reads v1 (default stats), v2 (explicit stats), v3 (objective mode) and
// v4 (persistent actor IDs and optional visual mission). Legacy projects stay
// v3 until stabilized.
// A failed load preserves the current project. Saves verify the staged project.
bool valid_project_title(std::string_view text);
bool validate(const Project& project, std::string& error);
// Call before deleting or reordering actors or editing wave times. Legacy wave
// IDs follow spawn order, including source order within equal ticks.
bool stabilize_actor_ids(Project& project, std::string& error);
// Stabilize existing IDs and reserve one new ID before inserting a unit or wave.
// Neither the project nor the output ID changes on failure.
bool allocate_actor_id(Project& project, std::uint32_t& id, std::string& error);
bool save_project(const Project& project, const std::filesystem::path& file, std::string& error);
bool load_project(const std::filesystem::path& file, Project& project, std::string& error);

// Both exports require a new destination. The ZIP mirrors the folder.
// A supplied custom menu adds a validated game.symenu sidecar to both.
// Custom sprite pixels are baked into game.sysprites, with no source paths.
bool export_game(const Project& project, const std::filesystem::path& player_exe,
                 const std::filesystem::path& destination, std::string& error,
                 const MenuDocument* custom_menu = nullptr, const SpriteBank* sprites = nullptr,
                 const SceneLook* look = nullptr);
bool export_zip(const Project& project, const std::filesystem::path& player_exe,
                const std::filesystem::path& destination_zip, std::string& error,
                const MenuDocument* custom_menu = nullptr, const SpriteBank* sprites = nullptr,
                const SceneLook* look = nullptr);

} // namespace sy
