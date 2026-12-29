#pragma once

#include "rts.hpp"

namespace sy::rts {

// Persistent mixed-radix codes. The all-default combination is the original
// simulation (ID zero). The remaining IDs form the authored catalogue.
enum class Weapon { direct, blast, chain, fire, frost, emp, pierce, leech, siege, execute, mortar, flak };
enum class Support { none, shield, repair, cloak, detector, regenerate, haste, salvage, industry, barrier, cleanse, armor };
enum class Priority { nearest, wounded, danger, structures, workers, aircraft, armor };
enum class Stance { standard, hunt, kite, withdraw, ambush, retaliate };
enum class Travel { land, air, naval, amphibious };

inline constexpr std::array behavior_sizes{12, 12, 7, 6, 4};
inline constexpr int behavior_count = 12 * 12 * 7 * 6 * 4 - 1;
constexpr int behavior_options(int axis) noexcept {
    return axis >= 0 && axis < 5 ? behavior_sizes[axis] : 0;
}
constexpr int behavior_stride(int axis) noexcept {
    int result = 1;
    for (int i=0; i<axis && i<5; ++i) result *= behavior_sizes[i];
    return result;
}
constexpr int behavior_choice(int id, int axis) noexcept {
    if (id < 0 || id > behavior_count || !behavior_options(axis)) return 0;
    return id / behavior_stride(axis) % behavior_options(axis);
}
constexpr int with_behavior_choice(int id, int axis, int choice) noexcept {
    if (id < 0 || id > behavior_count) return 0;
    if (choice < 0 || choice >= behavior_options(axis)) return id;
    return id + (choice - behavior_choice(id,axis)) * behavior_stride(axis);
}

struct Behavior {
    Weapon weapon{};
    Support support{};
    Priority priority{};
    Stance stance{};
    Travel travel{};
    constexpr int id() const noexcept {
        return int(weapon) + behavior_stride(1)*int(support) + behavior_stride(2)*int(priority)
             + behavior_stride(3)*int(stance) + behavior_stride(4)*int(travel);
    }
};
constexpr Behavior behavior(int id) noexcept {
    return {Weapon(behavior_choice(id,0)), Support(behavior_choice(id,1)), Priority(behavior_choice(id,2)),
            Stance(behavior_choice(id,3)), Travel(behavior_choice(id,4))};
}
constexpr bool is_air(int id) noexcept { return behavior(id).travel == Travel::air; }
constexpr bool is_naval(int id) noexcept { return behavior(id).travel == Travel::naval; }
constexpr bool is_amphibious(int id) noexcept { return behavior(id).travel == Travel::amphibious; }
const char* behavior_option_name(int axis, int choice) noexcept;
const char* behavior_option_description(int axis, int choice) noexcept;
std::string behavior_name(int id);
std::string behavior_description(int id);
bool cloaked(const State&, Id id, int viewer) noexcept;

} // namespace sy::rts
