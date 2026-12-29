#include "campaign_player.hpp"

#include "campaign_rules.hpp"

#include <algorithm>
#include <exception>
#include <ostream>
#include <utility>

namespace sy {

bool open_campaign_game(const Campaign& campaign, const std::filesystem::path& root, std::string_view id,
                        CampaignProject& assets, std::unique_ptr<Session>& session, std::string& error) {
    try {
        CampaignProject candidate;
        if (!load_campaign_project(campaign, root, id, candidate, error)) return false;
        const auto& mission = *campaign_mission(campaign, id);
        if (candidate.project.skirmish || candidate.project.scene) {
            if (!mission.rules.empty()) {
                error = "Skirmishes use headquarters victory. Remove the external rule program.";
                return false;
            }
            assets = std::move(candidate);
            session.reset();
            return true;
        }
        auto game = std::make_unique<Session>(candidate.project);
        if (!mission.rules.empty()) {
            std::vector<std::filesystem::path> plugins;
            for (const auto& plugin : campaign.plugins) plugins.push_back(campaign_path(root, plugin));
            if (!attach_campaign_rules(*game, campaign_path(root, mission.rules), campaign_path(root, mission.bindings),
                                       plugins, mission.winning_player, error)) return false;
        }
        assets = std::move(candidate);
        session = std::move(game);
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

bool play_campaign_reference(const Campaign& campaign, const std::filesystem::path& root,
                             std::ostream& report, std::string& error, bool omit_first_power_order) {
    auto progress = start_campaign(campaign);
    for (std::size_t route = 0; route < campaign.missions.size() && !progress.ended; ++route) {
        CampaignProject assets;
        std::unique_ptr<Session> game;
        if (!open_campaign_game(campaign, root, progress.mission, assets, game, error)) return false;
        if (!game) {
            error = "Use a skirmish order file to test this battle. The evacuation reference uses tactical maps.";
            return false;
        }
        // The test player requests charging and sentry coverage, keeps one unit
        // near the train and assigns the first available crawler to repair it.
        if (!(route == 0 && omit_first_power_order)) game->set_feeds(charge_and_sentry);
        const auto& units = game->snapshot().units;
        const auto train = std::find_if(units.begin(), units.end(), [](const Unit& unit) { return unit.kind == Actor::train; });
        if (train != units.end()) {
            for (const auto& unit : units) {
                if (unit.kind == Actor::crawler) {
                    game->repair(unit.id, train->id);
                    break;
                }
            }
            for (const auto& unit : units) {
                if (unit.kind == Actor::walker) {
                    for (const auto delta : {Cell{-1, 0}, Cell{1, 0}, Cell{0, -1}, Cell{0, 1}}) {
                        if (game->move(unit.id, {train->cell.x + delta.x, train->cell.y + delta.y})) break;
                    }
                    break;
                }
            }
        }
        constexpr int limit = 24'000;
        while (game->snapshot().outcome == Outcome::playing && game->snapshot().tick < limit) game->step();
        if (!game->campaign_error().empty()) {
            error = "Mission " + progress.mission + ": " + game->campaign_error();
            return false;
        }
        if (game->snapshot().outcome == Outcome::playing) {
            error = "Mission " + progress.mission + " exceeded the reference run's tick budget.";
            return false;
        }
        const bool won = game->snapshot().outcome == Outcome::departed;
        report << "mission=" << progress.mission << " tick=" << game->snapshot().tick
               << " outcome=" << (won ? "win" : "loss")
               << " rules=" << (game->has_campaign_rules() ? "authored" : "default") << '\n';
        if (!finish_campaign_mission(campaign, progress, won, error)) return false;
    }
    if (!progress.ended) { error = "Reference run encountered a campaign loop."; return false; }
    report << "campaign=" << progress.campaign << " missions=" << progress.completed
           << " outcome=" << (progress.victory ? "win" : "loss") << '\n';
    return report.good();
}

} // namespace sy
