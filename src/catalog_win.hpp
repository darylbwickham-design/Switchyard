#pragma once

#include "arsenal.hpp"

namespace sy {
bool edit_loadout(HWND owner, rts::Type& type);
// Model-only mode always returns a concrete asset ID or -1 on Cancel.
int select_model(HWND owner, int current);
// Surface 0 uses the scene palette. Cancel returns -1.
int select_surface(HWND owner, int current);
void paint_catalog(HDC dc, RECT bounds, const rts::Type* loadout, int surface);
} // namespace sy
