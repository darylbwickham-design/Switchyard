#pragma once

namespace sy {

struct Cell {
    int x{};
    int y{};
    friend constexpr bool operator==(const Cell&, const Cell&) = default;
};

} // namespace sy
