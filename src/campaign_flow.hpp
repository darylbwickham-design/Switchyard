#pragma once

#include "campaign.hpp"
#include "look.hpp"
#include "menu.hpp"
#include "model.hpp"
#include "sprite.hpp"

namespace sy {

struct CampaignProgress {
    std::string campaign, mission;
    std::uint32_t completed{};
    bool ended{}, victory{};
    realm::CampaignMemory memory{};
    friend bool operator==(const CampaignProgress&, const CampaignProgress&) = default;
};

struct CampaignProject {
    Project project;
    MenuDocument menu;
    SpriteBank sprites;
    SceneLook look;
    std::filesystem::path file;
};

const CampaignMission* campaign_mission(const Campaign& campaign, std::string_view id);
std::filesystem::path campaign_path(const std::filesystem::path& root, const std::filesystem::path& source);
CampaignProgress start_campaign(const Campaign& campaign, std::string_view mission = {});
bool finish_campaign_mission(const Campaign& campaign, CampaignProgress& progress, bool victory, std::string& error);
bool load_campaign_progress(const std::filesystem::path& path, const Campaign& campaign,
                            CampaignProgress& progress, std::string& error);
bool save_campaign_progress(const std::filesystem::path& path, const Campaign& campaign,
                            const CampaignProgress& progress, std::string& error);
bool load_campaign_project(const Campaign& campaign, const std::filesystem::path& root,
                           std::string_view mission, CampaignProject& project, std::string& error);

} // namespace sy
