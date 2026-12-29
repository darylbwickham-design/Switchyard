#include "sample.hpp"
#include "sim.hpp"
#include "rules.hpp"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {

using namespace sy;
namespace fs = std::filesystem;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

Project yard() {
    Project p;
    p.width = 10;
    p.height = 6;
    p.terrain.resize(p.width * p.height);
    p.placements = {{1, Actor::train, {8, 3}}, {2, Actor::crawler, {1, 2}},
                    {3, Actor::walker, {1, 4}}};
    p.terrain[p.index({1, 2})].low_road = true;
    return p;
}

void until(Session& s, int tick) {
    while (s.snapshot().tick < tick && s.snapshot().outcome == Outcome::playing) s.step();
    check(s.snapshot().tick == tick, "session ended early");
}

bool event(const Snapshot& f, EventKind kind) {
    return std::any_of(f.events.begin(), f.events.end(), [=](auto e) { return e.kind == kind; });
}

Project arena(ObjectiveMode mode) {
    auto p = yard();
    p.objective = mode;
    p.initial_feeds = 0;
    p.charge_ticks = p.transfer_ticks = p.drain_ticks = p.flood_ticks = 0;
    p.deadline_ticks = 17;
    p.placements = {{1, Actor::walker, {1, 2}}, {9, Actor::raider, {6, 2}}};
    p.actor_stats[static_cast<std::size_t>(Actor::raider)].hp = 24;
    p.waves = {{16, Actor::raider, {6, 2}}};
    return p;
}

struct ScriptedMission final : CampaignRuleDriver {
    rules::State progress;
    std::shared_ptr<CampaignRuleDriver> clone() const override {
        return std::make_shared<ScriptedMission>(*this);
    }
    const rules::State& state() const noexcept override { return progress; }
    Outcome evaluate(const Snapshot& frame, std::uint8_t feeds, std::span<std::uint8_t> cells,
                     bool& changed) override {
        check(feeds == 0, "Inactive power leaked into scripted mission");
        progress.tick = frame.tick;
        if (frame.tick <= 2) {
            cells.front() = cells.back() = std::uint8_t(frame.tick == 1);
            changed = true;
        }
        return frame.tick == 25 ? Outcome::departed : Outcome::playing;
    }
};

void squad_objectives() {
    auto p = arena(ObjectiveMode::elimination);
    Session battle(p);
    check(!battle.set_feeds(charge_and_sentry), "Power order accepted outside evacuation");
    battle.step();
    const auto& f = battle.snapshot();
    check(!f.units.back().hp && f.outcome == Outcome::playing, "Won before the scheduled wave");
    until(battle, 16);
    check(f.units.back().hp && event(f, EventKind::wave) && f.outcome == Outcome::playing,
          "Wave missed or ended early");
    battle.step();
    check(f.outcome == Outcome::departed && !f.units.back().hp && event(f, EventKind::outcome),
          "Eliminating the last threat at the deadline must win");
    check(!f.feeds && !f.target_feeds && !f.charge && !f.transfer_remaining && !f.flooded &&
          !f.road_remaining && !f.units.front().stalled, "Power timers ran in an unpowered mission");
    p.waves.clear();
    Session early(p);
    early.step();
    check(early.snapshot().outcome == Outcome::departed, "Elimination failed to end early");
    p.objective = ObjectiveMode::survival;
    Session hold(p);
    until(hold, 17);
    check(hold.snapshot().outcome == Outcome::departed, "Survival ended on the last enemy");
    p.placements[0].kind = Actor::crawler;
    p.placements[1].cell = {2, 2};
    Session hold_under_fire(p);
    until(hold_under_fire, 17);
    check(hold_under_fire.snapshot().outcome == Outcome::departed &&
          hold_under_fire.snapshot().units.back().hp, "Survival required killing the enemy");
    p.objective = ObjectiveMode::elimination;
    Session missed(p);
    until(missed, 17);
    check(missed.snapshot().outcome == Outcome::not_charged, "Missed elimination deadline");

    // A sentry firing later in ID order may still remove the last enemy.
    // An empty mobile squad loses even if this also clears every threat.
    p.deadline_ticks = 1;
    p.placements.push_back({10, Actor::sentry, {2, 3}});
    p.actor_stats[static_cast<std::size_t>(Actor::crawler)].hp = 1;
    p.actor_stats[static_cast<std::size_t>(Actor::raider)].hp = 1;
    for (const auto mode : {ObjectiveMode::elimination, ObjectiveMode::survival}) {
        p.objective = mode;
        Session last(p);
        last.step();
        check(last.snapshot().outcome == Outcome::destroyed && !last.snapshot().units[0].hp &&
              !last.snapshot().units[1].hp, "Squad loss must win ties, with independent sentry fire");
        auto draft = p;
        draft.placements.clear();
        Session empty(draft);
        empty.step();
        check(empty.snapshot().outcome == Outcome::destroyed && event(empty.snapshot(), EventKind::outcome),
              "Empty editor map was unsafe");
        Session scripted(draft);
        scripted.set_campaign_driver(std::make_shared<ScriptedMission>());
        until(scripted, 25);
        check(scripted.snapshot().outcome == Outcome::departed && scripted.campaign_state()->tick == 25 &&
              scripted.campaign_error().empty(), "Native objective overrode custom rules");
    }
}

void squad_targets() {
    auto p = arena(ObjectiveMode::survival);
    p.waves.clear();
    p.placements = {{8, Actor::crawler, {0, 2}}, {4, Actor::crawler, {8, 2}},
                    {9, Actor::raider, {4, 2}}, {1, Actor::train, {4, 3}}};
    Session pursuit(p);
    pursuit.step();
    check(pursuit.snapshot().units[3].x256 > 4 * 256 && !event(pursuit.snapshot(), EventKind::shot),
          "Pursuit targeted the optional train or broke a distance tie by placement order");
    p.placements[0].cell = {1, 2};
    Session nearer(p);
    nearer.step();
    check(nearer.snapshot().units[2].hp < nearer.snapshot().units[2].max_hp &&
          nearer.snapshot().units[0].hp == nearer.snapshot().units[0].max_hp,
          "Hostile failed to target nearest mobile");
    p.placements[1].cell = {7, 2};
    Session tie(p);
    tie.step();
    check(tie.snapshot().units[1].hp < tie.snapshot().units[1].max_hp &&
          tie.snapshot().units[2].hp == tie.snapshot().units[2].max_hp, "Firing tie ignored stable ID");
    p.placements[0].cell = {2, 2};
    p.placements[1].cell = {8, 2};
    p.actor_stats[static_cast<std::size_t>(Actor::crawler)].hp = 1;
    Session retarget(p);
    until(retarget, 2);
    check(!retarget.snapshot().units[2].hp && retarget.snapshot().units[3].x256 > 4 * 256,
          "Hostile failed to retarget after a mobile was destroyed");
}

