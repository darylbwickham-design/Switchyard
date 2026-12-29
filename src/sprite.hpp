#pragma once

#include "model.hpp"
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>

namespace sy {

// Each source row is a facing, clockwise from east in world coordinates.
// Animation frames advance from left to right. A tile is the full width of
// one ground diamond at source resolution. Pivots are relative to one frame.
struct SpriteRecipe {
    int directions{1}, frames{1}, frame_ticks{4};
    int pivot_x{-1}, pivot_y{-1}, tile_width{64};
    friend bool operator==(const SpriteRecipe&, const SpriteRecipe&) = default;
};
struct SpriteAtlas {
    SpriteRecipe recipe;
    int width{}, height{}; // one baked frame
    std::vector<std::uint32_t> pixels; // contiguous frames, straight alpha 0xAARRGGBB
    friend bool operator==(const SpriteAtlas&, const SpriteAtlas&) = default;
};
struct SpriteFrame {
    int width{}, height{}, pivot_x{}, pivot_y{}, tile_width{};
    std::span<const std::uint32_t> pixels; // invalidated by an atlas edit
};
using SpriteBank = std::array<std::optional<SpriteAtlas>, actor_count>;

std::string_view sprite_role(Actor) noexcept;
bool bake_sprite(std::span<const std::uint32_t> source, int image_width, int image_height,
                 const SpriteRecipe&, SpriteAtlas&, std::string& error);
bool import_sprite(const std::filesystem::path&, const SpriteRecipe&, SpriteAtlas&, std::string& error);
SpriteFrame sprite_frame(const SpriteAtlas&, int facing, int tick) noexcept;
bool validate_sprites(const SpriteBank&, std::string& error);
bool save_sprites(const std::filesystem::path&, const SpriteBank&, std::string& error);
bool load_sprites(const std::filesystem::path&, SpriteBank&, std::string& error);

} // namespace sy
