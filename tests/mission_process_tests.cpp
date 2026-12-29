#include "content.hpp"
#include "look.hpp"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;

void require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::wstring quote(const fs::path& path) { return L"\"" + path.wstring() + L"\""; }

void execute(const fs::path& program, std::wstring arguments) {
    auto line = quote(program) + L" " + arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION child{};
    require(CreateProcessW(program.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &startup, &child) != FALSE, "Could not launch " + program.string());
    CloseHandle(child.hThread);
    const auto waited = WaitForSingleObject(child.hProcess, 20000);
    DWORD status = 1;
    if (waited == WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess, &status);
    else {
        TerminateProcess(child.hProcess, 1);
        WaitForSingleObject(child.hProcess, 1000);
    }
    CloseHandle(child.hProcess);
    require(waited == WAIT_OBJECT_0 && status == 0, "Mission process returned " + std::to_string(status));
}

std::string read_report(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "Missing mission report.");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string compare_runs(const fs::path& studio, const fs::path& source, const fs::path& player,
                         const fs::path& orders, const fs::path& report) {
    auto exported = report;
    exported.replace_extension(".export.txt");
    const auto context = L"--mission-test " + quote(orders) + L" ";
    execute(studio, quote(source) + L" " + context + quote(report));
    execute(player, context + quote(exported));
    const auto proof = read_report(report);
    require(proof == read_report(exported), "Studio and the relocated player produced different mission traces.");
    return proof;
}

bool contains(const std::string& text, std::string_view pattern) { return text.find(pattern) != text.npos; }

void compare_skirmish(const fs::path& root, const fs::path& studio, const fs::path& player_template,
                      const fs::path& editor_fixture) {
    const auto source = root / "Dust Meridian.syd";
    execute(editor_fixture, quote(source));
    sy::Project map;
    std::string error;
    require(sy::load_project(source, map, error), error);
    require(map.skirmish && map.skirmish->types.back().name == "Trailbreaker",
            "Missing designer-authored roster.");
    const auto look = sy::look_preset(sy::LookPreset::desert_mesa);
    require(sy::save_look(root / "Dust Meridian.sylook", look, error), error);
    const auto output = root / "Published";
    require(sy::export_game(map, player_template, output, error, nullptr, nullptr, &look), error);
    const auto player = output / "Game.exe";
    execute(player, L"--check");
    const auto attack = root / "attack.orders", wait = root / "wait.orders";
    std::ofstream opening(attack);
    opening << "SWITCHYARD-SKIRMISH-TEST 1\nuntil 6000\nharvest 0 9 17 29\n"
            << "build 0 2 11 21\nbuild 0 3 16 29\nbuild 0 4 17 21\n";
    for (int tick : {200, 400, 600, 800})
        opening << "train " << tick << " 7 8\ntrain " << tick << " 17 8\n";
    opening << "move 1000 0 56 22\n";
    opening.close();
    std::ofstream(wait) << "SWITCHYARD-SKIRMISH-TEST 1\nuntil 6000\n";
    const auto win = compare_runs(studio, source, player, attack, root / "attack.txt");
    const auto loss = compare_runs(studio, source, player, wait, root / "defeat.txt");
    require(contains(win, "trained=8 built=3") && contains(win, "outcome=win"),
            "The two-factory attack failed.\n" + win);
    require(contains(loss, "outcome=loss") && contains(loss, "trained=0 built=0"),
            "The rival could not win against an idle player.\n" + loss);
    std::cout << win << loss;
}

