#pragma once

#include <iosfwd>
#include <string>

namespace sy {

// Fixed workload. Timing is observational and never used as a pass threshold.
bool run_nav_benchmark(std::ostream& out, std::string& error);

} // namespace sy
