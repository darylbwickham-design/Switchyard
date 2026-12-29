#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sy::net {

// TCP, one host (player 0) and up to two remote players. Default loopback.
// Supply the machine's explicit private IPv4 address to opt in to trusted LAN
// play. There is no encryption, authentication, discovery or NAT traversal.
struct Endpoint {
    std::string ipv4{"127.0.0.1"};
    std::uint16_t port{24970}; // 0 on the host asks Windows for a free port
};

enum class Phase { closed, connecting, lobby, running, disconnected };
enum class Action : std::uint32_t { feeds, move, attack, repair, stop, harvest, build, train, cancel };
enum class Channel { tactics, duel };
inline constexpr std::uint32_t max_queued_commands = 32;
struct Command {
    Action action{};
    std::uint32_t actor{}, target{}; // target is the bit mask for feeds
    std::uint32_t x{}, y{};
    friend bool operator==(const Command&, const Command&) = default;
};
struct Order {
    std::uint32_t player{}, sequence{};
    Command command{};
};
struct Batch {
    std::uint32_t tick{}; // completed tick, starting at 1
    std::uint32_t checksum{};
    std::vector<Order> orders; // apply in this order, then step once and compare checksum
};

// Single-threaded, nonblocking. Poll in the menu and during play. Drain pop()
// after every poll, including the final tick. Each player has a 32-command
// FIFO. The host processes up to eight requests per player per tick. A lost
// connection ends a running match. The caller handles checksum divergence.
// Use an initial simulation checksum as the shared content identity. It
// catches accidental differences and provides no proof of a peer's identity.
class Room {
public:
    Room();
    ~Room();
    Room(const Room&) = delete;
    Room& operator=(const Room&) = delete;
    bool host(std::uint32_t identity, Endpoint endpoint = {}, Channel channel = Channel::tactics);
    bool join(std::uint32_t identity, Endpoint endpoint = {}, Channel channel = Channel::tactics);
    bool poll();
    bool ready(bool on = true);
    bool start(); // host, after at least one peer joins and all members are ready
    // False when the local burst allowance is exhausted. A guest's successful
    // submission only queues a request. Host acceptance is conveyed in a batch.
    bool submit(Command input);
    // Exact host backlog. A guest sees only its local burst count, replenished
    // by eight per received tick because rejected commands have no wire ack.
    std::uint32_t pending(std::uint32_t player) const;
    // Host assigns player identity and sequence, orders the requests by
    // player then sequence, and commits only those accepted by the caller.
    // accept_apply must check ownership and game legality before mutation.
    bool advance(const std::function<bool(const Order&)>& accept_apply,
                 const std::function<std::uint32_t()>& step_and_checksum);
    bool pop(Batch& batch); // client only
    void close();
    Phase phase() const;
    std::uint16_t port() const;
    std::uint32_t player() const;
    std::uint32_t members() const; // bit n indicates player n is present
    std::uint32_t ready_mask() const;
    const std::string& error() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sy::net
