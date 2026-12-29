#include "net.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <deque>
#include <utility>

namespace sy::net {
namespace {
using Word = std::uint32_t;
using Frame = std::vector<Word>;
using Clock = std::chrono::steady_clock;
constexpr Word max_players = 3;
constexpr Word per_player = 8;
constexpr Word max_words = 4 + 7 * max_players * per_player;
constexpr std::size_t max_queue = 64 * 1024;
constexpr auto handshake_limit = std::chrono::seconds(8);

// All values are little-endian 32-bit words. A word count precedes each
// frame. No pointers, strings, executable data or native structs cross TCP.
enum Message : Word { hello = 1, welcome, lobby, readiness, start_game, request, tick, leave, mismatch };

bool permitted(Word ip) {
    // Host byte order. No wildcard binds or public addresses.
    return (ip >> 24) == 127 || (ip >> 24) == 10 || (ip >> 20) == 0xac1 ||
           (ip >> 16) == 0xc0a8;
}

bool valid(Command c, Channel channel) {
    if (channel == Channel::duel) {
        if (c.action == Action::feeds || c.action == Action::repair) return false;
    } else if (c.action > Action::stop) return false;
    switch (c.action) {
    case Action::feeds: return !c.actor && c.target && c.target <= 255 && !c.x && !c.y;
    case Action::build: return !c.actor && c.target && c.x <= 65535 && c.y <= 65535;
    case Action::harvest:
    case Action::move: return c.actor && !c.target && c.x <= 65535 && c.y <= 65535;
    case Action::train:
    case Action::attack:
    case Action::repair: return c.actor && c.target && !c.x && !c.y;
    case Action::cancel:
    case Action::stop: return c.actor && !c.target && !c.x && !c.y;
    }
    return false;
}

void append(Frame& out, Command c) {
    out.insert(out.end(), {static_cast<Word>(c.action), c.actor, c.target, c.x, c.y});
}
Command command(const Frame& in, std::size_t pos) {
    return {static_cast<Action>(in[pos]), in[pos+1], in[pos+2], in[pos+3], in[pos+4]};
}

void release(SOCKET& socket) {
    if (socket != INVALID_SOCKET) closesocket(std::exchange(socket, INVALID_SOCKET));
}

bool configure(SOCKET socket) {
    u_long async = 1;
    const int on = 1;
    return ioctlsocket(socket, FIONBIO, &async) == 0 &&
           setsockopt(socket, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&on), sizeof(on)) == 0;
}

struct Link {
    SOCKET socket{INVALID_SOCKET};
    std::vector<char> rx, tx;
    Clock::time_point opened{};
    bool introduced{};
    bool overflow{};

    void reset() {
        release(socket);
        *this = Link{};
    }
    void queue(const Frame& message) {
        if (tx.size() + 4 * (message.size() + 1) > max_queue) {
            overflow = true;
            return;
        }
        const auto put = [&](Word v) {
            for (int i = 0; i < 32; i += 8) tx.push_back(static_cast<char>((v >> i) & 255));
        };
        put(static_cast<Word>(message.size()));
        for (Word w : message) put(w);
    }
    bool flush() {
        if (overflow) return false;
        if (tx.empty()) return true;
        const int n = send(socket, tx.data(), static_cast<int>(tx.size()), 0);
        if (n == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK;
        tx.erase(tx.begin(), tx.begin() + n);
        return n != 0;
    }
    template<class Process>
    bool read(Process process) {
        // At most one 4 KiB read per peer per poll. Keep partial frames.
        char buffer[4096];
        const int n = recv(socket, buffer, sizeof(buffer), 0);
        if (n == SOCKET_ERROR) return WSAGetLastError() == WSAEWOULDBLOCK;
        if (n == 0) return false;
        rx.insert(rx.end(), buffer, buffer + n);
        std::size_t cursor = 0;
        const auto get = [&](std::size_t pos) {
            Word result = 0;
            for (int shift = 0; shift < 32; shift += 8)
                result |= Word(static_cast<unsigned char>(rx[pos++])) << shift;
            return result;
        };
        while (rx.size() - cursor >= 4) {
            const auto words = get(cursor);
            if (!words || words > max_words) return false;
            if (rx.size() - cursor < 4 * (words + 1)) break;
            cursor += 4;
            Frame frame(words);
            for (auto& w : frame) {
                w = get(cursor);
                cursor += 4;
            }
            if (!process(frame)) return false;
        }
        rx.erase(rx.begin(), rx.begin() + cursor);
        return true;
    }
};
} // namespace

struct Room::Impl {
    Channel channel{};
    Word protocol{1};
    bool initialized{}, server{}, connecting{}, ending{};
    SOCKET listener{INVALID_SOCKET};
    std::array<Link, max_players - 1> links{};
    Phase state{Phase::closed};
    std::string problem;
    std::uint16_t bound_port{};
    Word identity{}, local{}, members{}, ready{}, completed{};
    std::array<Word, max_players> sequence{};
    std::array<std::deque<Order>, max_players> pending;
    Word guest_burst{};
    std::deque<Batch> batches;

