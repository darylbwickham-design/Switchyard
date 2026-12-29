#include "content.hpp"
#include "rule_workbench.hpp"
#include "sample.hpp"
#include "sim.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {

namespace fs = std::filesystem;
using namespace sy;
using namespace sy::rules;

void verify(bool ok, const char* error) {
    if (!ok) throw std::runtime_error(error);
}

void reinforcement_bindings(const fs::path& dir) {
    const auto map = dir / "reinforcements.syd";
    const auto file = dir / "reinforcements.sybind";
    const auto program = parse(examples::extraction());
    std::string error;
    Project p;
    p.objective = ObjectiveMode::survival;
    p.width = p.height = 5;
    p.terrain.resize(25);
    p.placements = {{7, Actor::crate, {0, 4}}, {2, Actor::walker, {0, 0}}};
    p.waves = {{4, Actor::enemy_walker, {1, 1}}, {2, Actor::raider, {0, 1}}};
    p.actor_stats[unsigned(Actor::walker)] = {200, 15, 6, 500, 1};
    const auto target = wave_id(p, 0);
    verify(target == 9 && wave_id(p, 1) == 8, "legacy IDs must follow arrival time");
    std::ofstream(file) << "SWITCHYARD-BINDINGS 1\nentity 1 9\nunit 9 2\nowner 1 9\n";
    WorldBindings links;
    const auto observe = [&](const Project& project) {
        verify(load_bindings_file(file, program, project, links, error), "load reinforcement binding");
        verify(links.entities.at({1}) == target && links.players.at(target) == PlayerId{2} &&
               links.owner_units.at({1}) == target, "bindings no longer agree");
        Session game(project);
        Engine engine(program);
        for (int tick = 1; tick <= 4; ++tick) {
            game.step();
            step_world(engine, game.snapshot(), links, 0);
            verify(engine.state().completion.has_value() == (tick == 4),
                   "destruction rule tracked a different reinforcement");
        }
    };
    observe(p);
    std::uint32_t id{};
    verify(allocate_actor_id(p, id, error) && id == 10, "migrate scheduled IDs");
    p.waves.pop_back(); // Retire ID 8.
    p.waves.insert(p.waves.begin(), {1, Actor::raider, {0, 1}, id});
    p.placements.erase(p.placements.begin()); // Retire ID 7.
    verify(allocate_actor_id(p, id, error) && id == 11, "reserve new placement");
    p.placements.push_back({id, Actor::shed, {3, 4}});
    verify(save_project(p, map, error) && load_project(map, p, error), "round-trip bound project");
    observe(p);
    for (const auto* line : {"entity 1 8", "unit 7 2", "owner 1 8"}) {
        std::ofstream(file) << "SWITCHYARD-BINDINGS 1\n" << line << '\n';
        verify(!load_bindings_file(file, program, p, links, error) &&
               error.starts_with("Binding line 2 Unknown or deleted actor") &&
               links.entities.at({1}) == target, "failed binding edit changed valid links");
    }
    fs::remove(map);
    fs::remove(file);
}

