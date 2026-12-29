#include "campaign.hpp"
#include "content.hpp"
#include "look.hpp"
#include "menu.hpp"
#include "rule_workbench.hpp"
#include "sample.hpp"
#include "variant.hpp"

#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
namespace fs = std::filesystem;
using namespace sy;

void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

std::string bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    check(in.good(), "Missing fixture or package file.");
    return {std::istreambuf_iterator<char>(in), {}};
}

void put(const fs::path& file, const std::string& data) {
    std::ofstream out(file, std::ios::binary);
    out << data;
    out.close();
    check(out.good(), "Could not write test fixture.");
}

void reject_bad_manifests(const Campaign& original, const fs::path& file) {
    const auto before = bytes(file);
    std::string error;
    const auto reject = [&](auto change) {
        Campaign invalid = original;
        change(invalid);
        check(!save_campaign(invalid, file, error) && !error.empty(), "Invalid campaign saved.");
        check(bytes(file) == before, "Validation failure overwrote the last good manifest.");
    };
    reject([](Campaign& c) { c.id = "../bad"; });
    reject([](Campaign& c) { c.id = "CoN"; });
    reject([](Campaign& c) { c.id = "LPT7.stations"; });
    reject([](Campaign& c) { c.title = "invalid\ncaption"; });
    reject([](Campaign& c) { c.entry = "unknown"; });
    reject([](Campaign& c) { c.missions[0].id = c.missions[1].id; });
    reject([](Campaign& c) { c.missions[0].on_win = "missing"; });
    reject([](Campaign& c) { c.missions[0].on_loss = "missing"; });
    reject([](Campaign& c) { c.missions[0].rules.clear(); });
    reject([](Campaign& c) { c.missions[0].briefing = "\xc0\xaf"; });
    reject([](Campaign& c) { c.missions[0].briefing.assign(4097, 'a'); });
    reject([](Campaign& c) { c.missions[0].winning_player = 0; });
    reject([](Campaign& c) { c.plugins.push_back(c.plugins.front()); });
    reject([](Campaign& c) { c.plugins[0] = "not-a-plugin.exe"; });
    reject([](Campaign& c) { c.plugins.resize(17); });
    reject([](Campaign& c) { c.missions.resize(65); });

    const auto broken = file.parent_path() / "broken.sycampaign";
    Campaign checked = original;
    for (const auto& malformed : {before.substr(0, before.size()/2), before + "extra",
                                  std::string("SWITCHYARD-CAMPAIGN 72\n"), std::string(2*1024*1024+1, 'x')}) {
        put(broken, malformed);
        check(!load_campaign(broken, checked, error) && checked == original,
              "Bad input replaced the current campaign.");
    }
}