void power_timeline() {
    auto p = yard();
    Session s(p);
    const auto& f = s.snapshot();
    p.flood_ticks = 240;
    check(s.project().flood_ticks == 400, "playtest leaked document edit");
    until(s, 1200);
    check(!s.set_feeds(7) && !s.set_feeds(1) && !s.set_feeds(charge_and_pump), "invalid pair");
    check(s.set_feeds(charge_and_sentry), "switch to sentry");
    check(f.feeds == bit(Load::gantry) && f.transfer_remaining == 100, "immediate disconnect");
    check(!s.set_feeds(charge_and_pump), "switch lock");
    until(s, 1299);
    check(f.transfer_remaining == 1 && f.road_remaining == 301, "last transfer tick");
    s.step();
    check(f.feeds == charge_and_sentry && event(f, EventKind::transfer_ended), "sentry live at 65 s");
    until(s, 1599);
    check(!f.flooded && f.road_remaining == 1, "early flood");
    s.step();
    check(f.flooded && f.units[1].stalled && event(f, EventKind::flooded), "flood at 80 s");
    until(s, 1800);
    check(s.set_feeds(charge_and_pump) && s.move(2, {4, 2}), "restore pumps and give order");
    until(s, 1900);
    check(f.road_remaining == 200 && f.flooded, "drain begins after transfer");
    until(s, 2099);
    check(f.units[1].stalled && f.units[1].cell == Cell{1, 2}, "wheels stuck until dry");
    s.step();
    check(!f.flooded && !f.units[1].stalled && event(f, EventKind::drained), "dry at 105 s");
    until(s, 2160);
    check(f.units[1].cell == Cell{4, 2}, "resume destination");
    check(f.charge == f.tick, "shared feed never interrupted");
    Session edited(p);
    until(edited, 1200);
    check(edited.set_feeds(charge_and_sentry), "replay transfer");
    until(edited, 1440);
    check(event(edited.snapshot(), EventKind::flooded), "edited rule floods at 72 s");
}

void interruptions() {
    auto p = yard();
    p.transfer_ticks = 2;
    p.flood_ticks = p.drain_ticks = 10;
    Session s(p);
    const auto& f = s.snapshot();
    check(s.set_feeds(charge_and_sentry), "cut pump");
    until(s, 5);
    check(s.set_feeds(pump_and_sentry), "cut charge");
    until(s, 8);
    check(f.charge == 5 && f.road_remaining == 0 && !f.flooded, "reset wet timer");
    check(s.set_feeds(charge_and_sentry), "restart charge");
    until(s, 17);
    check(f.charge == 12 && !f.flooded, "charge resumes after transfer");
    s.step();
    check(f.flooded, "full consecutive flood delay");
    check(s.set_feeds(charge_and_pump), "start drain");
    until(s, 24);
    check(s.set_feeds(pump_and_sentry) && f.road_remaining == 6, "preserve shared pump");
    until(s, 30);
    check(!f.flooded, "completed uninterrupted drain");
}

void paths() {
    auto p = yard();
    p.terrain[p.index({1, 2})].low_road = false;
    for (int y = 0; y < p.height; ++y) p.terrain[p.index({3, y})].low_road = true;
    p.initial_feeds = charge_and_sentry;
    p.flood_ticks = 1;
    Session s(p);
    s.step();
    check(!s.move(1, {2, 2}) && !s.move(2, {-1, 1}) && !s.move(2, {3, 2}), "reject move");
    check(s.move(2, {5, 2}) && s.move(3, {5, 4}), "crossing orders");
    until(s, 220);
    const auto& units = s.snapshot().units;
    check(units[1].cell == Cell{1, 2} && units[2].cell == Cell{5, 4}, "wade versus wheels");
    p.terrain[p.index({3, 0})].low_road = false;
    Session bypass(p);
    bypass.step();
    check(bypass.move(2, {5, 2}), "use dry bypass");
    until(bypass, 150);
    check(bypass.snapshot().units[1].cell == Cell{5, 2}, "wheeled detour");
    p.terrain[p.index({3, 0})].elevation = 2;
    Session cliff(p);
    cliff.step();
    check(cliff.move(2, {5, 2}), "order behind cliff");
    until(cliff, 150);
    check(cliff.snapshot().units[1].cell == Cell{1, 2}, "no cliff hopping");
}

void outcomes() {
    auto p = yard();
    p.charge_ticks = p.deadline_ticks = 20;
    Session win(p);
    until(win, 20);
    check(win.snapshot().outcome == Outcome::departed, "charge counts at deadline");
    win.step();
    check(win.snapshot().tick == 20 && !win.move(2, {2, 2}), "terminal state frozen");
    p.initial_feeds = pump_and_sentry;
    Session lose(p);
    until(lose, 20);
    check(lose.snapshot().outcome == Outcome::not_charged, "missed charge");
    p.placements.resize(1);
    p.waves = {{2, Actor::raider, {9, 3}}};
    p.deadline_ticks = 2000;
    p.initial_feeds = charge_and_pump;
    Session attack(p);
    until(attack, 2);
    check(event(attack.snapshot(), EventKind::wave) && event(attack.snapshot(), EventKind::shot),
          "spawn and shoot");
    until(attack, 3);
    check(attack.snapshot().events.empty(), "one-shot events cleared");
    while (attack.snapshot().outcome == Outcome::playing) attack.step();
    check(attack.snapshot().outcome == Outcome::destroyed, "undefended train lost");
    p.charge_ticks = p.deadline_ticks = attack.snapshot().tick;
    Session last_tick(p);
    until(last_tick, p.deadline_ticks);
    check(last_tick.snapshot().outcome == Outcome::destroyed &&
          last_tick.snapshot().charge == p.charge_ticks, "destruction wins at deadline");
}

