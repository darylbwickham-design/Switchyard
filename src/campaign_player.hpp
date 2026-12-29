#pragma once

#include "campaign_flow.hpp"
#include "sim.hpp"

#include <iosfwd>
#include <memory>

namespace sy {

// A skirmish returns its assets and no tactical Session. The match host runs rts::World.
bool open_campaign_game(const Campaign& campaign, const std::filesystem::path& root, std::string_view mission,
                        CampaignProject& assets, std::unique_ptr<Session>& session, std::string& error);
// Diagnostic run of the shipped executable, using ordinary player orders.
bool play_campaign_reference(const Campaign& campaign, const std::filesystem::path& root,
                             std::ostream& report, std::string& error, bool omit_first_power_order = false);

} // namespace sy