void exercise(const fs::path& root, const fs::path& player, const fs::path& dll) {
    std::string error;
    const auto source = root / "source";
    const auto folder = root / "Two stations";
    const auto source_file = source / "yard.sycampaign";
    const auto first = source / "west" / "a yard.syd";
    const auto second = source / "east" / "a yard.syd";
    const auto welcome = fs::path(u8"Entr\u00e9e \u2014 \u6771.symenu");
    check(save_project(make_brinehook(), first, error), error);
    auto expanded = make_signal_hill();
    const auto original = expanded;
    expanded.width = expanded.height = 256;
    expanded.terrain.assign(256 * 256, Terrain{Tile::grass});
    for (int y = 0; y < original.height; ++y)
        for (int x = 0; x < original.width; ++x)
            expanded.terrain[expanded.index({x, y})] = original.terrain[original.index({x, y})];
    expanded.terrain.back() = {Tile::road, 7, true};
    check(save_project(expanded, second, error), error);
    check(save_menu(source / welcome, default_menu("Campaign"), error), error);
    check(save_menu(source / "east/a yard.symenu", default_menu("Second map"), error), error);
    check(save_look(source / "west/a yard.sylook", look_preset(LookPreset::cold_dusk), error), error);
    SpriteBank sprites{};
    sprites[0] = SpriteAtlas{{1,1,4,0,0,64}, 1, 1, {0xff13579au}};
    check(save_sprites(source / "west/a yard.sysprites", sprites, error), error);
    check(rules::write_examples(source / "logic", error), error);
    put(source / "pulse.syrules", R"(SWITCHYARD-RULES 1
player 1
rule 1 1 0 0 "Window open"
  when external sample.interval.every 100 30
  do finish 1
end
)");
    put(source / "west/a yard.syrules", "unlisted unrelated file");
    put(source / "editor.dll", "unlisted editor module");
    Campaign c;
    c.id = "shore";
    c.title = "Freight \"A\" \xe2\x80\x94 coast";
    c.entry = "west";
    c.menu = welcome;
    c.plugins = {dll};
    c.missions = {
        {"west", "Brinehook", "Route the power.\nDefend the freight line.", "west/a yard.syd",
         "logic/extraction.syrules", "logic/extraction.sybind", "east", "west", 1},
        {"east", "Signal Hill", "", second, "pulse.syrules", {}, "", "west", 1},
        {"reserve", "Reserve", "Fallback", first, {}, {}, "", "", 1}
    };
    check(validate_campaign(c, error), error);
    check(validate_campaign_files(c, source, error), error);
    check(!validate_campaign_files(c, source, error, true), "Accepted absolute packaged paths.");
    check(save_campaign(c, source_file, error), error);
    c.missions[0].on_loss = "reserve";
    check(save_campaign(c, source_file, error), error);
    Campaign loaded;
    check(load_campaign(source_file, loaded, error) && loaded == c, "Campaign round trip failed.");
    reject_bad_manifests(c, source_file);

    const auto refuse = [&](auto change) {
        auto bad = c;
        change(bad);
        check(!export_campaign(bad, source, player, folder, error) &&
              !error.empty() && !fs::exists(folder), "Invalid export left a release folder.");
    };
    refuse([](Campaign& x) { x.missions[1].project = "absent.syd"; });
    refuse([](Campaign& x) { x.missions[0].winning_player = 73; });
    refuse([](Campaign& x) { x.plugins.clear(); });
    refuse([](Campaign& x) { x.plugins = {"missing.dll"}; });
    refuse([](Campaign& x) { x.menu = "missing.symenu"; });
    refuse([](Campaign& x) { x.missions[0].bindings.clear(); });
    refuse([](Campaign& x) { x.missions[1].rules = "logic/territory.syrules"; });
    put(source / "endless.syrules",
        "SWITCHYARD-RULES 1\nplayer 1\ncounter 1 0 9\nrule 1 1 0 1 \"Loop\"\n"
        "if clock ge 1\ndo add 1 1\nend\n");
    refuse([](Campaign& x) { x.missions[1].rules = "endless.syrules"; });
    put(source / "bad.sybind", "SWITCHYARD-BINDINGS 1\nentity 1 999999\n");
    refuse([](Campaign& x) { x.missions[0].bindings = "bad.sybind"; });
    put(source / "east/a yard.sylook", "bad look");
    refuse([](Campaign&) {});
    fs::remove(source / "east/a yard.sylook");

    bool rival_ok{};
    std::string rival_error;
    std::thread rival([&] { rival_ok = export_campaign(c, source, player, folder, rival_error); });
    const bool ok = export_campaign(c, source, player, folder, error);
    rival.join();
    check(rival_ok != ok, "Exactly one concurrent export must claim the release folder. " + error + rival_error);
    const auto manifest = folder / "campaign.sycampaign";
    const auto before = bytes(manifest);
    check(!export_campaign(c, source, player, folder, error) && before == bytes(manifest),
          "Previous release was overwritten.");
    check(load_campaign(manifest, loaded, error, true), error);
    check(loaded.entry == "west" && loaded.missions[0].on_win == "east" &&
          loaded.missions[0].on_loss == "reserve" && loaded.missions[1].on_loss == "west",
          "Mission branches were lost.");
    check(loaded.missions[2].rules.empty() && loaded.missions[2].bindings.empty(),
          "Guessed a rule path that was never authored.");
    check(bytes(folder / "Game.exe") == bytes(player), "Wrong player.");
    check(bytes(folder / loaded.menu) == bytes(source / c.menu), "Wrong campaign menu.");
    check(loaded.plugins.size() == 1 && bytes(folder / loaded.plugins.front()) == bytes(dll),
          "The release must include exactly the selected plugin.");
    check(!fs::exists(folder / "editor.dll") && !fs::exists(folder / "plugins/2.dll"),
          "Unlisted plugin published.");
    check(bytes(folder / loaded.missions[0].project) == bytes(first) &&
          bytes(folder / loaded.missions[1].project) == bytes(second), "Source filename collision.");
    Project restored;
    check(load_project(folder / loaded.missions[1].project, restored, error) && restored == expanded,
          "Packaged campaign lost an expanded mission or its last terrain cell.");
    check(bytes(folder / "missions/1.sylook") == bytes(source / "west/a yard.sylook") &&
          bytes(folder / "missions/1.sysprites") == bytes(source / "west/a yard.sysprites") &&
          bytes(folder / "missions/2.symenu") == bytes(source / "east/a yard.symenu"),
          "Lost a mission companion file.");
    check(bytes(folder / loaded.missions[0].rules) == bytes(source / "logic/extraction.syrules") &&
          bytes(folder / loaded.missions[0].bindings) == bytes(source / "logic/extraction.sybind"),
          "Explicit rules or bindings were not preserved.");
    auto escape = loaded;
    escape.missions[0].project = "../source/west/a yard.syd";
    check(!validate_campaign_files(escape, folder, error, true), "Accepted an external mission.");
    escape = loaded;
    escape.plugins[0] = dll;
    check(!validate_campaign_files(escape, folder, error, true), "Accepted an external plugin.");
    escape = loaded;
    escape.missions[0].project = "missions/../missions/1.syd";
    check(!validate_campaign_files(escape, folder, error, true), "Accepted a parent traversal.");
    escape = loaded;
    escape.plugins[0] = "plugins/../plugins/1.dll";
    check(!validate_campaign_files(escape, folder, error, true), "Accepted a plugin parent traversal.");
    fs::remove(folder / loaded.missions[1].project);
    auto restore = c;
    check(!load_campaign(manifest, restore, error, true) && restore == c, "Accepted incomplete package.");
    for (const auto& e : fs::directory_iterator(root))
        check(!e.path().filename().string().starts_with(".sy-camp-"), "Leaked temporary campaign files.");
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) try {
#else
int main(int argc, char** argv) try {
#endif
    check(argc == 1 || argc == 3, "Supply Game.exe and a rule DLL, or neither.");
    const auto temp = fs::canonical(fs::temp_directory_path());
    const auto root = temp / ("camp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    check(fs::create_directory(root), "Could not reserve a private test directory.");
    auto player = root / "test.exe", plugin = root / "test.dll";
    if (argc == 3) {
        player = fs::absolute(argv[1]);
        plugin = fs::absolute(argv[2]);
    } else {
        // Opaque copy fixtures. No test here executes the player or a DLL.
        put(player, "MZ player fixture");
        put(plugin, "MZ rule fixture");
    }
    exercise(root, player, plugin);
    check(fs::canonical(root) == root && root.parent_path() == temp, "Unexpected test output path.");
    fs::remove_all(root);
    std::cout << "Campaign branch, validation, packaging, containment and concurrency checks passed.\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Campaign test failed. " << e.what() << '\n';
    return 1;
}
