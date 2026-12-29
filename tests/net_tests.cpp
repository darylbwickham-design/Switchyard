#include "net.hpp"
#include "mp_session.hpp"
#include "sample.hpp"
#include "sim.hpp"

#include <windows.h>

#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using namespace sy;
using namespace sy::net;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
constexpr int run_ticks = 120;

void check(bool value, const std::string& reason) {
    if (!value) throw std::runtime_error(reason);
}

// Only the host may switch circuits. Remote players own the crawler and
// scout respectively. Unit legality and targeting remain Session decisions.
bool apply(Session& game, const Order& order) {
    const auto& c = order.command;
    if (c.action == Action::feeds) {
        return order.player == 0 && c.target <= 7 && game.set_feeds(static_cast<std::uint8_t>(c.target));
    }
    if (c.actor != 6 + order.player) return false;
    switch (c.action) {
    case Action::move: return game.move(c.actor, {static_cast<int>(c.x), static_cast<int>(c.y)});
    case Action::attack: return game.attack(c.actor, c.target);
    case Action::repair: return game.repair(c.actor, c.target);
    case Action::stop: return game.stop(c.actor);
    default: return false;
    }
}

void guest(std::uint16_t port) {
    Session game(make_brinehook());
    Room client;
    check(client.join(game.state_checksum(), {"127.0.0.1", port}), client.error());
    bool ready = false, submitted = false;
    unsigned accepted = 0;
    const auto deadline = Clock::now() + 12s;
    while (game.snapshot().tick < run_ticks) {
        check(Clock::now() < deadline, "Client timed out.");
        check(client.poll(), client.error());
        if (!ready && client.phase() == Phase::lobby) {
            check(!client.submit({Action::stop, 7}), "Lobby took a game order.");
            check(client.ready(), "Ready failed.");
            ready = true;
        }
        if (!submitted && client.phase() == Phase::running) {
            check(client.members() == 7 && client.ready_mask() == 7, "Incomplete lobby at start.");
            check(!client.start(), "A guest started the session.");
            check(!client.advance({}, {}), "A guest authored a tick.");
            check(client.submit({Action::stop, 6}), "Cannot request an order."); // host must reject
            check(client.submit(client.player() == 1
                ? Command{Action::repair, 7, 1}
                : Command{Action::move, 8, 0, 25, 14}), "Cannot request own unit.");
            submitted = true;
        }
        Batch batch;
        while (client.pop(batch)) {
            for (const auto& order : batch.orders) {
                check(apply(game, order), "Client could not apply a committed order.");
                ++accepted;
            }
            game.step();
            check(batch.tick == static_cast<unsigned>(game.snapshot().tick), "Out of sequence.");
            check(batch.checksum == game.state_checksum(), "Client diverged from the host.");
        }
        std::this_thread::sleep_for(1ms);
    }
    check(accepted == 3 && game.snapshot().feeds == charge_and_sentry, "Unexpected order history.");
    client.close();
}

struct GuestProcess {
    HANDLE process{};
    explicit GuestProcess(std::uint16_t port) {
        std::wstring exe(32768, L'\0');
        const auto n = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
        check(n && n < exe.size(), "Cannot locate test executable.");
        exe.resize(n);
        auto command = L"\"" + exe + L"\" --guest " + std::to_wstring(port);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        check(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                             nullptr, nullptr, &startup, &info) != 0, "Could not start guest process.");
        CloseHandle(info.hThread);
        process = info.hProcess;
    }
    ~GuestProcess() { CloseHandle(process); }
    void verify() const {
        DWORD code{};
        check(WaitForSingleObject(process, 5000) == WAIT_OBJECT_0 &&
              GetExitCodeProcess(process, &code) && code == 0, "Client verification failed.");
    }
};

