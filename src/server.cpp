#include "content.hpp"
#include "mp_session.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

namespace {
using namespace sy;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

constexpr char usage[] =
    "SwitchyardServer project.syd [--port N] [--bind private-ip] [--players 2|3]\n"
    "                 [--auto-host] [--fast] [--timeout seconds]\n\n"
    "Defaults to 127.0.0.1:24970. Port 0 selects an available port.\n"
    "Use an explicit private address only on a trusted LAN. No authentication or encryption.\n"
    "Players is the minimum total including the server's host slot (default 2).\n"
    "Each guest must open the same project and ready up. Lobby timeout is 60 seconds.\n"
    "--auto-host sets power and assigns a guard in evacuation missions.\n"
    "In other modes host units hold their initial positions and fire automatically.\n"
    "--fast accelerates test runs. --timeout limits the entire run. Ctrl+C stops it.\n";

struct Config {
    net::Endpoint endpoint;
    int players{2};
    int timeout{};
    bool fast{}, automatic{};
};

int number(std::wstring_view s, int low, int high) {
    int value = 0;
    for (auto c : s) {
        if (c < L'0' || c > L'9') throw std::invalid_argument("Expected a decimal number.");
        value = 10 * value + (c - L'0');
        if (value > high) break;
    }
    if (s.empty() || value < low || value > high)
        throw std::invalid_argument("Expected a number from " + std::to_string(low) +
                                    " to " + std::to_string(high) + ".");
    return value;
}

Config parse(int argc, wchar_t** argv) {
    Config config;
    for (int i = 2; i < argc; ++i) {
        const std::wstring_view arg = argv[i];
        if (arg == L"--fast") config.fast = true;
        else if (arg == L"--auto-host") config.automatic = true;
        else {
            if (++i == argc) throw std::invalid_argument("Missing option value.");
            const std::wstring_view value = argv[i];
            if (arg == L"--port") config.endpoint.port = static_cast<std::uint16_t>(number(value, 0, 65535));
            else if (arg == L"--players") config.players = number(value, 2, 3);
            else if (arg == L"--timeout") config.timeout = number(value, 1, 86400);
            else if (arg == L"--bind") {
                if (value.empty() || value.size() > 15 ||
                    value.find_first_not_of(L"0123456789.") != std::wstring_view::npos)
                    throw std::invalid_argument("Expected a private IPv4 address.");
                config.endpoint.ipv4.clear();
                for (auto c : value) config.endpoint.ipv4.push_back(static_cast<char>(c));
            } else throw std::invalid_argument("Unknown option.");
        }
    }
    return config;
}

std::atomic<bool> interrupted{};
BOOL WINAPI stop_server(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    interrupted.store(true);
    return TRUE;
}

void report(const Session& game) {
    std::cout << multiplayer_report(game) << std::endl;
}

// Optional stand-in for player zero. Issue ordinary orders through the same
// authority and simulation checks as the desktop host, without a private AI.
void guard_train(MultiSession& match) {
    const auto& frame = match.game().snapshot();
    if (frame.feeds != charge_and_sentry)
        match.submit({net::Action::feeds, 0, charge_and_sentry});
    const auto& project = match.game().project();
    const auto train = std::find_if(frame.units.begin(), frame.units.end(),
        [](const Unit& u) { return u.kind == Actor::train; });
    if (train == frame.units.end()) return;
    for (const auto& u : frame.units) {
        if (!match.owns(u.id)) continue;
        if (u.kind == Actor::crawler) {
            match.submit({net::Action::repair, u.id, train->id});
            continue;
        }
        for (auto offset : {Cell{-1, 0}, Cell{1, 0}, Cell{0, -1}, Cell{0, 1}}) {
            const Cell cell{train->cell.x + offset.x, train->cell.y + offset.y};
            if (!project.contains(cell) || project.terrain[project.index(cell)].tile == Tile::water ||
                std::any_of(frame.units.begin(), frame.units.end(),
                    [cell](const Unit& other) { return other.cell == cell; })) continue;
            match.submit({net::Action::move, u.id, 0, static_cast<unsigned>(cell.x),
                          static_cast<unsigned>(cell.y)});
            return;
        }
    }
}

int run(Project project, const Config& config) {
    MultiSession match(std::move(project));
    if (!match.host(config.endpoint)) throw std::runtime_error(match.error());
    const auto& room = match.room();
    const auto& game = match.game();
    std::cout << "listening=" << config.endpoint.ipv4 << ':' << room.port()
              << " project=" << game.project().title << " minimum_players=" << config.players
              << " initial_checksum=" << game.state_checksum() << std::endl;
    const auto start = Clock::now();
    constexpr auto tick_duration = std::chrono::duration_cast<Clock::duration>(1s) / ticks_per_second;
    auto due = start;
    std::uint32_t members = 0, ready = 0;
    while (game.snapshot().outcome == Outcome::playing) {
        const auto now = Clock::now();
        if (interrupted.load()) {
            std::cout << "Interrupted.\n";
            report(game);
            return 130;
        }
        if ((config.timeout && now - start >= std::chrono::seconds(config.timeout)) ||
            (room.phase() == net::Phase::lobby && now - start >= 60s)) {
            std::cerr << "Timed out waiting for players or completion.\n";
            report(game);
            return 3;
        }
        if (!match.poll()) throw std::runtime_error(match.error());
        if (room.phase() == net::Phase::lobby) {
            if (members != room.members() || ready != room.ready_mask()) {
                members = room.members();
                ready = room.ready_mask();
                std::cout << "lobby_players=" << std::popcount(members)
                          << " ready=" << std::popcount(ready) << std::endl;
            }
            if (std::popcount(members) < config.players || ready != members) {
                std::this_thread::sleep_for(5ms);
                continue;
            }
            if (!match.start()) throw std::runtime_error(match.error());
            if (config.automatic && game.project().objective == ObjectiveMode::evacuation)
                guard_train(match);
            std::cout << "started players=" << std::popcount(members)
                      << " auto_host=" << int(config.automatic) << std::endl;
            due = Clock::now() + tick_duration;
            continue;
        }
        if (!config.fast && now < due) {
            std::this_thread::sleep_until(std::min(due, now + 5ms));
            continue;
        }
        if (!match.advance()) throw std::runtime_error("Host could not advance the session.");
        if (!match.poll()) throw std::runtime_error(match.error());
        due += tick_duration;
        const auto& state = game.snapshot();
        if (state.tick % (30 * ticks_per_second) == 0 && state.outcome == Outcome::playing)
            report(game);
        // Leave a client time to drain its bounded inbox even in fast mode.
        if (config.fast && state.tick % 4 == 0) std::this_thread::sleep_for(2ms);
    }
    report(game);
    return 0; // a completed mission is a successful server run, even on defeat
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc < 2 || std::wstring_view(argv[1]) == L"--help") {
        std::cout << usage;
        return argc < 2 ? 2 : 0;
    }
    const auto config = parse(argc, argv);
    SetConsoleCtrlHandler(stop_server, TRUE);
    Project project;
    std::string error;
    if (!load_project(argv[1], project, error)) throw std::invalid_argument(error);
    if (project.skirmish) throw std::invalid_argument("Base-building skirmishes currently run in single player.");
    return run(std::move(project), config);
} catch (const std::invalid_argument& e) {
    std::cerr << e.what() << '\n' << usage;
    return 2;
} catch (const std::exception& e) {
    std::cerr << "Server stopped. " << e.what() << '\n';
    return 1;
}
