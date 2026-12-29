#include "sim.hpp"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace sy {
namespace {

namespace fs = std::filesystem;
constexpr std::string_view magic = "SWITCHYARD-SAVE-3\n";
constexpr std::string_view modes_magic = "SWITCHYARD-SAVE-4\n";
constexpr std::string_view ids_magic = "SWITCHYARD-SAVE-5\n";
constexpr std::string_view routes_magic = "SWITCHYARD-SAVE-6\n";
// Includes a complete, bounded visual mission document and a full input log.
constexpr std::size_t max_save = 4 * 1024 * 1024;

void require(bool ok, const char* why = "Invalid or incomplete session data.") {
    if (!ok) throw std::runtime_error(why);
}

void require_plain_session(const Session& game) {
    require(!game.has_campaign_rules(),
            "Standalone saves and replays omit authored objectives. "
            "Use the campaign checkpoint to resume at the start of the mission.");
}

// Explicit little-endian words. No pointers, native structs or floating point.
struct Writer {
    std::string bytes;
    void put(std::uint32_t v) {
        for (int shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<char>((v >> shift) & 255u));
    }
    void cell(Cell p) { put(p.x); put(p.y); }
};

struct Reader {
    std::string_view bytes;
    std::uint32_t get() {
        require(bytes.size() >= 4);
        std::uint32_t v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<std::uint32_t>(static_cast<unsigned char>(bytes[i])) << (8 * i);
        bytes.remove_prefix(4);
        return v;
    }
    int bounded(int upper) {
        const auto v = get();
        require(upper >= 0 && v <= static_cast<std::uint32_t>(upper));
        return static_cast<int>(v);
    }
    Cell cell(const Project& p) { return {bounded(p.width - 1), bounded(p.height - 1)}; }
};

bool extended_format(const Project& p) {
    return p.mission || p.id_high_water || (!p.waves.empty() && p.waves.front().id);
}

bool route_format(const Project& p) {
    return p.mission && !p.mission->routes.empty();
}

// Bind to every source field, including actor IDs and wave ordering. On load
// this portion is compared byte-for-byte, never parsed as a new map.
std::string identity(const Project& p) {
    // Keep legacy formats and their replay checksums byte-for-byte.
    const bool classic = p.objective == ObjectiveMode::evacuation;
    const bool extended = extended_format(p);
    Writer out{std::string(route_format(p) ? routes_magic :
                           extended ? ids_magic : (classic ? magic : modes_magic))};
    if (!classic || extended) out.put(static_cast<unsigned>(p.objective));
    if (extended) {
        out.put(p.id_high_water);
        out.put(p.mission.has_value());
        if (p.mission) {
            const auto document = serialize_mission_document(*p.mission);
            out.put(static_cast<std::uint32_t>(document.size()));
            out.bytes += document;
        }
    }
    out.put(static_cast<std::uint32_t>(p.title.size()));
    out.bytes += p.title;
    for (int n : {p.width, p.height, p.deadline_ticks, p.charge_ticks, p.transfer_ticks,
                  p.flood_ticks, p.drain_ticks}) out.put(n);
    out.put(p.initial_feeds);
    for (const auto& profile : p.actor_stats) {
        out.put(profile.hp);
        out.put(profile.speed);
        out.put(profile.range);
        out.put(profile.damage);
        out.put(profile.period);
    }
    for (auto t : p.terrain) {
        out.put(static_cast<unsigned>(t.tile));
        out.put(t.elevation);
        out.put(t.low_road);
    }
    out.put(static_cast<std::uint32_t>(p.placements.size()));
    for (auto a : p.placements) {
        out.put(a.id);
        out.put(static_cast<unsigned>(a.kind));
        out.cell(a.cell);
    }
    out.put(static_cast<std::uint32_t>(p.waves.size()));
    for (auto w : p.waves) {
        out.put(w.at_tick);
        out.put(static_cast<unsigned>(w.kind));
        out.cell(w.entry);
        if (extended) out.put(w.id);
    }
    return std::move(out.bytes);
}

// FNV-1a catches accidental damage. The parser also checks bounds and
// invariants independently of this checksum.
std::uint32_t checksum(std::string_view bytes, std::uint32_t value = 2166136261u) {
    for (unsigned char c : bytes) value = (value ^ c) * 16777619u;
    return value;
}

std::string read_file(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    require(in.good(), "Could not open the saved game.");
    const std::streamoff n = in.tellg();
    require(n > 0 && n <= static_cast<std::streamoff>(max_save), "Invalid saved game size.");
    std::string data(static_cast<std::size_t>(n), '\0');
    in.seekg(0);
    require(in.read(data.data(), n).good(), "Could not read the complete saved game.");
    return data;
}

struct Staging {
    fs::path dir;
    ~Staging() {
        if (dir.empty()) return;
        std::error_code ignored;
        fs::remove(dir / "session.tmp", ignored);
        fs::remove(dir, ignored);
    }
};

void write_file(const fs::path& file, const std::string& data) {
    require(!file.filename().empty(), "Choose an output filename.");
    require(data.size() <= max_save, "Session exceeds the file size limit.");
    const auto parent = file.parent_path();
    if (!parent.empty()) fs::create_directories(parent);
    Staging stage;
    for (int i = 0; i < 128; ++i) {
        auto dir = parent / (".sy-save-" + std::to_string(i));
        if (dir != file && fs::create_directory(dir)) {
            stage.dir = std::move(dir);
            break;
        }
    }
    require(!stage.dir.empty(), "No staging folder available.");
    const auto path = stage.dir / "session.tmp";
    std::ofstream out(path, std::ios::binary);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.close();
    require(out.good() && read_file(path) == data, "Could not verify the staged file.");
    fs::rename(path, file);
}

void check_input(const RecordedOrder& cmd, const Project& p, int previous, int limit) {
    require(cmd.tick >= previous && cmd.tick <= limit, "Replay orders are out of sequence.");
    if (cmd.type == OrderType::feeds) {
        require(p.objective == ObjectiveMode::evacuation, "Power orders require an evacuation mission.");
        require(!cmd.actor && (cmd.target == charge_and_sentry || cmd.target == charge_and_pump ||
                               cmd.target == pump_and_sentry));
    } else if (cmd.type == OrderType::release_wave) {
        require(!cmd.actor && cmd.target && std::any_of(p.waves.begin(), p.waves.end(), [&](const Wave& wave) {
            return wave.at_tick == -1 && wave.id == cmd.target;
        }), "Unknown dormant wave in recording.");
    } else {
        require(cmd.actor != 0);
        if (cmd.type == OrderType::attack || cmd.type == OrderType::repair)
            require(cmd.target != 0 && cmd.target != cmd.actor);
        else
            require(!cmd.target);
    }
    require(cmd.type == OrderType::move ? p.contains(cmd.destination) : cmd.destination == Cell{});
}

} // namespace

