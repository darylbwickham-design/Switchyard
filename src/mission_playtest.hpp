#pragma once

#include <iosfwd>
#include <string>

namespace sy {

class Session;

// Run a saved set of orders against a newly started visual mission.
bool run_mission_playtest(Session&, std::istream& orders, std::ostream& report, std::string& error);

} // namespace sy
