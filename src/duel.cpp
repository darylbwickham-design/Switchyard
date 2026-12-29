#include "duel.hpp"

#include <algorithm>
#include <utility>

namespace sy::rts {
namespace {
constexpr std::array mapping{
    net::Action::move,net::Action::attack,net::Action::harvest,net::Action::stop,
    net::Action::build,net::Action::train,net::Action::cancel
};
static_assert(mapping.size()==std::size_t(Command::cancel)+1);

net::Command encode(const Order& order) {
    const auto action = mapping[std::size_t(order.command)];
    net::Command packet{action,order.actor};
    if (action==net::Action::attack || action==net::Action::train || action==net::Action::build)
        packet.target = order.target;
    if (action==net::Action::move || action==net::Action::harvest || action==net::Action::build) {
        packet.x = unsigned(order.cell.x);
        packet.y = unsigned(order.cell.y);
    }
    return packet;
}
bool apply(World& game, const net::Order& wire) {
    const auto& input = wire.command;
    const auto found = std::ranges::find(mapping,input.action);
    if (wire.player > 1 || found==mapping.end()) return false;
    const Order order{Command(found-mapping.begin()),input.actor,{int(input.x),int(input.y)},input.target};
    std::string why;
    return game.issue(int(wire.player),order,why);
}
} // namespace

bool Duel::fail(std::string message) {
    error_ = std::move(message);
    game_ = nullptr;
    room_.close();
    return false;
}
bool Duel::open(bool host, const World& game, std::string address, int port) {
    room_.close();
    error_.clear();
    host_ = host;
    ready_ = false;
    game_ = &game;
    address_ = std::move(address);
    if (game.state().tick != 0 || game.state().result != Result::playing)
        return fail("Start both commanders from a fresh match.");
    if (port < (host ? 0 : 1) || port > 65535) return fail("Choose a valid TCP port.");
    const net::Endpoint ep{address_,std::uint16_t(port)};
    const bool ok = host ? room_.host(game.checksum(),ep,net::Channel::duel)
                         : room_.join(game.checksum(),ep,net::Channel::duel);
    return ok || fail(room_.error());
}
bool Duel::running() const { return game_ && room_.phase()==net::Phase::running; }
bool Duel::poll() {
    if (!game_) return false;
    if (!room_.poll()) return fail(room_.error());
    if (room_.phase()==net::Phase::lobby) {
        if (room_.members() > 3 || (!host_ && room_.player()!=1))
            return fail("This duel supports exactly two commanders.");
        if (!ready_) ready_ = room_.ready();
        if (host_ && room_.members()==3 && room_.ready_mask()==3) {
            if (!room_.start()) return fail("Could not begin duel.");
            if (!room_.poll()) return fail(room_.error());
        }
    }
    return true;
}
bool Duel::submit(const Order& order, std::string& why) {
    why.clear();
    if (!running()) { why = status(); return false; }
    if (std::size_t(order.command)>=mapping.size()) { why = "Unknown order."; return false; }
    if (!game_->can_issue(host_ ? human : computer,order,why)) return false;
    if (!room_.submit(encode(order))) {
        why = "Order queue is full. Try again next tick.";
        return false;
    }
    return true;
}
bool Duel::advance(World& game) {
    if (!running() || game.state().result!=Result::playing) return false;
    if (&game!=game_) return fail("Duel world changed during play.");
    if (host_) {
        if (!room_.advance([&](const net::Order& o) { return apply(game,o); },
                           [&]() { game.step(); return game.checksum(); }))
            return fail("Could not advance the host.");
        // Flush immediately, including the winning batch. A match window
        // can stop sending timer events once the objective is complete.
        if (!room_.poll()) fail(room_.error());
        return true;
    }
    net::Batch batch;
    if (!room_.pop(batch)) return false;
    if (batch.tick!=unsigned(game.state().tick)+1) return fail("Duel tick sequence differed.");
    for (const auto& order : batch.orders)
        if (!apply(game,order)) return fail("Rejected a host order at tick " + std::to_string(batch.tick) + ".");
    game.step();
    if (game.checksum()!=batch.checksum) return fail("Simulation diverged at tick " + std::to_string(batch.tick) + ".");
    return true;
}
std::string Duel::status() const {
    if (!error_.empty()) return error_;
    if (!game_) return "Offline";
    const auto target = address_ + ":" + std::to_string(port());
    if (running()) return (host_ ? "Host  " : "Guest  ") + target;
    return (host_ ? "Waiting for opponent at " : "Joining ") + target;
}
} // namespace sy::rts
