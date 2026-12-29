#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "sprite.hpp"

namespace sy {
bool edit_sprites(HWND parent, SpriteBank&, const std::filesystem::path& file);
} // namespace sy
