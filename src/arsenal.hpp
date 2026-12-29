#pragma once

#include "rts.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace sy::art {
inline constexpr int models_per_family = 512;
inline constexpr int model_count = 10 * models_per_family;

// Stable IDs 1..5120. A field set to zero asks the caller to use default_model.
std::string model_name(int id);
std::string model_family(int id);
int default_model(const rts::Type& type);

// Ground pivot, 0 east and increasing clockwise. Paint into a GDI DC, including
// offscreen DIBs. Team 0 is teal, team 1 vermilion. No gameplay chrome.
void draw_model(HDC dc, int id, int team, int heading, int center_x, int center_y,
                int half_tile_width, int frame);

// Preview placement encloses the whole animation cycle and ignores cast shadow.
struct PreviewPlacement { int x{}, y{}, half{}; };
PreviewPlacement fit_model(int id, int heading, RECT bounds, int maximum_half = 160);
} // namespace sy::art
