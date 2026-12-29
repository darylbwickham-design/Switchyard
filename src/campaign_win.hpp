#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include "campaign.hpp"
#include <string_view>

namespace sy {

// Callbacks receive the current draft, including unsaved edits. The path is
// the source manifest (empty for a new draft), not the release directory.
using CampaignExport = bool(*)(HWND, const Campaign&, const std::filesystem::path&, std::string& error);
using CampaignPlaytest = bool(*)(HWND, const Campaign&, const std::filesystem::path&,
                                 const std::string& start_id, std::string& error);

// Returns the last opened or saved campaign. Discarding a subsequent edit
// leaves the last saved state intact. Opening the editor never loads a DLL.
bool edit_campaign(HWND owner, Campaign&, std::filesystem::path& file,
                   const std::filesystem::path& opened_project,
                   CampaignExport exporter = nullptr, CampaignPlaytest playtest = nullptr);
bool show_campaign_briefing(HWND owner, const Campaign&, const CampaignMission&,
                            std::string_view heading = {});
} // namespace sy
