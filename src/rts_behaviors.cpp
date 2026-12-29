#include "rts_behaviors.hpp"

#include <algorithm>
#include <span>

namespace sy::rts {
namespace {

struct Option { const char* name; const char* detail; };
constexpr Option weapons[]{
    {"Direct", "Fire one direct shot."},
    {"Blast", "Deal half damage to other enemies within two cells of the impact."},
    {"Chain", "Arc to two more visible enemies up to three cells apart for half and quarter damage."},
    {"Incendiary", "Set the target ablaze for three seconds. Fire deals a quarter hit each second."},
    {"Frost", "Halve movement speed for two seconds."},
    {"EMP", "Disable movement, weapons and production for one second."},
    {"Piercing", "Bypass shields and armor."},
    {"Leech", "Recover half the direct hit as hull integrity."},
    {"Demolition", "Deal double damage to buildings."},
    {"Execution", "Deal double damage to targets below one third hull integrity."},
    {"Mortar", "Shoot over ridges and buildings. Air mortars deal 50% more damage to structures."},
    {"Flak", "Deal double damage to aircraft and hit nearby enemy aircraft for half damage."}
};
constexpr Option supports[]{
    {"Standard", "No auxiliary system."},
    {"Shield", "Start with a shield equal to half hull capacity. Recharge after three quiet seconds."},
    {"Repair", "Every second repair the most damaged nearby ally for 5% of its maximum hull."},
    {"Cloak", "Hide outside two cells of an enemy. Firing or taking damage reveals you for three seconds."},
    {"Detector", "Gain four cells of sight and reveal concealed enemies within ten cells."},
    {"Regeneration", "Recover 4% of hull each second after two seconds without damage."},
    {"Haste", "Nearby allies move faster and reload faster within four cells."},
    {"Salvage", "Recover 20% of a destroyed enemy's price within five cells, once per wreck."},
    {"Industry", "Speed nearby production and ore loading within four cells."},
    {"Barrier", "Grant nearby allies a rechargeable quarter-hull shield."},
    {"Cleanse", "Every second remove fire, frost and EMP from allies within four cells."},
    {"Armor", "Reduce ordinary incoming hits by a quarter, with at least one point of damage."}
};
constexpr Option priorities[]{
    {"Nearest", "Prefer the nearest enemy."},
    {"Wounded", "Prefer targets with the lowest hull percentage."},
    {"Threat", "Prefer the highest sustained weapon damage."},
    {"Buildings", "Prefer buildings before mobile units."},
    {"Workers", "Prefer harvesters, then refineries."},
    {"Aircraft", "Prefer aircraft."},
    {"Heavy", "Prefer the largest hull capacity."}
};
constexpr Option stances[]{
    {"Hold", "Stay at rest until ordered. Fire automatically within range."},
    {"Hunt", "When idle, close on visible targets up to four cells beyond weapon range."},
    {"Skirmish", "Back away from nearby threats while reloading."},
    {"Withdraw", "Below one third hull, retreat toward a friendly headquarters."},
    {"Ambush", "Hold automatic fire until an enemy enters half range. Explicit attacks override this."},
    {"Retaliate", "Pursue the last visible attacker for up to four seconds."}
};
constexpr Option movement[]{
    {"Ground", "Use land with at most one elevation step."},
    {"Air", "Cross land, water and cliffs. Shoot over terrain."},
    {"Naval", "Use water and launch from a shoreline factory."},
    {"Amphibious", "Cross land and water, respecting steep land slopes."}
};
constexpr std::span<const Option> axes[]{weapons, supports, priorities, stances, movement};
static_assert([] {
    for (int i=0; i<5; ++i) if (int(axes[i].size()) != behavior_options(i)) return false;
    return true;
}());

std::string describe(int id, bool long_form) {
    if (id < 0 || id > behavior_count) return "Unknown behavior";
    if (id == 0) return long_form ? "Direct fire at the nearest target using standard ground movement." : "Classic";
    std::string text;
    for (int i=0; i<5; ++i) {
        const int choice = behavior_choice(id,i);
        if (!choice) continue;
        if (!text.empty()) text += long_form ? " " : " / ";
        text += long_form ? axes[i][choice].detail : axes[i][choice].name;
    }
    return text;
}
} // namespace

const char* behavior_option_name(int axis, int choice) noexcept {
    return choice >= 0 && choice < behavior_options(axis) ? axes[axis][choice].name : "Unknown";
}
const char* behavior_option_description(int axis, int choice) noexcept {
    return choice >= 0 && choice < behavior_options(axis) ? axes[axis][choice].detail : "";
}
std::string behavior_name(int id) { return describe(id,false); }
std::string behavior_description(int id) { return describe(id,true); }
bool cloaked(const State& state, Id id, int viewer) noexcept {
    const auto it = std::ranges::lower_bound(state.entities,id,{},&Entity::id);
    return it != state.entities.end() && it->id == id && it->side != viewer && it->concealed;
}
} // namespace sy::rts
