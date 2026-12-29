#pragma once

#include "rts.hpp"
#include "view_win.hpp"

namespace sy {

// Keep authored sprite slots consistent between the RTS editor and a live match.
inline Actor rts_actor(const rts::Type& type, int side) noexcept {
    switch (type.role) {
    case rts::Role::headquarters: return Actor::shed;
    case rts::Role::generator: return Actor::breaker;
    case rts::Role::refinery: return Actor::pump;
    case rts::Role::factory: return Actor::gantry;
    case rts::Role::turret: return Actor::sentry;
    case rts::Role::harvester: return Actor::crawler;
    case rts::Role::fighter:
        if (type.speed >= 26) return side == rts::human ? Actor::scout : Actor::raider;
        return side == rts::human ? Actor::walker : Actor::enemy_walker;
    }
    return Actor::crate;
}

Snapshot rts_preview(const rts::Definition& definition);
void draw_rts_overlay(HDC, RECT, const Project&, const rts::Definition&, const WorldView&, const Camera&,
                      const SpriteBank* sprites = nullptr);

// Both Studio and a release run the same modal match. A standalone game
// passes a null owner. Closing an unfinished match returns std::nullopt.
std::optional<rts::Result> play_rts(HWND owner, const Project& project, const SceneLook& look,
                                    const SpriteBank& sprites, const rts::Definition& definition,
                                    int network = 0, std::string address = "127.0.0.1");

} // namespace sy
