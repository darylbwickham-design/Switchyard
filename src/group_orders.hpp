#pragma once

#include "model.hpp"

#include <span>

namespace sy {

inline constexpr std::size_t max_control_group = 32;

struct FormationOrder {
    std::uint32_t actor{};
    Cell destination{};
    friend bool operator==(const FormationOrder&, const FormationOrder&) = default;
};

// Find distinct nearby legal cells on the clicked side of water, cliffs and
// closed gates. The caller submits regular move orders for the resulting slots.
std::vector<FormationOrder> plan_group_move(const Project&, const Snapshot&, std::span<const std::uint32_t> ids,
                                            Cell destination, std::span<const Cell> closed = {});
std::vector<FormationOrder> plan_skirmish_move(const Project&, const rts::Definition&, const rts::State&,
                                               std::span<const rts::Id> ids, Cell destination, int side = rts::human);

} // namespace sy