void files() {
    const auto seed = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto dir = fs::temp_directory_path() / ("sy-workbench-" + std::to_string(seed));
    std::string error;
    verify(write_examples(dir, error), "write examples");
    reinforcement_bindings(dir);
    verify(!write_examples(dir, error), "must not replace existing examples");
    const auto extraction = dir / "extraction.syrules";
    const auto territory = dir / "territory.syrules";
    const auto edited = dir / "revised.syrules";
    const auto invalid = dir / "invalid.syrules";
    Program p;
    verify(load_program_file(extraction, p, error), "load extraction");
    verify(save_program_file(edited, p, error), "save extracted program");
    std::ostringstream a, b, c;
    verify(trace_program(extraction, a, error), "trace extraction");
    verify(a.str().find("Tick 1600") != std::string::npos &&
           a.str().find("Tick 2100") != std::string::npos &&
           a.str().find("Final tick 10800  Winner 1") != std::string::npos, "extraction report");
    verify(trace_program(territory, b, error), "trace territory");
    verify(b.str().find("Tick 60") != std::string::npos &&
           b.str().find("Tick 200") != std::string::npos &&
           b.str().find("Final tick 280  Winner 2") != std::string::npos, "territory report");
    std::cout << a.str() << b.str();
    Workbench editor(examples::territory());
    verify(editor.open(extraction, error), "open editor");
    auto& preview = editor.play();
    auto original = editor.source();
    auto text = original;
    text.replace(text.find("400 1"), 3, "240");
    verify(editor.apply(text, error) && editor.dirty(), "change flood delay");
    verify(preview.program().milestones[1].delay == 400 && editor.program().milestones[1].delay == 240,
           "frozen preview changed after edit");
    verify(editor.undo() && !editor.dirty() && editor.redo() && editor.dirty(), "edit history");
    verify(editor.save(edited, error) && !editor.dirty(), "save edited program");
    editor.stop();
    verify(!editor.preview(), "discard preview");
    verify(trace_program(edited, dir / "extraction.sytrace", c, error) &&
           c.str().find("Tick 1440") != std::string::npos, "modified replay");
    std::cout << c.str();
    auto broken = text;
    broken.replace(broken.find("if signal 2 0"), 13, "if signal 42 0");
    verify(!editor.apply(broken, error) && error.starts_with("Line ") &&
           editor.source() == text && !editor.dirty(), "failed edit must preserve source");
    std::ofstream(invalid) << broken;
    const auto safe = serialize(p);
    verify(!load_program_file(invalid, p, error) && error.starts_with("Line ") &&
           serialize(p) == safe, "bad source must preserve program");
    verify(!editor.open(invalid, error) && editor.source() == text, "failed open must preserve source");
    std::ofstream(invalid) << "SWITCHYARD-TRACE 1\nticks 200\n1 signal 37 1\n";
    verify(!trace_program(edited, invalid, c, error) && error.starts_with("Trace line 3"),
           "trace diagnostic");
    const auto replay = dir / "world.syreplay";
    Session game(make_brinehook());
    verify(game.move(6, {24, 9}) && game.repair(7, 1), "record opening orders");
    while (game.snapshot().outcome == Outcome::playing) {
        if (game.snapshot().tick == 1200) verify(game.set_feeds(charge_and_sentry), "drop pump");
        if (game.snapshot().tick == 1800) verify(game.set_feeds(charge_and_pump), "switch back");
        game.step();
    }
    verify(game.write_replay(replay, error), "record world for binding test");
    std::ostringstream real_a, real_b;
    verify(trace_world(extraction, game.project(), replay, real_a, error), "trace extraction live");
    verify(trace_world(territory, game.project(), replay, real_b, error), "trace territory live");
    verify(real_a.str().find("Tick 1600") != std::string::npos &&
           real_a.str().find("Tick 2100") != std::string::npos &&
           real_a.str().find("Final tick 10800  Winner 1") != std::string::npos &&
           real_b.str().find("Winner 2") != std::string::npos,
           "different observers should produce different results on identical input");
    std::cout << real_a.str() << real_b.str();
    std::ofstream(dir / "territory.sybind") << "SWITCHYARD-BINDINGS 1\nunit 44 2\n";
    verify(!trace_world(territory, game.project(), replay, real_b, error) &&
           error.starts_with("Binding line 2"), "malformed binding accepted");
    fs::remove(replay);
    fs::remove(dir / "extraction.sybind");
    fs::remove(dir / "territory.sybind");
    fs::remove(extraction);
    fs::remove(territory);
    fs::remove(edited);
    fs::remove(invalid);
    fs::remove(dir / "extraction.sytrace");
    fs::remove(dir / "territory.sytrace");
    verify(fs::remove(dir), "unexpected staging leftovers");
}

void live_world() {
    Session game(make_brinehook());
    Engine engine(parse(examples::extraction()));
    WorldBindings links;
    links.feed_masks = {{{1}, bit(Load::gantry)}, {{2}, bit(Load::pump)}};
    links.entities.emplace(EntityId{1}, 1);
    verify(game.move(6, {24, 9}) && game.repair(7, 1), "opening orders");
    const auto& f = game.snapshot();
    while (f.outcome == Outcome::playing) {
        if (f.tick == 1200) verify(game.set_feeds(charge_and_sentry), "disconnect pump");
        if (f.tick == 1800) verify(game.set_feeds(charge_and_pump), "restore pump");
        const auto feeds = f.feeds;
        game.step();
        step_world(engine, f, links, feeds);
        verify(f.charge == engine.state().counters.at({1}), "world charge diverged");
        verify(f.flooded == engine.state().blocked.contains({1}), "world flood diverged");
    }
    verify(engine.state().completion && engine.state().completion->tick == f.tick &&
           (engine.state().completion->winner == PlayerId{1}) == (f.outcome == Outcome::departed),
           "world and authored outcome disagree");
    std::cout << "World comparison passed at tick " << f.tick << '\n';

    Session sandbox(make_brinehook());
    Engine alternate(parse(examples::territory()));
    WorldBindings relay;
    relay.players.emplace(6, PlayerId{2});
    relay.regions[RegionId{1}] = {{20,12}, {20,12}};
    bool rejected = false;
    try { step_world(alternate, sandbox.snapshot(), relay, 0); }
    catch (const std::invalid_argument&) { rejected = true; }
    verify(rejected && !alternate.state().tick, "reject duplicate boundary");
    for (int t = 0; t < 140; ++t) {
        sandbox.step();
        step_world(alternate, sandbox.snapshot(), relay, 0);
    }
    verify(alternate.state().completion == Completion{{2},{6},140} &&
           sandbox.snapshot().outcome == Outcome::playing, "alternate objective overwrote world");
}

} // namespace

int main() {
    try {
        files();
        live_world();
        std::cout << "Workbench tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << "Workbench test failed. " << error.what() << '\n';
        return 1;
    }
}