void final_tick() {
    Room server, client;
    check(server.host(17, {"127.0.0.1", 0}), server.error());
    check(client.join(17, {"127.0.0.1", server.port()}), client.error());
    const auto deadline = Clock::now() + 4s;
    bool ready = false;
    while (server.ready_mask() != 3) {
        check(Clock::now() < deadline, "Second lobby timeout.");
        check(server.poll(), server.error());
        check(client.poll(), client.error());
        if (client.phase() == Phase::lobby && !ready) ready = client.ready();
        std::this_thread::sleep_for(1ms);
    }
    check(server.start(), "Second lobby failed to start.");
    for (int i = 0; i < 32; ++i) check(server.submit({Action::stop, 6}), "Valid burst rejected.");
    check(!server.submit({Action::stop, 6}), "Unbounded burst.");
    check(server.advance([](const Order&) { return true; }, [] { return 123u; }), "Tick failed.");
    check(server.pending(0) == 24, "A single tick consumed the backlog.");
    server.close(); // final tick and leave may be delivered together
    check(!server.pending(0), "A closed room retained queued commands.");
    Batch last;
    while (client.poll()) {
        check(Clock::now() < deadline, "Did not process the final disconnect.");
        client.pop(last);
        std::this_thread::sleep_for(1ms);
    }
    check(last.tick == 1 && last.orders.size() == 8 && last.checksum == 123, "Lost the final tick.");
}

template<class Pump>
void until(Pump done) {
    const auto deadline = Clock::now() + 5s;
    while (!done()) {
        check(Clock::now() < deadline, "Adapter test timed out.");
        std::this_thread::sleep_for(1ms);
    }
}

void group_orders() {
    Room host, guest;
    check(host.host(11, {"127.0.0.1", 0}), host.error());
    check(guest.join(11, {"127.0.0.1", host.port()}), guest.error());
    const auto pump = [&] {
        check(guest.poll(), guest.error());
        check(host.poll(), host.error());
    };
    until([&] { pump(); return guest.phase() == Phase::lobby; });
    check(guest.ready(), "Could not ready group command test.");
    until([&] { pump(); return host.ready_mask() == 3; });
    check(host.start(), "Could not start group command test.");
    until([&] { pump(); return guest.phase() == Phase::running; });
    const auto move = [](unsigned player, unsigned i) {
        return Command{Action::move, 100 * player + i, 0, i, player};
    };
    const auto fill = [&](unsigned begin, unsigned end) {
        for (unsigned i = begin; i <= end; ++i) {
            check(guest.submit(move(1, i)), "Guest lost a queued group member.");
            check(host.submit(move(0, i)), "Host lost a queued group member.");
        }
        check(!host.submit(move(0, end + 1)) && !guest.submit(move(1, end + 1)), "Accepted a 33rd request.");
        until([&] { pump(); return host.pending(1) == 32; });
        check(host.pending(0) == 32 && !host.pending(2) && !host.pending(3) &&
              guest.pending(1) == 32 && !guest.pending(0), "Incorrect per-player burst accounting.");
    };
    fill(1, 32);
    for (unsigned tick = 1; tick <= 6; ++tick) {
        const auto expected = tick <= 5 ? 8u : 0u;
        unsigned attempted{};
        check(host.advance([&](const Order& order) {
            const auto player = attempted / 8;
            const auto sequence = (tick - 1) * 8 + attempted % 8 + 1;
            ++attempted;
            check(order.player == player && order.sequence == sequence &&
                  order.command == move(player, sequence), "Host lost per-player FIFO order.");
            return !(order.player == 1 && order.sequence == 36);
        }, [&] { return 500 + tick; }), "Host could not advance the queued group.");
        check(attempted == 2 * expected, "Host processed the wrong number of requests in one tick.");
        Batch batch;
        until([&] { pump(); return guest.pop(batch); });
        check(batch.tick == tick && batch.checksum == 500 + tick, "Wrong tick or checksum during group play.");
        std::size_t index = 0;
        for (unsigned player = 0; player < 2; ++player) {
            for (unsigned i = 1; i <= expected; ++i) {
                const auto sequence = (tick - 1) * 8 + i;
                if (player == 1 && sequence == 36) continue; // rejected at the host
                check(index < batch.orders.size(), "Lost a valid queued order in transit.");
                const auto& order = batch.orders[index++];
                check(order.player == player && order.sequence == sequence &&
                      order.command == move(player, sequence), "Committed group changed player, order or target.");
            }
        }
        check(index == batch.orders.size(), "Unexpected or duplicated command.");
        if (tick == 1) {
            check(host.pending(0) == 24 && host.pending(1) == 24 && guest.pending(1) == 24,
                  "Committed commands did not free exactly eight slots per player.");
            fill(33, 40); // refill before the original group has finished executing
        }
    }
    check(!host.pending(0) && !host.pending(1) && !guest.pending(1), "The command queues did not drain.");
    fill(41, 72);
    guest.close();
    check(!guest.pending(1), "Guest kept pending input on shutdown.");
    until([&] { return !host.poll(); });
    check(!host.pending(0) && !host.pending(1), "Disconnect kept pending host or guest commands.");
    check(host.host(12, {"127.0.0.1", 0}) && !host.pending(0) && !host.pending(1), "Rehost reused a queue.");
}

