#pragma once

#include "rules.hpp"
#include "sim.hpp"

namespace sy {

// Attach before the first tick. Paths come from the host's selected package.
// Only the supplied plugins are loaded. Failure leaves the session untouched.
bool attach_campaign_rules(Session& game,
                           const std::filesystem::path& rules_file,
                           const std::filesystem::path& bindings_file,
                           const std::vector<std::filesystem::path>& plugin_files,
                           std::uint32_t winning_player,
                           std::string& error);

} // namespace sy
