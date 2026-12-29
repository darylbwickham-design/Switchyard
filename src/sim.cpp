#include "sim.hpp"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <limits>
#include <queue>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace sy {
namespace {

constexpr bool ally(Actor k) {
    return k == Actor::walker || k == Actor::crawler || k == Actor::scout;
}
constexpr bool hostile(Actor k) {
    return k == Actor::raider || k == Actor::enemy_walker;
}
constexpr bool wheeled(Actor k) {
    return k == Actor::raider || k == Actor::scout || k == Actor::crawler;
}
constexpr bool valid_pair(std::uint8_t feeds) {
    return feeds == charge_and_pump || feeds == charge_and_sentry || feeds == pump_and_sentry;
}

constexpr int distance2(Cell a, Cell b) {
    const int x = a.x - b.x, y = a.y - b.y;
    return x * x + y * y;
}

constexpr int octile(int x, int y) {
    return 10 * std::max(x, y) + 4 * std::min(x, y);
}

int facing(Cell from, Cell to) {
    const int x = to.x - from.x, y = to.y - from.y;
    if (2 * std::abs(y) < std::abs(x)) return x > 0 ? 0 : 4;
    if (2 * std::abs(x) < std::abs(y)) return y > 0 ? 2 : 6;
    if (x > 0) return y > 0 ? 1 : 7;
    return y > 0 ? 3 : 5;
}

// Each timer counts continuous intervals. Switching between pairs that
// share a powered pump must not restart a drain already in progress.
void sync_road(const Project& p, Snapshot& f) {
    const bool pumping = (f.feeds & bit(Load::pump)) != 0;
    if (pumping != f.flooded) f.road_remaining = 0;
    else if (!f.road_remaining) f.road_remaining = pumping ? p.drain_ticks : p.flood_ticks;
}

} // namespace

int action_range(Actor actor) noexcept { return default_actor_stats(actor).range; }
int action_range(const Project& project, Actor actor) noexcept {
    return static_cast<std::size_t>(actor) < actor_count ? project.stats(actor).range : 0;
}

Session::Session(Project project) : project_(std::move(project)) {
    const auto& p = project_;
    const bool evacuating = p.objective == ObjectiveMode::evacuation;
    if (p.width < 1 || p.height < 1 || p.width > max_map_size || p.height > max_map_size ||
        p.terrain.size() != static_cast<std::size_t>(p.width * p.height) ||
        p.placements.size() > max_placements ||
        p.objective > ObjectiveMode::survival || p.deadline_ticks < 1 ||
        (evacuating && (!valid_pair(p.initial_feeds) || p.charge_ticks < 1 ||
                        p.transfer_ticks < 1 || p.flood_ticks < 1 || p.drain_ticks < 1)))
        throw std::invalid_argument("Invalid session map or rules");
    for (std::size_t i = 0; i < actor_count; ++i)
        if (!valid_actor_stats(static_cast<Actor>(i), p.actor_stats[i]))
            throw std::invalid_argument("Invalid actor profile");
    if (evacuating) {
        frame_.target_feeds = frame_.feeds = p.initial_feeds;
        sync_road(p, frame_);
    }
    auto spawns = p.placements;
    std::sort(spawns.begin(), spawns.end(), [](auto a, auto b) { return a.id < b.id; });
    train_ = spawns.size();
    for (auto a : spawns) {
        if (a.id < next_id_ || a.id > 1'000'000'000u || !p.contains(a.cell) ||
            static_cast<std::size_t>(a.kind) >= actor_count)
            throw std::invalid_argument("Invalid session placement ID or cell");
        if (a.kind == Actor::train) {
            if (train_ != spawns.size()) throw std::invalid_argument("Multiple trains");
            train_ = frame_.units.size();
        }
        spawn(a);
    }
    if (evacuating && train_ == spawns.size()) throw std::invalid_argument("Missing train");
    if (p.id_high_water > max_actor_id || (p.id_high_water && next_id_ - 1 > p.id_high_water))
        throw std::invalid_argument("Invalid reserved actor IDs");
    waves_ = p.waves;
    const bool explicit_ids = p.id_high_water || (!waves_.empty() && waves_.front().id);
    std::set<std::uint32_t> wave_ids;
    for (const auto& wave : waves_) {
        if (!hostile(wave.kind) || !p.contains(wave.entry) || wave.at_tick < (wave.id ? -1 : 0))
            throw std::invalid_argument("Invalid reinforcement");
        if (bool(wave.id) != explicit_ids || wave.id > max_actor_id ||
            (p.id_high_water && wave.id > p.id_high_water) ||
            (wave.id && (find(wave.id) != frame_.units.size() || !wave_ids.insert(wave.id).second)))
            throw std::invalid_argument("Invalid, mixed or duplicate reinforcement IDs");
    }
    std::erase_if(waves_, [](const Wave& wave) { return wave.at_tick == -1; });
    std::stable_sort(waves_.begin(), waves_.end(),
                     [](auto a, auto b) { return a.at_tick < b.at_tick; });
    if (!explicit_ids) {
        auto legacy_id = next_id_;
        for (auto& wave : waves_) wave.id = legacy_id++;
    }
    if (p.mission) {
        std::string error;
        if (!validate_mission_document(p, error)) throw std::invalid_argument(error);
        frame_.mission = initial_mission_state(*p.mission);
        campaign_cells_.assign(p.terrain.size(), 0);
    }
    reinforcements(); // include authored tick-zero arrivals in the opening snapshot
    project_checksum_ = project_checksum(p);
    if (p.width > 64 || p.height > 64) {
        columns_.resize(p.width);
        rows_.resize(p.height);
        const auto include = [](LandSpan& span, int coordinate) {
            span.low = std::min(span.low, coordinate);
            span.high = std::max(span.high, coordinate);
        };
        for (int y = 0; y < p.height; ++y) {
            for (int x = 0; x < p.width; ++x) {
                if (p.terrain[p.index({x, y})].tile == Tile::water) continue;
                include(columns_[x], y);
                include(rows_[y], x);
            }
        }
    }
}