void orders() {
    auto p = yard();
    p.placements[1].cell = {7, 3};
    p.placements.push_back({10, Actor::raider, {9, 3}});
    Session s(p);
    check(!s.attack(2, 10) && !s.attack(3, 2) && !s.attack(10, 1), "invalid attack");
    check(!s.repair(3, 1) && !s.repair(2, 10) && !s.repair(2, 2), "invalid repair");
    check(s.attack(3, 10) && s.repair(2, 1), "focus fire and repair");
    s.step();
    const auto& f = s.snapshot();
    check(f.units[0].hp < f.units[0].max_hp, "hit train");
    s.step();
    check(f.units[0].hp == f.units[0].max_hp, "patch train");
    until(s, 220);
    check(!f.units.back().hp && !s.attack(3, 10), "dead target");
    check(s.move(2, {2, 2}) && s.stop(2), "stop");
    until(s, 250);
    check(f.units[1].cell == Cell{7, 3}, "stop cancels movement");
}

void reinforcement_order() {
    auto p = yard();
    p.placements = {{8, Actor::train, {8, 3}}, {3, Actor::sentry, {3, 1}}};
    p.waves = {{5, Actor::enemy_walker, {0, 0}}, {0, Actor::raider, {0, 0}},
               {5, Actor::raider, {0, 0}}};
    p.transfer_ticks = 4;
    Session s(p);
    const auto& f = s.snapshot();
    check(s.project() == p && f.units.size() == 3 && f.units[2].id == 9 &&
          f.units[2].kind == Actor::raider, "tick-zero wave and untouched source");
    check(s.set_feeds(charge_and_sentry), "start sentry");
    until(s, 3);
    check(f.units[2].hp == f.units[2].max_hp, "unpowered sentry silent");
    s.step();
    check(event(f, EventKind::shot) && f.units[2].hp < f.units[2].max_hp, "sentry activated");
    s.step();
    check(f.units.size() == 5 && f.units[3].kind == Actor::enemy_walker &&
          f.units[4].kind == Actor::raider && f.units[3].cell != f.units[4].cell &&
          f.units[2].cell != f.units[3].cell && f.units[2].cell != f.units[4].cell,
          "simultaneous wave order and distinct cells");
}

void rerun() {
    auto p = yard();
    p.placements.push_back({4, Actor::scout, {4, 2}});
    auto reversed = p;
    std::reverse(reversed.placements.begin(), reversed.placements.end());
    Session a(p), b(reversed);
    for (auto* s : {&a, &b}) {
        check(s->move(2, {2, 2}) && s->move(4, {2, 2}), "competing orders");
    }
    for (int tick = 0; tick < 100; ++tick) {
        a.step();
        b.step();
        const auto& u = a.snapshot().units;
        const auto& v = b.snapshot().units;
        check(u[1].cell != u[3].cell, "reservation conflict");
        for (std::size_t i = 0; i < u.size(); ++i) {
            check(u[i].id == v[i].id && u[i].cell == v[i].cell &&
                  u[i].x256 == v[i].x256 && u[i].y256 == v[i].y256,
                  "placement order changed motion");
        }
    }
    check(a.snapshot().units[1].cell == Cell{2, 2}, "first reservation wins");
}

std::string bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    check(file.good(), "open save fixture");
    return {std::istreambuf_iterator<char>(file), {}};
}

void workshop(const fs::path& file, const fs::path& replay) {
    auto p = yard();
    p.placements[1].cell = {7, 2};
    p.waves = {{1, Actor::raider, {9, 3}}};
    const auto walker = static_cast<std::size_t>(Actor::walker);
    p.actor_stats[walker] = {310, 19, 9, 13, 47};
    p.actor_stats[static_cast<std::size_t>(Actor::raider)] = {143, 22, 1, 31, 49};
    p.actor_stats[static_cast<std::size_t>(Actor::train)].hp = 620;
    p.actor_stats[static_cast<std::size_t>(Actor::crawler)].damage = 5;
    Session s(p), loaded(p), played(p);
    check(action_range(Actor::walker) == 6 && action_range(p, Actor::walker) == 9,
          "custom range must not overwrite the built-in default");
    check(s.move(3, {3, 4}) && s.repair(2, 1), "workshop orders");
    s.step();
    const auto& units = s.snapshot().units;
    check(units[2].hp == 310 && units[2].x256 == 256 + 19, "custom walker HP and speed");
    check(units[3].max_hp == 143 && units[3].hp == 130 && units[0].hp == 589,
          "custom range, attack and wave profile");
    std::string error;
    check(s.save(file, error) && loaded.load(file, error), "custom profiles resume in battle");
    s.step();
    check(units[0].hp == 594, "crawler uses project repair strength");
    until(s, 47);
    check(units[3].hp == 130, "custom weapon cooldown held");
    s.step();
    check(units[3].hp == 117, "custom weapon cooldown elapsed");
    until(loaded, 48);
    check(loaded.state_checksum() == s.state_checksum() && loaded.write_replay(replay, error) &&
          played.replay(replay, error) && played.state_checksum() == s.state_checksum(),
          "custom profile save and replay diverged");
    for (auto field : {&ActorStats::hp, &ActorStats::speed, &ActorStats::range,
                       &ActorStats::damage, &ActorStats::period}) {
        auto changed = p;
        ++(changed.actor_stats[walker].*field);
        Session wrong(changed);
        check(!wrong.load(file, error) && !wrong.replay(replay, error) && !wrong.snapshot().tick,
              "changed actor profile accepted old recording");
    }
    p.waves.clear();
    p.actor_stats[walker].speed = 1;
    p.initial_feeds = charge_and_sentry;
    p.flood_ticks = 1;
    p.terrain[p.index({2, 3})].low_road = true;
    Session slow(p);
    check(slow.move(3, {2, 3}), "slow wading order");
    until(slow, 256);
    check(slow.snapshot().units[2].cell == Cell{2, 3}, "slow diagonal wading made no progress");
    p.actor_stats[walker].speed = 0;
    bool refused = false;
    try { Session invalid(p); }
    catch (const std::invalid_argument&) { refused = true; }
    check(refused, "invalid mobile profile reached the simulation");
}

