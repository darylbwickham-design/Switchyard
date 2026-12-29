#include "rts.hpp"
#include "rts_behaviors.hpp"

#include "content.hpp"

#include <algorithm>
#include <iomanip>
#include <istream>
#include <ostream>
#include <set>

namespace sy::rts {
namespace {
constexpr std::array role_names{"Headquarters", "Generator", "Refinery", "Factory", "Harvester", "Fighter", "Turret"};

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}

bool available(const Type& type, int side) {
    return type.faction == -1 || type.faction == side;
}
} // namespace

const Type* find_type(const Definition& def, Id id) {
    auto entry = std::ranges::find(def.types, id, &Type::id);
    return entry == def.types.end() ? nullptr : &*entry;
}

const char* role_name(Role role) {
    return unsigned(role) < role_names.size() ? role_names[unsigned(role)] : "Unknown";
}

Definition defaults(const Project& map) {
    Definition def;
    def.factions = {Faction{"Flint Union", 900}, Faction{"Cinder Pact", 900}};
    using enum Role;
    def.types = {
        {1, "Command post", headquarters, 0, 1, 1150, 0, 0, 0, 0, 10},
        {2, "Turbine", generator, 140, 70, 310, 0, 0, 0, 0, 45},
        {3, "Ore mill", refinery, 260, 110, 480, 0, 0, 0, 0, -10},
        {4, "Assembly bay", factory, 340, 150, 620, 0, 0, 0, 0, -20},
        {5, "Hauler", harvester, 170, 85, 210, 28, 0, 0, 0, 0, -1, 4},
        {6, "Kite", fighter, 120, 70, 135, 34, 4, 13, 16, 0, -1, 4},
        {7, "Watchtower", turret, 190, 95, 310, 0, 7, 21, 16, -15},
        {8, "Strider", fighter, 280, 130, 330, 19, 6, 27, 19, 0, -1, 4, 3}
    };
    // Find free land for both bases before placing secondary assets. The
    // designer can then reposition each start even on a very small map.
    std::vector<Cell> sites;
    for (int y = 0; y < map.height; ++y) {
        for (int x = 0; x < map.width; ++x) {
            if (map.terrain[map.index({x,y})].tile != Tile::water) sites.push_back({x,y});
        }
    }
    const auto take = [&](Cell near) {
        const auto distance = [near](Cell p) {
            const int dx = p.x - near.x, dy = p.y - near.y;
            return dx * dx + dy * dy;
        };
        auto where = std::ranges::min_element(sites, {}, distance);
        auto result = *where;
        sites.erase(where);
        return result;
    };
    const auto anchor = [&](int side, int dx, int dy) {
        const int x = map.width / 6 + dx, y = map.height / 2 + dy;
        return side == human ? Cell{x,y} : Cell{map.width - 1 - x, map.height - 1 - y};
    };
    const auto pair = [&](Id type, int dx, int dy) {
        for (int side : {human, computer}) {
            if (!sites.empty()) def.starts.push_back({side, type, take(anchor(side,dx,dy))});
        }
    };
    pair(1, 0, 0);
    pair(2, -2, -2);
    pair(3, 0, 3);
    pair(4, 3, -1);
    pair(5, 2, 4);
    pair(6, 5, 1);
    for (int side : {human, computer}) {
        for (Cell offset : {Cell{5,5}, Cell{6,6}, Cell{-3,-6}, Cell{map.width/4,-7}}) {
            if (!sites.empty()) def.deposits.push_back({take(anchor(side,offset.x,offset.y)), 5000});
        }
    }
    return def;
}

