#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <optional>
#include <span>
#include <vector>
#include "model.hpp"
#include "look.hpp"
#include "sprite.hpp"

namespace sy {

struct Camera {
    int pan_x{}, pan_y{}, zoom{100};
};

class WorldView {
public:
    // The session host owns the bank. Reset this pointer before replacing its owner.
    void set_sprites(const SpriteBank* bank) noexcept { sprites_ = bank; }
    void set_look(const SceneLook* look) noexcept { look_ = look; }
    void draw(HDC, RECT, const Project&, const Snapshot*, const Camera&,
              std::optional<Cell> hover, std::uint32_t selected, bool show_low, bool rain,
              std::span<const Cell> closed_by_rules = {}, std::span<const std::uint32_t> selected_group = {});
    std::optional<Cell> pick(RECT, const Project&, const Camera&, POINT) const;
    std::uint32_t pick_unit(RECT, const Project&, const Snapshot*, const Camera&, POINT) const;
    std::vector<std::uint32_t> units_in_box(RECT viewport, const Project&, const Snapshot&, const Camera&, RECT box) const;
    bool center_from_map(RECT, const Project&, Camera&, POINT) const;
    void center_cell(RECT, const Project&, Camera&, Cell) const;
    POINT cell_center(RECT, const Project&, const Camera&, Cell) const;
    double pitch(RECT, const Project&, const Camera&) const;
    void zoom_at(RECT, const Project&, Camera&, POINT cursor, int wheel_steps) const;
    void fit_map(RECT, const Project&, Camera&) const;
    void draw_brush_outline(HDC, RECT, const Project&, const Camera&, Cell start, Cell end,
                            bool rectangle, bool blocked = false) const;
private:
    // The camera and complete terrain value determine the static ground.
    // Actors, weather, water glints and editor overlays draw after that cache.
    struct Landscape {
        int w{}, h{}, map_width{}, map_height{}, ox{}, oy{}, step{};
        SceneLook look;
        double pitch{};
        friend bool operator==(const Landscape&, const Landscape&) = default;
    };
    std::optional<Landscape> landscape_;
    std::vector<std::uint32_t> background_;
    std::optional<Landscape> ground_key_;
    std::vector<Terrain> ground_cells_;
    std::vector<std::uint32_t> rendered_ground_;
    bool ground_wet_{};
    const SpriteBank* sprites_{};
    const SceneLook* look_{};
};

} // namespace sy
