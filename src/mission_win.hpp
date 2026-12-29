#pragma once

#include "model.hpp"
#include <windows.h>

namespace sy {
bool edit_mission(HWND owner, Project& draft);
bool edit_units(HWND owner, Project& draft);
bool edit_map_size(HWND owner, Project& draft, bool creating);
}