void cooperative_session() {
    Project project = make_brinehook();
    for (auto& actor : project.placements) actor.id += 100;
    MultiSession server(project), guest1(project);
    check(server.host({"127.0.0.1", 0}), server.error());
    check(guest1.join({"127.0.0.1", server.room().port()}), guest1.error());
    const auto both = [&] {
        check(server.poll(), server.error());
        check(guest1.poll(), guest1.error());
    };
    until([&] { both(); return guest1.room().phase() == Phase::lobby; });
    check(!server.start() && guest1.ready(), "Started before ready.");
    until([&] { both(); return server.room().ready_mask() == 3; });
    check(server.start(), server.error());
    until([&] { both(); return guest1.room().phase() == Phase::running; });
    check(server.owns(106) && server.owns(108) && !server.owns(107), "Host slot allocation failed.");
    check(guest1.owns(107) && !guest1.owns(106) && !guest1.owns(101), "Guest slot allocation failed.");
    check(!guest1.advance() && !guest1.submit({Action::feeds, 0, charge_and_sentry}) &&
          !server.submit({Action::stop, 107}), "Local ownership restriction failed.");
    check(server.submit({Action::feeds, 0, charge_and_sentry}) &&
          guest1.submit({Action::repair, 107, 101}), "Co-op orders not queued.");
    check(guest1.game().snapshot().tick == 0, "Client predicted uncommitted inputs.");
    until([&] {
        both();
        if (server.game().snapshot().tick < 120) check(server.advance(), "Adapter host step failed.");
        return guest1.game().snapshot().tick == 120;
    });
    const auto& frame = guest1.game().snapshot();
    check(frame.feeds == charge_and_sentry && frame.units[6].cell != Cell{11, 16},
          "Adapter failed to commit guest repair and host switch.");
    check(server.game().state_checksum() == guest1.game().state_checksum(),
          "Host and guest diverged in the cooperative session.");
}

void rectangular_session() {
    Project p;
    p.objective = ObjectiveMode::survival;
    p.width = 256;
    p.height = 97;
    p.terrain.resize(static_cast<std::size_t>(p.width * p.height));
    p.placements = {{12, Actor::walker, {190, 80}}, {16, Actor::scout, {252, 96}}};
    p.deadline_ticks = 80;
    MultiSession host(p), guest(p);
    check(host.host({"127.0.0.1", 0}), host.error());
    check(guest.join({"127.0.0.1", host.room().port()}), guest.error());
    const auto both = [&] {
        check(host.poll(), host.error());
        check(guest.poll(), guest.error());
    };
    until([&] { both(); return guest.room().phase() == Phase::lobby; });
    check(guest.ready(), "Could not ready the rectangular mission.");
    until([&] { both(); return host.room().ready_mask() == 3; });
    check(host.start(), host.error());
    until([&] { both(); return guest.room().phase() == Phase::running; });
    check(guest.submit({Action::move, 16, 0, 255, 96}), "Guest could not order the far corner.");
    check(host.submit({Action::move, 12, 0, 191, 81}), "Host could not order a distant move.");
    until([&] {
        both();
        if (host.game().snapshot().tick < 55) check(host.advance(), "Large map failed to advance.");
        return guest.game().snapshot().tick == 55;
    });
    const auto& frame = guest.game().snapshot();
    check(frame.units[0].cell == Cell{191, 81} && frame.units[1].cell == Cell{255, 96},
          "A transmitted coordinate was clipped to the original map size.");
    check(host.game().state_checksum() == guest.game().state_checksum(),
          "Large map host and guest diverged.");
}