std::uint32_t Session::project_checksum(const Project& p) {
    return checksum(identity(p));
}

std::string Session::encode_frame() const {
    Writer out{};
    const auto& f = frame_;
    out.put(f.tick);
    out.put(f.charge);
    out.put(f.feeds);
    out.put(f.target_feeds);
    out.put(f.transfer_remaining);
    out.put(f.flooded);
    out.put(f.road_remaining);
    out.put(static_cast<unsigned>(f.outcome));
    if (extended_format(project_)) {
        out.put(static_cast<unsigned>(activations_.size()));
        for (const auto& active : activations_) {
            out.put(active.id);
            out.put(active.at_tick);
        }
    }
    if (f.mission) {
        const auto& m = *f.mission;
        for (auto status : m.objectives) out.put(static_cast<unsigned>(status));
        for (auto n : m.held) out.put(n);
        for (auto flag : m.fired) out.put(flag);
        for (auto flag : m.blocked) out.put(flag);
        out.put(m.message_trigger);
        out.put(m.message_action);
        out.put(m.message_tick);
        if (route_format(project_)) {
            out.put(static_cast<unsigned>(m.route_orders.size()));
            for (const auto& order : m.route_orders) {
                out.put(order.actor);
                out.put(order.route);
                out.put(order.waypoint);
                out.put(order.radius);
                out.put(order.finished);
            }
        }
    }
    out.put(static_cast<unsigned>(next_wave_));
    for (std::size_t i = 0; i < f.units.size(); ++i) {
        const auto& u = f.units[i];
        const auto& o = orders_[i];
        out.cell(u.cell);
        out.put(u.x256);
        out.put(u.y256);
        out.put(u.hp);
        out.put(u.facing);
        out.put(u.stalled);
        out.put(static_cast<unsigned>(o.action));
        out.cell(o.goal);
        out.put(o.target);
        out.put(o.transit.has_value());
        if (o.transit) out.cell(*o.transit);
        out.put(o.retry);
        out.put(o.cooldown);
    }
    for (const auto* events : {&f.events, &pending_}) {
        out.put(static_cast<unsigned>(events->size()));
        for (auto e : *events) {
            out.put(e.tick);
            out.put(static_cast<unsigned>(e.kind));
            out.cell(e.cell);
            out.put(e.actor);
        }
    }
    out.put(recording_full_);
    out.put(static_cast<unsigned>(inputs_.size()));
    for (const auto& cmd : inputs_) {
        out.put(cmd.tick);
        out.put(static_cast<unsigned>(cmd.type));
        out.put(cmd.actor);
        out.put(cmd.target);
        out.cell(cmd.destination);
    }
    return std::move(out.bytes);
}

