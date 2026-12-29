#include "content.hpp"
#include "look.hpp"
#include "menu.hpp"
#include "sample.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;
using namespace sy;

namespace {
void check(bool passed, const std::string& detail) {
    if (!passed) throw std::runtime_error(detail);
}

std::string bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    check(file.good(), "Unable to read a test file.");
    return {std::istreambuf_iterator<char>(file), {}};
}

void generic_projects(const fs::path& root, const fs::path& player) {
    std::string error;
    Project p;
    p.width = 4;
    p.height = 3;
    p.terrain.resize(12);
    p.title = "Fort on the ridge";
    p.deadline_ticks = 250;
    p.charge_ticks = p.transfer_ticks = p.flood_ticks = p.drain_ticks = 0;
    p.initial_feeds = 0;
    const auto draft = root / "empty.syd";
    for (const auto mode : {ObjectiveMode::elimination, ObjectiveMode::survival}) {
        p.objective = mode;
        p.placements.clear();
        p.waves.clear();
        check(save_project(p, draft, error), error);
        Project loaded;
        check(load_project(draft, loaded, error) && loaded == p, "Empty draft did not round trip.");

        p.placements = {{1, Actor::walker, {1, 1}}, {2, Actor::crawler, {0, 0}}};
        p.waves.push_back({30, Actor::raider, {3, 2}});
        auto unused = p;
        unused.charge_ticks = p.deadline_ticks + 1;
        unused.initial_feeds = 7;
        check(validate(unused, error), "An inactive setting blocked a generic project.");
        unused.initial_feeds = 8;
        check(!validate(unused, error), "Accepted invalid circuit bits.");
        unused = p;
        unused.deadline_ticks = 0;
        check(!validate(unused, error), "Accepted a mission without a deadline.");
        unused = p;
        unused.charge_ticks = -1;
        check(!validate(unused, error), "Accepted a negative duration.");
        const std::string name(objective_code(mode));
        const auto folder = root / name;
        const auto archive = root / (name + ".zip");
        check(export_game(p, player, folder, error), error);
        check(export_zip(p, player, archive, error), error);
        check(load_project(folder / "game.syd", loaded, error) && loaded == p,
              "Train-free deployment did not round trip.");
        check(bytes(folder / "game.syd").find("\nobjective " + name + "\n") != std::string::npos,
              "Mission objective missing from game data.");
        check(bytes(folder / "manifest.json").find("\"objective\": \"" + name + "\"") != std::string::npos,
              "Missing release objective.");
        const auto help = bytes(folder / "Play.txt");
        check(help.find("train") == std::string::npos && help.find("gantry") == std::string::npos &&
              help.find("circuit") == std::string::npos && help.find("12.5 seconds") != std::string::npos &&
              help.find(mode == ObjectiveMode::elimination ? "Elimination" : "Survival") != std::string::npos,
              "Generic release contained an unrelated mission guide.");
        const auto zip = bytes(archive);
        for (const auto* file : {"Game.exe", "game.syd", "manifest.json", "Play.txt"}) {
            check(zip.find(bytes(folder / file)) != zip.npos, "Generic ZIP differed from its folder.");
            fs::remove(folder / file);
        }
        fs::remove(folder);
        fs::remove(archive);
    }
    fs::remove(draft);
}