void durable_waves(const fs::path& file, const fs::path& replay) {
    std::string error;
    auto p = yard();
    p.placements = {{80, Actor::train, {8, 3}}, {20, Actor::walker, {1, 4}}, {90, Actor::crawler, {7, 3}}};
    p.waves = {{9, Actor::raider, {0, 0}}, {3, Actor::enemy_walker, {1, 1}},
               {0, Actor::raider, {9, 3}}, {9, Actor::raider, {9, 5}}};
    check(wave_id(p, 0) == 93 && wave_id(p, 1) == 92 && wave_id(p, 2) == 91 &&
          wave_id(p, 3) == 94 && wave_id(p, 4) == 0, "Legacy IDs lost stable chronological order");
    Session legacy(p);
    until(legacy, 9);
    check(legacy.snapshot().units.back().id == 94 && legacy.save(file, error) &&
          bytes(file).starts_with("SWITCHYARD-SAVE-3\n"), "Legacy recording changed format");
    p.id_high_water = 200;
    p.waves[0].id = 10;
    p.waves[1].id = 50;
    p.waves[2].id = 60;
    p.waves[3].id = 4;
    Session game(p), loaded(p), played(p);
    check(!loaded.load(file, error) && game.snapshot().events.front().actor == 60,
          "Durable schedule accepted a mismatched save or lost opening wave identity");
    check(game.move(20, {4, 4}) && game.repair(90, 80), "Orders before an insertion failed");
    until(game, 3);
    check(game.snapshot().units[0].x256 > 256 && game.snapshot().units[1].id == 50 &&
          game.snapshot().units[3].id == 80 && game.snapshot().units[3].hp == 440,
          "Actor insertion orphaned orders or train index");
    check(game.attack(20, 50) && game.save(file, error) && loaded.load(file, error),
          "Mid-wave target did not restore");
    until(game, 9);
    until(loaded, 9);
    const auto& f = game.snapshot();
    check(f.events.size() >= 2 && f.events[0].actor == 10 && f.events[1].actor == 4 &&
          f.units.front().id == 4 && f.units.back().id == 90 &&
          std::is_sorted(f.units.begin(), f.units.end(), [](auto& a, auto& b) { return a.id < b.id; }),
          "Actor identity, trigger order and sorted roster conflated");
    check(game.state_checksum() == loaded.state_checksum() && game.save(file, error) &&
          loaded.load(file, error) && loaded.write_replay(replay, error) &&
          played.replay(replay, error) && played.state_checksum() == game.state_checksum(),
          "ID-preserving save or replay diverged");
    auto changed = p;
    changed.waves[0].id = 11;
    Session other(changed);
    check(!other.load(file, error) && !other.replay(replay, error), "Changed wave ID reused an old tape");
    p.placements.push_back({201, Actor::crate, {2, 2}});
    p.id_high_water = 202;
    p.waves.insert(p.waves.begin(), {1, Actor::raider, {1, 0}, 202});
    p.waves[2].at_tick = 12;
    Session retimed(p);
    until(retimed, 12);
    check(wave_id(p, 2) == 50 && retimed.snapshot().events.front().actor == 50 &&
          retimed.attack(20, 50), "Insertion or retiming redirected an existing reference");
    for (const auto bad : {0u, 20u, 50u, 203u, max_actor_id + 1}) {
        auto invalid = p;
        invalid.waves[0].id = bad;
        bool refused = false;
        try { Session unexpected(invalid); } catch (const std::invalid_argument&) { refused = true; }
        check(refused, "Invalid explicit wave IDs accepted");
    }

    p.waves = {{-1, Actor::raider, {2, 4}, 6}, {3, Actor::raider, {4, 3}, 9},
               {-1, Actor::enemy_walker, {8, 5}, 5}};
    Session triggered(p), restored(p), tape(p);
    until(triggered, 2);
    check(triggered.snapshot().units.size() == 4 && !triggered.release_wave(9) &&
          !triggered.release_wave(1234) && triggered.release_wave(6) && !triggered.release_wave(6) &&
          triggered.release_wave(5), "Dormant wave was automatic, unvalidated or released twice");
    check(triggered.save(file, error) && restored.load(file, error), "Pending releases failed to save");
    triggered.step();
    restored.step();
    const auto& events = triggered.snapshot().events;
    check(events.size() >= 3 && events[0].actor == 9 && events[1].actor == 6 && events[2].actor == 5 &&
          triggered.state_checksum() == restored.state_checksum() && !restored.release_wave(5),
          "Release order or one-shot semantics changed on load");
    check(restored.save(file, error) && tape.load(file, error) && tape.write_replay(replay, error) &&
          tape.replay(replay, error) && tape.state_checksum() == triggered.state_checksum(),
          "Dormant wave replay diverged");
    auto sealed = yard();
    sealed.width = sealed.height = 1;
    sealed.terrain.resize(1);
    sealed.placements = {{2, Actor::train, {0, 0}}};
    sealed.waves = {{-1, Actor::raider, {0, 0}, 1}};
    sealed.id_high_water = 2;
    Session full(sealed);
    check(full.release_wave(1), "Release into full map rejected");
    until(full, 4);
    check(full.snapshot().units.size() == 1 && full.save(file, error) && full.load(file, error) &&
          !full.release_wave(1), "Unspawnable wave was lost, duplicated or replaced a unit");
}

