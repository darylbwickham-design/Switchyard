#include "campaign_rules.hpp"
#include "campaign_demo.hpp"
#include "campaign_player.hpp"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace sy;

void check(bool passed, std::string_view detail) {
    if (!passed) throw std::runtime_error(std::string(detail));
}

struct Fixture {
    fs::path folder, rules_file, bindings;
    std::vector<fs::path> plugins;
    explicit Fixture(const fs::path& plugin) : plugins{plugin} {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        folder = fs::temp_directory_path() / ("switchyard-campaign-rules-" + std::to_string(stamp));
        check(fs::create_directory(folder), "Cannot create test directory.");
        rules_file = folder / "test.syrules";
        bindings = folder / "test.sybind";
    }
    void write(std::string_view source, std::string_view binding = "SWITCHYARD-BINDINGS 1\n") const {
        std::ofstream out(rules_file, std::ios::binary);
        out << source;
        out.close();
        check(out.good(), "Cannot write rules.");
        std::ofstream links(bindings, std::ios::binary);
        links << binding;
        links.close();
        check(links.good(), "Cannot write bindings.");
    }
    ~Fixture() {
        std::error_code ignored;
        const auto source = folder / "Harbour Watch";
        for (const auto* name : {"Harbour Watch.sycampaign", "Brinehook.syd", "Signal Hill.syd", "Emergency.syd",
                                 "Harbour Watch.symenu", "Dispatch.syrules", "Dispatch.sybind", "interval_rule.dll"})
            fs::remove(source / name, ignored);
        fs::remove(source, ignored);
        fs::remove(folder / "progress.syprogress", ignored);
        fs::remove(folder / "standalone.save", ignored);
        fs::remove(folder / "standalone.replay", ignored);
        fs::remove(rules_file, ignored);
        fs::remove(bindings, ignored);
        fs::remove(folder, ignored);
    }
};

Project yard() {
    Project p;
    p.width = 10;
    p.height = 6;
    p.terrain.resize(p.width * p.height);
    p.placements = {{11, Actor::train, {8, 4}}, {12, Actor::scout, {1, 2}}};
    p.deadline_ticks = 5;
    p.charge_ticks = 1;
    return p;
}

void advance(Session& game, int tick) {
    while (game.snapshot().tick < tick && game.snapshot().outcome == Outcome::playing)
        game.step();
    check(game.snapshot().tick == tick, "Unexpected terminal tick.");
    check(game.campaign_error().empty(), game.campaign_error());
}

void conditional_victory(const Fixture& fixture) {
    fixture.write(R"(SWITCHYARD-RULES 1
player 1
player 2
signal 5 0
counter 7 0 3
rule 1 1 0 1 "Signal pulses"
  when external sample.interval.every 20 3
  do add 7 1
end
rule 2 2 0 0 "Extraction window"
  when external sample.interval.gated 5 7 3
  do finish 2
end
rule 3 3 0 0 "Power lost"
  if clock ge 80
  do finish 1
end
)", "SWITCHYARD-BINDINGS 1\nfeed 5 1\n");
    Session legacy(yard());
    advance(legacy, 5);
    check(!legacy.has_campaign_rules() && !legacy.campaign_state() &&
          legacy.snapshot().outcome == Outcome::departed, "Plain session changed.");
    std::string error;
    Session game(yard());
    check(attach_campaign_rules(game, fixture.rules_file, fixture.bindings, fixture.plugins, 2, error), error);
    check(game.has_campaign_rules() && game.campaign_state()->tick == 0, "Initial rules state.");
    check(!attach_campaign_rules(game, fixture.rules_file, fixture.bindings, fixture.plugins, 2, error),
          "Duplicate attachment succeeded.");
    advance(game, 2);
    Session branch = game;
    check(branch.set_feeds(pump_and_sentry), "Power order rejected.");
    advance(game, 42);
    check(game.snapshot().outcome == Outcome::playing &&
          game.campaign_state()->counters.at({7}) == 2, "Legacy deadline overrode live rules.");
    check(branch.campaign_state()->tick == 2 && branch.campaign_state()->counters.at({7}) == 0,
          "Copied session shares mutable progress.");
    game.step();
    check(game.snapshot().outcome == Outcome::departed &&
          game.campaign_state()->completion == rules::Completion{{2}, {2}, 43},
          "Plugin did not determine the real winning tick.");
    const auto& events = game.snapshot().events;
    check(std::count_if(events.begin(), events.end(), [](auto e) { return e.kind == EventKind::outcome; }) == 1,
          "Expected one terminal event.");
    game.step();
    check(game.snapshot().tick == 43, "Finished game advanced.");
    advance(branch, 80);
    check(branch.snapshot().outcome == Outcome::destroyed &&
          branch.campaign_state()->completion == rules::Completion{{1}, {3}, 80},
          "Alternate power input failed to change the winner.");
    std::cout << "Legacy completion 5, native-rule victory 43, alternate power order defeat 80\n";
}

