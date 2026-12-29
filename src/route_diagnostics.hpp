#pragma once

#include "model.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sy {

struct RouteGap {
    std::uint32_t route{};
    std::size_t from{}, to{}; // Zero-based indices in MissionRoute::points.
    friend bool operator==(const RouteGap&, const RouteGap&) = default;
};

// In authoring order, including the closing leg of each loop. Ignore temporary
// obstacles, occupancy and invalid endpoints (reported by mission validation).
std::vector<RouteGap> find_route_gaps(const Project& project, const MissionDocument& mission);

} // namespace sy