void mission_progress(const fs::path& file, const fs::path& replay) {
    auto p = arena(ObjectiveMode::elimination);
    p.placements.resize(1);
    p.id_high_water = 70;
    p.waves = {{-1, Actor::raider, {5, 2}, 70}};
    MissionDocument doc;
    doc.regions = {{1, "Gate", {1, 2}, {2, 2}}, {2, "Inner gate", {2, 2}, {2, 2}}};
    doc.objectives = {{301, "Clear the gate", "Wait for the gate to open.", true, true}};
    using C = MissionCheckKind;
    using A = MissionActionKind;
    doc.triggers = {
        {101, "Seal gate", {C::start}, 0, {},
         {{A::block_region, 1, {}}, {A::block_region, 2, {}}, {A::message, 0, "Stand by."}}},
        {102, "Open gate", {C::allies_in_region, 1}, 4, {},
         {{A::open_region, 1, {}}, {A::spawn_wave, 70, {}}}},
        {103, "Finish", {C::unit_destroyed, 70}, 0, {},
         {{A::open_region, 2, {}}, {A::complete_objective, 301, {}}, {A::victory, 0, {}}}}
    };
    p.mission = doc;
    std::string error;
    Session game(p), restored(p), played(p);
    check(game.move(1, {2, 2}), "Move before visual gate rejected");
    game.step();
    check(event(game.snapshot(), EventKind::mission_message) && game.save(file, error) &&
          restored.load(file, error) && restored.state_checksum() == game.state_checksum(),
          "Mission trigger/notice event IDs were confused with actor IDs");
    until(game, 2);
    const auto& f = game.snapshot();
    check(f.mission && f.mission->message_trigger == 101 && game.campaign_blocks().size() == 2 &&
          f.units.front().stalled && game.save(file, error) && restored.load(file, error) &&
          f.mission == restored.snapshot().mission && restored.campaign_blocks().size() == 2,
          "Mid-trigger state, gates or notice failed to resume");
    until(game, 4);
    until(restored, 4);
    check(!game.campaign_blocked({1, 2}) && game.campaign_blocked({2, 2}) &&
          game.state_checksum() == restored.state_checksum() && f.units.size() == 1,
          "Overlapping closures or hold timers diverged");
    check(game.save(file, error) && restored.load(file, error), "Pending trigger release failed to resume");
    game.step();
    restored.step();
    check(f.units.size() == 2 && f.units.back().id == 70 && f.outcome == Outcome::departed &&
          game.campaign_blocks().empty() && f.mission->objectives.front() == MissionObjectiveStatus::complete &&
          game.state_checksum() == restored.state_checksum(), "Trigger release, gate or victory failed");
    check(game.save(file, error) && restored.load(file, error) && restored.write_replay(replay, error) &&
          played.replay(replay, error) && played.state_checksum() == game.state_checksum(),
          "Visual mission save or automatic release replay diverged");
    Replay inputs;
    check(game.read_replay(replay, inputs, error) && inputs.inputs.size() == 1,
          "A trigger action leaked into user commands");
    p.mission->briefing = "Changed revision";
    Session revision(p);
    check(!revision.load(file, error) && !revision.replay(replay, error),
          "Visual mission document was absent from game identity");
    bool rejected = false;
    try { revision.set_campaign_driver(std::make_shared<ScriptedMission>()); }
    catch (const std::invalid_argument&) { rejected = true; }
    check(rejected, "Two authoritative mission plans attached simultaneously");
    p.mission->triggers = {{401, "Defeat", {C::time_reached, 0, p.deadline_ticks}, 0, {},
                            {{A::fail_objective, 301, {}}, {A::defeat, 0, {}}}}};
    Session defeat(p);
    until(defeat, p.deadline_ticks);
    check(defeat.snapshot().outcome == Outcome::destroyed && defeat.save(file, error) &&
          defeat.load(file, error), "Explicit defeat did not take precedence over deadline fallback");
    p.mission->triggers.front().event.ticks++;
    Session timeout(p);
    until(timeout, p.deadline_ticks);
    check(timeout.snapshot().outcome == Outcome::not_charged && timeout.save(file, error) &&
          timeout.load(file, error), "Mission without a decision failed to time out");
}

Project patrol_map() {
    auto p = arena(ObjectiveMode::survival);
    p.width = 16;
    p.height = 9;
    p.terrain.assign(p.width * p.height, {});
    p.deadline_ticks = 500;
    p.id_high_water = 100;
    p.waves.clear();
    for (auto& profile : p.actor_stats)
        if (profile.speed) profile.speed = 128;
    p.mission.emplace();
    return p;
}

void squad_route(const fs::path& file, const fs::path& replay) {
    using C = MissionCheckKind;
    using A = MissionActionKind;
    auto p = patrol_map();
    p.placements = {{8, Actor::scout, {5, 3}}, {11, Actor::scout, {5, 4}}};
    auto& doc = *p.mission;
    doc.squads = {{1, "Vanguard", {11, 8}}};
    doc.routes = {{5, "Crossing", false, {{7, 3}, {13, 3}}}};
    doc.regions = {{1, "Gate", {6, 0}, {6, 8}}};
    doc.triggers = {
        {101, "Dispatch", {C::start}, 0, {}, {{A::block_region, 1, {}}, {A::assign_route, 1, {}, 5}}},
        {102, "Open", {C::time_reached, 0, 8}, 0, {}, {{A::open_region, 1, {}}}},
        {103, "Arrived", {C::squad_route_complete, 1}, 0, {}, {{A::victory, 0, {}}}}
    };
    std::string error;
    Session game(p), loaded(p), played(p);
    const auto& frame = game.snapshot();
    const auto& orders = frame.mission->route_orders;
    until(game, 7);
    check(orders.size() == 2 && orders[0].actor == 8 && orders[1].actor == 11 &&
          !orders[0].waypoint && !orders[1].waypoint && frame.units[0].cell == Cell{5, 3},
          "Squad advanced its route through a closed gate");
    until(game, 11);
    check(orders.front().waypoint == 1 && !orders.front().finished &&
          game.save(file, error) && bytes(file).starts_with("SWITCHYARD-SAVE-6\n") &&
          loaded.load(file, error) && loaded.state_checksum() == game.state_checksum(),
          "Failed to resume an active squad crossing");
    std::vector<std::uint32_t> arrivals;
    while (frame.outcome == Outcome::playing && frame.tick < 60) {
        game.step();
        loaded.step();
        check(game.state_checksum() == loaded.state_checksum(), "Resumed patrol diverged");
        for (const auto& e : frame.events) {
            if (e.kind != EventKind::mission_route_finished) continue;
            check(e.cell == Cell{13, 3}, "Wrong patrol completion marker");
            arrivals.push_back(e.actor);
        }
    }
    std::ranges::sort(arrivals);
    check(arrivals == std::vector<std::uint32_t>{8, 11} && frame.outcome == Outcome::departed &&
          event(frame, EventKind::mission_route_finished) && frame.units[0].cell != frame.units[1].cell &&
          orders.front().finished && orders.back().finished, "Squad did not finish together with distinct cells");
    check(game.save(file, error) && loaded.load(file, error) && loaded.write_replay(replay, error) &&
          played.replay(replay, error) && played.state_checksum() == game.state_checksum(),
          "Completed patrol save or replay diverged");
    doc.routes.front().points.back().x++;
    Session changed(p);
    check(!changed.load(file, error) && !changed.replay(replay, error), "Patrol absent from project identity");

    // Also keep an order stationary when the waypoint itself is sealed.
    doc.regions.front().from.x = doc.regions.front().to.x = 7;
    Session closed(p);
    until(closed, 7);
    check(closed.snapshot().units[0].cell == Cell{5, 3} &&
          closed.snapshot().mission->route_orders.front().waypoint == 0, "Closed marker counted as reached");
}

