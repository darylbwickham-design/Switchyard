#pragma once

#include "view_win.hpp"
#include "rts.hpp"

namespace sy {

// Apply returns an edited definition, or nullopt for an explicit return to
// tactical play. Cancel leaves the caller's document unchanged.
bool edit_rts(HWND owner, const Project& project, const SceneLook& look,
              const SpriteBank& sprites, std::optional<rts::Definition>& output);

} // namespace sy