void Session::spawn(Placement p) {
    const int hp = project_.stats(p.kind).hp;
    const Unit unit{p.id, p.kind, p.cell, p.cell.x * 256, p.cell.y * 256,
                    hp, hp, hostile(p.kind) ? 4 : 0, false};
    if (p.id >= next_id_) {
        frame_.units.push_back(unit);
        orders_.emplace_back();
        next_id_ = p.id + 1;
        return;
    }
    // A reserved reinforcement can arrive after an actor with a higher ID.
    // Keep orders attached to their actors, including in-flight reservations.
    auto& units = frame_.units;
    const auto at = std::lower_bound(units.begin(), units.end(), p.id,
        [](const Unit& item, auto id) { return item.id < id; });
    const auto offset = at - units.begin();
    if (static_cast<std::size_t>(offset) <= train_) ++train_;
    units.insert(at, unit);
    orders_.emplace(orders_.begin() + offset);
}

std::size_t Session::find(std::uint32_t id) const {
    const auto& v = frame_.units;
    const auto it = std::lower_bound(v.begin(), v.end(), id, [](const Unit& u, auto key) {
        return u.id < key;
    });
    return it == v.end() || it->id != id || !it->hp ? v.size() :
           static_cast<std::size_t>(it - v.begin());
}

bool Session::valid_unit_state(std::size_t i, Cell initial) const {
    const auto& v = frame_.units;
    const auto& u = v[i];
    const auto& o = orders_[i];
    const auto& profile = project_.stats(u.kind);
    if (!profile.speed && (u.cell != initial || o.transit || u.stalled)) return false;
    if (u.hp && (u.stalled != blocked(u.cell, u.kind) ||
                 (o.transit && (u.stalled || blocked(*o.transit, u.kind))))) return false;
    if (o.action == Action::idle) return true;
    if (!ally(u.kind)) return false;
    if (o.action == Action::move) return true;
    // A target may have died on the very last tick, before its followers
    // have had a chance to cancel their orders. Its identity must still exist.
    const auto it = std::lower_bound(v.begin(), v.end(), o.target, [](const Unit& item, auto id) {
        return item.id < id;
    });
    if (it == v.end() || it->id != o.target || it->id == u.id) return false;
    if (o.action == Action::attack) return u.kind != Actor::crawler && hostile(it->kind);
    return u.kind == Actor::crawler && (ally(it->kind) || it->kind == Actor::train);
}

void Session::record(RecordedOrder order) {
    if (inputs_.size() < max_inputs) inputs_.push_back(order);
    else recording_full_ = true; // gameplay and checkpoints still work
}

bool Session::apply(const RecordedOrder& input) {
    if (frame_.tick != input.tick) return false;
    switch (input.type) {
    case OrderType::feeds:
        return input.target <= 7 && set_feeds(static_cast<std::uint8_t>(input.target));
    case OrderType::move:   return move(input.actor, input.destination);
    case OrderType::attack: return attack(input.actor, input.target);
    case OrderType::repair: return repair(input.actor, input.target);
    case OrderType::stop:   return stop(input.actor);
    case OrderType::release_wave: return release_wave(input.target);
    }
    return false;
}