void divergent_session() {
    Room server;
    MultiSession client(make_brinehook());
    check(server.host(client.game().state_checksum(), {"127.0.0.1", 0}), server.error());
    check(client.join({"127.0.0.1", server.port()}), client.error());
    const auto both = [&] {
        check(server.poll(), server.error());
        check(client.poll(), client.error());
    };
    until([&] { both(); return client.room().phase() == Phase::lobby; });
    check(client.ready(), "Could not ready adapter client.");
    until([&] { both(); return server.ready_mask() == 3; });
    check(server.start(), "Could not start checksum test.");
    Session game(make_brinehook());
    game.step();
    check(server.advance([](const Order&) { return false; }, [&] { return game.state_checksum() + 1; }),
          "Could not send checksum test tick.");
    until([&] { check(server.poll(), server.error()); return !client.poll(); });
    check(client.error().find("diverged at tick 1") != std::string::npos, "Silent state divergence.");
}

void host() {
    Session game(make_brinehook());
    Room room;
    const auto id = game.state_checksum();
    check(!room.host(id, {"0.0.0.0", 0}), "Allowed wildcard listen.");
    check(room.host(id, {"127.0.0.1", 0}), room.error());
    check(!room.start(), "Started an empty lobby.");
    const auto deadline = Clock::now() + 10s;
    Room incompatible;
    check(incompatible.join(id + 1, {"127.0.0.1", room.port()}), incompatible.error());
    while (incompatible.poll()) {
        check(Clock::now() < deadline, "Incompatible client was not rejected.");
        check(room.poll(), room.error());
        std::this_thread::sleep_for(1ms);
    }
    check(incompatible.phase() == Phase::disconnected && room.members() == 1, "Bad handshake.");

    GuestProcess a(room.port()), b(room.port());
    while (room.ready_mask() != 7) {
        check(Clock::now() < deadline, "Guests did not reach the ready state.");
        check(room.poll(), room.error());
        std::this_thread::sleep_for(1ms);
    }
    check(room.start(), "Could not start a ready game.");
    check(room.submit({Action::feeds, 0, charge_and_sentry}), "Host could not switch circuits.");
    unsigned accepted = 0, rejected = 0;
    for (int i = 0; i < run_ticks; ++i) {
        check(room.poll(), room.error());
        check(room.advance([&](const Order& order) {
            const bool ok = apply(game, order);
            if (ok) ++accepted;
            else ++rejected;
            return ok;
        }, [&] {
            game.step();
            return game.state_checksum();
        }), "Host failed to advance.");
        check(room.poll(), room.error());
        std::this_thread::sleep_for(3ms);
    }
    check(accepted == 3 && rejected == 2, "Host ownership or filtering failed.");
    a.verify();
    b.verify();
    check(!room.poll() && room.phase() == Phase::disconnected, "Did not stop on peer disconnect.");
    room.close();
    final_tick();
    group_orders();
    cooperative_session();
    rectangular_session();
    divergent_session();
    std::cout << "Host + two guest processes agreed for 120 ticks. "
                 "Co-op session, ownership, divergence and disconnect checks passed.\n";
}
} // namespace

int main(int argc, char** argv) try {
    if (argc == 3 && std::string(argv[1]) == "--guest")
        guest(static_cast<std::uint16_t>(std::stoul(argv[2])));
    else host();
    return 0;
} catch (const std::exception& e) {
    std::cerr << "Multiplayer test failed. " << e.what() << '\n';
    return 1;
}