void rectangular_projects(const fs::path& root, const fs::path& player) {
    std::string error;
    const auto source = root / "Rectangle.syd";
    const auto package = root / "Long coast";
    const auto archive = root / "Long coast.zip";
    Project p, loaded;
    p.title = "Long coast";
    p.objective = ObjectiveMode::survival;
    for (const auto size : {Cell{1, 256}, Cell{256, 1}, Cell{77, 209}, Cell{256, 137}, Cell{256, 256}}) {
        p.width = size.x;
        p.height = size.y;
        p.terrain.resize(static_cast<std::size_t>(p.width * p.height));
        for (int y = 0; y < p.height; ++y) {
            for (int x = 0; x < p.width; ++x) {
                const auto i = static_cast<std::size_t>(y * p.width + x);
                p.terrain[i] = {x % 5 ? Tile::dirt : Tile::grass,
                                static_cast<std::uint8_t>((x + 3 * y) % 8), y % 9 == 0};
            }
        }
        p.placements = {{1, Actor::scout, {p.width - 1, p.height - 1}}};
        p.waves = {{50, Actor::raider, {0, 0}}};
        check(save_project(p, source, error), error);
        check(load_project(source, loaded, error) && loaded == p, "Rectangular terrain changed on reload.");
        if (size == Cell{256, 137}) {
            check(export_game(p, player, package, error), error);
            check(export_zip(p, player, archive, error), error);
            check(load_project(package / "game.syd", loaded, error) && loaded == p, "Large deployment changed.");
            const auto manifest = bytes(package / "manifest.json");
            check(manifest.find("\"map_width\": 256,") != manifest.npos &&
                  manifest.find("\"map_height\": 137,") != manifest.npos, "Incorrect package dimensions.");
            const auto zip = bytes(archive);
            check(zip.find(bytes(source)) != zip.npos && zip.find(manifest) != zip.npos,
                  "Large ZIP lost map bytes or metadata.");
            for (const auto* file : {"Game.exe", "game.syd", "manifest.json", "Play.txt"})
                fs::remove(package / file);
            fs::remove(package);
            fs::remove(archive);
        }
    }
    // Exercise the full terrain, actor and wave budgets together, using
    // long names, large placement IDs and three-digit map coordinates.
    p.placements.clear();
    for (int i = 0; i < max_placements; ++i)
        p.placements.push_back({1'000'000'000u - static_cast<unsigned>(i), Actor::enemy_walker,
                                {255 - i % 128, 255 - i / 128}});
    p.deadline_ticks = 24 * 60 * 60 * ticks_per_second;
    p.waves.assign(1024, Wave{p.deadline_ticks - 1, Actor::enemy_walker, {125, 195}});
    check(save_project(p, source, error), error);
    check(load_project(source, loaded, error) && loaded == p, "Full map budget failed to round trip.");
    const auto dense = bytes(source);
    p.placements.push_back({1, Actor::walker, {0, 0}});
    check(!save_project(p, source, error) && bytes(source) == dense, "Exceeded placement budget.");
    auto corrupt = dense;
    corrupt.replace(corrupt.find("actors 4096"), 11, "actors 4097");
    std::ofstream(source, std::ios::binary) << corrupt;
    check(!load_project(source, loaded, error) && error.find("4096") != error.npos,
          "The reader did not enforce the placement budget.");
    for (const auto& dimensions : {"257 1", "1 257", "0 256", "256 0", "-1 20"}) {
        auto invalid = dense;
        invalid.replace(invalid.find("size 256 256") + 5, 7, dimensions);
        std::ofstream(source, std::ios::binary) << invalid;
        check(!load_project(source, loaded, error) && error.find("256") != error.npos,
              "Invalid dimensions were not rejected at the map header.");
    }
    p.placements.pop_back();
    check(loaded == p, "An invalid map replaced the current project.");
    std::uint32_t id = 73;
    check(!allocate_actor_id(p, id, error) && id == 73 && p == loaded,
          "Failed allocation partially changed the legacy map.");
    check(stabilize_actor_ids(p, error) && p.id_high_water == max_actor_id &&
          p.waves.back().id == max_actor_id, "The last legacy reinforcement ID was lost.");
    check(save_project(p, source, error) && load_project(source, loaded, error) && p == loaded,
          "Full version 4 map failed to round trip.");
    // Escaping every byte doubles the size of the longest legal free-text
    // records. A full mission must fit alongside a full terrain and actor list.
    auto& m = p.mission.emplace();
    const std::string name(mission_max_name, '"');
    m.briefing = std::string(mission_max_text, '\\');
    for (std::uint32_t i = 1; i <= mission_max_regions; ++i)
        m.regions.push_back({i, name, {100, 100}, {255, 255}});
    for (std::uint32_t i = 1; i <= mission_max_objectives; ++i)
        m.objectives.push_back({i, name, m.briefing});
    for (std::uint32_t i = 1; i <= mission_max_squads; ++i) {
        auto& squad = m.squads.emplace_back(MissionSquad{i, name, {}});
        for (std::uint32_t j = 0; j < mission_max_squad_members; ++j)
            squad.members.push_back(max_actor_id - (i - 1) * mission_max_squad_members - j);
    }
    for (std::uint32_t i = 1; i <= mission_max_routes; ++i) {
        auto& route = m.routes.emplace_back(MissionRoute{i, name, true, {}});
        for (int j = 0; j < mission_max_waypoints; ++j) route.points.push_back({255 - j, 255 - j});
    }
    for (std::uint32_t i = 1; i <= mission_max_triggers; ++i) {
        MissionTrigger trigger;
        trigger.id = i;
        trigger.name = name;
        trigger.event = {MissionCheckKind::unit_destroyed, max_actor_id};
        trigger.conditions.assign(mission_max_conditions, {MissionCheckKind::unit_destroyed, max_actor_id});
        trigger.actions.assign(mission_max_actions, {MissionActionKind::message, 0, m.briefing});
        m.triggers.push_back(trigger);
    }
    check(save_project(p, source, error) && fs::file_size(source) > 512 * 1024 &&
          load_project(source, loaded, error) && p == loaded, "Full mission document failed to round trip.");
    fs::resize_file(source, 4 * 1024 * 1024 + 1);
    check(!load_project(source, loaded, error) && p == loaded, "Accepted oversized version 4 data.");
    fs::remove(source);
}

