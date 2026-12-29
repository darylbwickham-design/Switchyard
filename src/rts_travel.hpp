#pragma once

#include "model.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>

namespace sy::rts {

// Presentation samples are expressed in map space, so camera motion and zoom
// never become part of a unit's movement. Never infer a route from an order.
struct TravelPoint {
    double x{}, y{}, z{};
    static TravelPoint sample(const Project& map, const Entity& e) {
        const int dx = e.x256 - e.cell.x * 256, dy = e.y256 - e.cell.y * 256;
        const Cell next{e.cell.x + (dx>0) - (dx<0), e.cell.y + (dy>0) - (dy<0)};
        const double fraction = std::max(std::abs(dx), std::abs(dy)) / 256.;
        const int level = map.terrain[map.index(e.cell)].elevation;
        const int end = map.contains(next) ? map.terrain[map.index(next)].elevation : level;
        return {e.x256 / 256., e.y256 / 256., std::lerp(double(level), double(end), fraction)};
    }
    double distance2(const TravelPoint& p) const {
        return (x-p.x)*(x-p.x)+(y-p.y)*(y-p.y);
    }
};

struct TravelTrack {
    TravelPoint before{}, after{};
    int tick{-1}, still_ticks{};
    Cell destination{};
    struct Mark { TravelPoint point; int at; };
    std::array<Mark,13> trail{};
    int count{};

    void record(TravelPoint next, int now) {
        if (tick == now) return; // A UI refresh in the same tick does not move the unit.
        if (tick < 0 || tick != now-1 || after.distance2(next)>1.) {
            before=after=next;
            count=0;
        } else {
            before=after;
            after=next;
        }
        tick=now;
        if (count == 0 || trail[count-1].point.distance2(before) >= .09) {
            if (count == int(trail.size())) {
                std::move(trail.begin()+1,trail.end(),trail.begin());
                --count;
            }
            trail[count++]={before,now};
        }
    }
    TravelPoint position(double t) const {
        return {std::lerp(before.x,after.x,t),std::lerp(before.y,after.y,t),
                std::lerp(before.z,after.z,t)};
    }
};

struct TravelView {
    std::unordered_map<Id, TravelTrack> tracks;
    double fraction{1.};
    void clear() { tracks.clear(); fraction=1.; }
    void record(const Project& map, const Entity& e, int tick) {
        auto& track=tracks[e.id];
        auto sample=TravelPoint::sample(map,e);
        if(track.tick!=tick) {
            const bool stuck=e.action==Command::move&&!e.disabled&&track.tick==tick-1&&track.tick>=0&&
                             track.destination==e.destination&&track.after.distance2(sample)==0;
            track.still_ticks=stuck?track.still_ticks+1:0;
            track.destination=e.destination;
        }
        track.record(sample,tick);
    }
    void finish(int tick) {
        // Never interpolate through fog or from another unit's old list index.
        std::erase_if(tracks,[tick](const auto& pair){return pair.second.tick != tick;});
    }
    TravelPoint position(const Project& map, const Entity& e) const {
        auto it=tracks.find(e.id);
        return it==tracks.end() ? TravelPoint::sample(map,e) : it->second.position(fraction);
    }
};

} // namespace sy::rts
