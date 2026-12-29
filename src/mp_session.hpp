#pragma once

#include "net.hpp"
#include "sim.hpp"

namespace sy {

// Identical final-line format for the command-line server and test guest.
std::string multiplayer_report(const Session& game);

// Owns the authoritative simulation on the host and a deterministic replica
// on each guest. All methods run on the game thread. No local prediction.
class MultiSession {
public:
    explicit MultiSession(Project project);
    bool host(net::Endpoint endpoint = {});
    bool join(net::Endpoint endpoint = {});
    bool poll();  // pump network and apply every available committed guest tick
    bool ready();
    bool start();
    bool submit(net::Command input); // queued, still subject to host game rules
    bool advance(); // host only, exactly one simulation tick on success

    const Session& game() const { return game_; }
    const net::Room& room() const { return room_; }
    bool is_host() const { return hosting_; }
    bool owns(std::uint32_t actor) const;
    std::string role() const;
    std::string error() const;

private:
    Session game_;
    net::Room room_;
    std::vector<std::uint32_t> allies_;
    bool hosting_{};
    std::string issue_;

    void reset(bool hosting);
    std::uint32_t owner(std::uint32_t actor) const;
    bool apply(const net::Order& order);
    bool desync(std::uint32_t tick);
};

} // namespace sy