void stable_actors(const fs::path& root, const fs::path& player) {
    const auto source = root / "Permanence.syd";
    const auto folder = root / "Permanence";
    const auto archive = root / "Permanence.zip";
    std::string error;
    Project p, loaded;
    p.width = p.height = 5;
    p.terrain.resize(25);
    p.objective = ObjectiveMode::elimination;
    p.placements = {{7, Actor::crate, {1, 1}}, {2, Actor::walker, {0, 0}}};
    p.waves = {{20, Actor::enemy_walker, {4, 4}}, {10, Actor::raider, {3, 3}}, {10, Actor::raider, {3, 2}}};
    check(save_project(p, source, error) && load_project(source, loaded, error) && p == loaded, error);
    const auto legacy = bytes(source);
    check(legacy.starts_with("SWITCHYARD 3\n") && wave_id(p, 0) == 10 && wave_id(p, 1) == 8 &&
          wave_id(p, 2) == 9, "Legacy spawn order changed.");
    auto bad = p;
    bad.waves[1].id = 19;
    const auto mixed = bad;
    check(!stabilize_actor_ids(bad, error) && bad == mixed, "Mixed automatic and explicit IDs accepted.");
    bad = p;
    bad.waves[0].at_tick = -1;
    check(!validate(bad, error), "Legacy wave accepted a dormant entry.");

    std::uint32_t id{};
    check(allocate_actor_id(p, id, error) && id == 11 && p.waves[0].id == 10 &&
          p.waves[1].id == 8 && p.waves[2].id == 9, "Stable chronological migration failed.");
    p.waves.insert(p.waves.begin(), {1, Actor::raider, {0, 4}, id});
    check(allocate_actor_id(p, id, error) && id == 12, error);
    p.placements.push_back({id, Actor::scout, {2, 2}});
    const auto stable = p;
    check(stabilize_actor_ids(p, error) && p == stable, "Stabilization changed assigned IDs.");
    p.placements.pop_back(); // Retire the largest ID even though its placement is gone.
    p.placements.erase(p.placements.begin());
    p.waves.erase(p.waves.begin() + 2);
    p.waves[1].at_tick = 3;
    check(save_project(p, source, error) && load_project(source, loaded, error) && loaded == p, error);
    const auto v4 = bytes(source);
    check(v4.starts_with("SWITCHYARD 4\n") && v4.find("\nid_high_water 12\n") != v4.npos &&
          v4.find("\n10 3 enemy_walker 4 4\n") != v4.npos, "ID or high-water record missing.");
    const auto malformed = [&](std::string_view before, std::string_view after) {
        auto text = v4;
        text.replace(text.find(before), before.size(), after);
        std::ofstream(source, std::ios::binary) << text;
        check(!load_project(source, loaded, error) && !error.empty() && loaded == p,
              "Invalid ID data replaced a valid project.");
    };
    malformed("id_high_water 12", "id_high_water 10");
    malformed("id_high_water 12", "id_high_water 0");
    malformed("id_high_water 12", "id_high_water -1");
    malformed("id_high_water 12", "");
    malformed("10 3 enemy_walker", "0 3 enemy_walker");
    malformed("10 3 enemy_walker", "2 3 enemy_walker");
    malformed("10 3 enemy_walker", "9 3 enemy_walker");
    malformed("10 3 enemy_walker", "1000001025 3 enemy_walker");
    malformed("10 3 enemy_walker", "10 -2 enemy_walker");
    malformed("\nend\n", "\nmission 2\nend\n");
    malformed("\nend\n", "\nmission 1\nend\n");
    std::ofstream(source, std::ios::binary) << legacy << std::string(512 * 1024, ' ');
    check(!load_project(source, loaded, error), "Version 4 raised the legacy size limit.");

    check(allocate_actor_id(loaded, id, error) && id == 13 && wave_id(loaded, 1) == 10 &&
          loaded.waves[2].id == 9, "Deleted actor ID reused or earlier reinforcement changed a binding.");
    loaded.waves.push_back({-1, Actor::enemy_walker, {4, 0}, id});
    auto& mission = loaded.mission.emplace();
    mission.briefing = "Protect the \"Aster\" outpost.";
    mission.objectives = {{1, "Break the advance", "Destroy the approaching walker."},
                          {2, "Do not reveal", "Secret", false, false}};
    mission.triggers = {
        {1, "Reserve", {MissionCheckKind::start}, 0, {}, {{MissionActionKind::spawn_wave, 13, {}}}},
        {2, "End", {MissionCheckKind::unit_destroyed, 10}, 0, {},
            {{MissionActionKind::complete_objective, 1, {}}, {MissionActionKind::victory, 0, {}}}}
    };
    check(save_project(loaded, source, error), error);
    const auto authored = bytes(source);
    check(authored.find("\nmission 1\n") != authored.npos && authored.ends_with("endmission\nend\n"),
          "Mission document was not framed correctly.");
    check(load_project(source, p, error) && p == loaded, error);
    for (auto index : {1, 3}) {
        bad = p;
        bad.waves.erase(bad.waves.begin() + index);
        check(!save_project(bad, source, error) && !error.empty() && bytes(source) == authored,
              "A missing mission target replaced the previous save.");
    }
    check(export_game(p, player, folder, error) && export_zip(p, player, archive, error), error);
    const auto manifest = bytes(folder / "manifest.json");
    const auto guide = bytes(folder / "Play.txt");
    const auto zip = bytes(archive);
    check(manifest.find("\"content_version\": 4") != manifest.npos &&
          manifest.find("\"authored_mission\": true") != manifest.npos &&
          guide.find(mission.briefing) != guide.npos && guide.find("Break the advance") != guide.npos &&
          guide.find("Do not reveal") == guide.npos && guide.find("Defeat all enemies") == guide.npos,
          "Published mission instructions exposed a secret or used fallback rules.");
    for (auto* name : {"Game.exe", "Play.txt", "game.syd", "manifest.json"}) {
        const auto payload = bytes(folder / name);
        check(zip.find(payload) != zip.npos, "ZIP lost authored mission data.");
        if (std::string_view(name) == "game.syd") check(payload == authored, "Published IDs changed.");
        fs::remove(folder / name);
    }
    fs::remove(folder);
    fs::remove(archive);
    p.mission.reset();
    p.placements.clear();
    p.waves.clear();
    check(save_project(p, source, error) && load_project(source, loaded, error) &&
          allocate_actor_id(loaded, id, error) && id == 14, "Deleting the last actor reset the ID sequence.");
    p.id_high_water = 0;
    p.mission.emplace().briefing = "Draft without actors";
    check(save_project(p, source, error) && load_project(source, loaded, error) && p == loaded,
          "An empty mission draft did not round trip.");
    fs::remove(source);
}