std::string Session::encode_save() const {
    Writer out{identity(project_)};
    out.bytes += encode_frame();
    out.put(checksum(out.bytes));
    return std::move(out.bytes);
}

// This runs only on a pristine, disposable session. IDs, actor types, maximum
// HP, train index, wave order and the next ID are reconstructed from sources.
void Session::decode_save(std::string_view bytes) {
    const auto& p = project_;
    auto& f = frame_;
    require(bytes.starts_with(magic) || bytes.starts_with(modes_magic) ||
            bytes.starts_with(ids_magic) || bytes.starts_with(routes_magic),
            "Unrecognised saved game or unsupported save version.");
    require(bytes.size() >= magic.size() + 4);
    Reader trailer{bytes.substr(bytes.size() - 4)};
    bytes.remove_suffix(4);
    require(checksum(bytes) == trailer.get(), "The saved game is damaged.");
    const auto prefix = identity(p);
    require(bytes.starts_with(prefix), "This save belongs to a different game or project revision.");
    Reader in{bytes.substr(prefix.size())};
    f.tick = in.bounded(p.deadline_ticks);
    const bool evacuating = p.objective == ObjectiveMode::evacuation;
    f.charge = in.bounded(evacuating ? std::min(f.tick, p.charge_ticks) : 0);
    f.feeds = static_cast<std::uint8_t>(in.bounded(evacuating ? 7 : 0));
    f.target_feeds = static_cast<std::uint8_t>(in.bounded(evacuating ? 7 : 0));
    f.transfer_remaining = in.bounded(evacuating ? p.transfer_ticks : 0);
    f.flooded = in.bounded(evacuating ? 1 : 0) != 0;
    f.road_remaining = in.bounded(evacuating ? (f.flooded ? p.drain_ticks : p.flood_ticks) : 0);
    if (evacuating) {
        require(f.target_feeds == charge_and_pump || f.target_feeds == charge_and_sentry ||
                f.target_feeds == pump_and_sentry);
        require(f.transfer_remaining ? ((f.feeds == 1 || f.feeds == 2 || f.feeds == 4) &&
                                         (f.feeds & f.target_feeds)) : f.feeds == f.target_feeds);
        const bool pumping = (f.feeds & bit(Load::pump)) != 0;
        require((f.road_remaining > 0) == (pumping == f.flooded));
    }
    f.outcome = static_cast<Outcome>(in.bounded(static_cast<int>(Outcome::destroyed)));
    if (extended_format(p)) {
        const int released = in.bounded(static_cast<int>(p.waves.size() - waves_.size()));
        for (int i = 0; i < released; ++i) {
            const auto id = in.get();
            const auto tick = in.bounded(f.tick + 1);
            require(schedule_wave(id, tick), "Invalid or duplicate reinforcement activation.");
        }
    }
    if (f.mission) {
        auto& m = *f.mission;
        for (auto& status : m.objectives)
            status = static_cast<MissionObjectiveStatus>(in.bounded(static_cast<int>(MissionObjectiveStatus::failed)));
        for (auto& n : m.held) n = in.bounded(f.tick);
        for (auto& flag : m.fired) flag = static_cast<std::uint8_t>(in.bounded(1));
        for (auto& flag : m.blocked) flag = static_cast<std::uint8_t>(in.bounded(1));
        for (std::size_t i = 0; i < m.held.size(); ++i) {
            const auto limit = p.mission->triggers[i].hold_ticks;
            require(m.fired[i] ? m.held[i] == limit : (m.held[i] == 0 || m.held[i] < limit),
                    "Saved mission hold timer does not match trigger state.");
        }
        m.message_trigger = in.get();
        m.message_action = in.get();
        m.message_tick = in.bounded(f.tick);
        if (m.message_trigger) {
            require(m.message_tick && current_mission_message(*p.mission, m), "Invalid saved mission notice.");
            const auto& triggers = p.mission->triggers;
            const auto trigger = std::find_if(triggers.begin(), triggers.end(),
                [&](const MissionTrigger& t) { return t.id == m.message_trigger; });
            require(trigger != triggers.end() && m.fired[trigger - triggers.begin()],
                    "Saved notice belongs to an inactive trigger.");
        } else require(!m.message_tick && !m.message_action);
        if (route_format(p)) {
            const int count = in.bounded(mission_max_squads * mission_max_squad_members);
            for (int i = 0; i < count; ++i) {
                MissionRouteOrder order;
                order.actor = in.get();
                order.route = in.get();
                order.waypoint = in.get();
                order.radius = in.bounded(squad_radius(mission_max_squad_members));
                order.finished = in.bounded(1) != 0;
                const auto* path = scripted_route(order.route);
                require(order.actor && (m.route_orders.empty() || m.route_orders.back().actor < order.actor),
                        "Saved patrol orders must be unique and sorted by actor ID.");
                require(path && order.waypoint < path->points.size() &&
                        (!order.finished || (!path->loop && order.waypoint + 1 == path->points.size())),
                        "Invalid saved patrol waypoint or completion.");
                const auto assigned = [&](const MissionSquad& squad) {
                    if (order.radius != squad_radius(squad.members.size()) ||
                        std::ranges::find(squad.members, order.actor) == squad.members.end()) return false;
                    for (std::size_t j = 0; j < m.fired.size(); ++j) {
                        if (!m.fired[j]) continue;
                        for (const auto& action : p.mission->triggers[j].actions)
                            if (action.kind == MissionActionKind::assign_route && action.target == squad.id &&
                                action.argument == order.route) return true;
                    }
                    return false;
                };
                require(std::ranges::any_of(p.mission->squads, assigned), "Unassigned saved patrol.");
                m.route_orders.push_back(order);
            }
        }
        if (!f.tick) require(m == initial_mission_state(*p.mission), "Invalid opening mission state.");
        rebuild_visual_blocks();
    }
    const auto arrived = static_cast<std::size_t>(in.bounded(static_cast<int>(waves_.size())));
    require(arrived >= next_wave_);
    for (; next_wave_ < arrived; ++next_wave_) {
        const auto& wave = waves_[next_wave_];
        require(wave.at_tick <= f.tick);
        spawn({wave.id, wave.kind, wave.entry});
    }
    if (f.mission) {
        for (const auto& order : f.mission->route_orders)
            require((!order.waypoint && !order.finished) || find(order.actor) != f.units.size(),
                    "An unspawned reinforcement cannot have made patrol progress.");
    }
    std::vector<bool> used(p.terrain.size());
    const auto claim = [&](Cell cell) {
        const auto idx = p.index(cell);
        require(!used[idx] && p.terrain[idx].tile != Tile::water);
        used[idx] = true;
    };
    for (std::size_t i = 0; i < f.units.size(); ++i) {
        auto& u = f.units[i];
        auto& o = orders_[i];
        const Cell initial = u.cell;
        u.cell = in.cell(p);
        u.x256 = in.bounded((p.width - 1) * 256);
        u.y256 = in.bounded((p.height - 1) * 256);
        u.hp = in.bounded(u.max_hp);
        u.facing = in.bounded(7);
        u.stalled = in.bounded(1) != 0;
        o.action = static_cast<Action>(in.bounded(static_cast<int>(Action::repair)));
        o.goal = in.cell(p);
        o.target = in.get();
        require(o.target < next_id_);
        if (in.bounded(1)) o.transit = in.cell(p);
        o.retry = in.bounded(ticks_per_second / 2);
        o.cooldown = in.bounded(p.stats(u.kind).period);
        require(valid_unit_state(i, initial), "Invalid saved unit or order.");
        if (const auto* order = scripted_order(u.id); order && u.hp) {
            require(o.action == Action::idle, "Conflicting player order and patrol.");
            if (order->finished) {
                const auto station = scripted_route(order->route)->points.back();
                const int dx = u.cell.x - station.x, dy = u.cell.y - station.y;
                require(!o.transit && dx * dx + dy * dy <= order->radius * order->radius,
                        "Patrol is away from its completed station.");
            }
        }
        const auto to = o.transit.value_or(u.cell);
        const auto on_edge = [](int from, int dest, int x) {
            return std::abs(from - dest) <= 1 && x >= std::min(from, dest) * 256 &&
                   x <= std::max(from, dest) * 256;
        };
        require(on_edge(u.cell.x, to.x, u.x256) && on_edge(u.cell.y, to.y, u.y256));
        if (o.transit) {
            // A reserved destination becomes the origin as soon as both axes
            // finish. A diagonal must advance each axis by the same distance.
            const auto dx = std::abs(u.x256 - u.cell.x * 256);
            const auto dy = std::abs(u.y256 - u.cell.y * 256);
            require(std::max(dx, dy) > 0 && std::max(dx, dy) < 256);
            if (to.x != u.cell.x && to.y != u.cell.y) require(dx == dy);
        }
        if (u.hp) {
            claim(u.cell);
            if (o.transit) claim(*o.transit);
        }
    }
    if (f.mission) {
        auto expected = f.tick >= p.deadline_ticks ? Outcome::not_charged : Outcome::playing;
        const auto& m = *f.mission;
        for (std::size_t i = 0; i < m.fired.size(); ++i) {
            if (!m.fired[i]) continue;
            require(f.tick > 0);
            for (const auto& action : p.mission->triggers[i].actions) {
                if (action.kind == MissionActionKind::victory) expected = Outcome::departed;
                if (action.kind == MissionActionKind::defeat) expected = Outcome::destroyed;
            }
        }
        require(f.outcome == expected, "Saved outcome does not match visual mission progress.");
    } else require(f.outcome == objective_result(), "Saved outcome does not match mission objectives.");
    for (auto* events : {&f.events, &pending_}) {
        events->clear();
        const int notices = (p.mission ? mission_max_triggers * (1 + mission_max_actions) : 0)
                          + (route_format(p) ? mission_max_squads * mission_max_squad_members : 0);
        const int count = in.bounded(events == &pending_ ? 1 : 3 * static_cast<int>(f.units.size()) + 5 + notices);
        for (int i = 0; i < count; ++i) {
            Event e;
            e.tick = in.bounded(f.tick);
            e.kind = static_cast<EventKind>(in.bounded(static_cast<int>(
                route_format(p) ? EventKind::mission_route_finished :
                p.mission ? EventKind::mission_message : EventKind::outcome)));
            e.cell = in.cell(p);
            e.actor = in.get();
            require(e.tick >= f.tick - 1);
            const auto matches = [&](const auto& entry) { return entry.id == e.actor; };
            if (e.kind == EventKind::mission_objective)
                require(std::any_of(p.mission->objectives.begin(), p.mission->objectives.end(), matches));
            else if (e.kind == EventKind::mission_trigger || e.kind == EventKind::mission_message)
                require(std::any_of(p.mission->triggers.begin(), p.mission->triggers.end(), matches));
            else if (e.kind == EventKind::mission_route_finished)
                require(find(e.actor) < f.units.size() &&
                        std::ranges::any_of(p.mission->routes, [&](const MissionRoute& path) {
                            return !path.loop && e.cell == path.points.back();
                        }), "Invalid patrol arrival event.");
            else require(e.actor < next_id_);
            if (!evacuating) require(e.kind >= EventKind::wave);
            if (events == &pending_) require(e.kind == EventKind::transfer_started);
            events->push_back(e);
        }
    }
    recording_full_ = in.bounded(1) != 0;
    const int input_count = in.bounded(max_inputs);
    require(!recording_full_ || input_count == max_inputs);
    for (int i = 0; i < input_count; ++i) {
        RecordedOrder cmd;
        cmd.tick = in.bounded(f.tick);
        cmd.type = static_cast<OrderType>(in.bounded(static_cast<int>(OrderType::release_wave)));
        cmd.actor = in.get();
        cmd.target = in.get();
        cmd.destination = in.cell(p);
        check_input(cmd, p, i ? inputs_.back().tick : 0, f.tick);
        inputs_.push_back(cmd);
    }
    require(in.bytes.empty());
}

