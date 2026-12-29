#include "game_book.hpp"
#include "content.hpp"
#include "campaign_demo.hpp"
#include "look.hpp"
#include "map_edit.hpp"
#include "menu.hpp"
#include "nav_benchmark.hpp"
#include "pack_playtest.hpp"
#include "rule_workbench.hpp"
#include "route_diagnostics.hpp"
#include "rts_playtest.hpp"
#include "sample.hpp"
#include "sim.hpp"
#include "starter.hpp"
#include "strategy.hpp"
#include "variant.hpp"
#include "voxel_bake.hpp"
#ifdef _WIN32
#include "rule_plugin_host.hpp"
#endif

#include <algorithm>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>

namespace {
namespace fs = std::filesystem;
using namespace sy;

int fail(const std::string& error) {
    std::cerr << error << '\n';
    return 1;
}

bool write_new_text(const fs::path& path, std::string_view text, std::string& error) {
    std::error_code ec;
    if (fs::exists(path, ec) || ec) { error = "Choose a new output path."; return false; }
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    stream.close();
    if (!stream) { error = "Could not write the sample."; return false; }
    return true;
}

std::size_t sprite_slot(std::string_view role) {
    std::size_t index = 0;
    while (index < actor_count && sprite_role(static_cast<Actor>(index)) != role) ++index;
    return index;
}

bool parse_number(const std::string& text, int& value) {
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}

bool write_starter(StarterMap source, const fs::path& project_path, std::string& error) {
    if (project_path.extension() != ".syd") { error = "Choose a new project path ending in .syd."; return false; }
    auto look_path = project_path;
    look_path.replace_extension(".sylook");
    std::error_code ec;
    if (fs::exists(project_path, ec) || ec || fs::exists(look_path, ec) || ec) {
        error = "Choose a path with no existing project or look file.";
        return false;
    }
    if (!save_look(look_path, source.look, error)) return false;
    if (save_project(source.project, project_path, error)) return true;
    fs::remove(look_path, ec);
    return false;
}

template<class Data, class Read>
bool load_export_sidecar(const fs::path& project, const char* extension, const fs::path& explicit_file,
                         Data& data, const Data*& included, Read read, std::string& error) {
    if (explicit_file == "-") return true;
    auto file = explicit_file;
    if (file.empty()) {
        file = project;
        file.replace_extension(extension);
        std::error_code ec;
        if (!fs::exists(file, ec) && !ec) return true;
    }
    if (!read(file, data, error)) return false;
    included = &data;
    return true;
}

bool stage_strategy(const fs::path& source, const fs::path& player, const fs::path& destination, std::string& error) {
    strategy::Definition definition;
    if (!strategy::load_strategy_file(source, definition, error)) return false;
    std::error_code ec;
    const auto target = fs::absolute(destination, ec);
    if (ec || fs::exists(target, ec) || ec || !fs::is_regular_file(player, ec)) {
        error = "Choose a new destination and an existing Windows Player.";
        return false;
    }
    struct Stage {
        fs::path path;
        bool owns{};
        ~Stage() {
            if (!owns) return;
            std::error_code ignored;
            for (const auto* name : {"Game.exe", "game.systrategy", "Play.txt"})
                fs::remove(path / name, ignored);
            fs::remove(path, ignored);
        }
    } stage{target.parent_path() / (".switchyard-strategy-" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    stage.owns = fs::create_directory(stage.path, ec);
    if (!stage.owns) {
        error = "Could not stage the strategy game. " + ec.message();
        return false;
    }
    if (!fs::copy_file(player, stage.path / "Game.exe", ec) ||
        !fs::copy_file(source, stage.path / "game.systrategy", ec)) {
        error = "Could not stage the Player or strategy source. " + ec.message();
        return false;
    }
    std::ofstream readme(stage.path / "Play.txt", std::ios::binary);
    readme << definition.name << "\r\n\r\n"
        "Open Game.exe on Windows x64. Keep game.systrategy beside the executable.\r\n"
        "Select your assets, issue production and capture orders, and follow the objective readout.\r\n";
    readme.close();
    if (!readme) { error = "Could not write the launch guide."; return false; }
    if (!strategy::load_strategy_file(stage.path / "game.systrategy", definition, error)) return false;
    fs::rename(stage.path, target, ec);
    if (ec) { error = "Could not publish the strategy folder. " + ec.message(); return false; }
    stage.owns = false;
    return true;
}

int trace(Project project, const fs::path& save_replay = {}) {
    const int flood_ticks = project.flood_ticks;
    const int drain_ticks = project.drain_ticks;
    const int transfer_ticks = project.transfer_ticks;
    const int deadline = project.deadline_ticks;
    const int dry_start = 1200 + flood_ticks + transfer_ticks + 100;
    if (dry_start + transfer_ticks + drain_ticks > deadline) {
        return fail("The reference orders exceed this project's deadline.");
    }
    Session session(std::move(project));
    int flooded = -1;
    int drained = -1;
    while (session.snapshot().outcome == Outcome::playing) {
        if (session.snapshot().tick == 0) {
            session.move(6, {24, 9});
            session.repair(7, 1);
        }
        if (session.snapshot().tick == 1200 && !session.set_feeds(charge_and_sentry)) {
            return fail("Cannot apply the reference power order at tick 1200.");
        }
        if (session.snapshot().tick == dry_start && !session.set_feeds(charge_and_pump)) {
            return fail("Cannot restore the pumps at the reference tick.");
        }
        session.step();
        for (const auto& event : session.snapshot().events) {
            if (event.kind == EventKind::flooded) flooded = event.tick;
            if (event.kind == EventKind::drained) drained = event.tick;
        }
    }
    std::cout << "Flood tick: " << flooded << "\nDrain tick: " << drained
              << "\nFinal tick: " << session.snapshot().tick << '\n';
    if (flooded != 1200 + flood_ticks || drained != dry_start + transfer_ticks + drain_ticks) {
        return fail("Flood or drain timing differs from the reference.");
    }
    if (!save_replay.empty()) {
        std::string error;
        if (!session.write_replay(save_replay, error)) return fail(error);
    }
    return 0;
}

template<class Char>
int run(int argc, Char** argv) {
    using String = std::basic_string_view<Char>;
    const auto is = [&](std::string_view expected) {
        if (argc < 2) return false;
        const String value(argv[1]);
        return std::equal(value.begin(), value.end(), expected.begin(), expected.end());
    };
    std::string error;
    if (is("new-game") && argc==4) {
        int mode{};
        if (!parse_number(fs::path(argv[2]).string(), mode)||mode<0||mode>6) return fail("Expected 0 RTS, 1 adventure, 2 settlement, 3 tactics, 4 mixed, 5 puzzle or 6 blank.");
        return book::create(fs::path(argv[3]),mode,book::titles[mode],error)?0:fail(error);
    }
    if (is("game-test") && argc==4) {
        Campaign c;
        auto file=fs::path(argv[2]);
        std::ifstream test{fs::path(argv[3])};
        return load_campaign(file,c,error) && book::play_book(c,file.parent_path(),test,std::cout,error)?0:fail(error);
    }
    if (is("templates") && argc == 2) {
        for (const auto& starter : starters)
            std::cout << starter.key << '\t' << starter.title << "  " << starter.description << '\n';
        return 0;
    }
    if (is("template") && (argc == 4 || argc == 6)) {
        const auto key = fs::path(argv[2]).string();
        const auto starter = std::find_if(starters.begin(), starters.end(), [&](const auto& option) { return option.key == key; });
        if (starter == starters.end()) return fail("Unknown template. Use sy templates to list the available projects.");
        auto source = make_starter(starter->id);
        if (argc == 6) {
            if (starter->id != Starter::blank) return fail("Specify dimensions for a blank map.");
            MapResize bounds{0, 0, Tile::grass};
            if (!parse_number(fs::path(argv[4]).string(), bounds.width) ||
                !parse_number(fs::path(argv[5]).string(), bounds.height)) return fail("Enter the width and height in whole cells.");
            if (!resize_map(source.project, bounds, error)) return fail(error);
        }
        return write_starter(std::move(source), fs::path(argv[3]), error) ? 0 : fail(error);
    }
    if (is("sample") && argc == 3)
        return save_project(make_brinehook(), fs::path(argv[2]), error) ? 0 : fail(error);
    if (is("campaign-sample") && argc == 4)
        return create_campaign_example(fs::path(argv[2]), fs::path(argv[3]), error) ? 0 : fail(error);
    if ((is("campaign-check") && argc == 3) || (is("campaign-export") && argc == 5)) {
        const auto file = fs::absolute(fs::path(argv[2]));
        Campaign campaign;
        if (!load_campaign(file, campaign, error)) return fail(error);
        if (is("campaign-export"))
            return export_campaign(campaign, file.parent_path(), fs::path(argv[3]), fs::path(argv[4]), error) ? 0 : fail(error);
        if (!validate_campaign_files(campaign, file.parent_path(), error)) return fail(error);
        std::cout << "Campaign checked: " << campaign.title << " (" << campaign.missions.size() << " missions)\n";
        return 0;
    }
    if (is("signal-hill") && argc == 3)
        return save_project(make_signal_hill(), fs::path(argv[2]), error) ? 0 : fail(error);
    if (is("iron-basin-run") && argc == 2)
        return strategy::run_iron_basin(std::cout, error) ? 0 : fail(error);
    if (is("nav-benchmark") && argc == 2)
        return run_nav_benchmark(std::cout, error) ? 0 : fail(error);
    if (is("iron-basin-run") && argc == 3)
        return strategy::run_file(fs::path(argv[2]), std::cout, error) ? 0 : fail(error);
    if (is("iron-basin-sample") && argc == 3) {
        return write_new_text(fs::path(argv[2]), strategy::serialize_definition(strategy::iron_basin()), error) ? 0 : fail(error);
    }
    if (is("strategy-kit") && argc == 5)
        return stage_strategy(fs::path(argv[2]), fs::path(argv[3]), fs::path(argv[4]), error) ? 0 : fail(error);
    Project project;
    if (is("menu-sample") && (argc == 3 || argc == 4)) {
        if (argc == 4 && !load_project(fs::path(argv[3]), project, error)) return fail(error);
        return save_menu(fs::path(argv[2]), default_menu(project.title), error) ? 0 : fail(error);
    }
    if (is("menu-check") && argc == 3) {
        MenuDocument menu;
        if (!load_menu(fs::path(argv[2]), menu, error)) return fail(error);
        std::cout << menu.screens.size() << " menu screens verified\n";
        return 0;
    }
    if (is("rules-examples") && argc == 3)
        return rules::write_examples(fs::path(argv[2]), error) ? 0 : fail(error);
    if (is("rules-trace") && (argc == 3 || argc == 4)) {
        const bool success = argc == 4 ? rules::trace_program(fs::path(argv[2]), fs::path(argv[3]), std::cout, error)
                                       : rules::trace_program(fs::path(argv[2]), std::cout, error);
        return success ? 0 : fail(error);
    }
    if (is("rules-world") && argc == 5) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        return rules::trace_world(fs::path(argv[3]), project, fs::path(argv[4]), std::cout, error) ? 0 : fail(error);
    }
    if (is("rules-validate") && argc == 3) {
        rules::Program program;
        if (!rules::load_program_file(fs::path(argv[2]), program, error)) return fail(error);
        std::cout << "Rule program verified\n";
        return 0;
    }
#ifdef _WIN32
    if (is("rules-plugin-run") && (argc == 4 || argc == 5)) {
        int stop_tick = 12000;
        if (argc == 5 && (!parse_number(fs::path(argv[4]).string(), stop_tick) || stop_tick < 1 || stop_tick > 12000))
            return fail("Choose an execution window between 1 and 12000 ticks.");
        rules::Program program;
        RulePluginHost plugins;
        if (!rules::load_program_file(fs::path(argv[2]), program, error) || !plugins.load(fs::path(argv[3]), error))
            return fail(error);
        try {
            rules::Engine game(std::move(program), [&](std::string_view id, std::span<const int> args, const rules::State& state) {
                return plugins.evaluate(id, args, state);
            });
            while (!game.state().completion && game.state().tick < stop_tick) game.step();
            std::cout << "Completed ticks: " << game.state().tick << '\n';
            if (game.state().completion) std::cout << "Winner: " << game.state().completion->winner.value << '\n';
            else std::cout << "No outcome in the requested window\n";
            return 0;
        } catch (const std::exception& problem) {
            return fail(problem.what());
        }
    }
#endif
    if (is("look-sample") && argc == 4) {
        using enum LookPreset;
        const auto choice = fs::path(argv[2]).string();
        const std::pair<std::string_view, LookPreset> presets[]{
            {"storm", storm_industrial}, {"day", sunlit_quarry}, {"dusk", cold_dusk},
            {"plain", neutral_plain}, {"desert", desert_mesa}, {"alpine", alpine_pass}};
        const auto preset = std::find_if(std::begin(presets), std::end(presets),
                                         [&](const auto& option) { return option.first == choice; });
        if (preset == std::end(presets)) return fail("Choose storm, day, dusk, plain, desert or alpine.");
        return save_look(fs::path(argv[3]), look_preset(preset->second), error) ? 0 : fail(error);
    }
    if (is("look-check") && argc == 3) {
        SceneLook look;
        return load_look(fs::path(argv[2]), look, error) ? 0 : fail(error);
    }
    if (is("sprite-bake") && (argc == 5 || argc == 7)) {
        const auto index = sprite_slot(fs::path(argv[3]).string());
        if (index == actor_count) return fail("Unknown sprite role. Use a built-in profile name, for example walker.");
        SpriteRecipe recipe;
        if (argc == 7) {
            if (!parse_number(fs::path(argv[5]).string(), recipe.directions) || !parse_number(fs::path(argv[6]).string(), recipe.frames))
                return fail("Enter numeric facing and frame counts.");
        }
        SpriteAtlas atlas;
        if (!import_sprite(fs::path(argv[2]), recipe, atlas, error)) return fail(error);
        SpriteBank bank;
        bank[index] = std::move(atlas);
        return save_sprites(fs::path(argv[4]), bank, error) ? 0 : fail(error);
    }
    if (is("sprite-check") && argc == 3) {
        SpriteBank bank;
        if (!load_sprites(fs::path(argv[2]), bank, error)) return fail(error);
        const auto count = std::count_if(bank.begin(), bank.end(), [](const auto& entry) { return entry.has_value(); });
        std::cout << count << " sprite profile overrides verified\n";
        return 0;
    }
    if (is("voxel-sample") && argc == 3)
        return write_new_text(fs::path(argv[2]), sample_voxel_source(), error) ? 0 : fail(error);
    if (is("voxel-bake") && (argc == 5 || argc == 6)) {
        const auto index = sprite_slot(fs::path(argv[3]).string());
        if (index == actor_count) return fail("Unknown sprite role.");
        int facings = 8;
        if (argc == 6 && !parse_number(fs::path(argv[5]).string(), facings))
            return fail("Enter an 8- or 16-facing bake.");
        VoxelModel model;
        SpriteAtlas atlas;
        if (!load_voxel(fs::path(argv[2]), model, error) || !bake_voxel(model, facings, atlas, error)) return fail(error);
        SpriteBank bank;
        bank[index] = std::move(atlas);
        return save_sprites(fs::path(argv[4]), bank, error) ? 0 : fail(error);
    }
    if (is("validate") && argc == 3) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        std::cout << project.title << "  " << project.width << 'x' << project.height << '\n';
        return 0;
    }
    if (is("skirmish-test") && argc == 4) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        std::ifstream orders{fs::path(argv[3])};
        if (!orders) return fail("Cannot open the skirmish order file.");
        return rts::run_trial(project, orders, std::cout, error) ? 0 : fail(error);
    }
    if (is("route-check") && argc == 3) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        if (!project.mission || project.mission->routes.empty()) {
            std::cout << "No authored routes.\n";
            return 0;
        }
        const auto& mission = *project.mission;
        const auto gaps = find_route_gaps(project, mission);
        if (gaps.empty()) {
            std::cout << mission.routes.size() << " authored routes have connected waypoints.\n";
            return 0;
        }
        for (const auto& gap : gaps) {
            const auto route = std::ranges::find(mission.routes, gap.route, &MissionRoute::id);
            const auto from = route->points[gap.from], to = route->points[gap.to];
            std::cerr << route->name << " (#" << route->id << ") waypoint " << gap.from + 1 << " (" << from.x << ',' << from.y
                      << ") cannot reach waypoint " << gap.to + 1 << " (" << to.x << ',' << to.y << ").\n";
        }
        return 1;
    }
    if (is("trace") && (argc == 3 || argc == 4)) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        return trace(std::move(project), argc == 4 ? fs::path(argv[3]) : fs::path{});
    }
    if (is("verify-replay") && argc == 4) {
        if (!load_project(fs::path(argv[2]), project, error)) return fail(error);
        Session replay(std::move(project));
        if (!replay.replay(fs::path(argv[3]), error)) return fail(error);
        std::cout << "Replay verified at tick " << replay.snapshot().tick
                  << " with checksum " << replay.state_checksum() << '\n';
        return 0;
    }
    const bool multiplayer_kit = is("playtest-kit") && argc >= 6 && argc <= 9;
    if (((is("export") || is("zip")) && argc >= 5 && argc <= 8) || multiplayer_kit) {
        const fs::path source(argv[2]);
        if (!load_project(source, project, error)) return fail(error);
        const int first_asset = multiplayer_kit ? 6 : 5;
        const auto asset = [&](int offset) { return argc > first_asset + offset ? fs::path(argv[first_asset + offset]) : fs::path{}; };
        MenuDocument menu;
        SpriteBank bank;
        SceneLook look;
        const MenuDocument* authored = nullptr;
        const SpriteBank* sprites = nullptr;
        const SceneLook* palette = nullptr;
        if (!load_export_sidecar(source, ".symenu", asset(0), menu, authored, load_menu, error) ||
            !load_export_sidecar(source, ".sysprites", asset(1), bank, sprites, load_sprites, error) ||
            !load_export_sidecar(source, ".sylook", asset(2), look, palette, load_look, error)) return fail(error);
        if (multiplayer_kit) {
            return stage_playtest(project, fs::path(argv[3]), fs::path(argv[4]), fs::path(argv[5]), error,
                                  authored, sprites, palette) ? 0 : fail(error);
        }
        const bool success = is("export") ? export_game(project, fs::path(argv[3]), fs::path(argv[4]), error, authored, sprites, palette)
                                          : export_zip(project, fs::path(argv[3]), fs::path(argv[4]), error, authored, sprites, palette);
        return success ? 0 : fail(error);
    }
    std::cerr << "sy templates\nsy template <key> <new-project.syd> [width height for blank]\n"
                 "sy route-check <project.syd>\n"
                 "sy skirmish-test <project.syd> <input.orders>\n"
                 "sy sample <project.syd>\nsy signal-hill <project.syd>\nsy validate <project.syd>\n"
                 "sy campaign-sample <new-source-folder> <interval_rule.dll>\n"
                 "sy new-game <0-6> <new-folder>\nsy game-test <campaign.sycampaign> <game.orders>\n"
                 "sy campaign-check <campaign.sycampaign>\nsy campaign-export <campaign.sycampaign> <Game.exe> <new-folder>\n"
                 "sy iron-basin-run [file.systrategy]\nsy iron-basin-sample <new-strategy-source>\nsy nav-benchmark\n"
                 "sy strategy-kit <source.systrategy> <Game.exe> <new-folder>\n"
                 "sy menu-sample <menu.symenu> [project.syd]\nsy menu-check <menu.symenu>\n"
                 "sy rules-examples <new-folder>\nsy rules-trace <program.syrules> [inputs.sytrace]\n"
                 "sy rules-validate <program.syrules>\nsy rules-world <project.syd> <program.syrules> <play.syreplay>\n"
                 "sy rules-plugin-run <program.syrules> <trusted-predicate.dll> [ticks]\n"
                 "sy look-sample <storm|day|dusk|plain|desert|alpine> <scene.sylook>\nsy look-check <scene.sylook>\n"
                 "sy sprite-bake <image> <role> <out.sysprites> [facings frames]\nsy sprite-check <bank.sysprites>\n"
                 "sy voxel-sample <model.syvox>\nsy voxel-bake <model.syvox> <role> <out.sysprites> [facings]\n"
                 "sy trace <brinehook.syd> [out.syreplay]\nsy verify-replay <project.syd> <in.syreplay>\n"
                 "sy export <project.syd> <Game.exe> <new-release-folder> [menu.symenu|-] [bank.sysprites|-] [scene.sylook|-]\n"
                 "sy zip <project.syd> <Game.exe> <new-release.zip> [menu.symenu|-] [bank.sysprites|-] [scene.sylook|-]\n"
                 "sy playtest-kit <project.syd> <Game.exe> <SwitchyardServer.exe> <new-folder> [menu.symenu|-] [bank.sysprites|-] [scene.sylook|-]\n";
    return 2;
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) { return run(argc, argv); }
#else
int main(int argc, char** argv) { return run(argc, argv); }
#endif