bool Session::set_feeds(std::uint8_t feeds) {
    auto& f = frame_;
    if (project_.objective != ObjectiveMode::evacuation ||
        f.outcome != Outcome::playing || f.transfer_remaining ||
        !valid_pair(feeds) || feeds == f.feeds) return false;
    f.feeds &= feeds;
    f.target_feeds = feeds;
    f.transfer_remaining = project_.transfer_ticks;
    sync_road(project_, f);
    pending_.push_back({f.tick, EventKind::transfer_started});
    record({f.tick, OrderType::feeds, 0, feeds});
    return true;
}

bool Session::move(std::uint32_t id, Cell destination) {
    const auto i = find(id);
    if (frame_.outcome != Outcome::playing || i == orders_.size() ||
        !ally(frame_.units[i].kind) || blocked(destination, frame_.units[i].kind) ||
        occupied(destination, i)) return false;
    cancel_route(id);
    auto& o = orders_[i];
    o.action = Action::move;
    o.goal = destination;
    o.retry = 0;
    record({frame_.tick, OrderType::move, id, 0, destination});
    return true;
}

bool Session::attack(std::uint32_t id, std::uint32_t target) {
    const auto i = find(id), j = find(target);
    if (frame_.outcome != Outcome::playing || i == orders_.size() || j == orders_.size() ||
        !hostile(frame_.units[j].kind)) return false;
    const auto k = frame_.units[i].kind;
    if (k != Actor::walker && k != Actor::scout) return false;
    cancel_route(id);
    auto& o = orders_[i];
    o.action = Action::attack;
    o.target = target;
    o.retry = 0;
    record({frame_.tick, OrderType::attack, id, target});
    return true;
}

bool Session::repair(std::uint32_t id, std::uint32_t target) {
    const auto i = find(id), j = find(target);
    if (frame_.outcome != Outcome::playing || i == j ||
        i == orders_.size() || j == orders_.size() || frame_.units[i].kind != Actor::crawler ||
        (!ally(frame_.units[j].kind) && frame_.units[j].kind != Actor::train)) return false;
    cancel_route(id);
    auto& o = orders_[i];
    o.action = Action::repair;
    o.target = target;
    o.retry = 0;
    record({frame_.tick, OrderType::repair, id, target});
    return true;
}

bool Session::stop(std::uint32_t id) {
    const auto i = find(id);
    if (frame_.outcome != Outcome::playing || i == orders_.size() ||
        !ally(frame_.units[i].kind)) return false;
    cancel_route(id);
    orders_[i].action = Action::idle;
    record({frame_.tick, OrderType::stop, id});
    return true;
}

bool Session::schedule_wave(std::uint32_t id, int at_tick) {
    const auto& source = project_.waves;
    const auto item = std::find_if(source.begin(), source.end(), [id](const Wave& wave) {
        return wave.id == id && wave.at_tick == -1;
    });
    if (item == source.end() || at_tick < 1 || (!activations_.empty() && activations_.back().at_tick > at_tick) ||
        std::any_of(activations_.begin(), activations_.end(), [id](const Wave& wave) { return wave.id == id; }))
        return false;
    // Pre-authored arrivals precede trigger releases at the same tick. Equal
    // releases retain action order, even when actor IDs are out of sequence.
    Wave active = *item;
    active.at_tick = at_tick;
    const auto pos = std::upper_bound(waves_.begin(), waves_.end(), at_tick,
        [](int tick, const Wave& wave) { return tick < wave.at_tick; });
    waves_.insert(pos, active);
    activations_.push_back(active);
    return true;
}

bool Session::release_wave(std::uint32_t id) {
    if (frame_.outcome != Outcome::playing || frame_.tick == std::numeric_limits<int>::max() ||
        !schedule_wave(id, frame_.tick + 1)) return false;
    record({frame_.tick, OrderType::release_wave, 0, id});
    return true;
}

void Session::power() {
    auto& f = frame_;
    if ((f.feeds & bit(Load::gantry)) && f.charge < project_.charge_ticks) ++f.charge;
    if (f.road_remaining && --f.road_remaining == 0) {
        f.flooded = !f.flooded;
        f.events.push_back({f.tick, f.flooded ? EventKind::flooded : EventKind::drained});
        for (auto& o : orders_) o.retry = 0;
    }
    if (f.transfer_remaining && --f.transfer_remaining == 0) {
        f.feeds = f.target_feeds;
        f.events.push_back({f.tick, EventKind::transfer_ended});
    }
    sync_road(project_, f);
}

bool Session::blocked(Cell p, Actor kind) const {
    if (!project_.contains(p)) return true;
    const auto& t = project_.terrain[project_.index(p)];
    return t.tile == Tile::water || (t.low_road && frame_.flooded && wheeled(kind)) ||
           (!campaign_cells_.empty() && project_.stats(kind).speed && campaign_cells_[project_.index(p)]);
}

