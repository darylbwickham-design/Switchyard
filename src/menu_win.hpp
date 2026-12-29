#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "menu.hpp"

namespace sy {
struct Project;
struct SceneLook;
bool edit_menu(HWND parent, MenuDocument&, const std::filesystem::path& file,
               const Project* project = nullptr, const SceneLook* look = nullptr);
MenuAction show_menu(HWND parent, const MenuDocument&, bool can_continue, MenuRole = MenuRole::entry,
                     const Project* project = nullptr, const SceneLook* look = nullptr);
void paint_title(HDC, RECT, const MenuDocument&, bool can_continue, const Project*, const SceneLook*);
} // namespace sy