bool Session::save(const fs::path& file, std::string& error) const {
    error.clear();
    try {
        require_plain_session(*this);
        write_file(file, encode_save());
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool Session::load(const fs::path& file, std::string& error) {
    error.clear();
    try {
        require_plain_session(*this);
        Session restored(project_);
        restored.decode_save(read_file(file));
        *this = std::move(restored);
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

std::uint32_t Session::state_checksum() const {
    // Continue the checksum from the immutable project prefix. This produces
    // the save trailer exactly, without serializing the terrain every tick.
    return checksum(encode_frame(), project_checksum_);
}

bool Session::write_replay(const fs::path& file, std::string& error) const {
    error.clear();
    try {
        require_plain_session(*this);
        require(!recording_full_, "The replay exceeded 16,384 orders. You can still save the game.");
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << "SWITCHYARD-REPLAY 1\nproject " << project_checksum_
            << "\nticks " << frame_.tick << "\norders " << inputs_.size() << '\n';
        for (const auto& cmd : inputs_) {
            out << cmd.tick << ' ';
            switch (cmd.type) {
            case OrderType::feeds:  out << "feeds " << cmd.target; break;
            case OrderType::stop:   out << "stop " << cmd.actor; break;
            case OrderType::release_wave: out << "release " << cmd.target; break;
            case OrderType::attack: out << "attack " << cmd.actor << ' ' << cmd.target; break;
            case OrderType::repair: out << "repair " << cmd.actor << ' ' << cmd.target; break;
            case OrderType::move:
                out << "move " << cmd.actor << ' ' << cmd.destination.x << ' ' << cmd.destination.y;
                break;
            }
            out << '\n';
        }
        out << "checksum " << state_checksum() << '\n';
        require(out.good(), "Could not encode replay.");
        write_file(file, out.str());
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool Session::read_replay(const fs::path& file, Replay& out, std::string& error) const {
    error.clear();
    try {
        require_plain_session(*this);
        std::istringstream in(read_file(file));
        in.imbue(std::locale::classic());
        std::string token;
        int version{}, count{};
        std::uint32_t project{};
        Replay tape;
        require((in >> token >> version) && token == "SWITCHYARD-REPLAY" && version == 1,
                "Unknown replay format or version.");
        require((in >> token >> project) && token == "project" && project == project_checksum_,
                "Replay belongs to a different game or project revision.");
        require((in >> token >> tape.end_tick) && token == "ticks" &&
                tape.end_tick >= 0 && tape.end_tick <= project_.deadline_ticks, "Invalid replay duration.");
        require((in >> token >> count) && token == "orders" && count >= 0 && count <= max_inputs,
                "Invalid replay length.");
        for (int i = 0; i < count; ++i) {
            RecordedOrder cmd;
            in >> cmd.tick >> token;
            if (token == "feeds") {
                cmd.type = OrderType::feeds;
                in >> cmd.target;
            } else if (token == "move") {
                cmd.type = OrderType::move;
                in >> cmd.actor >> cmd.destination.x >> cmd.destination.y;
            } else if (token == "attack" || token == "repair") {
                cmd.type = token == "attack" ? OrderType::attack : OrderType::repair;
                in >> cmd.actor >> cmd.target;
            } else if (token == "stop") {
                cmd.type = OrderType::stop;
                in >> cmd.actor;
            } else if (token == "release") {
                cmd.type = OrderType::release_wave;
                in >> cmd.target;
            } else {
                throw std::runtime_error("Unknown replay order.");
            }
            require(!in.fail(), "Incomplete replay order.");
            check_input(cmd, project_, i ? tape.inputs.back().tick : 0, tape.end_tick);
            tape.inputs.push_back(cmd);
        }
        require((in >> token >> tape.expected_checksum) && token == "checksum" && !(in >> token),
                "Missing replay checksum or unexpected trailing data.");
        out = std::move(tape);
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool Session::replay(const fs::path& file, std::string& error) {
    Replay tape;
    if (!read_replay(file, tape, error)) return false;
    Session played(project_);
    std::size_t next = 0;
    for (;;) {
        const int tick = played.frame_.tick;
        while (next < tape.inputs.size() && tape.inputs[next].tick == tick) {
            if (!played.apply(tape.inputs[next++])) {
                error = "Rejected replay order at tick " + std::to_string(tick);
                return false;
            }
        }
        if (tick == tape.end_tick) break;
        if (played.frame_.outcome != Outcome::playing) {
            error = "Mission ended earlier than the replay.";
            return false;
        }
        played.step();
    }
    if (played.state_checksum() != tape.expected_checksum) {
        error = "Replayed state differs from the recording.";
        return false;
    }
    *this = std::move(played);
    return true;
}

} // namespace sy