void closure(const Fixture& fixture) {
    fixture.write(R"(SWITCHYARD-RULES 1
player 1
region 1
region 2
rule 1 1 0 0 "Native gate"
  when external sample.interval.every 20 1
  do block 1 1
  do block 2 1
end
rule 2 1 0 0 "Partial opening"
  if clock eq 3
  do block 1 0
end
rule 3 1 0 0 "Reopen"
  if clock eq 5
  do block 2 0
end
rule 4 1 0 0 "Arrive"
  if occupancy 1 1 ge 1
  do finish 1
end
)", "SWITCHYARD-BINDINGS 1\nunit 12 1\ncell 1 2 2\ncell 2 1 2\ncell 2 2 2\n");
    Session game(yard());
    std::string error;
    check(attach_campaign_rules(game, fixture.rules_file, fixture.bindings, fixture.plugins, 1, error), error);
    check(game.move(12, {2, 2}), "Failed to start travel.");
    game.step();
    const auto& scout = game.snapshot().units[1];
    check(game.campaign_blocked({1, 2}) && game.campaign_blocked({2, 2}) &&
          !game.campaign_blocked({-1, 2}) && scout.stalled && scout.x256 == 256,
          "Closing a route did not release a live reservation.");
    advance(game, 3);
    check(!game.move(12, {2, 2}) && game.campaign_blocked({2, 2}),
          "Opening one region cleared a second region.");
    advance(game, 5);
    check(!game.campaign_blocked({2, 2}) && !scout.stalled,
          "Reopening did not allow the actor to move.");
    advance(game, 14);
    check(game.snapshot().outcome == Outcome::departed && scout.cell == Cell{2, 2} &&
          game.campaign_state()->completion == rules::Completion{{1}, {4}, 14},
          "Retained order or live occupancy failed.");
    std::cout << "DLL closure stalled a moving scout, overlapping region reopened at 5, arrived at 14\n";
}

void custom_loss(const Fixture& fixture) {
    auto project = yard();
    project.placements.push_back({13, Actor::raider, {9, 4}});
    project.actor_stats[static_cast<std::size_t>(Actor::train)].hp = 1;
    Session game(project);
    fixture.write(R"(SWITCHYARD-RULES 1
player 1
entity 9
rule 1 1 2 0 "Hold after impact"
  if destroyed 9 1
  do finish 0
end
)", "SWITCHYARD-BINDINGS 1\nentity 9 11\n");
    std::string error;
    check(attach_campaign_rules(game, fixture.rules_file, fixture.bindings, {}, 1, error), error);
    game.step();
    check(!game.snapshot().units.front().hp && game.snapshot().outcome == Outcome::playing,
          "Train death defeated campaign override.");
    advance(game, 2);
    check(game.snapshot().outcome == Outcome::not_charged &&
          game.campaign_state()->completion == rules::Completion{{0}, {1}, 2}, "Authored draw ignored.");
}

