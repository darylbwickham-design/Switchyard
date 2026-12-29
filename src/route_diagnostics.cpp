#include "route_diagnostics.hpp"

#include <algorithm>
#include <cstdlib>

namespace sy {
namespace {

class DryTerrain {
    const Project& project_;
    // Zero is water or an unlabelled cell. Cardinal edges have equal
    // reachability in both directions, so flood each land mass just once.
    std::vector<std::size_t> component_;
    std::size_t count_{};
    std::vector<std::vector<std::size_t>> crossings_;
    std::vector<std::size_t> visited_, work_;
    std::size_t search_{};

    bool step(std::size_t from, std::size_t to) const {
        const auto& a = project_.terrain[from];
        const auto& b = project_.terrain[to];
        return b.tile != Tile::water && std::abs(a.elevation - b.elevation) <= 1;
    }

    void diagonal(std::size_t from, std::size_t to, std::size_t side_a, std::size_t side_b) {
        const auto a = component_[from], b = component_[to];
        if (!a || !b || a == b) return;
        if (step(from, to) && step(from, side_a) && step(from, side_b)) crossings_[a].push_back(b);
    }

    void link_diagonals() {
        // Match Session::route. The two side steps are tested from the
        // origin. In a 2x2 elevation square [1 0 / 0 2], 1 can move directly
        // to 2, but 2 cannot step down to either side to travel back.
        crossings_.resize(count_ + 1);
        visited_.resize(count_ + 1);
        for (int y = 1; y < project_.height; ++y) {
            for (int x = 1; x < project_.width; ++x) {
                const auto se = project_.index({x, y}), sw = se - 1;
                const auto ne = se - project_.width, nw = ne - 1;
                diagonal(nw, se, ne, sw);
                diagonal(se, nw, ne, sw);
                diagonal(ne, sw, nw, se);
                diagonal(sw, ne, nw, se);
            }
        }
    }

public:
    explicit DryTerrain(const Project& p) : project_(p), component_(p.terrain.size()) {
        const auto width = static_cast<std::size_t>(p.width);
        for (std::size_t i = 0; i < component_.size(); ++i) {
            if (component_[i] || p.terrain[i].tile == Tile::water) continue;
            component_[i] = ++count_;
            work_.push_back(i);
            while (!work_.empty()) {
                const auto cell = work_.back();
                work_.pop_back();
                const auto visit = [&](std::size_t next) {
                    if (!component_[next] && step(cell, next)) {
                        component_[next] = count_;
                        work_.push_back(next);
                    }
                };
                if (cell % width) visit(cell - 1);
                if (cell % width + 1 < width) visit(cell + 1);
                if (cell >= width) visit(cell - width);
                if (cell + width < component_.size()) visit(cell + width);
            }
        }
    }

    bool disconnected(Cell from, Cell to) {
        if (!project_.contains(from) || !project_.contains(to)) return false;
        const auto a = component_[project_.index(from)], b = component_[project_.index(to)];
        if (!a || !b || a == b) return false;
        if (crossings_.empty()) link_diagonals();
        work_.clear();
        work_.push_back(a);
        visited_[a] = ++search_;
        while (!work_.empty()) {
            const auto current = work_.back();
            work_.pop_back();
            for (const auto next : crossings_[current]) {
                if (next == b) return false;
                if (visited_[next] == search_) continue;
                visited_[next] = search_;
                work_.push_back(next);
            }
        }
        return true;
    }
};

} // namespace

std::vector<RouteGap> find_route_gaps(const Project& project, const MissionDocument& mission) {
    if (project.width < 1 || project.width > max_map_size || project.height < 1 || project.height > max_map_size ||
        project.terrain.size() != static_cast<std::size_t>(project.width * project.height) ||
        mission.routes.size() > mission_max_routes) return {};
    const auto has_legs = [](const MissionRoute& r) {
        return r.points.size() >= 2 && r.points.size() <= mission_max_waypoints;
    };
    if (std::ranges::none_of(mission.routes, has_legs)) return {};
    if (std::ranges::any_of(project.terrain, [](const Terrain& t) {
            return t.tile > Tile::grass || t.elevation > 7;
        })) return {};

    DryTerrain terrain(project);
    std::vector<RouteGap> gaps;
    for (const auto& route : mission.routes) {
        if (!has_legs(route)) continue;
        const auto n = route.points.size();
        for (std::size_t from = 0; from < (route.loop ? n : n - 1); ++from) {
            const auto to = (from + 1) % n;
            if (terrain.disconnected(route.points[from], route.points[to]))
                gaps.push_back({route.id, from, to});
        }
    }
    return gaps;
}

} // namespace sy
