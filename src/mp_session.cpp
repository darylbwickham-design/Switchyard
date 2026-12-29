#include "mp_session.hpp"
#include "content.hpp"

#include <algorithm>
#include <locale>
#include <sstream>
#include <utility>

namespace sy {

std::string multiplayer_report(const Session& game) {
    const auto& state = game.snapshot();
    const auto objective = game.project().objective;
    const bool evacuation = objective == ObjectiveMode::evacuation;
    const char* outcome = "playing";
    switch (state.outcome) {
    case Outcome::playing: break;
    case Outcome::departed: outcome = evacuation ? "departed" : "win"; break;
    case Outcome::not_charged: outcome = evacuation ? "not_charged" : "timeout"; break;
    case Outcome::destroyed: outcome = evacuation ? "destroyed" : "defeat"; break;
    }
    std::ostringstream report;
    report.imbue(std::locale::classic());
    report << "tick=" << state.tick << " outcome=" << outcome;
    if (evacuation)
        report << " charge_ticks=" << state.charge << " feeds=" << unsigned(state.feeds)
               << " flooded=" << int(state.flooded);
    else
        report << " objective=" << objective_code(objective);
    report << " checksum=" << game.state_checksum();
    return report.str();
}

MultiSession::MultiSession(Project project) : game_(std::move(project)) {
    // Ownership follows the starting roster, never the set of survivors.
    for (const auto& unit : game_.snapshot().units) {
        if (unit.kind == Actor::walker || unit.kind == Actor::crawler || unit.kind == Actor::scout)
            allies_.push_back(unit.id);
    }
    std::sort(allies_.begin(), allies_.end());
}

void MultiSession::reset(bool hosting) {
    if (game_.snapshot().tick) game_ = Session(game_.project());
    hosting_ = hosting;
    issue_.clear();
}

bool MultiSession::host(net::Endpoint endpoint) {
    reset(true);
    return room_.host(game_.state_checksum(), std::move(endpoint));
}

bool MultiSession::join(net::Endpoint endpoint) {
    reset(false);
    return room_.join(game_.state_checksum(), std::move(endpoint));
}

std::uint32_t MultiSession::owner(std::uint32_t actor) const {
    const auto it = std::lower_bound(allies_.begin(), allies_.end(), actor);
    if (it == allies_.end() || *it != actor) return 3; // not a friendly mobile
    const auto slot = static_cast<std::uint32_t>(it - allies_.begin());
    if ((slot == 1 || slot == 2) && (room_.members() & (1u << slot))) return slot;
    return 0; // host controls the first unit and any unassigned slots
}

bool MultiSession::owns(std::uint32_t actor) const {
    return (room_.phase() == net::Phase::lobby || room_.phase() == net::Phase::running) &&
           owner(actor) == room_.player();
}

std::string MultiSession::role() const {
    if (room_.phase() == net::Phase::connecting) return "Connecting";
    if (room_.phase() != net::Phase::lobby && room_.phase() != net::Phase::running) return "Offline";
    std::string description = hosting_ ? "Host" : "Guest " + std::to_string(room_.player());
    if (hosting_ && game_.project().objective == ObjectiveMode::evacuation) description += " / power";
    unsigned count = 0;
    for (auto actor : allies_) {
        if (!owns(actor)) continue;
        if (++count <= 3) description += " / #" + std::to_string(actor);
    }
    if (count > 3) description += " +" + std::to_string(count - 3);
    if (!hosting_ && !count) description += " / no unit";
    return description;
}

bool MultiSession::ready() { return room_.ready(); }

bool MultiSession::start() {
    issue_.clear();
    if (!hosting_ || room_.phase() != net::Phase::lobby) return false;
    for (unsigned player = 1; player <= 2; ++player) {
        if ((room_.members() & (1u << player)) && player >= allies_.size()) {
            issue_ = "Add enough friendly mobile units for the connected players.";
            return false;
        }
    }
    if (room_.start()) return true;
    issue_ = "Wait for at least one guest and every player to be ready.";
    return false;
}

bool MultiSession::submit(net::Command input) {
    if (game_.snapshot().outcome != Outcome::playing) return false;
    if (input.action == net::Action::feeds) {
        if (!hosting_ || game_.project().objective != ObjectiveMode::evacuation) return false;
    } else if (!owns(input.actor)) return false;
    return room_.submit(input);
}

bool MultiSession::apply(const net::Order& order) {
    const auto& c = order.command;
    // Independent of local UI restrictions. Never trust a guest's actor ID.
    if (c.action == net::Action::feeds)
        return order.player == 0 && c.target <= 7 && game_.set_feeds(static_cast<std::uint8_t>(c.target));
    if (order.player != owner(c.actor)) return false;
    switch (c.action) {
    case net::Action::move: return game_.move(c.actor, {static_cast<int>(c.x), static_cast<int>(c.y)});
    case net::Action::attack: return game_.attack(c.actor, c.target);
    case net::Action::repair: return game_.repair(c.actor, c.target);
    case net::Action::stop: return game_.stop(c.actor);
    default: return false;
    }
}

bool MultiSession::advance() {
    if (!hosting_ || game_.snapshot().outcome != Outcome::playing) return false;
    return room_.advance([this](const net::Order& order) { return apply(order); }, [this] {
        game_.step();
        return game_.state_checksum();
    });
}

bool MultiSession::desync(std::uint32_t tick) {
    issue_ = "Session diverged at tick " + std::to_string(tick) + ". Restart with matching builds.";
    room_.close();
    return false;
}

bool MultiSession::poll() {
    if (!room_.poll()) return false;
    if (hosting_) return true;
    net::Batch batch;
    while (room_.pop(batch)) {
        if (batch.tick != static_cast<std::uint32_t>(game_.snapshot().tick) + 1 ||
            game_.snapshot().outcome != Outcome::playing) return desync(batch.tick);
        for (const auto& order : batch.orders)
            if (!apply(order)) return desync(batch.tick);
        game_.step();
        if (batch.checksum != game_.state_checksum()) return desync(batch.tick);
    }
    return true;
}

std::string MultiSession::error() const {
    return room_.error().empty() ? issue_ : room_.error();
}

} // namespace sy