void squad_routes(const fs::path& root) {
    std::string error;
    // Canonical mission v1 bytes are embedded in existing saves and replays.
    const std::string legacy =
        "SWITCHYARD-MISSION 1\nbriefing \"Move out\"\nregions 0\nobjectives 0\ntriggers 1\n"
        "trigger 5 0 \"Go\"\nevent start 0 0\nconditions 0\nactions 1\ndo message 0 \"Go!\"\nendmission\n";
    MissionDocument original;
    std::istringstream v1(legacy);
    check(read_mission_document(v1, original, error) && serialize_mission_document(original) == legacy,
          "Version 1 mission bytes changed.");
    const auto malformed = [&](std::string text, std::string_view old, std::string_view replacement) {
        text.replace(text.find(old), old.size(), replacement);
        std::istringstream input(text);
        auto result = original;
        check(!read_mission_document(input, result, error) && !error.empty() && result == original,
              "Malformed mission records replaced the current document.");
    };
    malformed(legacy, "event start 0 0", "event route_complete 1 0");
    malformed(legacy, "do message", "do stop_squad");
    malformed(legacy, "MISSION 1", "MISSION 3");

    using enum MissionCheckKind;
    using enum MissionActionKind;
    Project p, copy;
    p.objective = ObjectiveMode::survival;
    p.width = 7;
    p.height = 5;
    p.terrain.resize(35);
    p.placements = {{1, Actor::walker, {0, 0}}, {2, Actor::shed, {1, 1}}, {3, Actor::enemy_walker, {6, 4}}};
    p.waves = {{17, Actor::raider, {5, 4}, 4}, {-1, Actor::raider, {4, 4}, 5}};
    p.id_high_water = 5;
    auto& doc = p.mission.emplace();
    doc.squads = {{7, "Reserve patrol", {3, 5, 4}}, {8, "Lead", {3}}, {9, "Scout", {1}}};
    doc.routes = {{21, "Way out", false, {{0, 4}}}, {22, "Loop", true, {{1, 2}, {6, 4}}}};
    doc.triggers = {
        {1, "Select patrol", {start}, 0, {}, {{assign_route, 8, {}, 22}, {stop_squad, 8, {}}}},
        {2, "Done", {squad_route_complete, 7}, 0, {{squad_route_complete, 9}}, {{victory, 0, {}}}}
    };
    const auto file = root / "routes.syd";
    check(save_project(p, file, error) && load_project(file, copy, error) && p == copy, error);
    const auto before = bytes(file);
    const auto text = serialize_mission_document(doc);
    check(text.starts_with("SWITCHYARD-MISSION 2\n") && before.find("mission 1\n" + text) != before.npos &&
          text.find("squad 7 \"Reserve patrol\" members 3 3 5 4\n") != text.npos &&
          text.find("route 22 \"Loop\" 1 points 2 1 2 6 4\n") != text.npos &&
          text.find("do assign_route 8 22 \"\"\n") != text.npos, "Incomplete version 2 records.");
    malformed(text, "squads 3", "squads 33");
    malformed(text, "routes 2", "routes 33");
    malformed(text, "members 3", "members 0");
    malformed(text, "members 3", "members 33");
    malformed(text, "members 3 3", "members 3 -4294967293");
    malformed(text, "points 2", "points 33");
    malformed(text, "points 2", "points 0");
    malformed(text, "\"Loop\" 1", "\"Loop\" 2");
    malformed(text, "assign_route 8 22", "assign_route 8 -1");
    const auto reject = [&](auto mutate) {
        auto bad = p;
        mutate(*bad.mission);
        check(!validate(bad, error) && !error.empty(), "Accepted invalid squad, route or trigger.");
    };
    reject([](auto& m) { m.squads[1].id = 7; });
    reject([](auto& m) { m.squads[0].name = " "; });
    reject([](auto& m) { m.squads[0].members.clear(); });
    reject([](auto& m) { m.squads[0].members = {1, 1}; });
    reject([](auto& m) { m.squads[0].members = {2}; }); // Stationary building.
    reject([](auto& m) { m.squads[0].members = {42}; });
    reject([](auto& m) { m.routes[1].id = 21; });
    reject([](auto& m) { m.routes[0].name.clear(); });
    reject([](auto& m) { m.routes[0].points.clear(); });
    reject([](auto& m) { m.routes[0].points.resize(33); });
    reject([](auto& m) { m.routes[0].points[0] = {7, 4}; });
    reject([](auto& m) { m.routes[0].loop = true; });
    reject([](auto& m) { m.routes[1].points = {{1, 2}, {1, 2}}; });
    reject([](auto& m) { m.triggers[0].actions[0].target = 999; });
    reject([](auto& m) { m.triggers[0].actions[0].argument = 999; });
    reject([](auto& m) { m.triggers[0].actions[1].argument = 22; });
    reject([](auto& m) { m.triggers[1].event.target = 999; });
    reject([](auto& m) { m.triggers[1].conditions[0].target = 999; });
    copy.terrain[copy.index({0, 4})].tile = Tile::water;
    check(!save_project(copy, file, error) && bytes(file) == before, "Water waypoint replaced a valid project.");
    copy = p;
    copy.waves.pop_back();
    check(!save_project(copy, file, error) && bytes(file) == before, "Removed squad member remained valid.");

    auto state = initial_mission_state(doc);
    state.route_orders = {{1, 21, 0, 0, true}, {3, 21, 0, 0, true},
                          {4, 21, 0, 0, true}, {5, 21, 0, 0, true}};
    Snapshot frame;
    frame.units = {{1, Actor::walker}, {3, Actor::enemy_walker}, {4, Actor::raider}, {5, Actor::raider}};
    const auto evaluate = [&] { ++frame.tick; return step_visual_mission(doc, state, frame); };
    const auto first = evaluate();
    check(first.route_commands == std::vector<MissionRouteCommand>{{8, 22}, {8, 0}} && !first.victory,
          "A same-tick command did not supersede a shared member's old completion.");
    // Model the runtime's end-of-tick order cancellation.
    state.route_orders.erase(state.route_orders.begin() + 1);
    check(!evaluate().victory, "A living actor with no route counted as finished.");
    frame.units[1].hp = 0;
    frame.units.pop_back();
    check(!evaluate().victory, "Unspawned wave counted as a casualty.");
    frame.units.push_back({5, Actor::raider});
    state.route_orders.back().finished = false;
    check(!evaluate().victory, "A moving survivor counted as finished.");
    frame.units[2].hp = frame.units[3].hp = 0;
    check(!evaluate().victory, "A wiped-out squad passed route completion.");
    frame.units[2].hp = 100;
    state.route_orders.front().finished = false;
    check(!evaluate().victory, "A route condition failed to gate its trigger.");
    state.route_orders.front().finished = true;
    check(evaluate().victory == true && evaluate().route_commands.empty(),
          "A casualty blocked surviving members or an assignment fired twice.");
    fs::remove(file);
}
} // namespace

