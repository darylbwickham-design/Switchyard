#pragma once

#include "rts.hpp"

namespace sy::rts {
bool run_trial(const Project& project, std::istream& orders, std::ostream& report, std::string& error);
} // namespace sy::rts
