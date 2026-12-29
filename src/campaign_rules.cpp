#include "campaign_rules.hpp"

#include "rule_plugin_host.hpp"
#include "rule_workbench.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace sy {
namespace {

namespace fs = std::filesystem;

struct Wiring {
    rules::WorldBindings links;
    std::map<rules::RegionId, std::vector<std::size_t>> cell_offsets;
    rules::PlayerId winning_player;
};

class LiveRules final : public CampaignRuleDriver {
public:
    LiveRules(rules::Engine engine, std::shared_ptr<const Wiring> wiring)
        : engine_(std::move(engine)), wiring_(std::move(wiring)) {}

    std::shared_ptr<CampaignRuleDriver> clone() const override {
        // Only immutable bindings and the native predicate provider are shared.
        // The copied engine owns independent counters, timers and decisions.
        return std::make_shared<LiveRules>(*this);
    }

    const rules::State& state() const noexcept override { return engine_.state(); }

    Outcome evaluate(const Snapshot& frame, std::uint8_t feeds,
                     std::span<std::uint8_t> blocked, bool& changed) override {
        const auto effects = rules::step_world(engine_, frame, wiring_->links, feeds);
        changed = std::any_of(effects.begin(), effects.end(), [](const auto& effect) {
            return std::holds_alternative<rules::SetBlocked>(effect.action);
        });
        if (changed) {
            // Rebuild the union so opening one area cannot clear overlapping
            // restrictions still held by a second authored region.
            std::fill(blocked.begin(), blocked.end(), std::uint8_t{0});
            for (const auto region : state().blocked) {
                auto found = wiring_->cell_offsets.find(region);
                if (found == wiring_->cell_offsets.end()) continue;
                for (auto index : found->second) blocked[index] = 1;
            }
        }
        if (!state().completion) return Outcome::playing;
        const auto winner = state().completion->winner;
        if (!winner.value) return Outcome::not_charged;
        return winner == wiring_->winning_player ? Outcome::departed : Outcome::destroyed;
    }

private:
    rules::Engine engine_;
    std::shared_ptr<const Wiring> wiring_;
};

void check_objectives(const rules::Program& program, const Wiring& wiring,
                      const std::vector<std::string>& providers) {
    if (!program.players.contains(wiring.winning_player))
        throw std::invalid_argument("The campaign winning player is absent from the rules.");
    bool terminal = false;
    for (const auto& rule : program.milestones) {
        for (const auto& action : rule.actions) {
            if (std::holds_alternative<rules::Finish>(action)) terminal = true;
        }
        for (const auto& condition : rule.all) {
            if (auto call = std::get_if<rules::External>(&condition)) {
                if (std::find(providers.begin(), providers.end(), call->id) == providers.end())
                    throw std::invalid_argument("Rule " + std::to_string(rule.id.value) +
                        " needs the unavailable predicate " + call->id + ".");
            }
            if (auto test = std::get_if<rules::Destroyed>(&condition)) {
                if (!wiring.links.entities.contains(test->entity))
                    throw std::invalid_argument("Add an entity binding for objective entity " +
                                                std::to_string(test->entity.value) + ".");
            }
            if (auto test = std::get_if<rules::Occupancy>(&condition)) {
                if (!wiring.links.regions.contains(test->region))
                    throw std::invalid_argument("Bind cells for objective region " +
                                                std::to_string(test->region.value) + ".");
            }
        }
    }
    if (!terminal) throw std::invalid_argument("Campaign objectives need at least one finish action.");
}

} // namespace

bool attach_campaign_rules(Session& game, const fs::path& rules_file, const fs::path& bindings_file,
                           const std::vector<fs::path>& plugin_files, std::uint32_t winning_player,
                           std::string& error) {
    error.clear();
    try {
        if (game.has_campaign_rules() || game.snapshot().tick || game.snapshot().outcome != Outcome::playing)
            throw std::invalid_argument("Attach rules once to a new session before tick 1.");
        rules::Program program;
        if (!rules::load_program_file(rules_file, program, error)) return false;
        auto wiring = std::make_shared<Wiring>();
        wiring->winning_player = rules::PlayerId{winning_player};
        if (!bindings_file.empty() &&
            !rules::load_bindings_file(bindings_file, program, game.project(), wiring->links, error))
            return false;
        for (const auto& [id, cells] : wiring->links.regions) {
            auto& offsets = wiring->cell_offsets[id];
            for (auto cell : cells) offsets.push_back(game.project().index(cell));
        }
        // Never scan the project directory for executable code. The host
        // explicitly selects trusted providers for this particular campaign.
        auto provider = std::make_shared<RulePluginHost>();
        for (const auto& path : plugin_files)
            if (!provider->load(path, error)) return false;
        check_objectives(program, *wiring, provider->predicates());
        rules::ExternalPredicate callback =
            [provider](std::string_view id, std::span<const int> args, const rules::State& state) {
                return provider->evaluate(id, args, state);
            };
        rules::Engine engine(std::move(program), std::move(callback));
        game.set_campaign_driver(std::make_shared<LiveRules>(std::move(engine), std::move(wiring)));
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

} // namespace sy
