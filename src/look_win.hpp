#pragma once

#include "look.hpp"
#include "view_win.hpp"

namespace sy {
bool edit_scene_look(HWND parent, SceneLook&, const std::filesystem::path& path,
                     const Project* reference = nullptr, const SpriteBank* sprites = nullptr);
}