void reinforcement_route(const fs::path& file, const fs::path& replay) {
    using C = MissionCheckKind;
    using A = MissionActionKind;
    auto p = patrol_map();
    p.placements = {{11, Actor::crawler, {6, 4}}};
    p.waves = {{-1, Actor::raider, {7, 4}, 9}};
    auto& doc = *p.mission;
    doc.squads = {{1, "Rearguard", {9}}};
    doc.routes = {{5, "Evade", false, {{13, 4}}}};
    doc.triggers = {
        {101, "Preassign", {C::start}, 0, {}, {{A::assign_route, 1, {}, 5}}},
        {102, "Deploy", {C::time_reached, 0, 4}, 0, {}, {{A::spawn_wave, 9, {}}}},
        {103, "Signal", {C::squad_route_complete, 1}, 0, {}, {{A::message, 0, "At station"}}},
        {104, "Resume pursuit", {C::time_reached, 0, 40}, 0, {}, {{A::stop_squad, 1, {}}}}
    };
    std::string error;
    Session game(p), loaded(p), played(p);
    const auto& frame = game.snapshot();
    until(game, 4);
    check(frame.units.size() == 1 && frame.mission->route_orders.size() == 1 &&
          !frame.mission->fired[2] && game.save(file, error) && loaded.load(file, error),
          "Unspawned patrol order lost or completed early");
    game.step();
    check(frame.units.front().id == 9 && frame.units.front().x256 > 7 * 256 &&
          frame.units.back().hp < frame.units.back().max_hp, "Hostile patrol failed to fire while moving away");
    until(game, 39);
    until(loaded, 39);
    check(frame.units.front().cell == Cell{13, 4} && frame.mission->route_orders.front().finished &&
          frame.mission->fired[2] && loaded.state_checksum() == game.state_checksum(),
          "Hostile abandoned its station or lost a pending assignment");
    until(game, 45);
    check(frame.mission->route_orders.empty() && frame.units.front().cell.x < 13 &&
          game.write_replay(replay, error) && played.replay(replay, error) &&
          game.state_checksum() == played.state_checksum(), "Stopping patrol failed to restore hostile pursuit");
}

void dense_station() {
    auto p = patrol_map();
    p.width = 48;
    p.height = 32;
    p.terrain.resize(p.width * p.height);
    p.placements.clear();
    auto& doc = *p.mission;
    doc.squads = {{1, "Column", {}}};
    doc.routes = {{1, "Muster", false, {{40, 16}}}};
    doc.triggers = {
        {1, "Start", {MissionCheckKind::start}, 0, {}, {{MissionActionKind::assign_route, 1, {}, 1}}},
        {2, "Assembled", {MissionCheckKind::squad_route_complete, 1}, 0, {}, {{MissionActionKind::victory, 0, {}}}}
    };
    for (int i = 0; i < mission_max_squad_members; ++i) {
        const auto id = static_cast<std::uint32_t>(i + 1);
        p.placements.push_back({id, Actor::scout, {2 + i / 8, 12 + i % 8}});
        doc.squads.front().members.push_back(id);
    }
    Session game(p);
    const auto& f = game.snapshot();
    while (f.outcome == Outcome::playing) game.step();
    check(f.outcome == Outcome::departed, "Full squad blocked itself at a shared station");
    for (const auto& unit : f.units) {
        const int dx = unit.cell.x - 40, dy = unit.cell.y - 16;
        check(dx * dx + dy * dy <= 16 && std::ranges::count(f.units, unit.cell, &Unit::cell) == 1,
              "Unit assigned outside the station or on top of another member");
    }
}

void patrol_overrides(const fs::path& file, const fs::path& replay) {
    using C = MissionCheckKind;
    using A = MissionActionKind;
    auto p = patrol_map();
    p.placements = {{2, Actor::scout, {1, 1}}, {4, Actor::crawler, {1, 7}}, {7, Actor::raider, {15, 8}}};
    auto& doc = *p.mission;
    doc.squads = {{1, "Patrol", {2, 4}}, {3, "Scout", {2}}};
    doc.routes = {{5, "Station", false, {{9, 7}}}, {6, "Loop", true, {{4, 1}, {1, 1}}}};
    doc.triggers = {{101, "Split", {C::start}, 0, {},
                     {{A::assign_route, 1, {}, 5}, {A::assign_route, 3, {}, 6}}}};
    Session game(p);
    game.step();
    const auto& frame = game.snapshot();
    const auto& orders = frame.mission->route_orders;
    check(orders.size() == 2 && orders[0].route == 6 && orders[0].radius == 0 && orders[1].route == 5,
          "Overlapping squads lost last route assignment");
    check(!game.move(2, {16, 1}) && !game.repair(2, 4) && !game.attack(2, 4) && orders.size() == 2,
          "Rejected input interrupted patrol");
    Session attack = game, move = game;
    check(attack.attack(2, 7) && attack.snapshot().mission->route_orders.size() == 1 &&
          attack.snapshot().mission->route_orders.front().actor == 4 && attack.repair(4, 2) &&
          attack.snapshot().mission->route_orders.empty(), "Attack or repair failed to override patrol");
    check(move.move(2, {1, 5}) && move.snapshot().mission->route_orders.size() == 1 &&
          move.snapshot().mission->route_orders.front().actor == 4, "Move affected the wrong patrol member");
    until(game, 7);
    check(frame.units.front().cell == Cell{4, 1} && orders.front().waypoint == 1, "Loop missed its first marker");
    std::string error;
    Session loaded(p);
    check(game.save(file, error) && loaded.load(file, error), "Failed to restore looping patrol");
    until(game, 13);
    until(loaded, 13);
    check(frame.units.front().cell == Cell{1, 1} && !orders.front().waypoint && !orders.front().finished,
          "Loop ended instead of wrapping");
    check(std::ranges::none_of(frame.events, [](const Event& e) {
              return e.kind == EventKind::mission_route_finished && e.actor == 2;
          }) && loaded.state_checksum() == game.state_checksum(), "Loop completion event or replay mismatch");
    check(game.stop(2) && orders.size() == 1 && orders.front().actor == 4, "Stop interrupted another actor");
    until(game, 20);
    check(frame.units.front().cell == Cell{1, 1} && game.write_replay(replay, error) &&
          loaded.replay(replay, error) && loaded.state_checksum() == game.state_checksum(),
          "Stopped loop moved again or replay diverged");
}

