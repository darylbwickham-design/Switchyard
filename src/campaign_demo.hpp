#pragma once

#include "campaign.hpp"

namespace sy {
bool create_campaign_example(const std::filesystem::path& folder,
                             const std::filesystem::path& predicate_library, std::string& error);
}
