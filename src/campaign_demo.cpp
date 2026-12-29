#include "campaign_demo.hpp"

#include "content.hpp"
#include "menu.hpp"
#include "sample.hpp"
#include "variant.hpp"

#include <algorithm>
#include <fstream>

namespace sy {
namespace {
namespace fs = std::filesystem;

bool write(const fs::path& path, std::string_view source, std::string& error) {
    std::ofstream file(path, std::ios::binary);
    file << source;
    file.close();
    if (file) return true;
    error = "Cannot write " + path.filename().string();
    return false;
}

constexpr std::string_view rules_source = R"(SWITCHYARD-RULES 1
player 1
player 2
signal 5 0
counter 7 0 600
entity 9
region 1
rule 1 1 0 0 "Train destroyed"
  if destroyed 9 1
  do finish 2
end
rule 2 10 0 1 "Accumulate transmission charge"
  if signal 5 1
  do add 7 1
end
rule 3 20 0 0 "Close the dispatch gate"
  when external sample.interval.every 10000 1
  do block 1 1
end
rule 4 20 0 0 "Reopen the dispatch gate"
  when external sample.interval.every 10000 81
  do block 1 0
end
rule 5 30 0 0 "Send on the dispatch clock"
  when external sample.interval.every 20 3
  when external sample.interval.gated 5 7 600
  do finish 1
end
rule 6 40 0 0 "Missed dispatch"
  if clock ge 1800
  do finish 2
end
)";
}

bool create_campaign_example(const fs::path& folder, const fs::path& predicate, std::string& error) {
    std::error_code ec;
    if (!fs::is_regular_file(predicate, ec)) { error = "Choose the compiled interval_rule.dll sample."; return false; }
    if (!fs::create_directory(folder, ec)) { error = "Choose a new source folder with an existing parent."; return false; }
    const auto plugin = fs::path("interval_rule.dll");
    if (!fs::copy_file(predicate, folder / plugin, ec)) { error = "Cannot copy the sample plugin."; return false; }

    auto dispatch = make_brinehook();
    dispatch.title = "Brinehook Dispatch";
    dispatch.initial_feeds = pump_and_sentry;
    dispatch.deadline_ticks = 90 * ticks_per_second;
    dispatch.charge_ticks = 30 * ticks_per_second;
    std::erase_if(dispatch.waves, [&](const Wave& wave) { return wave.at_tick >= dispatch.deadline_ticks; });
    auto ridge = make_signal_hill();
    auto emergency = make_signal_hill();
    emergency.title = "Emergency Crossing";
    emergency.initial_feeds = charge_and_pump;
    emergency.deadline_ticks = 45 * ticks_per_second;
    emergency.charge_ticks = 25 * ticks_per_second;
    emergency.waves.clear();

    auto menu = default_menu("Harbour Watch");
    auto& home = menu.screens.front().items;
    home[2].text = "Start campaign";
    home[4].text = "Continue campaign";
    home.erase(home.begin() + 3);
    for (auto& screen : menu.screens) {
        for (auto& item : screen.items) if (item.type == MenuType::title) item.text = "{game.title}";
    }
    const Campaign campaign{
        "harbour-watch", "Harbour Watch", "dispatch",
        {
            {"dispatch", "Brinehook Dispatch",
             "Raise a signal for the relief train. Power the gantry for thirty seconds before the dispatch window closes. "
             "The native interval rule controls both the gate and the transmission clock.",
             "Brinehook.syd", "Dispatch.syrules", "Dispatch.sybind", "ridge", "emergency", 1},
            {"ridge", "Signal Hill",
             "The train has reached the tidal junction. Keep it intact and charge it before the bridge aligns. "
             "Use the crawler to repair the train and the walker to hold the high road.",
             "Signal Hill.syd", {}, {}, {}, "emergency", 1},
            {"emergency", "Emergency Crossing",
             "The main route failed. Charge the rescue train at an inland crossing to evacuate the remaining crew.",
             "Emergency.syd", {}, {}, {}, {}, 1}
        },
        {plugin}, "Harbour Watch.symenu"
    };
    return save_project(dispatch, folder / "Brinehook.syd", error) &&
           save_project(ridge, folder / "Signal Hill.syd", error) &&
           save_project(emergency, folder / "Emergency.syd", error) &&
           save_menu(folder / campaign.menu, menu, error) &&
           write(folder / "Dispatch.syrules", rules_source, error) &&
           write(folder / "Dispatch.sybind", "SWITCHYARD-BINDINGS 1\nfeed 5 1\nentity 9 1\ncell 1 8 10\ncell 1 8 11\n", error) &&
           save_campaign(campaign, folder / "Harbour Watch.sycampaign", error);
}

} // namespace sy