int main(int argc, char** argv) try {
    check(argc > 0, "No test executable supplied.");
    const auto id = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::temp_directory_path() / ("Switchyard test " + std::to_string(id));
    check(fs::create_directory(root), "Cannot create a new test directory.");
    const auto file = root / "Test project.syd";
    const auto bad = root / "invalid.syd";
    const auto release = root / "My game";
    const auto player = fs::absolute(argv[0]); // a real executable to test copying, never launched

    std::string error;
    Project authored = make_brinehook();
    check(save_project(authored, file, error), error);
    authored.title = "Brinehook   \xe2\x80\x94  \"Night shift\"";
    authored.flood_ticks = 12 * ticks_per_second;
    authored.initial_feeds = charge_and_sentry;
    authored.terrain[authored.index({1, 1})] = {Tile::road, 7, true};
    authored.waves.push_back({0, Actor::enemy_walker, {1, 1}});
    authored.actor_stats[unsigned(Actor::walker)] = {700, 128, 15, 27, 51};
    authored.actor_stats[unsigned(Actor::sentry)] = {10000, 0, 24, 500, 1200};
    authored.actor_stats[unsigned(Actor::crawler)] = {1, 1, 1, 1, 1};
    authored.actor_stats[unsigned(Actor::train)].hp = 580;
    check(save_project(authored, file, error), error);
    Project loaded;
    check(load_project(file, loaded, error), error);
    check(loaded == authored, "Save lost an edit.");
    const auto original = bytes(file);
    check(original.starts_with("SWITCHYARD 3\n") && original.find("\nobjective evacuation\n") != original.npos,
          "New saves should use v3 and store the mission objective.");

    // An independent v1 fixture has no actor stats. Previously loaded v3
    // settings must not leak into the original mission's balance.
    const auto legacy = root / "Legacy.syd";
    std::ofstream(legacy, std::ios::binary) <<
        "SWITCHYARD 1\ntitle Old yard\nsize 1 1\nrules 200 150 10 40 20 3\n"
        "terrain\nT00\nactors 1\n1 train 0 0\nwaves 0\nend\n";
    Project upgraded = authored;
    upgraded.objective = ObjectiveMode::survival;
    check(load_project(legacy, upgraded, error), error);
    check(upgraded.objective == ObjectiveMode::evacuation && upgraded.actor_stats == default_profiles() &&
          upgraded.stats(Actor::walker) == ActorStats{230,15,6,24,16} &&
          upgraded.stats(Actor::train).hp == 440, "Legacy load changed the original balance.");
    check(save_project(upgraded, legacy, error), error);
    check(bytes(legacy).starts_with("SWITCHYARD 3\n"), "Legacy project was not upgraded on save.");

    // Version two included editable stats but no objective record.
    auto v2 = original;
    v2.replace(0, std::string_view("SWITCHYARD 3").size(), "SWITCHYARD 2");
    v2.erase(v2.find("objective evacuation\n"), std::string_view("objective evacuation\n").size());
    std::ofstream(legacy, std::ios::binary) << v2;
    upgraded.objective = ObjectiveMode::elimination;
    check(load_project(legacy, upgraded, error) && upgraded == authored, "Legacy v2 lost settings or objective.");
    check(save_project(upgraded, legacy, error) && bytes(legacy) == original, "Legacy v2 upgrade failed.");

    auto reject = [&](Project p) {
        check(!save_project(p, file, error) && !error.empty(), "Accepted invalid project.");
        check(bytes(file) == original, "Invalid edit replaced last good save.");
    };
    auto invalid = authored;
    invalid.objective = static_cast<ObjectiveMode>(255);
    reject(invalid);
    invalid = authored;
    for (auto& a : invalid.placements) if (a.kind == Actor::train) a.kind = Actor::crate;
    reject(invalid);
    invalid = authored;
    for (auto& a : invalid.placements) if (a.kind == Actor::walker) a.kind = Actor::train;
    reject(invalid);
    invalid = authored;
    invalid.placements[0].id = invalid.placements[1].id;
    reject(invalid);
    invalid = authored;
    invalid.placements[1].cell = invalid.placements[0].cell;
    reject(invalid);
    invalid = authored;
    invalid.waves[0].entry = {-1, -1};
    reject(invalid);
    invalid = authored;
    invalid.terrain[invalid.index(invalid.placements[0].cell)].tile = Tile::water;
    reject(invalid);
    invalid = authored;
    invalid.charge_ticks = invalid.deadline_ticks + 1;
    reject(invalid);
    invalid = authored;
    invalid.title = "new\nline";
    reject(invalid);
    invalid = authored;
    invalid.initial_feeds = 7;
    reject(invalid);
    const auto reject_stats = [&](Actor kind, ActorStats stats) {
        auto p = authored;
        p.actor_stats[unsigned(kind)] = stats;
        reject(p);
    };
    reject_stats(Actor::walker, {0, 5, 5, 5, 5});
    reject_stats(Actor::walker, {10001, 5, 5, 5, 5});
    reject_stats(Actor::raider, {100, 0, 5, 5, 5});
    reject_stats(Actor::scout, {100, 129, 5, 5, 5});
    reject_stats(Actor::sentry, {100, 1, 5, 5, 5});
    reject_stats(Actor::sentry, {100, 0, 25, 5, 5});
    reject_stats(Actor::crawler, {100, 5, 0, 5, 5});
    reject_stats(Actor::crawler, {100, 5, 5, 0, 5});
    reject_stats(Actor::walker, {100, 5, 5, 501, 5});
    reject_stats(Actor::enemy_walker, {100, 5, 5, 5, 1201});
    reject_stats(Actor::enemy_walker, {100, 5, 5, 5, 0});
    reject_stats(Actor::train, {100, 0, 0, 1, 0});
    reject_stats(Actor::crate, {100, 0, 1, 0, 0});
    reject_stats(Actor::pump, {100, 0, 0, 0, 1});

    auto duplicate = original, missing = original, unknown = original, bad_objective = original;
    bad_objective.replace(bad_objective.find("objective evacuation"), 20, "objective mystery");
    auto missing_objective = v2;
    missing_objective.replace(0, std::string_view("SWITCHYARD 2").size(), "SWITCHYARD 3");
    duplicate.replace(duplicate.find("\nwalker "), 8, "\nscout ");
    unknown.replace(unknown.find("\nsentry "), 8, "\ntower ");
    missing.replace(missing.find("stats 12"), 8, "stats 11");
    for (const auto& malformed : {std::string("SWITCHYARD 9\n"), original + "extra",
                                  duplicate, missing, unknown, bad_objective, missing_objective,
                                  original.substr(0, original.size() / 2), std::string(600000, 'x')}) {
        std::ofstream(bad, std::ios::binary) << malformed;
        check(!load_project(bad, loaded, error) && !error.empty(), "Accepted malformed file.");
        check(loaded == authored, "Failed load lost the last good project.");
    }
    generic_projects(root, player);
    rectangular_projects(root, player);
    stable_actors(root, player);
    squad_routes(root);
    check(!export_game(authored, root / "missing.exe", release, error), "Exported missing player.");
    std::ofstream(bad, std::ios::binary) << "x";
    check(!export_game(authored, bad, release, error), "Exported unreadable player.");
    check(!fs::exists(release), "Left a partial release after failure.");
    check(export_game(authored, player, release, error), error);
    check(bytes(release / "Game.exe") == bytes(player), "Player executable changed during export.");
    check(bytes(release / "game.syd") == original, "Editor and exported data differ.");
    check(!export_game(make_brinehook(), player, release, error), "Overwrote release directory.");
    check(load_project(release / "game.syd", loaded, error), error);
    check(loaded == authored, "Failed export altered previous release.");
    check(loaded.stats(Actor::walker) == ActorStats{700,128,15,27,51}, "Release lost edited stats.");
    const auto manifest = bytes(release / "manifest.json");
    check(manifest.find("\"content_version\": 3") != std::string::npos &&
          manifest.find("\"objective\": \"evacuation\"") != std::string::npos, "Wrong packaged schema version.");
    check(manifest.find("\\\"Night shift\\\"") != std::string::npos, "Title was not JSON escaped.");
    check(bytes(release / "Play.txt").find("12 seconds") != std::string::npos, "Guide uses stale timing.");

    const auto zip = root / "Play this.zip";
    const auto again = root / "Another copy.zip";
    check(!export_zip(authored, bad, zip, error) && !fs::exists(zip), "Exported partial archive.");
    check(export_zip(authored, player, zip, error), error);
    check(export_zip(authored, player, again, error), error);
    check(!export_zip(make_brinehook(), player, zip, error), "Overwrote an existing archive.");
    const auto archive = bytes(zip);
    check(archive == bytes(again), "ZIP differs between identical releases.");
    check(archive.starts_with("PK\x03\x04") && archive.size() >= 22 &&
          archive.compare(archive.size()-22, 4, "PK\x05\x06") == 0, "Missing ZIP headers.");
    for (auto* name : {"Game.exe", "Play.txt", "game.syd", "manifest.json"})
        check(archive.find(bytes(release / name)) != std::string::npos, "Missing stored file.");
    check(!fs::exists(release / "game.symenu") && manifest.find("\"menu\"") == std::string::npos &&
          archive[archive.size() - 12] == 4, "Default release unexpectedly bundled a menu.");

    const auto themed = root / "Themed release";
    const auto themed_zip = root / "Themed release.zip";
    const auto second_zip = root / "Themed release copy.zip";
    auto menu = default_menu(authored.title);
    menu.screens[0].items[2].text = "Begin night shift";
    menu.screens[1].background = 0x650402;
    auto broken = menu;
    broken.screens[0].items[3].target = static_cast<int>(broken.screens.size());
    check(!export_game(authored, player, themed, error, &broken) && !fs::exists(themed),
          "Invalid menu left a partial release folder.");
    check(!export_zip(authored, player, themed_zip, error, &broken) && !fs::exists(themed_zip),
          "Invalid menu left a partial ZIP.");
    check(export_game(authored, player, themed, error, &menu), error);
    MenuDocument verified;
    check(load_menu(themed / "game.symenu", verified, error) && verified == menu, "Released menu differs from editor.");
    check(bytes(themed / "manifest.json").find("\"menu\": \"game.symenu\"") != std::string::npos,
          "Manifest does not name the custom menu.");
    check(export_zip(authored, player, themed_zip, error, &menu), error);
    check(export_zip(authored, player, second_zip, error, &menu), error);
    const auto themed_bytes = bytes(themed_zip);
    check(themed_bytes == bytes(second_zip) && themed_bytes.size() > 22 && themed_bytes[themed_bytes.size() - 12] == 5,
          "Custom menu ZIP must have five deterministic members.");
    for (auto* name : {"Game.exe", "Play.txt", "game.syd", "manifest.json", "game.symenu"}) {
        check(themed_bytes.find(bytes(themed / name)) != std::string::npos, "Custom menu ZIP lost a file.");
        fs::remove(themed / name);
    }
    // Optional archive paths for independent extraction tests.
    if (argc >= 2) check(fs::copy_file(zip, fs::path(argv[1])), "Cannot write test archive.");
    if (argc >= 3) check(fs::copy_file(themed_zip, fs::path(argv[2])), "Cannot write themed test archive.");
    fs::remove(themed);
    fs::remove(themed_zip);
    fs::remove(second_zip);

    // A sprite-only archive must omit the menu. A complete release includes both.
    SpriteBank art{};
    check(export_zip(authored, player, themed_zip, error, nullptr, &art), error);
    check(bytes(themed_zip) == archive, "Empty artwork should use the default four files.");
    fs::remove(themed_zip);
    auto& atlas = art[static_cast<unsigned>(Actor::walker)].emplace();
    check(!export_zip(authored, player, themed_zip, error, nullptr, &art) && !fs::exists(themed_zip),
          "Invalid sprite created a partial archive.");
    const std::array<std::uint32_t, 4> pixels{0xff3333ff, 0x997733ff, 0x114433ff, 0x00};
    check(bake_sprite(pixels, 2, 2, {}, atlas, error), error);
    check(export_game(authored, player, themed, error, &menu, &art), error);
    SpriteBank reopened{};
    check(load_sprites(themed / "game.sysprites", reopened, error) && reopened == art, "Published sprite changed.");
    check(bytes(themed / "manifest.json").find("\"sprites\": \"game.sysprites\"") != std::string::npos,
          "Missing sprite manifest entry.");
    check(export_zip(authored, player, themed_zip, error, nullptr, &art), error);
    check(export_zip(authored, player, second_zip, error, &menu, &art), error);
    auto art_only = bytes(themed_zip), complete = bytes(second_zip);
    check(art_only.size() > 22 && art_only[art_only.size() - 12] == 5 &&
          art_only.find(bytes(themed / "game.sysprites")) != std::string::npos, "Sprite-only ZIP failed.");
    check(complete.size() > 22 && complete[complete.size() - 12] == 6, "Complete release needs six members.");
    for (auto* name : {"Game.exe", "Play.txt", "game.syd", "manifest.json", "game.symenu", "game.sysprites"}) {
        check(complete.find(bytes(themed / name)) != std::string::npos, "Complete ZIP lost a file.");
        fs::remove(themed / name);
    }
    if (argc >= 4) check(fs::copy_file(second_zip, fs::path(argv[3])), "Cannot write complete archive.");
    fs::remove(themed);
    fs::remove(themed_zip);
    fs::remove(second_zip);

    const auto daytime = look_preset(LookPreset::sunlit_quarry);
    auto invalid_look = daytime;
    invalid_look.tint = 0x1000000u;
    check(!export_game(authored, player, themed, error, &menu, &art, &invalid_look) && !fs::exists(themed),
          "Invalid scene look created a partial release.");
    check(export_game(authored, player, themed, error, &menu, &art, &daytime), error);
    SceneLook reopened_look;
    check(load_look(themed / "game.sylook", reopened_look, error) && reopened_look == daytime,
          "Published scene look changed.");
    check(export_zip(authored, player, themed_zip, error, &menu, &art, &daytime), error);
    const auto final_zip = bytes(themed_zip);
    check(final_zip.size() > 22 && final_zip[final_zip.size() - 12] == 7 &&
          final_zip.find(bytes(themed / "game.sylook")) != std::string::npos,
          "Release ZIP lost its scene look.");
    for (auto* name : {"Game.exe", "Play.txt", "game.syd", "manifest.json", "game.symenu", "game.sysprites", "game.sylook"})
        fs::remove(themed / name);
    fs::remove(themed);
    fs::remove(themed_zip);

    fs::remove(zip);
    fs::remove(again);
    fs::remove(release / "Game.exe");
    fs::remove(release / "game.syd");
    fs::remove(release / "Play.txt");
    fs::remove(release / "manifest.json");
    fs::remove(release);
    fs::remove(legacy);
    fs::remove(bad);
    fs::remove(file);
    check(fs::remove(root), "Staging files left behind.");
    std::cout << "Passed content round-trip, rejection, staging and reproducible ZIP tests.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Content test failed. " << e.what() << '\n';
    return 1;
}