bool Session::campaign_blocked(Cell cell) const noexcept {
    return !campaign_cells_.empty() && project_.contains(cell) && campaign_cells_[project_.index(cell)] != 0;
}

void Session::set_campaign_driver(std::shared_ptr<CampaignRuleDriver> driver) {
    if (project_.mission) throw std::invalid_argument("Choose visual mission triggers or campaign rules, not both.");
    if (!driver || campaign_ || frame_.tick || frame_.outcome != Outcome::playing)
        throw std::invalid_argument("Attach rules once to a new session before tick 1.");
    campaign_cells_.assign(project_.terrain.size(), 0);
    campaign_ = std::move(driver);
}

void Session::refresh_blocked_units() {
    campaign_blocks_.clear();
    for (std::size_t n = 0; n < campaign_cells_.size(); ++n) {
        if (!campaign_cells_[n]) continue;
        const auto index = static_cast<int>(n);
        campaign_blocks_.push_back({index % project_.width, index / project_.width});
    }
    // Resolve closures at the completed boundary. Keep the actor's order
    // but release a reservation that can no longer be reached.
    for (std::size_t i = 0; i < orders_.size(); ++i) {
        auto& u = frame_.units[i];
        if (!u.hp || !project_.stats(u.kind).speed) continue;
        auto& order = orders_[i];
        order.retry = 0;
        u.stalled = blocked(u.cell, u.kind);
        if (order.transit && (u.stalled || blocked(*order.transit, u.kind))) {
            order.transit.reset();
            u.x256 = u.cell.x * 256;
            u.y256 = u.cell.y * 256;
        }
    }
}

void Session::rebuild_visual_blocks() {
    std::fill(campaign_cells_.begin(), campaign_cells_.end(), std::uint8_t{0});
    const auto& regions = project_.mission->regions;
    for (std::size_t i = 0; i < regions.size(); ++i) {
        if (!frame_.mission->blocked[i]) continue;
        const auto& r = regions[i];
        for (int y = r.from.y; y <= r.to.y; ++y)
            for (int x = r.from.x; x <= r.to.x; ++x)
                campaign_cells_[project_.index({x, y})] = 1;
    }
    refresh_blocked_units();
}

int Session::squad_radius(std::size_t members) noexcept {
    if (members <= 1) return 0;
    int side = 1;
    while (static_cast<std::size_t>(side * side) < members) ++side;
    return side / 2 + 1;
}

const MissionRouteOrder* Session::scripted_order(std::uint32_t actor) const {
    if (!frame_.mission) return nullptr;
    const auto& orders = frame_.mission->route_orders;
    const auto pos = std::ranges::lower_bound(orders, actor, {}, &MissionRouteOrder::actor);
    return pos != orders.end() && pos->actor == actor ? &*pos : nullptr;
}

const MissionRoute* Session::scripted_route(std::uint32_t id) const {
    const auto& routes = project_.mission->routes;
    const auto route = std::ranges::find(routes, id, &MissionRoute::id);
    return route == routes.end() ? nullptr : &*route;
}

void Session::cancel_route(std::uint32_t actor) {
    if (!frame_.mission) return;
    auto& orders = frame_.mission->route_orders;
    const auto pos = std::ranges::lower_bound(orders, actor, {}, &MissionRouteOrder::actor);
    if (pos == orders.end() || pos->actor != actor) return;
    orders.erase(pos);
    const auto index = find(actor);
    if (index != orders_.size()) orders_[index].retry = 0;
}

void Session::assign_route(MissionRouteCommand command) {
    const auto& squads = project_.mission->squads;
    const auto squad = std::ranges::find(squads, command.squad, &MissionSquad::id);
    if (squad == squads.end()) return;
    auto& orders = frame_.mission->route_orders;
    for (auto actor : squad->members) {
        if (!command.route) {
            cancel_route(actor);
            continue;
        }
        const MissionRouteOrder next{actor, command.route, 0, squad_radius(squad->members.size()), false};
        const auto pos = std::ranges::lower_bound(orders, actor, {}, &MissionRouteOrder::actor);
        if (pos != orders.end() && pos->actor == actor) *pos = next;
        else orders.insert(pos, next);

        // An unspawned reinforcement retains its order by stable ID. Units
        // already crossing a cell finish that reservation before replanning.
        const auto index = find(actor);
        if (index == orders_.size()) continue;
        auto& o = orders_[index];
        o.action = Action::idle;
        o.target = 0;
        o.retry = 0;
    }
}

