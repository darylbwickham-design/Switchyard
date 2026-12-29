#pragma once

#include "mission_document.hpp"
#include "view_win.hpp"
#include <optional>

namespace sy {

// The host saves the accepted draft as part of its project edit transaction.
// An empty result document means the author chose the built-in mission.
bool edit_visual_mission(HWND owner, const Project&, std::optional<MissionDocument>& document,
                         const SceneLook* look = nullptr, const SpriteBank* sprites = nullptr);

} // namespace sy
