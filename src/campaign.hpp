#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sy {

struct CampaignMission {
    std::string id, title, briefing;
    std::filesystem::path project, rules, bindings;
    std::string on_win, on_loss; // empty means end the campaign
    std::uint32_t winning_player{1};
    friend bool operator==(const CampaignMission&, const CampaignMission&) = default;
};

struct Campaign {
    std::string id, title, entry;
    std::vector<CampaignMission> missions;
    std::vector<std::filesystem::path> plugins;
    std::filesystem::path menu;
    friend bool operator==(const Campaign&, const Campaign&) = default;
};

// Source paths may be absolute or relative to the manifest's parent.
// Packaged paths must resolve inside that parent. DLLs are never loaded here.
bool validate_campaign(const Campaign& campaign, std::string& error);
bool validate_campaign_files(const Campaign& campaign, const std::filesystem::path& source_root,
                             std::string& error, bool packaged = false);
bool load_campaign(const std::filesystem::path& file, Campaign& campaign,
                   std::string& error, bool packaged = false);
bool save_campaign(const Campaign& campaign, const std::filesystem::path& file, std::string& error);
bool export_campaign(const Campaign& campaign, const std::filesystem::path& source_root,
                     const std::filesystem::path& player, const std::filesystem::path& destination,
                     std::string& error);

} // namespace sy