void compare_escort(const fs::path& root, const fs::path& studio, const fs::path& player_template, const fs::path& editor_fixture) {
    const auto source = root / "Authored escort.syd";
    execute(editor_fixture, L"--route " + quote(source));
    sy::Project project;
    std::string error;
    require(sy::load_project(source, project, error), error);
    require(project.mission && project.mission->squads.size() == 2 && project.mission->routes.size() == 2,
            "Expected both squads and routes from the native editor.");
    const auto look = sy::look_preset(sy::LookPreset::desert_mesa);
    auto look_file = source;
    look_file.replace_extension(".sylook");
    require(sy::save_look(look_file, look, error), error);
    const auto stage = root / "Escort stage", relocated = root / "Relocated escort";
    require(sy::export_game(project, player_template, stage, error, nullptr, nullptr, &look), error);
    fs::rename(stage, relocated);
    const auto player = relocated / "Game.exe";
    const auto orders = root / "escort.orders", waiting = root / "escort-wait.orders";
    std::ofstream(orders) << "SWITCHYARD-MISSION-TEST 1\nuntil 1500\nmove 1 3 7 11\n";
    std::ofstream(waiting) << "SWITCHYARD-MISSION-TEST 1\nuntil 1500\n";
    execute(player, L"--check");
    const auto win = compare_runs(studio, source, player, orders, root / "escort-win.txt");
    const auto loss = compare_runs(studio, source, player, waiting, root / "escort-loss.txt");
    require(contains(win, "region=2 opened") && contains(win, "reinforcement=9") &&
            contains(win, "route_finished=1 endpoint=27,11") && contains(win, "route_finished=2 endpoint=27,11") &&
            contains(win, "objective=2 final=complete") && contains(win, "outcome=win"),
            "The authored escort did not open the crossing and bring both units to their station.\n" + win);
    require(contains(loss, "tick=1400 outcome=loss") && !contains(loss, "route_finished=") && !contains(loss, "reinforcement=9"),
            "The escort moved without the player opening the gate.\n" + loss);
    std::cout << win << loss;
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    require(argc == 4 || (argc == 5 && std::wstring_view(argv[4]) == L"--skirmish"),
            "Expected Switchyard.exe, Game.exe and the native editor fixture.");
    const auto sequence = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::current_path() / "Testing" /
        ("Mission-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(sequence));
    fs::create_directories(root);
    if (argc == 5) {
        compare_skirmish(root, argv[1], argv[2], argv[3]);
        return 0;
    }
    const auto source = root / "Authored map.syd";
    const auto win_orders = root / "crossing.orders", loss_orders = root / "wait.orders";
    std::string error;
    execute(argv[3], quote(source));
    sy::Project project;
    require(sy::load_project(source, project, error), error);
    require(project.mission && project.mission->triggers.size() == 6 && project.mission->regions.size() == 4,
            "Expected the project authored in the native mission editor.");
    const auto look = sy::look_preset(sy::LookPreset::desert_mesa);
    auto look_file = source;
    look_file.replace_extension(".sylook");
    require(sy::save_look(look_file, look, error), error);
    const auto stage = root / "Staged sample", relocated = root / "Relocated game";
    require(sy::export_game(project, fs::path(argv[2]), stage, error, nullptr, nullptr, &look), error);
    fs::rename(stage, relocated);
    const auto player = relocated / "Game.exe";
    std::ofstream(win_orders) << "SWITCHYARD-MISSION-TEST 1\nuntil 1200\nmove 1 1 7 11\nmove 120 1 27 11\n";
    std::ofstream(loss_orders) << "SWITCHYARD-MISSION-TEST 1\nuntil 1200\n";
    execute(player, L"--check");
    const auto win = compare_runs(argv[1], source, player, win_orders, root / "win.txt");
    const auto loss = compare_runs(argv[1], source, player, loss_orders, root / "loss.txt");
    require(contains(win, "region=2 blocked") && contains(win, "region=2 opened") &&
            contains(win, "reinforcement=9") && contains(win, "objective=1 final=complete") &&
            contains(win, "objective=2 final=complete") && contains(win, "East bank reached") && contains(win, "outcome=win"),
            "The authored success route did not activate the relay, release the wave, and win.\n" + win);
    require(contains(loss, "tick=1100 outcome=loss") && contains(loss, "objective=2 final=failed") &&
            !contains(loss, "region=2 opened") && !contains(loss, "reinforcement=9"),
            "The authored defeat route released the gate or reinforcement.\n" + loss);
    std::cout << win << loss << "Matching editor and export reports: " << root.string() << '\n';
    compare_escort(root, argv[1], argv[2], argv[3]);
    return 0;
} catch (const std::exception& trouble) {
    std::cerr << trouble.what() << '\n';
    return 1;
}