bool validate(const Project& map, const Definition& def, std::string& error) {
    error.clear();
    if (def.types.empty() || def.types.size() > max_types || def.starts.size() > max_starts ||
        def.deposits.size() > max_deposits)
        return fail(error, "Use 1 to 256 types, up to 512 starting objects and up to 1024 ore deposits.");
    if (def.build_radius < 1 || def.build_radius > 64 || def.attack_group < 1 || def.attack_group > 32)
        return fail(error, "Use a build radius of 1 to 64 and an attack group of 1 to 32.");
    for (const auto& faction : def.factions) {
        if (!valid_project_title(faction.name) || faction.credits < 0 || faction.credits > 1'000'000)
            return fail(error, "Each faction needs a name and 0 to 1000000 starting credits.");
    }
    std::set<Id> ids;
    for (const auto& type : def.types) {
        if (!type.id || type.id > 1'000'000'000 || !ids.insert(type.id).second || !valid_project_title(type.name))
            return fail(error, "Give every type a unique positive ID and a name of up to 128 UTF-8 bytes.");
        const auto invalid = [&](std::string why) { return fail(error, type.name + " " + why); };
        if (unsigned(type.role) >= role_names.size() || type.faction < -1 || type.faction > 1)
            return invalid("needs a valid role and faction.");
        if (type.cost < 0 || type.cost > 100000 || type.ticks < 1 || type.ticks > 12000 ||
            type.hp < 1 || type.hp > 10000 || type.power < -1000 || type.power > 1000)
            return invalid("has invalid cost, build time, hit points or power.");
        if (mobile(type.role) ? type.speed < 1 || type.speed > 128 : type.speed != 0)
            return invalid("needs speed 1–128 for units and zero for structures.");
        const bool armed = type.range || type.damage || type.cooldown;
        if (type.art > 5120 || type.behavior > behavior_count) return invalid("has an unknown model or behavior.");
        const auto spec = behavior(type.behavior);
        if (!mobile(type.role) && (spec.travel != Travel::land || spec.stance != Stance::standard))
            return invalid("needs the static stance and ground movement.");
        if (!armed && (spec.weapon != Weapon::direct || spec.priority != Priority::nearest || spec.stance != Stance::standard))
            return invalid("needs a weapon before assigning combat behavior.");
        if ((armed || type.role == Role::fighter || type.role == Role::turret) &&
            (type.range < 1 || type.range > 24 || type.damage < 1 || type.damage > 500 ||
             type.cooldown < 1 || type.cooldown > 1200))
            return invalid("needs range 1–24, damage 1–500 and cooldown 1–1200 for a weapon.");
        auto* producer = find_type(def, type.producer);
        if (mobile(type.role) ? !producer || producer->role != Role::factory : type.producer != 0)
            return invalid("needs a factory for mobile units and no producer for buildings.");
        auto* required = find_type(def, type.prerequisite);
        if (type.prerequisite && (!required || mobile(required->role)))
            return invalid("requires a valid building as a prerequisite.");
        for (int side : {human, computer}) {
            if (!available(type, side)) continue;
            if ((producer && !available(*producer, side)) || (required && !available(*required, side)))
                return invalid("depends on a type unavailable to its faction.");
        }
        auto* dependency = required;
        for (std::size_t depth = 0; dependency; ++depth) {
            if (depth >= def.types.size()) return invalid("has a circular prerequisite.");
            dependency = find_type(def, dependency->prerequisite);
        }
    }
    std::set<std::size_t> occupied;
    const auto& g = def.goal;
    if (g.kind < 0 || g.kind > 5 || g.radius < 1 || g.radius > 64 || g.amount < 1 ||
        g.amount > 1000000 || g.deadline < 0 || g.deadline > 1728000 ||
        ((g.kind==1 || g.kind==3) && !map.contains(g.center)) ||
        ((g.kind==1 || g.kind==4) && g.deadline && g.deadline<g.amount) ||
        (g.type && !find_type(def,g.type)))
        return fail(error, "Invalid objective location, quantity, time limit or target.");
    if (g.kind == 5 && !std::ranges::any_of(def.starts,[&](const Start& s){ return s.side==computer && s.type==g.type; }))
        return fail(error, "Place a rival asset of the objective type before choosing Destroy.");
    if (g.kind == 3 && (!g.type || !mobile(find_type(def,g.type)->role) || find_type(def,g.type)->faction==computer))
        return fail(error, "Evacuation requires a mobile type available to the player.");
    const auto place = [&](Cell cell, int profile=0) {
        return map.contains(cell) && map.index(cell) < map.terrain.size() &&
               (is_air(profile) || is_amphibious(profile) || (is_naval(profile) == (map.terrain[map.index(cell)].tile == Tile::water))) &&
               occupied.insert(map.index(cell)).second;
    };
    std::array<bool,2> bases{};
    for (const auto& item : def.starts) {
        const auto* type = find_type(def, item.type);
        if (item.side < 0 || item.side > 1 || !type || !available(*type, item.side))
            return fail(error, "A starting object needs a type available to its faction.");
        if (!place(item.cell,type->behavior)) return fail(error, type->name +
            (is_naval(type->behavior) ? " needs open water." : " needs a free passable cell."));
        if (type->role == Role::headquarters) bases[item.side] = true;
    }
    for (int side : {human, computer}) {
        if (!bases[side]) return fail(error, "Place a headquarters for " + def.factions[side].name + ".");
    }
    for (const auto& ore : def.deposits) {
        if (!place(ore.cell) || ore.amount < 1 || ore.amount > 1'000'000)
            return fail(error, "Each deposit needs a free land cell and 1 to 1000000 ore.");
    }
    return true;
}

void write(std::ostream& out, const Definition& def) {
    const bool extended = def.goal != Goal{} || std::ranges::any_of(def.types,[](const Type& t){return t.art || t.behavior;});
    out << "skirmish " << (extended ? 2 : 1) << ' ' << int(def.fog) << ' ' << def.build_radius << ' ' << def.attack_group << '\n';
    for (const auto& team : def.factions)
        out << "faction " << std::quoted(team.name) << ' ' << team.credits << '\n';
    out << "types " << def.types.size() << '\n';
    for (const auto& t : def.types) {
        out << "type " << t.id << ' ' << std::quoted(t.name) << ' ' << role_name(t.role) << ' '
            << t.cost << ' ' << t.ticks << ' ' << t.hp << ' ' << t.speed << ' ' << t.range << ' '
            << t.damage << ' ' << t.cooldown << ' ' << t.power << ' ' << t.faction << ' '
            << t.producer << ' ' << t.prerequisite;
        if (extended) out << ' ' << t.art << ' ' << t.behavior;
        out << '\n';
    }
    if (extended) {
        const auto& g=def.goal;
        out << "goal " << g.kind << ' ' << g.center.x << ' ' << g.center.y << ' ' << g.radius << ' '
            << g.amount << ' ' << g.deadline << ' ' << g.type << '\n';
    }
    out << "starts " << def.starts.size() << '\n';
    for (const auto& s : def.starts)
        out << "start " << s.side << ' ' << s.type << ' ' << s.cell.x << ' ' << s.cell.y << '\n';
    out << "deposits " << def.deposits.size() << '\n';
    for (const auto& d : def.deposits)
        out << "ore " << d.cell.x << ' ' << d.cell.y << ' ' << d.amount << '\n';
    out << "endskirmish\n";
}

bool read(std::istream& in, Definition& def, std::string& error) {
    Definition draft;
    int version{}, fog{};
    std::string key;
    const auto expect = [&](const char* value) { return (in >> key) && key == value; };
    const auto rows = [&](const char* label, int maximum, auto& items) {
        int count{};
        if (!expect(label) || !(in >> count) || count < 0 || count > maximum) return false;
        items.resize(count);
        return true;
    };
    if (!(in >> version >> fog >> draft.build_radius >> draft.attack_group) ||
        (version != 1 && version != 2) || (fog != 0 && fog != 1)) return fail(error, "Invalid skirmish settings.");
    draft.fog = fog != 0;
    for (auto& f : draft.factions) {
        if (!expect("faction") || !(in >> std::quoted(f.name) >> f.credits)) return fail(error, "Invalid faction.");
    }
    if (!rows("types", max_types, draft.types)) return fail(error, "Invalid type count.");
    for (auto& t : draft.types) {
        std::string role;
        if (!expect("type") || !(in >> t.id >> std::quoted(t.name) >> role >> t.cost >> t.ticks
            >> t.hp >> t.speed >> t.range >> t.damage >> t.cooldown >> t.power >> t.faction
            >> t.producer >> t.prerequisite)) return fail(error, "Invalid type definition.");
        if (version == 2 && !(in >> t.art >> t.behavior)) return fail(error, "Invalid model or behavior.");
        const auto match = std::ranges::find(role_names, role);
        if (match == role_names.end()) return fail(error, "Unknown skirmish role.");
        t.role = static_cast<Role>(match - role_names.begin());
    }
    if (version == 2) {
        auto& g=draft.goal;
        if (!expect("goal") || !(in >> g.kind >> g.center.x >> g.center.y >> g.radius >> g.amount >> g.deadline >> g.type))
            return fail(error,"Invalid objective.");
    }
    if (!rows("starts", max_starts, draft.starts)) return fail(error, "Invalid start count.");
    for (auto& s : draft.starts) {
        if (!expect("start") || !(in >> s.side >> s.type >> s.cell.x >> s.cell.y))
            return fail(error, "Invalid starting object.");
    }
    if (!rows("deposits", max_deposits, draft.deposits)) return fail(error, "Invalid deposit count.");
    for (auto& d : draft.deposits) {
        if (!expect("ore") || !(in >> d.cell.x >> d.cell.y >> d.amount)) return fail(error, "Invalid deposit.");
    }
    if (!expect("endskirmish")) return fail(error, "Missing end of skirmish data.");
    def = std::move(draft);
    return true;
}
} // namespace sy::rts
