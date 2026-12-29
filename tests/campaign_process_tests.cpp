#include "campaign_demo.hpp"
#include "campaign_flow.hpp"
#include "content.hpp"
#include "starter.hpp"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;

void require(bool passed, const std::string& detail) {
    if (!passed) throw std::runtime_error(detail);
}

void run(const fs::path& player, std::wstring command) {
    std::wstring line = L"\"" + player.wstring() + L"\" " + command;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION child{};
    require(CreateProcessW(player.c_str(), line.data(), nullptr, nullptr, FALSE,
                           CREATE_NO_WINDOW, nullptr, nullptr, &startup, &child) != FALSE,
            "Could not launch the staged player.");
    CloseHandle(child.hThread);
    const auto awaited = WaitForSingleObject(child.hProcess, 30000);
    DWORD status = 1;
    if (awaited == WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess, &status);
    else {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, 1000);
    }
    CloseHandle(child.hProcess);
    require(awaited == WAIT_OBJECT_0 && status == 0, "The staged player returned " + std::to_string(status));
}

std::string report(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    require(bool(input), "Expected an exported player report.");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

void test_landscapes(const fs::path& root, const fs::path& player) {
    const auto source = root / "Inland source";
    const auto staged = root / "Inland stage";
    const auto relocated = root / "Inland release";
    fs::create_directory(source);
    std::string error;
    const auto blank = sy::make_starter(sy::Starter::blank);
    require(blank.project.placements.empty() && blank.project.waves.empty() &&
            blank.look.style == sy::WorldStyle::plain && sy::validate(blank.project, error), "Invalid blank map. " + error);
    const auto mesa = sy::make_starter(sy::Starter::copper_mesa);
    const auto pass = sy::make_starter(sy::Starter::white_pass);
    const sy::Campaign campaign{
        "inland-patrol", "Inland Patrol", "mesa",
        {
            {"mesa", "Copper Mesa", "Clear the hostile patrols and their reinforcements.",
             "Copper Mesa.syd", {}, {}, "pass", {}, 1},
            {"pass", "White Pass", "Keep at least one mobile unit alive for ninety seconds.",
             "White Pass.syd", {}, {}, {}, {}, 1},
        }, {}, {}
    };
    const std::array maps{&mesa, &pass};
    for (std::size_t i = 0; i < maps.size(); ++i) {
        const auto& [project, look] = *maps[i];
        require(std::ranges::none_of(project.placements, [](const sy::Placement& unit) { return unit.kind == sy::Actor::train; }) &&
                std::ranges::none_of(project.terrain, [](const sy::Terrain& tile) { return tile.tile == sy::Tile::rail; }),
                "Inland maps must run without a train or tracks.");
        const auto file = source / campaign.missions[i].project;
        auto look_file = file;
        look_file.replace_extension(".sylook");
        require(sy::save_project(project, file, error) && sy::save_look(look_file, look, error), error);
    }
    require(sy::save_campaign(campaign, source / "Inland Patrol.sycampaign", error), error);
    require(sy::export_campaign(campaign, source, player, staged, error), error);
    fs::rename(source, root / "Inland Patrol Source");
    fs::rename(staged, relocated);
    sy::Campaign released;
    require(sy::load_campaign(relocated / "campaign.sycampaign", released, error, true), error);
    for (std::size_t i = 0; i < maps.size(); ++i) {
        sy::CampaignProject assets;
        require(sy::load_campaign_project(released, relocated, released.missions[i].id, assets, error), error);
        require(assets.project == maps[i]->project && assets.look == maps[i]->look, "Inland mission data changed in export.");
    }
    const auto release_player = relocated / "Game.exe";
    const auto run_path = root / "inland.txt";
    run(release_player, L"--check");
    run(release_player, L"--campaign-smoke \"" + run_path.wstring() + L"\"");
    const auto played = report(run_path);
    require(played.find("mission=mesa tick=") != std::string::npos &&
            played.find("mission=pass tick=1800 outcome=win rules=default") != std::string::npos &&
            played.find("campaign=inland-patrol missions=2 outcome=win") != std::string::npos,
            "The staged inland campaign did not complete. " + played);
    std::cout << played;
}
}

int wmain(int argc, wchar_t** argv) try {
    require(argc == 3, "Expected the player and native plugin paths.");
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::current_path() / "Testing" /
        ("Campaign-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(stamp));
    fs::create_directories(root);
    const auto source = root / "source";
    const auto release = root / "Staged campaign";
    const auto relocated = root / "Relocated campaign";
    std::string error;
    require(sy::create_campaign_example(source, fs::path(argv[2]), error), error);
    sy::Campaign campaign;
    require(sy::load_campaign(source / "Harbour Watch.sycampaign", campaign, error), error);
    require(sy::export_campaign(campaign, source, fs::path(argv[1]), release, error), error);
    fs::rename(source, root / "moved source");
    fs::rename(release, relocated);
    const auto player = relocated / "Game.exe";
    run(player, L"--check");
    const auto win_path = root / "win.txt", loss_path = root / "loss.txt";
    run(player, L"--campaign-smoke \"" + win_path.wstring() + L"\"");
    run(player, L"--campaign-smoke-loss \"" + loss_path.wstring() + L"\"");
    const auto win = report(win_path), loss = report(loss_path);
    require(win.find("mission=dispatch tick=703 outcome=win rules=authored") != std::string::npos &&
            win.find("mission=ridge tick=3600 outcome=win") != std::string::npos,
            "The declared DLL and win branch did not execute in the staged player.");
    require(loss.find("mission=dispatch tick=1800 outcome=loss rules=authored") != std::string::npos &&
            loss.find("mission=emergency tick=900 outcome=win") != std::string::npos,
            "The staged player did not choose the loss branch.");
    test_landscapes(root, fs::path(argv[1]));
    std::cout << win << loss << "Relocated campaign and reports: " << root.string() << '\n';
    return 0;
} catch (const std::exception& trouble) {
    std::cerr << trouble.what() << '\n';
    return 1;
}