    ~Impl() { shutdown_room(); }
    void shutdown_room() {
        release(listener);
        for (auto& link : links) {
            if (link.socket != INVALID_SOCKET && link.introduced) {
                link.queue({leave});
                link.flush(); // Best effort. EOF is also a disconnect.
                shutdown(link.socket, SD_SEND);
            }
            link.reset();
        }
        if (initialized) WSACleanup();
        initialized = false;
        state = Phase::closed;
        members = ready = 0;
        batches.clear();
        for (auto& queue : pending) queue.clear();
        guest_burst = 0;
        sequence.fill(0);
    }
    bool fail(std::string why) {
        shutdown_room();
        problem = std::move(why);
        state = Phase::disconnected;
        return false;
    }
    bool open(bool host, Word id, const Endpoint& ep, Channel mode) {
        channel = mode;
        protocol = mode == Channel::duel ? 2u : 1u;
        WSADATA data{};
        initialized = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        if (!initialized) return fail("Winsock is unavailable.");
        server = host;
        identity = id;
        bound_port = ep.port;
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(ep.port);
        if ((!host && ep.port == 0) || ep.ipv4.find('\0') != std::string::npos ||
            InetPtonA(AF_INET, ep.ipv4.c_str(), &address.sin_addr) != 1 ||
            !permitted(ntohl(address.sin_addr.s_addr)))
            return fail("Choose loopback or a private LAN IPv4 address and valid port.");
        auto& s = host ? listener : links[0].socket;
        s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET || !configure(s)) return fail("Could not open a TCP socket.");
        if (host) {
            const int exclusive = 1;
            int size = sizeof(address);
            if (setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                           reinterpret_cast<const char*>(&exclusive), sizeof(exclusive)) ||
                bind(s, reinterpret_cast<sockaddr*>(&address), size) || listen(s, 2) ||
                getsockname(s, reinterpret_cast<sockaddr*>(&address), &size))
                return fail("Cannot host on this address or port.");
            bound_port = ntohs(address.sin_port);
            members = ready = 1;
            state = Phase::lobby;
        } else {
            state = Phase::connecting;
            links[0].opened = Clock::now();
            connecting = connect(s, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0;
            if (connecting && WSAGetLastError() != WSAEWOULDBLOCK)
                return fail("Could not connect to the host.");
            links[0].queue({hello, protocol, identity});
        }
        return true;
    }
    void broadcast(const Frame& frame) {
        for (auto& link : links) if (link.introduced) link.queue(frame);
    }
    void update_lobby() { broadcast({lobby, members, ready}); }
    bool propose(Word player, Command input) {
        auto& queue = pending[player];
        if (!valid(input,channel) || queue.size() >= max_queued_commands) return false;
        queue.push_back({player, ++sequence[player], input});
        return true;
    }
    bool from_guest(Word player, const Frame& f) {
        auto& link = links[player - 1];
        if (!link.introduced) {
            if (f.size() != 3 || f[0] != hello) return false;
            if (f[1] != protocol || f[2] != identity) {
                link.queue({mismatch});
                link.flush();
                return false;
            }
            link.introduced = true;
            members |= 1u << player;
            link.queue({welcome, protocol, identity, player});
            update_lobby();
            return true;
        }
        if (f[0] == readiness && f.size() == 2 && f[1] <= 1) {
            // A final lobby toggle can cross the host's authoritative start.
            if (state == Phase::running) return true;
            if (f[1]) ready |= 1u << player;
            else ready &= ~(1u << player);
            update_lobby();
            return true;
        }
        if (state == Phase::running && f[0] == request && f.size() == 6) {
            const auto input = command(f, 1);
            if (!valid(input,channel)) return false;
            // Never rely on a guest to enforce the admission limit. Excess
            // input cannot displace an earlier request or exhaust another slot.
            propose(player, input);
            return true;
        }
        return false;
    }
    bool from_host(const Frame& f) {
        if (f[0] == mismatch && state == Phase::connecting) {
            problem = "Protocol or project differs from the host.";
            return false;
        }
        if (f[0] == welcome && state == Phase::connecting && f.size() == 4 &&
            f[1] == protocol && f[2] == identity && f[3] > 0 && f[3] < max_players) {
            links[0].introduced = true;
            local = f[3];
            state = Phase::lobby;
            return true;
        }
        if (f[0] == lobby && state == Phase::lobby && f.size() == 3 &&
            f[1] < (1u << max_players) && (f[1] & 1u) && (f[1] & (1u << local)) && !(f[2] & ~f[1])) {
            members = f[1];
            ready = f[2];
            return true;
        }
        if (f[0] == start_game && state == Phase::lobby && f.size() == 1 && members && ready == members) {
            state = Phase::running;
            return true;
        }
        if (f[0] != tick || state != Phase::running || f.size() < 4 || f[1] != completed + 1 ||
            f[3] > max_players * per_player || f.size() != 4 + 7 * f[3] || batches.size() >= 128) return false;
        Batch batch{f[1], f[2], {}};
        for (std::size_t i = 4; i < f.size(); i += 7) {
            Order order{f[i], f[i+1], command(f, i+2)};
            if (order.player >= max_players || !(members & (1u << order.player)) ||
                order.sequence <= sequence[order.player] || !valid(order.command,channel) ||
                (!batch.orders.empty() && order.player < batch.orders.back().player)) return false;
            sequence[order.player] = order.sequence;
            batch.orders.push_back(order);
        }
        batches.push_back(std::move(batch));
        guest_burst -= (std::min)(guest_burst, per_player);
        ++completed;
        return true;
    }
    bool poll() {
        if (!initialized) return false;
        if (ending) return fail("The host closed the room.");
        if (connecting) {
            if (Clock::now() - links[0].opened > handshake_limit) return fail("Connection timed out.");
            WSAPOLLFD fd{links[0].socket, POLLWRNORM, 0};
            const int result = WSAPoll(&fd, 1, 0);
            if (result < 0 || (fd.revents & (POLLERR | POLLHUP | POLLNVAL)))
                return fail("The host is unavailable.");
            if (!result) return true;
            connecting = false;
        }
        for (Word i = 0; i < links.size(); ++i) {
            if (channel == Channel::duel && i > 0) break;
            auto& link = links[i];
            if (link.socket == INVALID_SOCKET && listener != INVALID_SOCKET) {
                sockaddr_in guest{};
                int size = sizeof(guest);
                link.socket = accept(listener, reinterpret_cast<sockaddr*>(&guest), &size);
                if (link.socket == INVALID_SOCKET) {
                    if (WSAGetLastError() != WSAEWOULDBLOCK) return fail("Cannot accept a player.");
                } else if (!permitted(ntohl(guest.sin_addr.s_addr)) || !configure(link.socket)) {
                    link.reset();
                }
                link.opened = Clock::now();
            }
            if (link.socket == INVALID_SOCKET) continue;
            const bool expired = !link.introduced && Clock::now() - link.opened > handshake_limit;
            if (!expired && link.flush() && link.read([&](const Frame& f) {
                    if (f[0] == leave && f.size() == 1) {
                        // A final tick and the leave message may share a TCP
                        // read. Give the client this poll to consume that tick.
                        if (!server && !batches.empty()) return ending = true;
                        return false;
                    }
                    if (ending) return false;
                    return server ? from_guest(i + 1, f) : from_host(f);
                }) && link.flush()) continue;
            if (!server || state == Phase::running)
                return fail(problem.empty() ? "Player disconnected or sent invalid data." : problem);
            if (link.introduced) {
                members &= ~(1u << (i + 1));
                ready &= members;
            }
            link.reset();
            update_lobby();
        }
        return true;
    }
};