bool Session::at_waypoint(Cell from, Cell goal, Actor kind, int radius) const {
    if (distance2(from, goal) > radius * radius || blocked(goal, kind)) return false;
    // A shared arrival radius permits a squad to spread out. Require a short
    // traversable line to the marker, ignoring mobile reservations but still
    // respecting closed gates, elevation steps and diagonal corners.
    const int dx = std::abs(goal.x - from.x), dy = std::abs(goal.y - from.y);
    const int sx = from.x < goal.x ? 1 : -1, sy = from.y < goal.y ? 1 : -1;
    int error = dx - dy;
    const auto open = [&](Cell next) {
        return !blocked(next, kind) && std::abs(project_.terrain[project_.index(next)].elevation -
                                             project_.terrain[project_.index(from)].elevation) <= 1;
    };
    while (from != goal) {
        const int twice = 2 * error;
        auto next = from;
        if (twice > -dy) { error -= dy; next.x += sx; }
        if (twice < dx) { error += dx; next.y += sy; }
        if (!open(next)) return false;
        if (from.x != next.x && from.y != next.y && (!open({from.x, next.y}) || !open({next.x, from.y})))
            return false;
        from = next;
    }
    return true;
}

// At a final shared station fill inner cells first. Stopping on the arrival
// perimeter can otherwise form an impassable ring around empty spaces.
std::optional<Cell> Session::station_step(std::size_t index, Cell goal, int radius) const {
    const auto& unit = frame_.units[index];
    const auto from = unit.cell;
    const auto clear = [&](Cell cell) {
        return !blocked(cell, unit.kind) && !occupied(cell, index) &&
               std::abs(project_.terrain[project_.index(cell)].elevation -
                        project_.terrain[project_.index(from)].elevation) <= 1;
    };
    int best = distance2(from, goal);
    std::optional<Cell> step;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const Cell next{from.x + x, from.y + y};
            const int d = distance2(next, goal);
            if (d >= best || !clear(next) || !at_waypoint(next, goal, unit.kind, radius)) continue;
            if (x && y && (!clear({next.x, from.y}) || !clear({from.x, next.y}))) continue;
            best = d;
            step = next;
        }
    }
    return step;
}

void Session::advance_routes() {
    for (auto& order : frame_.mission->route_orders) {
        if (order.finished) continue;
        const auto index = find(order.actor);
        if (index == orders_.size() || orders_[index].transit) continue;
        const auto& unit = frame_.units[index];
        if (unit.stalled) continue;
        const auto& path = *scripted_route(order.route);
        const auto target = path.points[order.waypoint];
        if (!at_waypoint(unit.cell, target, unit.kind, order.radius)) continue;
        orders_[index].retry = 0;
        // Consume at most one waypoint per actor per tick, even on a loop
        // whose adjacent markers share an arrival area.
        if (order.waypoint + 1 < path.points.size()) ++order.waypoint;
        else if (path.loop) order.waypoint = 0;
        else {
            if (order.radius && station_step(index, target, order.radius)) continue;
            order.finished = true;
            frame_.events.push_back({frame_.tick, EventKind::mission_route_finished, target, order.actor});
        }
    }
}

void Session::resolve_visual_mission() {
    auto& f = frame_;
    advance_routes();
    const auto update = step_visual_mission(*project_.mission, *f.mission, f);
    // Automatic releases are consequences of the tick and are reproduced by
    // the trigger on replay. Only manual release_wave calls are player inputs.
    for (auto id : update.waves) schedule_wave(id, f.tick + 1);
    for (auto command : update.route_commands) assign_route(command);
    if (update.regions_changed) rebuild_visual_blocks();
    if (update.victory) f.outcome = *update.victory ? Outcome::departed : Outcome::destroyed;
    else if (f.tick >= project_.deadline_ticks) f.outcome = Outcome::not_charged;
}

void Session::resolve_campaign(std::uint8_t interval_feeds) {
    try {
        if (campaign_.use_count() > 1) campaign_ = campaign_->clone();
        bool changed = false;
        frame_.outcome = campaign_->evaluate(frame_, interval_feeds, campaign_cells_, changed);
        if (changed) refresh_blocked_units();
    } catch (const std::exception& problem) {
        campaign_error_ = problem.what();
        if (campaign_error_.empty()) campaign_error_ = "Campaign evaluation failed.";
        frame_.outcome = Outcome::not_charged;
    } catch (...) {
        campaign_error_ = "Unexpected error while evaluating campaign objectives.";
        frame_.outcome = Outcome::not_charged;
    }
}

bool Session::occupied(Cell p, std::size_t except) const {
    for (std::size_t j = 0; j < orders_.size(); ++j) {
        const auto& u = frame_.units[j];
        if (j != except && u.hp && (u.cell == p || orders_[j].transit == p)) return true;
    }
    return false;
}

