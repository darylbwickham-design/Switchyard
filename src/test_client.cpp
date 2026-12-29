#include "content.hpp"
#include "mp_session.hpp"

#include <windows.h>

#include <atomic>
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
    "SwitchyardTestClient project.syd [--host private-ip] [--port N] [--timeout seconds]\n"
    "                     [--auto-guest] [--expect-win]\n\n"
    "Join a running lobby, ready up and verify each committed tick against the host.\n"
    "Default 127.0.0.1:24970. Use only on localhost or a trusted private LAN.\n"
    "--auto-guest assigns a crawler to repair the train in evacuation missions.\n"
    "--expect-win (alias --expect-departure) fails the test on defeat.\n"
    "Default timeout is mission length + 90s.\n"
    "Exit codes: 0 completed, 1 session error, 2 usage or input, 3 timeout,\n"
    "4 expected victory, 130 interrupted.\n";

struct Config {
    net::Endpoint endpoint;
    int timeout{};
    bool automatic{}, expect_win{};
};

int positive(std::wstring_view value, int maximum) {
    int result = 0;
    for (wchar_t c : value) {
        if (c < L'0' || c > L'9') throw std::invalid_argument("Expected a positive decimal number.");
        result = 10 * result + (c - L'0');
        if (result > maximum) break;
    }
    if (!result || result > maximum)
        throw std::invalid_argument("Expected a number from 1 to " + std::to_string(maximum) + ".");
    return result;
}

Config parse(int argc, wchar_t** argv) {
    Config config;
    for (int i = 2; i < argc; ++i) {
        const std::wstring_view option = argv[i];
        if (option == L"--auto-guest") config.automatic = true;
        else if (option == L"--expect-win" || option == L"--expect-departure") config.expect_win = true;
        else {
            if (++i == argc) throw std::invalid_argument("Missing option value.");
            const std::wstring_view value = argv[i];
            if (option == L"--host") {
                if (value.empty() || value.size() > 15 ||
                    value.find_first_not_of(L"0123456789.") != std::wstring_view::npos)
                    throw std::invalid_argument("Expected a private IPv4 address.");
                config.endpoint.ipv4.clear();
                for (wchar_t c : value) config.endpoint.ipv4.push_back(static_cast<char>(c));
            } else if (option == L"--port") {
                config.endpoint.port = static_cast<std::uint16_t>(positive(value, 65535));
            } else if (option == L"--timeout") config.timeout = positive(value, 86400);
            else throw std::invalid_argument("Unknown option.");
        }
    }
    return config;
}

std::atomic<bool> interrupted{};
BOOL WINAPI stop_client(DWORD signal) {
    if (signal != CTRL_C_EVENT && signal != CTRL_BREAK_EVENT) return FALSE;
    interrupted.store(true);
    return TRUE;
}

void repair_train(MultiSession& guest) {
    std::uint32_t train = 0, crawler = 0;
    for (const auto& unit : guest.game().snapshot().units) {
        if (unit.kind == Actor::train) train = unit.id;
        if (unit.kind == Actor::crawler && guest.owns(unit.id)) crawler = unit.id;
    }
    if (!crawler) {
        std::cout << "auto_guest=no_assigned_crawler" << std::endl;
        return;
    }
    if (!guest.submit({net::Action::repair, crawler, train}))
        throw std::runtime_error("Could not submit the repair request.");
    std::cout << "repair_requested actor=" << crawler << " target=" << train << std::endl;
}

int run(Project project, const Config& config) {
    const auto seconds = config.timeout ? config.timeout : 90 + project.deadline_ticks / ticks_per_second;
    const auto deadline = Clock::now() + std::chrono::seconds(seconds);
    MultiSession guest(std::move(project));
    if (!guest.join(config.endpoint)) throw std::runtime_error(guest.error());
    const auto& game = guest.game();
    const auto& state = game.snapshot();
    std::cout << "joining=" << config.endpoint.ipv4 << ':' << config.endpoint.port
              << " initial_checksum=" << game.state_checksum() << std::endl;
    bool ready = false, started = false;
    while (state.outcome == Outcome::playing) {
        if (interrupted.load()) return 130;
        if (Clock::now() >= deadline) {
            std::cerr << "Client timed out after tick " << state.tick << ".\n";
            return 3;
        }
        // MultiSession validates sequence and checksum for every received batch,
        // even if one poll processes multiple ticks during accelerated playback.
        if (!guest.poll()) throw std::runtime_error(guest.error());
        if (!ready && guest.room().phase() == net::Phase::lobby) {
            if (!guest.ready()) throw std::runtime_error("Could not ready the guest.");
            ready = true;
            std::cout << "ready player=" << guest.room().player() << std::endl;
            continue; // flush the ready message immediately
        }
        if (!started && guest.room().phase() == net::Phase::running) {
            started = true;
            if (config.automatic && state.outcome == Outcome::playing &&
                game.project().objective == ObjectiveMode::evacuation) repair_train(guest);
            continue;
        }
        std::this_thread::sleep_for(1ms);
    }
    // A visual mission can declare victory at any completed tick, independent
    // of the map's fallback objective.
    const bool early_victory = state.outcome == Outcome::departed &&
                               (game.project().mission || game.project().objective == ObjectiveMode::elimination);
    if (!started || state.tick <= 0 || state.tick > game.project().deadline_ticks ||
        (!early_victory && state.outcome != Outcome::destroyed && state.tick != game.project().deadline_ticks))
        throw std::runtime_error("Unexpected terminal tick.");
    std::cout << multiplayer_report(game) << std::endl;
    return config.expect_win && state.outcome != Outcome::departed ? 4 : 0;
}
} // namespace

int wmain(int argc, wchar_t** argv) try {
    if (argc < 2 || std::wstring_view(argv[1]) == L"--help") {
        std::cout << usage;
        return argc < 2 ? 2 : 0;
    }
    const auto config = parse(argc, argv);
    SetConsoleCtrlHandler(stop_client, TRUE);
    Project project;
    std::string error;
    if (!load_project(argv[1], project, error)) throw std::invalid_argument(error);
    return run(std::move(project), config);
} catch (const std::invalid_argument& e) {
    std::cerr << e.what() << '\n' << usage;
    return 2;
} catch (const std::exception& e) {
    std::cerr << "Client stopped. " << e.what() << '\n';
    return 1;
}