Room::Room() : impl_(std::make_unique<Impl>()) {}
Room::~Room() = default;

bool Room::host(Word id, Endpoint endpoint, Channel channel) {
    impl_ = std::make_unique<Impl>();
    return impl_->open(true, id, endpoint, channel);
}
bool Room::join(Word id, Endpoint endpoint, Channel channel) {
    impl_ = std::make_unique<Impl>();
    return impl_->open(false, id, endpoint, channel);
}
bool Room::poll() { return impl_->poll(); }
bool Room::ready(bool on) {
    auto& r = *impl_;
    if (r.state != Phase::lobby) return false;
    if (r.server) {
        if (on) r.ready |= 1u;
        else r.ready &= ~1u;
        r.update_lobby();
    } else r.links[0].queue({readiness, Word(on)});
    return true;
}
bool Room::start() {
    auto& r = *impl_;
    if (!r.server || r.state != Phase::lobby || r.members == 1 || r.members != r.ready) return false;
    release(r.listener);
    for (auto& link : r.links) if (!link.introduced) link.reset();
    r.broadcast({start_game});
    r.state = Phase::running;
    return true;
}
bool Room::submit(Command input) {
    auto& r = *impl_;
    if (r.state != Phase::running || !valid(input,r.channel)) return false;
    if (r.server) return r.propose(0, input);
    if (r.guest_burst >= max_queued_commands) return false;
    Frame frame{request};
    append(frame, input);
    r.links[0].queue(frame);
    if (r.links[0].overflow) return false;
    ++r.guest_burst;
    return true;
}
Word Room::pending(Word player) const {
    const auto& r = *impl_;
    if (player >= max_players) return 0;
    if (r.server) return static_cast<Word>(r.pending[player].size());
    return player == r.local ? r.guest_burst : 0u;
}
bool Room::advance(const std::function<bool(const Order&)>& accept_apply,
                   const std::function<Word()>& step_and_checksum) {
    auto& r = *impl_;
    if (!r.server || r.state != Phase::running || !accept_apply || !step_and_checksum) return false;
    Frame frame{tick, ++r.completed, 0, 0};
    // Slot order followed by FIFO order preserves the original wire ordering.
    // A rejected request consumes one processing slot, bounding host work.
    for (auto& queue : r.pending) {
        const auto count = (std::min)(queue.size(), static_cast<std::size_t>(per_player));
        for (std::size_t i = 0; i < count; ++i) {
            const auto order = queue.front();
            queue.pop_front();
            if (!accept_apply(order)) continue;
            frame.push_back(order.player);
            frame.push_back(order.sequence);
            append(frame, order.command);
            ++frame[3];
        }
    }
    frame[2] = step_and_checksum();
    r.broadcast(frame);
    return true;
}
bool Room::pop(Batch& batch) {
    if (impl_->batches.empty()) return false;
    batch = std::move(impl_->batches.front());
    impl_->batches.pop_front();
    return true;
}
void Room::close() { impl_->shutdown_room(); }
Phase Room::phase() const { return impl_->state; }
std::uint16_t Room::port() const { return impl_->bound_port; }
Word Room::player() const { return impl_->local; }
Word Room::members() const { return impl_->members; }
Word Room::ready_mask() const { return impl_->ready; }
const std::string& Room::error() const { return impl_->problem; }

} // namespace sy::net