void Session::reinforcements() {
    if (next_wave_ == waves_.size() || waves_[next_wave_].at_tick > frame_.tick) return;
    std::vector<bool> taken(project_.terrain.size());
    for (std::size_t i = 0; i < orders_.size(); ++i) {
        if (!frame_.units[i].hp) continue;
        taken[project_.index(frame_.units[i].cell)] = true;
        if (orders_[i].transit) taken[project_.index(*orders_[i].transit)] = true;
    }
    while (next_wave_ < waves_.size()) {
        const auto& wave = waves_[next_wave_];
        if (wave.at_tick > frame_.tick) break;
        auto open = [&](Cell c) {
            return !blocked(c, wave.kind) && !taken[project_.index(c)];
        };
        auto entry = wave.entry;
        if (!open(entry)) {
            int best = std::numeric_limits<int>::max();
            for (int y = 0; y < project_.height; ++y) {
                for (int x = 0; x < project_.width; ++x) {
                    const Cell c{x, y};
                    const int d = distance2(c, wave.entry);
                    if (d < best && open(c)) {
                        entry = c;
                        best = d;
                    }
                }
            }
            if (best == std::numeric_limits<int>::max()) break;
        }
        spawn({wave.id, wave.kind, entry});
        taken[project_.index(entry)] = true;
        frame_.events.push_back({frame_.tick, EventKind::wave, entry, wave.id});
        ++next_wave_;
    }
}

// Search only when crossing a cell boundary. Return the next reservation,
// letting a unit replan around moving traffic without keeping a stale path.
std::optional<Cell> Session::route(std::size_t i, Cell goal, int range, bool waypoint) {
    const auto& u = frame_.units[i];
    const auto& p = project_;
    if (blocked(goal, u.kind) && !range) return {};
    if (search_.empty()) search_.resize(p.terrain.size());
    if (++search_stamp_ == 0) {
        for (auto& entry : search_) entry.stamp = 0;
        ++search_stamp_;
    }
    const auto reserved = [&](Cell c) {
        const auto& item = search_[p.index(c)];
        return item.stamp == search_stamp_ && item.cost < 0;
    };
    for (std::size_t j = 0; j < orders_.size(); ++j) {
        const auto& other = frame_.units[j];
        if (!other.hp || i == j) continue;
        search_[p.index(other.cell)] = {search_stamp_, -1, {}};
        if (orders_[j].transit) search_[p.index(*orders_[j].transit)] = {search_stamp_, -1, {}};
    }
    if (!range && reserved(goal)) return {};
    const auto legal = [&](Cell a, Cell b) {
        return !blocked(b, u.kind) && !reserved(b) &&
               std::abs(p.terrain[p.index(a)].elevation - p.terrain[p.index(b)].elevation) <= 1;
    };
    // Legacy maps must keep the original path choices for recorded games.
    // On expanded maps, octile distance to the target's range square is a
    // lower bound even when a diagonal corner is blocked or a road is wet.
    const bool large = !columns_.empty();
    const auto direct = [&](Cell c) {
        const int dx = std::max(0, std::abs(c.x - goal.x) - range);
        const int dy = std::max(0, std::abs(c.y - goal.y) - range);
        return octile(dx, dy);
    };
    // Every path to the target square must cross the intervening rows and
    // columns on land. Pick the strongest such lower bound for this lookup.
    // The two legs can touch different land cells, so the estimate remains
    // optimistic even with several bridges, elevations or temporary gates.
    struct Crossing {
        LandSpan land;
        int line{}, direction{}, remaining{};
        bool column{};
    } crossing;
    const auto gap = [](LandSpan land, int c) {
        return std::max(0, std::max(land.low - c, c - land.high));
    };
    if (large) {
        int strongest = direct(u.cell);
        for (bool column : {true, false}) {
            const auto& spans = column ? columns_ : rows_;
            const int from = column ? u.cell.x : u.cell.y, to = column ? goal.x : goal.y;
            const int start_edge = column ? u.cell.y : u.cell.x, end_edge = column ? goal.y : goal.x;
            const int distance = std::abs(to - from) - range, direction = to < from ? -1 : 1;
            for (int offset = 1; offset <= distance; ++offset) {
                const int line = from + direction * offset;
                const auto land = spans[line];
                if (land.high < 0) return {};
                const int remaining = octile(distance - offset, std::max(0, gap(land, end_edge) - range));
                const int via = octile(offset, gap(land, start_edge)) + remaining;
                if (via <= strongest) continue;
                strongest = via;
                crossing = {land, line, direction, remaining, column};
            }
        }
    }
    const auto estimate = [&](Cell c) {
        if (!large)
            return 10 * std::max(0, std::max(std::abs(c.x - goal.x), std::abs(c.y - goal.y)) - range);
        const int straight = direct(c);
        const int to_line = (crossing.line - (crossing.column ? c.x : c.y)) * crossing.direction;
        if (to_line <= 0) return straight;
        const int across = gap(crossing.land, crossing.column ? c.y : c.x);
        return std::max(straight, octile(to_line, across) + crossing.remaining);
    };
    // Prefer progress on equal-cost large-map routes, then row-major index.
    using Node = std::tuple<int, int, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> frontier;
    const auto start = static_cast<int>(p.index(u.cell));
    search_[start] = {search_stamp_, 0, {}};
    frontier.emplace(estimate(u.cell), 0, start);
    constexpr Cell directions[]{{1,0},{1,1},{0,1},{-1,1},{-1,0},{-1,-1},{0,-1},{1,-1}};
    while (!frontier.empty()) {
        const auto [score, priority, idx] = frontier.top();
        frontier.pop();
        const Cell cur{idx % p.width, idx / p.width};
        const int dist = search_[idx].cost;
        if (score != dist + estimate(cur)) continue;
        if (waypoint ? at_waypoint(cur, goal, u.kind, range) : distance2(cur, goal) <= range * range)
            return search_[idx].first;
        for (const auto d : directions) {
            const Cell next{cur.x + d.x, cur.y + d.y};
            const bool diagonal = d.x && d.y;
            if (!legal(cur, next)) continue;
            if (diagonal && (!legal(cur, {next.x, cur.y}) || !legal(cur, {cur.x, next.y}))) continue;
            const auto n = p.index(next);
            const int wade = frame_.flooded && p.terrain[n].low_road ? 2 : 1;
            const int next_dist = dist + (diagonal ? 14 : 10) * wade;
            auto& item = search_[n];
            if (item.stamp == search_stamp_ && item.cost <= next_dist) continue;
            item = {search_stamp_, next_dist, idx == start ? next : search_[idx].first};
            frontier.emplace(next_dist + estimate(next), large ? -next_dist : 0, static_cast<int>(n));
        }
    }
    return {};
}

