#pragma once

#include "rts.hpp"
#include "net.hpp"

namespace sy::rts {

// Host plays side 0. Guest plays side 1. Pass a fresh World with duel=true
// on both machines and keep it alive through the duel. Poll in the lobby.
// On the guest, call advance until
// it returns false to consume every available tick before rendering.
class Duel {
public:
    bool open(bool host, const World& game, std::string address = "127.0.0.1", int port = 24868);
    bool poll();
    bool running() const;
    bool submit(const Order&, std::string& why);
    bool advance(World& game);
    std::string status() const;
    std::uint16_t port() const { return room_.port(); }

private:
    bool fail(std::string message);
    net::Room room_;
    const World* game_{};
    std::string error_, address_;
    bool host_{}, ready_{};
};

} // namespace sy::rts