void squad_persistence(const fs::path& file, const fs::path& replay) {
    std::string error;
    for (const auto mode : {ObjectiveMode::elimination, ObjectiveMode::survival}) {
        auto p = arena(mode);
        Session game(p), loaded(p), played(p);
        check(game.move(1, {2, 2}), "No move in a train-free mission");
        until(game, 5);
        check(game.save(file, error) && loaded.load(file, error), "No mid-battle resume");
        until(game, p.deadline_ticks);
        until(loaded, p.deadline_ticks);
        check(game.state_checksum() == loaded.state_checksum() && loaded.write_replay(replay, error) &&
              played.replay(replay, error) && played.state_checksum() == game.state_checksum(),
              "Train-free continuation/replay diverged");
        check(played.save(file, error) && loaded.load(file, error) &&
              loaded.snapshot().outcome == Outcome::departed, "Cannot restore completed non-evacuation mission");
        p.objective = mode == ObjectiveMode::elimination ? ObjectiveMode::survival : ObjectiveMode::elimination;
        Session altered(p);
        check(!altered.load(file, error) && !altered.replay(replay, error) && !altered.snapshot().tick,
              "Different objective accepted the same save or replay");
        auto tape = bytes(replay);
        const auto at = tape.find("move 1 2 2");
        check(at != std::string::npos, "Missing recorded movement");
        tape.replace(at, 10, "feeds 3");
        std::ofstream(replay, std::ios::binary) << tape;
        Replay invalid;
        check(!game.read_replay(replay, invalid, error), "Power orders parsed in a train-free recording");
    }
}

