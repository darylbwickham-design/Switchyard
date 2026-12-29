#include "pack_playtest.hpp"
#include "variant.hpp"

#include <windows.h>

#include <charconv>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE h) : value(h) {
        require(h && h != INVALID_HANDLE_VALUE, "Could not open a process stream.");
    }
    ~Handle() { CloseHandle(value); }
    Handle(const Handle&) = delete;
};

// Use a separate inherited handle list per process. The player binary is
// staged to exercise deployment but only the console tools are started.
class Child {
    HANDLE process_{};
public:
    Child(const fs::path& exe, const fs::path& cwd, const std::wstring& args,
          const fs::path& output, const fs::path& errors) {
        SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
        const auto log = [&](const fs::path& path) {
            return CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        };
        Handle in(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        Handle out(log(output)), err(log(errors));
        STARTUPINFOEXW info{};
        info.StartupInfo.cb = sizeof(info);
        info.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        info.StartupInfo.hStdInput = in.value;
        info.StartupInfo.hStdOutput = out.value;
        info.StartupInfo.hStdError = err.value;
        HANDLE streams[]{in.value, out.value, err.value};
        std::wstring command = L"\"" + exe.wstring() + L"\" " + args;
        SIZE_T size{};
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> storage(size);
        info.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        require(InitializeProcThreadAttributeList(info.lpAttributeList, 1, 0, &size) != 0,
                "Could not initialize process attributes.");
        PROCESS_INFORMATION pi{};
        const bool ok = UpdateProcThreadAttribute(info.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                                   streams, sizeof(streams), nullptr, nullptr) &&
            CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, TRUE,
                           CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT, nullptr, cwd.c_str(),
                           &info.StartupInfo, &pi);
        const auto code = GetLastError();
        DeleteProcThreadAttributeList(info.lpAttributeList);
        require(ok, "Could not launch a console tool. Windows error " + std::to_string(code));
        CloseHandle(pi.hThread);
        process_ = pi.hProcess;
    }
    Child(const Child&) = delete;
    bool running() const { return WaitForSingleObject(process_, 0) == WAIT_TIMEOUT; }
    void verify(const std::string& label) const {
        DWORD code{};
        require(GetExitCodeProcess(process_, &code) != FALSE, "Could not read the exit code.");
        require(code == 0, label + " exited with code " + std::to_string(code));
    }
    ~Child() {
        // Only on failure, and only the handle returned by our own CreateProcessW.
        if (running()) {
            TerminateProcess(process_, 1);
            WaitForSingleObject(process_, 2000);
        }
        CloseHandle(process_);
    }
};

std::string announced_port(const fs::path& log, const Child& server, Clock::time_point limit) {
    constexpr std::string_view prefix = "listening=127.0.0.1:";
    while (Clock::now() < limit && server.running()) {
        std::ifstream in(log);
        std::string line;
        if (std::getline(in, line) && !in.eof()) {
            require(line.starts_with(prefix), "Expected a loopback announcement.");
            const auto end = line.find(' ', prefix.size());
            require(end != line.npos, "Incomplete listening address.");
            unsigned port{};
            const auto parsed = std::from_chars(line.data() + prefix.size(), line.data() + end, port);
            require(parsed.ec == std::errc{} && parsed.ptr == line.data() + end &&
                    port && port <= 65535, "Invalid listening port.");
            return std::to_string(port);
        }
        std::this_thread::sleep_for(10ms);
    }
    throw std::runtime_error("Server exited or timed out before announcing its port.");
}

std::string final_report(const fs::path& file, bool guest, const sy::Project& project) {
    std::ifstream in(file);
    std::string line, last;
    bool repaired = false;
    while (std::getline(in, line)) {
        if (line.starts_with("repair_requested ")) repaired = true;
        if (!line.empty()) last = line;
    }
    require(last.starts_with("tick=") && last.find(" checksum=") != last.npos,
            "The final report did not include a tick and checksum.");
    if (project.objective == sy::ObjectiveMode::evacuation) {
        require(!guest || repaired, "The guest never requested a repair.");
        require(last.starts_with("tick=3600 outcome=departed charge_ticks=1800 "),
                "No successful Signal Hill departure.");
    } else {
        require(!repaired, "A guest tried to repair a train in a squad mission.");
        int tick{};
        const auto parsed = std::from_chars(last.data() + 5, last.data() + last.size(), tick);
        const auto suffix = " outcome=win objective=" + std::string(sy::objective_code(project.objective)) +
                            " checksum=";
        require(parsed.ec == std::errc{} && last.starts_with("tick=" + std::to_string(tick) + suffix),
                "Expected a squad victory in " + project.title + ".");
        if (project.mission)
            require(tick == 49, "The match must wait for the escort to reach the last waypoint.");
        else if (project.objective == sy::ObjectiveMode::elimination)
            require(tick > 1 && tick < project.deadline_ticks, "Expected victory before the deadline.");
        else
            require(tick == project.deadline_ticks, "Survival did not finish at the deadline.");
    }
    return last;
}

