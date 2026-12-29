#include "campaign_flow.hpp"

#include "content.hpp"
#include "starter.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <utility>

namespace sy {
namespace {
namespace fs = std::filesystem;
constexpr std::uint32_t max_completed = 1'000'000;

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}

bool valid_progress(const Campaign& campaign, const CampaignProgress& progress, std::string& error) {
    if (std::ranges::any_of(progress.memory,[](int v){return v < -1000000 || v>1000000;}))
        return fail(error, "Invalid campaign variable.");
    if (progress.campaign != campaign.id || !campaign_mission(campaign, progress.mission) ||
        progress.completed > max_completed || (progress.ended && progress.completed == 0) ||
        (!progress.ended && progress.victory)) {
        return fail(error, "The checkpoint does not match this campaign.");
    }
    return true;
}

template<class Data, class Reader>
bool optional_sidecar(const fs::path& project, const char* ext, Data& result, Reader read, std::string& error) {
    auto file = project;
    file.replace_extension(ext);
    std::error_code ec;
    if (!fs::exists(file, ec) && !ec) return true;
    return read(file, result, error);
}
} // namespace

const CampaignMission* campaign_mission(const Campaign& campaign, std::string_view id) {
    const auto item = std::find_if(campaign.missions.begin(), campaign.missions.end(),
                                  [id](const CampaignMission& mission) { return mission.id == id; });
    return item == campaign.missions.end() ? nullptr : &*item;
}

fs::path campaign_path(const fs::path& root, const fs::path& source) {
    return source.empty() || source.is_absolute() ? source : (root / source).lexically_normal();
}

CampaignProgress start_campaign(const Campaign& campaign, std::string_view mission) {
    return {campaign.id, std::string(mission.empty() ? std::string_view(campaign.entry) : mission), 0, false, false};
}

bool finish_campaign_mission(const Campaign& campaign, CampaignProgress& progress, bool victory, std::string& error) {
    if (!valid_progress(campaign, progress, error)) return false;
    if (progress.ended || progress.completed >= max_completed)
        return fail(error, "This campaign run has already ended or reached its mission limit.");
    const auto& mission = *campaign_mission(campaign, progress.mission);
    const auto& next = victory ? mission.on_win : mission.on_loss;
    if (!next.empty() && !campaign_mission(campaign, next))
        return fail(error, "The outcome link targets a missing mission.");
    ++progress.completed;
    if (next.empty()) {
        progress.ended = true;
        progress.victory = victory;
    } else {
        progress.mission = next;
    }
    return true;
}

bool load_campaign_progress(const fs::path& path, const Campaign& campaign, CampaignProgress& progress, std::string& error) {
    error.clear();
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (size <= 0 || size > 1024) return fail(error, "No readable campaign checkpoint was found.");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    if (!input.seekg(0).read(bytes.data(), static_cast<std::streamsize>(size)))
        return fail(error, "Cannot read the campaign checkpoint.");
    std::istringstream stream(bytes);
    CampaignProgress candidate;
    std::string tag;
    int version{}, ended{}, victory{};
    if (!(stream >> tag >> version >> std::quoted(candidate.campaign) >> std::quoted(candidate.mission)
                 >> candidate.completed >> ended >> victory) || tag != "SYPROGRESS" || (version != 1 && version != 2) ||
        ended < 0 || ended > 1 || victory < 0 || victory > 1)
        return fail(error, "Unsupported or invalid campaign checkpoint.");
    if (version==2) for(auto& value:candidate.memory)
        if(!(stream>>value))return fail(error,"Incomplete campaign variables.");
    if(!(stream>>std::ws).eof())return fail(error,"Unexpected campaign checkpoint data.");
    candidate.ended = ended != 0;
    candidate.victory = victory != 0;
    if (!valid_progress(campaign, candidate, error)) return false;
    progress = std::move(candidate);
    return true;
}

bool save_campaign_progress(const fs::path& path, const Campaign& campaign, const CampaignProgress& progress,
                            std::string& error) {
    error.clear();
    if (path.empty()) return fail(error, "The player's local progress directory is unavailable.");
    if (!valid_progress(campaign, progress, error)) return false;
    std::error_code ec;
    if (!path.parent_path().empty()) fs::create_directories(path.parent_path(), ec);
    if (ec) return fail(error, "Cannot create a campaign progress directory.");
    for (int attempt = 0; attempt < 64; ++attempt) {
        const auto stage = path.parent_path() / (".syprogress-stage-" + std::to_string(attempt));
        if (!fs::create_directory(stage, ec)) continue;
        const auto temp = stage / "next.syprogress";
        std::ofstream output(temp, std::ios::binary);
        output << "SYPROGRESS 2 " << std::quoted(progress.campaign) << ' ' << std::quoted(progress.mission) << ' '
               << progress.completed << ' ' << progress.ended << ' ' << progress.victory;
        for(auto value:progress.memory)output<<' '<<value;
        output<<'\n';
        output.close();
        CampaignProgress verified;
        bool ok = output.good() && load_campaign_progress(temp, campaign, verified, error) && verified == progress;
        if (ok) {
            fs::rename(temp, path, ec);
            ok = !ec;
        }
        if (!ok) fs::remove(temp, ec);
        fs::remove(stage, ec);
        if (!ok) return fail(error, "Cannot verify or replace the campaign checkpoint.");
        return true;
    }
    return fail(error, "Cannot stage the campaign checkpoint.");
}

bool load_campaign_project(const Campaign& campaign, const fs::path& root, std::string_view id,
                           CampaignProject& project, std::string& error) {
    const auto* mission = campaign_mission(campaign, id);
    if (!mission) return fail(error, "Unknown campaign mission: " + std::string(id));
    CampaignProject candidate;
    candidate.file = campaign_path(root, mission->project);
    if (!load_project(candidate.file, candidate.project, error)) return false;
    candidate.menu = default_menu(campaign.title);
    candidate.look = default_project_look(candidate.project);
    if (!optional_sidecar(candidate.file, ".symenu", candidate.menu, load_menu, error) ||
        !optional_sidecar(candidate.file, ".sysprites", candidate.sprites, load_sprites, error) ||
        !optional_sidecar(candidate.file, ".sylook", candidate.look, load_look, error)) return false;
    if (!campaign.menu.empty() && !load_menu(campaign_path(root, campaign.menu), candidate.menu, error)) return false;
    project = std::move(candidate);
    return true;
}

} // namespace sy