void Session::advance(std::size_t i) {
    auto& u = frame_.units[i];
    auto& o = orders_[i];
    const auto& profile = project_.stats(u.kind);
    if (!profile.speed) return;
    u.stalled = blocked(u.cell, u.kind);
    if (o.transit && (u.stalled || blocked(*o.transit, u.kind))) {
        // On a newly impassable edge, return to the last owned cell.
        // Free the reservation and keep the original order for replanning.
        o.transit.reset();
        u.x256 = u.cell.x * 256;
        u.y256 = u.cell.y * 256;
    }
    if (u.stalled) return;
    if (!o.transit) {
        if (o.retry > 0) {
            --o.retry;
            return;
        }
        Cell goal = o.goal;
        int range = 0;
        bool station = false;
        const auto* script = scripted_order(u.id);
        if (script) {
            if (script->finished) return;
            const auto& path = *scripted_route(script->route);
            goal = path.points[script->waypoint];
            if (blocked(goal, u.kind)) return;
            range = script->radius;
            station = range && !path.loop && script->waypoint + 1 == path.points.size();
        } else if (hostile(u.kind)) {
            range = profile.range;
            if (project_.objective == ObjectiveMode::evacuation) {
                goal = frame_.units[train_].cell;
                for (const auto& other : frame_.units)
                    if (other.hp && ally(other.kind) &&
                        distance2(u.cell, other.cell) <= range * range) return;
            } else {
                // Stable ID order and strict comparison settle equal distances.
                int nearest = std::numeric_limits<int>::max();
                for (const auto& other : frame_.units) {
                    if (!other.hp || !ally(other.kind)) continue;
                    const int d = distance2(u.cell, other.cell);
                    if (d >= nearest) continue;
                    nearest = d;
                    goal = other.cell;
                }
                if (nearest == std::numeric_limits<int>::max()) return;
            }
        } else if (o.action == Action::idle) {
            return;
        } else if (o.action != Action::move) {
            const auto j = find(o.target);
            if (j == orders_.size()) {
                o.action = Action::idle;
                return;
            }
            goal = frame_.units[j].cell;
            range = profile.range;
        }
        if (script ? at_waypoint(u.cell, goal, u.kind, range) : distance2(u.cell, goal) <= range * range) {
            if (o.action == Action::move) o.action = Action::idle;
            if (!station) return;
            o.transit = station_step(i, goal, range);
            if (!o.transit) return;
        } else o.transit = route(i, goal, range, script != nullptr);
        if (!o.transit) {
            o.retry = ticks_per_second / 2;
            return;
        }
    }
    const Cell to = *o.transit;
    u.facing = facing(u.cell, to);
    int speed = profile.speed;
    if (to.x != u.cell.x && to.y != u.cell.y) speed = (speed * 181 + 128) / 256;
    if (frame_.flooded && project_.terrain[project_.index(to)].low_road)
        speed = std::max(1, speed / 2);
    u.x256 += std::clamp(to.x * 256 - u.x256, -speed, speed);
    u.y256 += std::clamp(to.y * 256 - u.y256, -speed, speed);
    if (u.x256 == to.x * 256 && u.y256 == to.y * 256) {
        u.cell = to;
        o.transit.reset();
    }
}