void run_match(const fs::path& folder, const sy::Project& project, wchar_t** argv) {
    const auto root = folder / (project.mission ? std::string_view("authored") : sy::objective_code(project.objective));
    const auto kit = root / "playtest kit";
    std::string error;
    require(sy::stage_playtest(project, argv[1], argv[2], kit, error), error);
    const bool evacuation = project.objective == sy::ObjectiveMode::evacuation;
    const auto text = [](const fs::path& file) {
        std::ifstream in(file);
        require(in.good(), "Missing kit instructions or manifest.");
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const auto manifest = text(kit / "playtest.json");
    require((manifest.find("\"authored_mission\": true") != manifest.npos) == project.mission.has_value(),
            "Deployment metadata names the wrong mission source.");
    if (project.mission) {
        const auto map = text(kit / "client" / "game.syd");
        require(map.starts_with("SWITCHYARD 4\n") && map.find("\nmission 1\nSWITCHYARD-MISSION 2\n") != map.npos &&
                map.find("\nif route_complete 7 0\n") != map.npos &&
                map == text(kit / "server" / "game.syd"), "Host and guest need the same visual mission.");
    }
    require(manifest.find("\"objective\": \"" +
            std::string(sy::objective_code(project.objective)) + "\"") != std::string::npos,
            "Deployment metadata names the wrong objective.");
    require(manifest.find("\"map_width\": " + std::to_string(project.width) + ",") != manifest.npos &&
            manifest.find("\"map_height\": " + std::to_string(project.height) + ",") != manifest.npos,
            "Deployment metadata has the wrong map dimensions.");
    require((text(kit / "README.txt").find("server handles power") != std::string::npos) == evacuation,
            "Power instructions did not match the objective.");
    const auto deadline = Clock::now() + 60s;
    const auto host = kit / "server";
    const auto server_log = root / "server.log", guest_log = root / "client.log";
    Child server(host / "SwitchyardServer.exe", host, L"game.syd --port 0 --fast --auto-host --timeout 55",
                 server_log, root / "server.err");
    const auto port = announced_port(server_log, server, Clock::now() + 10s);
    Child guest(fs::absolute(argv[3]), kit / "client",
                L"game.syd --host 127.0.0.1 --port " + std::wstring(port.begin(), port.end()) +
                (evacuation ? L" --auto-guest --expect-departure --timeout 55" :
                              L" --auto-guest --expect-win --timeout 55"), guest_log, root / "client.err");
    while (server.running() || guest.running()) {
        if (!server.running()) server.verify("Server");
        if (!guest.running()) guest.verify("Guest");
        require(Clock::now() < deadline, "Dedicated match timed out.");
        std::this_thread::sleep_for(20ms);
    }
    server.verify("Server");
    guest.verify("Guest");
    const auto report = final_report(server_log, false, project);
    require(final_report(guest_log, true, project) == report, "Final host and guest reports differ.");
    std::cout << "Host and guest agreed. " << report << std::endl;
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    require(argc == 4, "Supply Game.exe, SwitchyardServer.exe and SwitchyardTestClient.exe.");
    const auto root = fs::current_path() / "Testing" / ("Dedicated-" +
        std::to_string(GetCurrentProcessId()) + "-" +
        std::to_string(Clock::now().time_since_epoch().count()));
    require(fs::create_directories(root), "Could not reserve the test directory.");
    std::wcout << L"Dedicated match logs and kits in " << root.wstring() << std::endl;
    run_match(root, sy::make_signal_hill(), argv);

    // Same units, terrain and orders, but only elimination may finish early.
    // Zero all unused infrastructure settings to exercise fully independent modes.
    sy::Project field;
    field.title = "Field exercise";
    field.width = 160;
    field.height = 96;
    field.terrain.resize(static_cast<std::size_t>(field.width * field.height));
    field.deadline_ticks = 200;
    field.initial_feeds = 0;
    field.charge_ticks = field.transfer_ticks = field.flood_ticks = field.drain_ticks = 0;
    field.placements = {{1, sy::Actor::walker, {156, 92}}, {2, sy::Actor::crawler, {156, 93}}};
    field.waves = {{1, sy::Actor::raider, {159, 95}}};
    for (auto mode : {sy::ObjectiveMode::elimination, sy::ObjectiveMode::survival}) {
        field.objective = mode;
        run_match(root, field, argv);
    }
    // The host's walker destroys the trigger-only patrol. The guest's crawler
    // receives a one-way route after tick 1. Four cardinal cells at 12 ticks
    // each put arrival at tick 49, later than the time gate at tick 37.
    field.title = "The last patrol";
    field.objective = sy::ObjectiveMode::survival;
    field.actor_stats[unsigned(sy::Actor::walker)].damage = 500;
    field.id_high_water = 43;
    field.waves = {{-1, sy::Actor::raider, {159, 95}, 43}};
    auto& mission = field.mission.emplace();
    mission.briefing = "Stop the patrol and escort the repair crawler to the depot.";
    mission.squads = {{7, "Relief squad", {2}}};
    mission.routes = {{12, "Depot approach", false, {{158, 93}, {158, 95}}}};
    mission.triggers = {
        {1, "Release patrol", {sy::MissionCheckKind::start}, 0, {},
         {{sy::MissionActionKind::spawn_wave, 43, {}}, {sy::MissionActionKind::assign_route, 7, {}, 12}}},
        {2, "Relief arrives", {sy::MissionCheckKind::time_reached, 0, 37}, 0,
         {{sy::MissionCheckKind::unit_destroyed, 43}, {sy::MissionCheckKind::squad_route_complete, 7}},
         {{sy::MissionActionKind::victory, 0, {}}}}
    };
    run_match(root, field, argv);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Dedicated match failed. " << e.what() << '\n';
    return 1;
}