void expanded_maps(const fs::path& file, const fs::path& replay) {
    auto p = arena(ObjectiveMode::survival);
    p.placements = {{1, Actor::scout, {0, 0}}};
    p.actor_stats[static_cast<std::size_t>(Actor::scout)].speed = 128;
    p.deadline_ticks = 5000;
    p.waves.clear();
    std::string error;
    for (auto size : {Cell{1, 256}, Cell{256, 1}, Cell{199, 83}, Cell{256, 256}}) {
        p.width = size.x;
        p.height = size.y;
        p.terrain.assign(p.width * p.height, {});
        const Cell far{size.x - 1, size.y - 1};
        Session game(p), resumed(p), played(p);
        check(!game.move(1, {size.x, 0}) && !game.move(1, {0, size.y}) &&
              game.move(1, far), "Rectangular bounds or long route rejected");
        until(game, 177);
        check(game.save(file, error) && resumed.load(file, error), "Expanded map resume failed");
        for (auto* session : {&game, &resumed}) {
            until(*session, 800);
            const auto& scout = session->snapshot().units.front();
            check(scout.cell == far && scout.x256 == far.x * 256 && scout.y256 == far.y * 256,
                  "Far corner unreachable or coordinate truncated");
            check(session->move(1, {0, 0}), "Large map return order");
            until(*session, 1600);
            check(scout.cell == Cell{0, 0}, "Repeated corner route failed");
        }
        check(game.state_checksum() == resumed.state_checksum() && game.write_replay(replay, error) &&
              played.replay(replay, error) && game.state_checksum() == played.state_checksum(),
              "Expanded map path depended on search history");
    }
    Session scripted(p);
    scripted.set_campaign_driver(std::make_shared<ScriptedMission>());
    scripted.step();
    const auto closed = scripted.campaign_blocks();
    check(closed.size() == 2 && closed.front() == Cell{0, 0} && closed.back() == Cell{255, 255} &&
          scripted.campaign_blocked(closed.back()), "Expanded campaign block index");
    scripted.step();
    check(scripted.campaign_blocks().empty() && !scripted.campaign_blocked({255, 255}),
          "Stale campaign closure after reopening");

    for (bool vertical : {true, false}) {
        auto crossing = p;
        crossing.width = vertical ? 256 : 75;
        crossing.height = vertical ? 75 : 256;
        crossing.terrain.resize(crossing.width * crossing.height);
        const auto point = [&](int along, int across) {
            return vertical ? Cell{along, across} : Cell{across, along};
        };
        const auto far = point(255, 0);
        for (int i = 0; i < 75; ++i) crossing.terrain[crossing.index(point(129, i))].tile = Tile::water;
        Session sealed(crossing);
        check(sealed.move(1, far), "Legal destination across barrier rejected");
        until(sealed, 100);
        check(sealed.snapshot().units.front().cell == Cell{0, 0}, "Crossed impassable water");
        crossing.terrain[crossing.index(point(129, 74))].tile = Tile::road;
        Session bridge(crossing);
        check(bridge.move(1, far), "Single-cell bridge order failed");
        until(bridge, 1000);
        check(bridge.snapshot().units.front().cell == far && bridge.move(1, {0, 0}),
              "Cannot navigate to the only crossing");
        until(bridge, 2000);
        check(bridge.snapshot().units.front().cell == Cell{0, 0}, "Reverse bridge route failed");
    }
    auto ranged = p;
    ranged.width = 256;
    ranged.height = 1;
    ranged.terrain.resize(256);
    ranged.terrain[128].tile = Tile::water;
    ranged.placements.push_back({2, Actor::raider, {130, 0}});
    Session attack(ranged);
    check(attack.attack(1, 2), "Ranged order across barrier rejected");
    until(attack, 270);
    check(attack.snapshot().units.front().cell.x < 128 &&
          attack.snapshot().units.back().hp < attack.snapshot().units.back().max_hp,
          "A water barrier incorrectly blocked a ranged firing position");

    // Upper-bound save fixture. Reserve distinct cells for a full opening
    // reinforcement wave and exercise every accepted input slot.
    for (int i = 1; i < max_placements; ++i)
        p.placements.push_back({static_cast<std::uint32_t>(i + 1), Actor::crate, {i % 256, i / 256}});
    for (int i = 0; i < 1024; ++i)
        p.waves.push_back({0, Actor::raider, {i % 256, 200 + i / 256}});
    Session dense(p), copy(p);
    for (int i = 0; i < 16'384; ++i) check(dense.stop(1), "Failed to fill input history");
    check(dense.snapshot().units.size() == max_placements + 1024 &&
          dense.save(file, error) && copy.load(file, error) &&
          dense.state_checksum() == copy.state_checksum(), "Dense map checkpoint did not fit");
    const auto saved = bytes(file);
    std::uint32_t trailer = 0;
    for (int i = 0; i < 4; ++i)
        trailer |= static_cast<std::uint32_t>(static_cast<unsigned char>(saved[saved.size()-4+i])) << (8*i);
    check(trailer == dense.state_checksum(), "Cached map checksum differs from complete save trailer");
    check(dense.write_replay(replay, error) && copy.replay(replay, error) &&
          copy.state_checksum() == trailer, "Full input history failed to replay");
    std::cout << "256 x 256 save, 5120 units, 16384 inputs: " << saved.size() << " bytes\n";
    p.placements.push_back({8500, Actor::crate, {255, 255}});
    bool refused = false;
    try { Session too_many(p); } catch (const std::invalid_argument&) { refused = true; }
    check(refused, "Actor cap grew with terrain size");
    p.placements.resize(1);
    p.waves.clear();
    for (auto size : {Cell{257, 1}, Cell{1, 257}}) {
        p.width = size.x;
        p.height = size.y;
        p.terrain.resize(p.width * p.height);
        refused = false;
        try { Session too_large(p); } catch (const std::invalid_argument&) { refused = true; }
        check(refused, "Map axis over 256 accepted");
    }
}

void persistence() {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("sy-sim-test-" + std::to_string(stamp));
    check(fs::create_directory(dir), "create private test folder");
    const auto file = dir / "play.sav";
    const auto copy = dir / "copy.sav";
    const auto bad = dir / "broken.sav";
    const auto replay = dir / "mission.syr";
    std::string error;
    auto p = make_brinehook();
    Session game(p), restored(p);
    until(game, 1200);
    check(game.set_feeds(charge_and_sentry), "save during switch");
    check(game.move(6, {24, 9}) && game.repair(7, 1), "queue movement and repair");
    check(game.save(file, error) && restored.load(file, error), "restore pending orders");
    game.step();
    restored.step();
    check(event(restored.snapshot(), EventKind::transfer_started), "restored pending event");
    check(game.save(file, error) && restored.save(copy, error) && bytes(file) == bytes(copy),
          "serialized states differ after pending orders");
    until(game, 1208);
    const auto& f = game.snapshot();
    check(f.transfer_remaining && (f.units[5].x256 % 256 || f.units[5].y256 % 256),
          "in-flight movement fixture");
    check(game.save(file, error), "replace an existing save");
    const auto saved = bytes(file);
    check(restored.load(file, error) && restored.save(copy, error) && bytes(copy) == saved,
          "loading a mid-move save changed state");
    for (int checkpoint : {1300, 1600, 3300, 5500, p.deadline_ticks}) {
        until(game, checkpoint);
        until(restored, checkpoint);
        check(game.save(file, error) && restored.save(copy, error) && bytes(file) == bytes(copy),
              "resumed state diverged");
        check(restored.load(file, error), "restore later battle checkpoint");
    }
    const auto stable = bytes(file);
    const auto rejected = [&](const std::string& invalid) {
        std::ofstream out(bad, std::ios::binary);
        out.write(invalid.data(), static_cast<std::streamsize>(invalid.size()));
        out.close();
        check(!restored.load(bad, error) && !error.empty(), "accepted broken save");
        check(restored.save(copy, error) && bytes(copy) == stable, "bad save altered live game");
    };
    rejected("");
    rejected(saved.substr(0, saved.size() / 2));
    rejected("SWITCHYARD-SAVE-99\n" + saved);
    auto corrupt = saved;
    corrupt[corrupt.size() - 6] ^= 1;
    rejected(corrupt);
    rejected(std::string(2 * 1024 * 1024 + 1, 'x'));
    ++p.drain_ticks;
    Session changed(p);
    check(!changed.load(file, error) && !error.empty() && !changed.snapshot().tick,
          "save accepted a different project revision");
    check(!game.save(file / "blocked.sav", error) && bytes(file) == stable,
          "invalid output path changed the saved game");

    check(restored.write_replay(replay, error), "export replay from loaded save");
    Replay tape;
    check(game.read_replay(replay, tape, error) && tape.inputs.size() == 3 &&
          tape.inputs[0].type == OrderType::feeds && tape.inputs[1].type == OrderType::move &&
          tape.inputs[2].type == OrderType::repair, "accepted input order");
    Session player(game.project());
    check(player.replay(replay, error) && player.state_checksum() == game.state_checksum() &&
          player.save(copy, error) && bytes(copy) == stable, "full replay diverged");
    check(!changed.replay(replay, error) && !changed.snapshot().tick, "replay project mismatch");
    auto invalid_replay = bytes(replay);
    const auto at = invalid_replay.find("move 6 24 9");
    check(at != std::string::npos, "human-readable movement order");
    invalid_replay.replace(at, 11, "move 6 25 9");
    std::ofstream(bad, std::ios::binary) << invalid_replay;
    check(!player.replay(bad, error) && player.state_checksum() == game.state_checksum(),
          "divergent replay replaced the current session");

    auto skirmish = yard();
    skirmish.placements.push_back({10, Actor::raider, {9, 3}});
    Session partial(skirmish), resumed(skirmish);
    check(partial.attack(3, 10) && !partial.repair(3, 10), "attack issued, invalid order ignored");
    until(partial, 7);
    check(partial.stop(3) && partial.write_replay(replay, error) && resumed.replay(replay, error),
          "replay a paused game ending on a stop order");
    check(partial.state_checksum() == resumed.state_checksum() &&
          partial.read_replay(replay, tape, error) && tape.inputs.size() == 2 &&
          tape.end_tick == 7 && tape.expected_checksum == partial.state_checksum(), "partial tape");
    workshop(file, replay);
    durable_waves(file, replay);
    mission_progress(file, replay);
    squad_route(file, replay);
    reinforcement_route(file, replay);
    patrol_overrides(file, replay);
    squad_persistence(file, replay);
    expanded_maps(file, replay);
    fs::remove(replay);
    fs::remove(bad);
    fs::remove(copy);
    fs::remove(file);
    check(fs::remove(dir), "save left temporary files");
}

void sample() {
    auto p = make_brinehook();
    for (int mode = 0; mode < 3; ++mode) {
        Session s(p);
        if (mode > 0) check(s.set_feeds(charge_and_sentry), "sample sentry");
        if (mode == 2) {
            check(s.move(6, {24, 9}) && s.repair(7, 1), "deploy sample units");
        }
        const auto& f = s.snapshot();
        while (f.outcome == Outcome::playing) s.step();
        std::cout << "Brinehook strategy " << mode << " ended at " << f.tick
                  << " ticks, train HP " << f.units[0].hp << '\n';
        if (mode == 2) check(f.outcome == Outcome::departed && f.units[0].hp == 440,
                             "coordinated defence should win at full health");
        else check(f.outcome == Outcome::destroyed, "passive defence should lose");
    }
}

} // namespace

int main() {
    try {
        power_timeline();
        interruptions();
        paths();
        outcomes();
        squad_objectives();
        squad_targets();
        dense_station();
        orders();
        reinforcement_order();
        rerun();
        persistence();
        sample();
        std::cout << "Simulation tests passed\n";
    } catch (const std::exception& e) {
        std::cerr << "Simulation test failed: " << e.what() << '\n';
        return 1;
    }
}