void Session::combat(std::size_t i) {
    auto& u = frame_.units[i];
    auto& o = orders_[i];
    const auto& profile = project_.stats(u.kind);
    if (!profile.period || (o.cooldown && --o.cooldown) || u.stalled) return;
    const bool evacuating = project_.objective == ObjectiveMode::evacuation;
    if (evacuating && u.kind == Actor::sentry && !(frame_.feeds & bit(Load::sentry))) return;
    int best = profile.range * profile.range;
    if (u.kind == Actor::crawler) {
        if (o.action != Action::repair) return;
        const auto j = find(o.target);
        if (j == orders_.size()) return;
        auto& other = frame_.units[j];
        if (other.hp < other.max_hp && distance2(u.cell, other.cell) <= best) {
            other.hp = std::min(other.max_hp, other.hp + profile.damage);
            u.facing = facing(u.cell, other.cell);
            o.cooldown = profile.period;
        }
        return;
    }
    Unit* target = nullptr;
    for (auto& other : frame_.units) {
        if (!other.hp) continue;
        if (hostile(u.kind) ? !(ally(other.kind) || (evacuating && other.kind == Actor::train)) :
                              !hostile(other.kind)) continue;
        const int d = distance2(u.cell, other.cell);
        const bool focus = o.action == Action::attack && other.id == o.target;
        if (focus && d <= profile.range * profile.range) {
            target = &other;
            break;
        }
        if (d < best || (d == best && !target)) {
            best = d;
            target = &other;
        }
    }
    if (!target) return;
    o.cooldown = profile.period;
    u.facing = facing(u.cell, target->cell);
    target->hp = std::max(0, target->hp - profile.damage);
    frame_.events.push_back({frame_.tick, EventKind::shot, target->cell, u.id});
    if (!target->hp)
        frame_.events.push_back({frame_.tick, EventKind::destroyed, target->cell, target->id});
}

Outcome Session::objective_result() const noexcept {
    const auto& f = frame_;
    if (project_.objective == ObjectiveMode::evacuation) {
        if (!f.units[train_].hp) return Outcome::destroyed;
        if (f.tick < project_.deadline_ticks) return Outcome::playing;
        return f.charge >= project_.charge_ticks ? Outcome::departed : Outcome::not_charged;
    }
    // Tick zero is a setup boundary, even in an empty editor simulation.
    if (!f.tick) return Outcome::playing;
    bool squad = false, threats = next_wave_ < waves_.size();
    for (const auto& unit : f.units) {
        if (!unit.hp) continue;
        squad |= ally(unit.kind);
        threats |= hostile(unit.kind);
    }
    // Resolve only after the last shot. Losing the squad beats all other
    // conditions. Clearing the final threat on the deadline still wins.
    if (!squad) return Outcome::destroyed;
    if (project_.objective == ObjectiveMode::elimination && !threats) return Outcome::departed;
    if (f.tick < project_.deadline_ticks) return Outcome::playing;
    return project_.objective == ObjectiveMode::survival ? Outcome::departed : Outcome::not_charged;
}

void Session::step() {
    auto& f = frame_;
    if (f.outcome != Outcome::playing) return;
    const auto interval_feeds = f.feeds;
    f.events.clear();
    f.events.swap(pending_);
    ++f.tick;
    const bool evacuating = project_.objective == ObjectiveMode::evacuation;
    if (evacuating) power();
    reinforcements();
    for (std::size_t i = 0; i < f.units.size(); ++i) if (f.units[i].hp) advance(i);
    for (std::size_t i = 0; i < f.units.size(); ++i) if (f.units[i].hp) combat(i);
    if (campaign_) resolve_campaign(interval_feeds);
    else if (project_.mission) resolve_visual_mission();
    else f.outcome = objective_result();
    if (f.outcome != Outcome::playing) {
        if (evacuating) {
            const auto& train = f.units[train_];
            f.events.push_back({f.tick, EventKind::outcome, train.cell, train.id});
        } else {
            f.events.push_back({f.tick, EventKind::outcome});
        }
    }
}

} // namespace sy