void authored_extraction(const Fixture& fixture) {
    fixture.write(rules::examples::extraction(),
                  "SWITCHYARD-BINDINGS 1\nfeed 1 1\nfeed 2 2\nentity 1 11\ncell 1 2 2\n");
    Session game(yard());
    std::string error;
    check(attach_campaign_rules(game, fixture.rules_file, fixture.bindings, {}, 1, error), error);
    check(game.set_feeds(charge_and_sentry), "Could not cut pump power.");
    advance(game, 399);
    check(!game.campaign_blocked({2, 2}), "Low road flooded early.");
    advance(game, 400);
    check(game.campaign_blocked({2, 2}) && game.set_feeds(charge_and_pump), "Low road failed to flood.");
    advance(game, 699);
    check(game.campaign_blocked({2, 2}), "Transfer completed one interval too early.");
    advance(game, 700);
    check(!game.campaign_blocked({2, 2}) && game.campaign_state()->counters.at({1}) == 700,
          "Low road did not reopen after transfer and drainage.");
    advance(game, 10'800);
    check(game.snapshot().outcome == Outcome::departed && game.campaign_state()->counters.at({1}) == 6'000,
          "Stock extraction rules failed to finish independently of the yard deadline.");
}

void standalone_files(const Fixture& fixture) {
    fixture.write(R"(SWITCHYARD-RULES 1
player 1
rule 1 1 0 0 "Timer"
  when external sample.interval.every 20 8
  do finish 1
end
)");
    const auto save = fixture.folder / "standalone.save";
    const auto replay = fixture.folder / "standalone.replay";
    Session plain(yard());
    plain.step();
    std::string error;
    check(plain.save(save, error) && plain.write_replay(replay, error), error);
    Session game(yard());
    check(attach_campaign_rules(game, fixture.rules_file, {}, fixture.plugins, 1, error), error);
    advance(game, 3);
    const auto before = *game.campaign_state();
    const auto guarded = [&](bool ok) {
        check(!ok && error.find("campaign checkpoint") != error.npos, "Missing campaign checkpoint guidance.");
        check(game.has_campaign_rules() && *game.campaign_state() == before && game.snapshot().tick == 3,
              "Standalone file operation changed an active mission.");
    };
    guarded(game.save(save, error));
    guarded(game.load(save, error));
    guarded(game.write_replay(replay, error));
    Replay prior{42, 1234, {}};
    guarded(game.read_replay(replay, prior, error));
    check(prior.end_tick == 42 && prior.expected_checksum == 1234, "Failed read changed its destination.");
    guarded(game.replay(replay, error));
    Session restored(yard());
    check(restored.load(save, error) && restored.snapshot().tick == 1, "Original save was overwritten.");
    check(restored.replay(replay, error) && restored.snapshot().tick == 1, "Original replay was overwritten.");
    advance(game, 8);
    check(game.snapshot().outcome == Outcome::departed, "Standalone operations lost the timers.");
}

void harbour_watch(const Fixture& fixture) {
    const auto source = fixture.folder / "Harbour Watch";
    const auto checkpoint = fixture.folder / "progress.syprogress";
    std::string error;
    check(create_campaign_example(source, fixture.plugins.front(), error), error);
    Campaign campaign;
    check(load_campaign(source / "Harbour Watch.sycampaign", campaign, error), error);
    check(validate_campaign_files(campaign, source, error), error);
    std::ostringstream report;
    check(play_campaign_reference(campaign, source, report, error), error);
    check(report.str().find("mission=dispatch tick=703 outcome=win") != std::string::npos &&
          report.str().find("mission=ridge tick=3600 outcome=win") != std::string::npos,
          "The sample victory route no longer reaches Signal Hill.");

    // Stand down on dispatch instead. Losing this mission must select the
    // fallback branch and survive a checkpoint round trip without rule state.
    CampaignProject assets;
    std::unique_ptr<Session> game;
    auto progress = start_campaign(campaign);
    check(save_campaign_progress(checkpoint, campaign, progress, error), error);
    check(open_campaign_game(campaign, source, progress.mission, assets, game, error), error);
    advance(*game, 1);
    check(game->campaign_blocked({8, 10}) && game->campaign_blocked({8, 11}), "Missing dispatch gate.");
    advance(*game, 81);
    check(!game->campaign_blocked({8, 10}) && !game->campaign_blocked({8, 11}), "Dispatch gate stayed closed.");
    advance(*game, 1800);
    check(game->snapshot().outcome == Outcome::destroyed, "Unpowered dispatch should fail.");
    check(finish_campaign_mission(campaign, progress, false, error) &&
          progress.mission == "emergency" && !progress.ended, "Missing emergency branch.");
    check(save_campaign_progress(checkpoint, campaign, progress, error), error);
    CampaignProgress restored;
    check(load_campaign_progress(checkpoint, campaign, restored, error) && restored == progress, error);

    auto broken = campaign;
    broken.plugins[0] = "missing.dll";
    const auto original = game.get();
    const auto original_path = assets.file;
    check(!open_campaign_game(broken, source, campaign.entry, assets, game, error) &&
          !error.empty() && game.get() == original && assets.file == original_path &&
          game->snapshot().tick == 1800, "Missing provider replaced the active mission.");
    check(open_campaign_game(campaign, source, restored.mission, assets, game, error), error);
    check(!game->has_campaign_rules(), "Default fallback mission inherited the old rules.");
    advance(*game, 900);
    check(game->snapshot().outcome == Outcome::departed, "Rescue did not depart.");
    check(finish_campaign_mission(campaign, restored, true, error) && restored.ended &&
          restored.victory && restored.completed == 2, "Rescue did not finish the campaign.");
    check(save_campaign_progress(checkpoint, campaign, restored, error) &&
          load_campaign_progress(checkpoint, campaign, progress, error) && progress == restored, error);
    std::cout << "Harbour Watch reached Signal Hill and resumed Emergency Crossing after a missed dispatch\n";
}

void rejected(const Fixture& fixture) {
    fixture.write(R"(SWITCHYARD-RULES 1
player 1
counter 7 0 8
rule 1 1 0 1 "Counter"
  if clock ge 1
  do add 7 1
end
rule 2 2 0 0 "Rejected query"
  if clock ge 5
  when external sample.interval.every 0 0
  do finish 1
end
)");
    Session game(yard());
    std::string error;
    check(!attach_campaign_rules(game, fixture.rules_file, fixture.bindings, {}, 1, error) &&
          error.find("sample.interval.every") != error.npos && !game.has_campaign_rules(),
          "Missing predicate accepted.");
    check(!attach_campaign_rules(game, fixture.rules_file, fixture.bindings, fixture.plugins, 99, error) &&
          !game.has_campaign_rules(), "Missing player accepted.");
    check(!attach_campaign_rules(game, fixture.rules_file, fixture.rules_file, fixture.plugins, 1, error) &&
          !game.has_campaign_rules(), "Bad binding attached.");
    check(attach_campaign_rules(game, fixture.rules_file, fixture.bindings, fixture.plugins, 1, error), error);
    advance(game, 4);
    const auto before = *game.campaign_state();
    game.step();
    check(game.campaign_error().find("tick 5") != error.npos && game.snapshot().outcome == Outcome::not_charged &&
          before == *game.campaign_state(), "Native rejection produced a win or committed rule changes.");
    game.step();
    check(game.snapshot().tick == 5, "Failed session did not halt.");
    Session late(yard());
    late.step();
    check(!attach_campaign_rules(late, fixture.rules_file, fixture.bindings, fixture.plugins, 1, error),
          "Mid-game attachment accepted.");
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    check(argc == 2, "Pass the sample interval_rule.dll path.");
    Fixture fixture(argv[1]);
    conditional_victory(fixture);
    closure(fixture);
    custom_loss(fixture);
    authored_extraction(fixture);
    standalone_files(fixture);
    rejected(fixture);
    harbour_watch(fixture);
    std::cout << "Campaign rules tests passed\n";
    return 0;
} catch (const std::exception& problem) {
    std::cerr << "Campaign rules test failed. " << problem.what() << '\n';
    return 1;
}
