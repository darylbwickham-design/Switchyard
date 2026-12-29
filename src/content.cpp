#include "content.hpp"
#include "look.hpp"
#include "landscape.hpp"
#include "menu.hpp"
#include "mission_document.hpp"
#include "publish_win.hpp"
#include "zip.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <string_view>
#include <utility>

namespace sy {
namespace fs = std::filesystem;

namespace {
constexpr std::string_view tile_codes = "DRTWCG"; // dirt, road, track, water, concrete, grass
constexpr std::string_view actor_names[]{
    "walker", "crawler", "scout", "train", "gantry", "pump", "sentry", "breaker",
    "raider", "enemy_walker", "shed", "crate"
};
static_assert(static_cast<unsigned>(Tile::grass) + 1 == tile_codes.size());
static_assert(actor_count == std::size(actor_names));
constexpr std::uint32_t max_placement_id = 1'000'000'000u;
int content_version(const Project& p) noexcept {
    if (p.scene || std::ranges::any_of(p.terrain, [](const Terrain& t){ return t.surface != 0; })) return 6;
    if (p.skirmish) return 5;
    return p.id_high_water || p.mission ? 4 : 3;
}
constexpr int max_waves = 1024;
constexpr int max_ticks = 24 * 60 * 60 * ticks_per_second;
constexpr std::streamoff legacy_max_bytes = 512 * 1024;
constexpr std::streamoff max_bytes = 4 * 1024 * 1024; // Includes escaped mission messages.
// Bound the full terrain and actor text (including CRLF rows, 10-digit IDs and the
// longest actor name). Every valid project must fit the Player's reader.
static_assert(4096 + max_map_size * (3 * max_map_size + 2) +
              36 * max_placements + 48 * max_waves <= legacy_max_bytes);

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}

// Only inspect identity here. The editor may be partway through a placement
// edit, with incomplete terrain or objective references.
bool inspect_ids(const Project& p, bool editing, std::uint32_t& last, std::string& error) {
    if (p.placements.size() > max_placements)
        return fail(error, "At most " + std::to_string(max_placements) + " actor placements are supported.");
    if (p.waves.size() > max_waves) return fail(error, "At most 1024 waves are supported.");
    std::set<std::uint32_t> ids;
    for (const auto& a : p.placements)
        if (!a.id || a.id > max_placement_id || !ids.insert(a.id).second)
            return fail(error, "Placements need unique IDs from 1 to 1000000000.");
    const bool legacy = !p.waves.empty() && !p.waves.front().id;
    for (const auto& w : p.waves) {
        if (!w.id && (p.id_high_water || w.at_tick == -1))
            return fail(error, "A persistent or trigger-only reinforcement requires an explicit actor ID.");
        if (legacy != (w.id == 0))
            return fail(error, "Reinforcements cannot mix automatic and explicit actor IDs.");
        if (w.id && (w.id > max_actor_id || !ids.insert(w.id).second))
            return fail(error, "Reinforcement ID " + std::to_string(w.id) +
                               " is out of range or already used by another actor.");
    }
    last = ids.empty() ? 0u : *ids.rbegin();
    if (legacy) last += static_cast<std::uint32_t>(p.waves.size());
    if (p.id_high_water > max_actor_id || (p.id_high_water && p.id_high_water < last))
        return fail(error, "Actor ID high-water mark must cover every assigned ID and remain within range.");
    if (!editing && !p.id_high_water && last && (p.mission || (!legacy && !p.waves.empty())))
        return fail(error, "Stabilize actor IDs before saving a mission or explicit reinforcements.");
    last = (std::max)(last, p.id_high_water);
    return true;
}

bool prepare_ids(Project& p, std::uint32_t* allocated, std::string& error) {
    error.clear();
    std::uint32_t last{};
    if (!inspect_ids(p, true, last, error)) return false;
    if (allocated && last >= max_placement_id)
        return fail(error, "The project has no new actor IDs available.");
    // Resolve every legacy ID from the original schedule before changing it.
    if (!p.waves.empty() && !p.waves.front().id) {
        std::vector<std::uint32_t> ids(p.waves.size());
        for (std::size_t i = 0; i < ids.size(); ++i) ids[i] = wave_id(p, i);
        for (std::size_t i = 0; i < ids.size(); ++i) p.waves[i].id = ids[i];
    }
    if (allocated) *allocated = ++last;
    p.id_high_water = last;
    return true;
}

bool valid_title(std::string_view s) {
    if (s.empty() || s.size() > 128 || s.find_first_not_of(' ') == s.npos) return false;
    // Reject controls, truncated sequences, overlong encodings, and UTF-16 surrogates.
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = s[i++];
        if (c < 32 || c == 127) return false;
        if (c < 128) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        const unsigned extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        if (i + extra > s.size()) return false;
        const unsigned char next = s[i];
        if ((c == 0xc2 && next < 0xa0) || (c == 0xe0 && next < 0xa0) ||
            (c == 0xed && next >= 0xa0) || (c == 0xf0 && next < 0x90) ||
            (c == 0xf4 && next >= 0x90)) return false;
        for (unsigned j = 0; j < extra; ++j)
            if ((s[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

bool valid_size(const Project& p) {
    return p.width > 0 && p.width <= max_map_size && p.height > 0 && p.height <= max_map_size;
}

bool read_kind(std::istream& in, Actor& kind) {
    std::string name;
    if (!(in >> name)) return false;
    const auto it = std::find(std::begin(actor_names), std::end(actor_names), name);
    if (it == std::end(actor_names)) return false;
    kind = static_cast<Actor>(it - std::begin(actor_names));
    return true;
}

bool read_actor(std::istream& in, Actor& kind, Cell& cell) {
    return read_kind(in, kind) && (in >> cell.x >> cell.y);
}

bool read_stats(std::istream& in, Project& p, std::string& error) {
    std::string token;
    int count{};
    if (!(in >> token >> count) || token != "stats" || count != static_cast<int>(actor_count))
        return fail(error, "Expected a stats record for every actor type.");
    std::array<bool, actor_count> seen{};
    for (std::size_t i = 0; i < actor_count; ++i) {
        Actor kind{};
        if (!read_kind(in, kind)) return fail(error, "Unknown or missing actor type in stats.");
        const auto index = static_cast<std::size_t>(kind);
        if (seen[index]) return fail(error, "Duplicate stats for " + std::string(actor_names[index]) + ".");
        auto& s = p.actor_stats[index];
        if (!(in >> s.hp >> s.speed >> s.range >> s.damage >> s.period))
            return fail(error, "Incomplete stats for " + std::string(actor_names[index]) + ".");
        seen[index] = true;
    }
    return true;
}

bool decode(std::istream& in, Project& p, std::string& error) {
    std::string token, version;
    if (!(in >> token >> version) || token != "SWITCHYARD" ||
        (version != "1" && version != "2" && version != "3" && version != "4" && version != "5" && version != "6"))
        return fail(error, "Expected a Switchyard version 1 through 6 project.");
    const bool explicit_ids = version == "4" || version == "5" || version == "6";
    if (!(in >> token) || token != "title" || in.get() != ' ' || !std::getline(in, p.title))
        return fail(error, "Missing project title.");
    if (!p.title.empty() && p.title.back() == '\r') p.title.pop_back();
    if (!(in >> token >> p.width >> p.height) || token != "size" || !valid_size(p))
        return fail(error, "Map width and height must each be 1 to " + std::to_string(max_map_size) + " cells.");
    p.objective = ObjectiveMode::evacuation;
    if (version == "3" || explicit_ids) {
        std::string objective;
        if (!(in >> token >> objective) || token != "objective")
            return fail(error, "Missing mission objective.");
        if (objective == objective_code(ObjectiveMode::elimination)) p.objective = ObjectiveMode::elimination;
        else if (objective == objective_code(ObjectiveMode::survival)) p.objective = ObjectiveMode::survival;
        else if (objective != objective_code(ObjectiveMode::evacuation))
            return fail(error, "Choose evacuation, elimination or survival as the objective.");
    }
    if (explicit_ids) {
        std::int64_t high{};
        if (!(in >> token >> high) || token != "id_high_water" || high < 0 || high > max_actor_id)
            return fail(error, "Invalid or missing actor ID high-water mark.");
        p.id_high_water = static_cast<std::uint32_t>(high);
    }
    int feeds{};
    if (!(in >> token >> p.deadline_ticks >> p.charge_ticks >> p.transfer_ticks
             >> p.flood_ticks >> p.drain_ticks >> feeds) || token != "rules" ||
        feeds < 0 || feeds > 7)
        return fail(error, "Invalid timing or power settings.");
    p.initial_feeds = static_cast<std::uint8_t>(feeds);
    // V1 used fixed runtime stats. Its newly constructed Project already
    // holds those defaults, independent of the previously opened project.
    if (version != "1" && !read_stats(in, p, error)) return false;
    if (!(in >> token) || token != "terrain") return fail(error, "Missing terrain.");
    p.terrain.reserve(static_cast<std::size_t>(p.width) * p.height);
    for (int y = 0; y < p.height; ++y) {
        if (!(in >> token) || token.size() != 3u * p.width)
            return fail(error, "Wrong terrain width at row " + std::to_string(y) + ".");
        for (std::size_t i = 0; i < token.size(); i += 3) {
            const auto tile = tile_codes.find(token[i]);
            const auto elevation = token[i+1] - '0';
            const auto low = token[i+2] - '0';
            if (tile == tile_codes.npos || elevation < 0 || elevation > 7 || low < 0 || low > 1)
                return fail(error, "Bad terrain code at row " + std::to_string(y) + ".");
            p.terrain.push_back({static_cast<Tile>(tile), static_cast<std::uint8_t>(elevation), low != 0});
        }
    }
    int count{};
    if (version == "6") {
        if (!(in >> token) || token != "surfaces") return fail(error, "Missing terrain surfaces.");
        for (auto& t : p.terrain) {
            int surface{};
            if (!(in >> surface) || surface < 0 || surface > land::surface_count)
                return fail(error, "Unknown terrain surface.");
            t.surface = static_cast<std::uint16_t>(surface);
        }
    }
    if (!(in >> token >> count) || token != "actors" || count < 0 || count > p.width * p.height)
        return fail(error, "Invalid placement count.");
    if (count > max_placements)
        return fail(error, "At most " + std::to_string(max_placements) + " actor placements are supported.");
    p.placements.reserve(count);
    for (int i = 0; i < count; ++i) {
        Placement a;
        std::int64_t id{};
        if (!(in >> id) || id < 1 || id > max_placement_id || !read_actor(in, a.kind, a.cell))
            return fail(error, "Invalid placement " + std::to_string(i+1) + ".");
        a.id = static_cast<std::uint32_t>(id);
        p.placements.push_back(a);
    }
    if (!(in >> token >> count) || token != "waves" || count < 0 || count > max_waves)
        return fail(error, "Invalid wave count.");
    p.waves.reserve(count);
    for (int i = 0; i < count; ++i) {
        Wave w;
        if (explicit_ids) {
            std::int64_t id{};
            if (!(in >> id) || id < 1 || id > max_actor_id)
                return fail(error, "Invalid actor ID for wave " + std::to_string(i+1) + ".");
            w.id = static_cast<std::uint32_t>(id);
        }
        if (!(in >> w.at_tick) || !read_actor(in, w.kind, w.entry))
            return fail(error, "Invalid wave " + std::to_string(i+1) + ".");
        p.waves.push_back(w);
    }
    if (!(in >> token)) return fail(error, "Missing project end marker.");
    if (explicit_ids && token == "mission") {
        if (!(in >> token) || token != "1")
            return fail(error, "Expected mission 1 before the authored mission.");
        in >> std::ws;
        if (!read_mission_document(in, p.mission.emplace(), error)) return false;
        if (!(in >> token)) return fail(error, "Missing project end marker after mission.");
    }
    if (version == "5" || (version == "6" && token == "skirmish")) {
        if (token != "skirmish") return fail(error, "Expected the skirmish definition.");
        if (!rts::read(in, p.skirmish.emplace(), error)) return false;
        if (!(in >> token)) return fail(error, "Missing end marker after skirmish.");
    }
    if (version=="6" && token=="scene") {
        if (!realm::read(in,p.scene.emplace(),error) || !(in>>token)) return false;
    }
    if (version == "4" && !p.id_high_water && !p.mission)
        return fail(error, "A version 4 project needs a persistent actor ID or authored mission.");
    if (token != "end" || (in >> token))
        return fail(error, "Missing end marker or unexpected trailing data.");
    return validate(p, error);
}

// Each terrain cell uses three bytes, e.g.
// R21 is a road at elevation 2 inside the floodable region.
bool write_verified(const Project& p, const fs::path& path, std::string& error) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return fail(error, "Cannot create the staged game file.");
    out.imbue(std::locale::classic());
    out << "SWITCHYARD " << content_version(p) << "\ntitle " << p.title << "\nsize " << p.width << ' ' << p.height
        << "\nobjective " << objective_code(p.objective);
    if (content_version(p) >= 4) out << "\nid_high_water " << p.id_high_water;
    out << "\nrules " << p.deadline_ticks << ' ' << p.charge_ticks << ' ' << p.transfer_ticks
        << ' ' << p.flood_ticks << ' ' << p.drain_ticks << ' ' << int(p.initial_feeds)
        << "\nstats " << actor_count << '\n';
    for (std::size_t i = 0; i < actor_count; ++i) {
        const auto& s = p.actor_stats[i];
        out << actor_names[i] << ' ' << s.hp << ' ' << s.speed << ' ' << s.range
            << ' ' << s.damage << ' ' << s.period << '\n';
    }
    out << "terrain\n";
    for (int y = 0; y < p.height; ++y) {
        for (int x = 0; x < p.width; ++x) {
            const auto& t = p.terrain[p.index({x, y})];
            out << tile_codes[unsigned(t.tile)] << int(t.elevation) << int(t.low_road);
        }
        out << '\n';
    }
    if (content_version(p) == 6) {
        out << "surfaces\n";
        for (int y=0; y<p.height; ++y)
            for (int x=0; x<p.width; ++x) out << p.terrain[p.index({x,y})].surface << (x+1==p.width ? '\n':' ');
    }
    out << "actors " << p.placements.size() << '\n';
    for (const auto& a : p.placements)
        out << a.id << ' ' << actor_names[unsigned(a.kind)] << ' ' << a.cell.x << ' ' << a.cell.y << '\n';
    out << "waves " << p.waves.size() << '\n';
    for (const auto& w : p.waves) {
        if (content_version(p) >= 4) out << w.id << ' ';
        out << w.at_tick << ' ' << actor_names[unsigned(w.kind)] << ' ' << w.entry.x << ' ' << w.entry.y << '\n';
    }
    if (p.mission) {
        const auto mission = serialize_mission_document(*p.mission);
        out << "mission 1\n" << mission;
        if (mission.empty() || mission.back() != '\n') out << '\n';
    }
    if (p.skirmish) rts::write(out, *p.skirmish);
    if (p.scene) realm::write(out,*p.scene);
    out << "end\n";
    out.close();
    if (!out) return fail(error, "Could not finish writing the staged file.");
    Project check;
    if (!load_project(path, check, error)) return false;
    return check == p || fail(error, "The staged file did not match its source.");
}

// Only remove files we created in a new sibling directory. Renames stay on
// the same volume, and a failed export never modifies an earlier build.
struct Stage {
    fs::path dir;

    bool create(const fs::path& target, std::string& error) {
        if (target.filename().empty() || target.filename() == "." || target.filename() == "..")
            return fail(error, "Choose a file or folder name.");
        std::error_code ec;
        const auto parent = target.parent_path();
        if (!parent.empty()) fs::create_directories(parent, ec);
        if (ec) return fail(error, "Cannot create parent directory. " + ec.message());
        for (int i = 0; i < 128; ++i) {
            auto candidate = parent / (".sy-stage-" + std::to_string(i));
            if (candidate == target) continue;
            if (fs::create_directory(candidate, ec)) {
                dir = std::move(candidate);
                return true;
            }
            if (ec && ec != std::errc::file_exists) break;
        }
        return fail(error, "Cannot create a staging folder. Check write permissions.");
    }

    ~Stage() {
        if (dir.empty()) return;
        std::error_code ignored;
        for (auto* name : detail::release_files) fs::remove(dir / name, ignored);
        fs::remove(dir / "release.zip", ignored);
        fs::remove(dir, ignored);
    }
};
} // namespace

bool stabilize_actor_ids(Project& p, std::string& error) {
    return prepare_ids(p, nullptr, error);
}

bool allocate_actor_id(Project& p, std::uint32_t& id, std::string& error) {
    return prepare_ids(p, &id, error);
}

bool valid_project_title(std::string_view text) { return valid_title(text); }

bool validate(const Project& p, std::string& error) {
    error.clear();
    if (!valid_title(p.title)) return fail(error, "Use a one-line UTF-8 title of 1 to 128 bytes.");
    if (!valid_size(p) || p.terrain.size() != static_cast<std::size_t>(p.width * p.height))
        return fail(error, "Terrain must match a map of 1 to " + std::to_string(max_map_size) + " cells per side.");
    std::uint32_t last{};
    if (!inspect_ids(p, false, last, error)) return false;
    for (const auto& t : p.terrain)
        if (unsigned(t.tile) >= tile_codes.size() || t.elevation > 7 || t.surface > land::surface_count)
            return fail(error, "Unknown tile type or elevation outside 0 to 7.");
    if (objective_code(p.objective).empty()) return fail(error, "Unknown mission objective.");
    const bool evacuation = p.objective == ObjectiveMode::evacuation;
    if (p.deadline_ticks < 1 || p.deadline_ticks > max_ticks)
        return fail(error, "Mission duration must be 1 tick to 24 hours.");
    // Keep these settings when switching modes in the editor. Generic
    // objectives have no power system, so zero or inactive settings are valid.
    for (int n : {p.charge_ticks, p.transfer_ticks, p.flood_ticks, p.drain_ticks})
        if (n < (evacuation ? 1 : 0) || n > max_ticks)
            return fail(error, evacuation ? "Durations must be 1 tick to 24 hours."
                                          : "Unused durations must be between zero and 24 hours.");
    if (evacuation && p.charge_ticks > p.deadline_ticks)
        return fail(error, "Required charge exceeds the mission duration.");
    if (p.initial_feeds > 7) return fail(error, "Unknown power setting.");
    if (evacuation && p.initial_feeds != charge_and_pump && p.initial_feeds != charge_and_sentry &&
        p.initial_feeds != pump_and_sentry) return fail(error, "Choose exactly two initial circuits.");

    for (std::size_t i = 0; i < actor_count; ++i) {
        const auto& s = p.actor_stats[i];
        const auto defaults = default_actor_stats(static_cast<Actor>(i));
        const auto invalid = [&](const char* message) {
            return fail(error, std::string(actor_names[i]) + message);
        };
        if (s.hp < 1 || s.hp > 10000) return invalid(" health must be 1 to 10000.");
        if (!defaults.speed && s.speed != 0) return invalid(" is stationary and must have zero speed.");
        if (defaults.speed && (s.speed < 1 || s.speed > 128)) return invalid(" speed must be 1 to 128.");
        if (!defaults.period) {
            if (s.range || s.damage || s.period) return invalid(" must have zero range, power and period.");
            continue;
        }
        if (s.range < 1 || s.range > 24) return invalid(" range must be 1 to 24 cells.");
        if (s.damage < 1 || s.damage > 500) return invalid(" damage or repair must be 1 to 500.");
        if (s.period < 1 || s.period > 1200) return invalid(" action period must be 1 to 1200 ticks.");
    }

    const auto on_land = [&p](Cell c) { return p.contains(c) && p.terrain[p.index(c)].tile != Tile::water; };
    std::vector<bool> occupied(p.terrain.size());
    int trains = 0;
    for (const auto& a : p.placements) {
        if (unsigned(a.kind) >= std::size(actor_names)) return fail(error, "Unknown actor type.");
        if (!on_land(a.cell) || occupied[p.index(a.cell)])
            return fail(error, "Actor " + std::to_string(a.id) + " needs its own land cell.");
        occupied[p.index(a.cell)] = true;
        if (a.kind == Actor::train) ++trains;
    }
    if (evacuation && trains != 1) return fail(error, "Evacuation requires exactly one train.");
    if (!evacuation && trains > 1) return fail(error, "At most one train is supported.");
    for (const auto& w : p.waves) {
        if (!on_land(w.entry)) return fail(error, "Wave entries must be on land inside the map.");
        if (w.at_tick < -1 || w.at_tick >= p.deadline_ticks)
            return fail(error, "Waves must use a tick before the deadline, or -1 for a trigger.");
        if (w.kind != Actor::raider && w.kind != Actor::enemy_walker)
            return fail(error, "Waves support raiders and enemy walkers.");
    }
    if (p.scene && !realm::validate(p,*p.scene,error)) return false;
    if (p.skirmish && !rts::validate(p, *p.skirmish, error)) return false;
    return !p.mission || validate_mission_document(p, error);
}

bool load_project(const fs::path& file, Project& project, std::string& error) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    if (!in) return fail(error, "Cannot open the project file.");
    const std::streamoff size = in.tellg();
    if (size <= 0 || size > max_bytes) return fail(error, "Empty or oversized project file.");
    if (size > legacy_max_bytes) {
        // Preserve the older formats' 512 KiB limit before allocating the file buffer.
        in.seekg(0);
        in.imbue(std::locale::classic());
        std::string signature, version;
        if (!(in >> std::setw(16) >> signature >> std::setw(8) >> version) ||
            signature != "SWITCHYARD" || (version != "4" && version != "5" && version != "6"))
            return fail(error, "Only version 4 through 6 projects may exceed 512 KiB.");
    }
    std::string bytes(static_cast<std::size_t>(size), '\0');
    in.seekg(0);
    if (!in.read(bytes.data(), size)) return fail(error, "Incomplete project file.");
    std::istringstream data(std::move(bytes));
    data.imbue(std::locale::classic());
    Project candidate;
    if (!decode(data, candidate, error)) return false;
    project = std::move(candidate);
    return true;
}

bool save_project(const Project& p, const fs::path& file, std::string& error) {
    Stage stage;
    if (!validate(p, error) || !stage.create(file, error)) return false;
    const auto saved = stage.dir / "game.syd";
    if (!write_verified(p, saved, error)) return false;
    std::error_code ec;
    fs::rename(saved, file, ec);
    return !ec || fail(error, "Cannot replace project file. " + ec.message());
}

namespace {
bool has_artwork(const SpriteBank* bank) {
    return bank && std::any_of(bank->begin(), bank->end(), [](auto& slot) { return slot.has_value(); });
}
bool write_guide(const Project& p, const fs::path& dir, std::string& error, bool has_menu, bool has_sprites, bool has_look) {
    std::ofstream json(dir / "manifest.json", std::ios::binary);
    json.imbue(std::locale::classic());
    // Validation already excludes control characters from the title.
    json << "{\n"
         << "  \"format\": \"switchyard-release\",\n"
         << "  \"version\": 1,\n"
         << "  \"title\": " << std::quoted(p.title) << ",\n"
         << "  \"objective\": \"" << (p.scene ? realm::name(p.scene->mode) : p.skirmish ? (p.skirmish->goal.kind ? "scenario" : "headquarters") : objective_code(p.objective)) << "\",\n"
         << (p.mission && !p.skirmish ? "  \"authored_mission\": true,\n" : "")
         << "  \"map_width\": " << p.width << ",\n"
         << "  \"map_height\": " << p.height << ",\n"
         << "  \"platform\": \"windows-x64\",\n"
         << "  \"player\": \"Game.exe\",\n"
         << "  \"content\": \"game.syd\",\n"
         << (has_menu ? "  \"menu\": \"game.symenu\",\n" : "")
         << (has_sprites ? "  \"sprites\": \"game.sysprites\",\n" : "")
         << (has_look ? "  \"look\": \"game.sylook\",\n" : "")
         << "  \"content_version\": " << content_version(p) << ",\n"
         << "  \"ticks_per_second\": " << ticks_per_second << ",\n"
         << "  \"instructions\": \"Play.txt\"\n"
         << "}\n";
    json.close();
    if (!json) return fail(error, "Could not write manifest.json.");

    std::ofstream play(dir / "Play.txt", std::ios::binary);
    play.imbue(std::locale::classic());
    play << std::setprecision(8) << p.title << "\r\n\r\n"
         << "If you received a ZIP, extract it first. Open Game.exe on Windows x64.\r\n"
         << (has_menu ? "Keep game.symenu beside Game.exe. Select a button with the mouse or arrow keys and Enter.\r\n" : "")
         << (has_sprites ? "Keep game.sysprites alongside Game.exe for the custom artwork.\r\n" : "")
         << (has_look ? "Keep game.sylook alongside Game.exe for the authored lighting and materials.\r\n" : "")
         << "Keep game.syd in the same folder. Press Space to pause or resume.\r\n\r\n";
    if (p.scene) {
        play << realm::name(p.scene->mode) << "\r\nClick to move, interact or build. Use Space to end a turn or month. Mouse wheel zooms.\r\n";
        play.close();
        return play.good() || fail(error, "Could not write instructions.");
    }
    if (p.skirmish) {
        play << p.skirmish->factions[0].name << " vs " << p.skirmish->factions[1].name << "\r\n"
             << "Destroy all rival headquarters while protecting yours.\r\n"
             << "Select units with the left mouse button. Right-click to move, attack or harvest ore.\r\n"
             << "Build close to your structures. Keep generators online and queue units at a factory.\r\n"
             << "The opponent gathers ore and pays for its own army. Disrupt its supply lines.\r\n";
        play.close();
        return play.good() || fail(error, "Could not write the skirmish instructions.");
    }
    const auto seconds = p.deadline_ticks / double(ticks_per_second);
    if (p.mission) {
        play << "Mission briefing\r\n";
        if (!p.mission->briefing.empty()) play << p.mission->briefing << "\r\n";
        for (const auto& objective : p.mission->objectives) {
            if (!objective.initially_visible) continue;
            play << "\r\n" << (objective.required ? "Required" : "Optional") << " - " << objective.title << "\r\n";
            if (!objective.description.empty()) play << objective.description << "\r\n";
        }
        play << "\r\nWatch for mission updates during play.\r\n\r\n";
    } else switch (p.objective) {
    case ObjectiveMode::evacuation:
        play << "Evacuation\r\n"
             << "Protect the train for " << seconds
             << " seconds and give it at least " << p.charge_ticks / double(ticks_per_second)
             << " seconds of charge.\r\n"
             << "Choose two circuits. The gantry charges the train, the pumps keep the\r\n"
             << "road dry and the sentry fires on raiders. Stored charge survives a switch.\r\n"
             << "After " << p.flood_ticks / double(ticks_per_second)
             << " seconds without pumps, floodwater can strand wheeled vehicles.\r\n\r\n";
        break;
    case ObjectiveMode::elimination:
        play << "Elimination\r\n"
             << "Defeat all enemies, including reinforcements, within " << seconds << " seconds.\r\n"
             << "Keep at least one mobile unit alive.\r\n\r\n";
        break;
    case ObjectiveMode::survival:
        play << "Survival\r\n"
             << "Keep at least one mobile unit alive for " << seconds << " seconds.\r\n\r\n";
        break;
    }
    play << "Left-click a unit to select it. Right-click the ground to move or an\r\n"
         << "enemy to attack. With the crawler, right-click a friendly unit to repair.\r\n"
         << "Drag with the middle mouse button to pan. Use the wheel to zoom.\r\n";
    play.close();
    return play.good() || fail(error, "Could not write Play.txt.");
}

bool prepare_release(const Project& p, const fs::path& player_exe, const fs::path& destination,
                     Stage& stage, std::string& error, const MenuDocument* custom_menu,
                     const SpriteBank* sprites, const SceneLook* look) {
    if (!validate(p, error) || (custom_menu && !validate_menu(*custom_menu, error)) ||
        (sprites && !validate_sprites(*sprites, error)) || (look && !validate_look(*look, error))) return false;
    if ((p.skirmish||p.scene) && custom_menu && !can_start_game(*custom_menu))
        return fail(error, "Connect a Single player button to your entry screen.");
    std::error_code ec;
    if (fs::exists(destination, ec) || ec) return fail(error, "Choose a new release destination.");
    if (!fs::is_regular_file(player_exe, ec)) return fail(error, "Cannot find the Player executable.");
    if (!stage.create(destination, error)) return false;
    const auto game = stage.dir / "Game.exe";
    if (!fs::copy_file(player_exe, game, ec)) return fail(error, "Cannot copy Player. " + ec.message());
    {
        std::ifstream copied(game, std::ios::binary);
        char prefix[2]{};
        if (!copied.read(prefix, 2)) return fail(error, "The copied Player is empty or unreadable.");
#ifdef _WIN32
        if (prefix[0] != 'M' || prefix[1] != 'Z') return fail(error, "Expected a Windows Player executable.");
#endif
    }
    return write_verified(p, stage.dir / "game.syd", error) &&
           (!custom_menu || save_menu(stage.dir / "game.symenu", *custom_menu, error)) &&
           (!has_artwork(sprites) || save_sprites(stage.dir / "game.sysprites", *sprites, error)) &&
           (!look || save_look(stage.dir / "game.sylook", *look, error)) &&
           write_guide(p, stage.dir, error, custom_menu != nullptr, has_artwork(sprites), look != nullptr);
}
} // namespace

bool export_game(const Project& p, const fs::path& player_exe, const fs::path& destination,
                 std::string& error, const MenuDocument* custom_menu, const SpriteBank* sprites, const SceneLook* look) {
    Stage stage;
    if (!prepare_release(p, player_exe, destination, stage, error, custom_menu, sprites, look)) return false;
    std::error_code ec;
#ifdef _WIN32
    ec = detail::publish_new(stage.dir, destination);
#else
    fs::rename(stage.dir, destination, ec);
#endif
    if (ec) return fail(error, "Cannot publish the release folder. " + ec.message());
    stage.dir.clear();
    return true;
}

bool export_zip(const Project& p, const fs::path& player_exe, const fs::path& destination_zip,
                std::string& error, const MenuDocument* custom_menu, const SpriteBank* sprites, const SceneLook* look) {
    Stage stage;
    if (!prepare_release(p, player_exe, destination_zip, stage, error, custom_menu, sprites, look)) return false;
    const auto archive = stage.dir / "release.zip";
    if (!detail::write_release_zip(stage.dir, archive, error, custom_menu != nullptr, has_artwork(sprites), look != nullptr)) return false;
    std::error_code ec;
    if (fs::exists(destination_zip, ec) || ec) return fail(error, "Choose a new ZIP filename.");
#ifdef _WIN32
    ec = detail::publish_new(archive, destination_zip);
#else
    fs::rename(archive, destination_zip, ec);
#endif
    return !ec || fail(error, "Cannot publish the archive. " + ec.message());
}

} // namespace sy
