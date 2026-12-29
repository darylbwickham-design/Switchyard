#pragma once

#include "look.hpp"
#include "model.hpp"

#include <cstdint>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace sy::land {

inline constexpr int family_count = 48;
inline constexpr int variants_per_family = 64;
inline constexpr int surface_count = family_count * variants_per_family;

// Surface 0 follows the scene palette. Positive surface IDs are permanent.
std::string surface_name(int id);
std::string surface_family(int id);
Tile surface_tile(int id) noexcept;
#ifdef _WIN32
void draw_sample(HDC dc, int id, int x, int y, int half_tile_width);
#endif

// Top-down contiguous RGB. Each ink is 0x00RRGGBB, matching WorldView.
struct Raster {
    std::uint32_t* pixels{};
    int width{}, height{};
};

// Corner UV coordinates are inclusive 0..64, so adjacent tiles can share
// the exact same sample on a seam regardless of their variation number.
std::uint32_t surface_pixel(int id, int u, int v);
std::uint32_t base_color(const SceneLook&, const Terrain&) noexcept;
void draw_cell(Raster, const Project&, const SceneLook&, Cell, int x, int y, int pitch, bool flooded);

} // namespace sy::land
