#include "nav_benchmark.hpp"

#include "sim.hpp"

#include <algorithm>
#include <chrono>
#include <iomanip>
#include <locale>
#include <numeric>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace sy {
namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

struct Yard {
    Project project;
    std::vector<Cell> goals;
    int ticks{}, bank{}, first_mobile{};
};

Yard crossing() {
    Yard yard;
    yard.ticks = 1400;
    yard.bank = 33;
    yard.first_mobile = 1;
    auto& p = yard.project;
    p.title = "Navigation benchmark v1";
    p.width = p.height = 64;
    p.deadline_ticks = yard.ticks + 1;
    p.charge_ticks = yard.ticks;
    p.terrain.resize(static_cast<std::size_t>(p.width * p.height));
    for (int y = 0; y < p.height; ++y)
        for (const int x : {31, 32})
            p.terrain[p.index({x, y})].tile = y >= 28 && y <= 35 ? Tile::road : Tile::water;

    // Keep the original evacuation fixture and checksum unchanged.
    p.placements.push_back({1, Actor::train, {63, 63}});
    constexpr Actor classes[]{Actor::scout, Actor::crawler, Actor::walker};
    for (int i = 0; i < 100; ++i) {
        const int x = 12 - i / 10;
        const int y = 5 + 6 * (i % 10);
        p.placements.push_back({static_cast<std::uint32_t>(i + 2), classes[i % 3], {x, y}});
        yard.goals.push_back({x + 48, y});
    }
    return yard;
}

Yard long_route(bool barrier) {
    Yard yard;
    yard.ticks = 3200;
    yard.bank = 129;
    auto& p = yard.project;
    p.title = "Long-range navigation";
    p.width = 256;
    p.height = 192;
    p.terrain.resize(p.width * p.height);
    p.objective = ObjectiveMode::survival;
    p.deadline_ticks = 5000;
    if (barrier) {
        for (int y = 0; y < p.height; ++y)
            for (int x : {127, 128})
                if (y < 80 || y >= 112) p.terrain[p.index({x, y})].tile = Tile::water;
    }
    for (int i = 0; i < 24; ++i) {
        const int y = i * 6 + 6;
        p.placements.push_back({static_cast<std::uint32_t>(i + 1), Actor::scout, {3, y}});
        yard.goals.push_back({252, y + 32});
    }
    return yard;
}

void measure(std::ostream& report, Yard yard) {
    const auto intervals = yard.ticks;
    const auto offset = static_cast<std::size_t>(yard.first_mobile);
    const auto mobile_count = yard.goals.size();
    Session session(std::move(yard.project));
    for (std::size_t i = 0; i < mobile_count; ++i)
        if (!session.move(session.snapshot().units[i + offset].id, yard.goals[i]))
            throw std::runtime_error("An initial benchmark move was rejected.");

    // Time only complete calls to step(). All movers receive orders at tick
    // zero, so the first planning spike is part of the measured population.
    std::vector<double> times(intervals);
    const auto start = Clock::now();
    for (auto& sample : times) {
        const auto begin = Clock::now();
        session.step();
        sample = Milliseconds(Clock::now() - begin).count();
    }
    const auto wall = Milliseconds(Clock::now() - start).count();
    const auto& f = session.snapshot();
    if (f.tick != intervals || f.units.size() != mobile_count + offset)
        throw std::runtime_error("Benchmark did not complete its fixed workload.");
    int passed = 0, arrived = 0;
    for (std::size_t i = 0; i < mobile_count; ++i) {
        const auto& u = f.units[i + offset];
        passed += u.cell.x >= yard.bank;
        arrived += u.cell == yard.goals[i];
    }
    const auto first = times.front();
    const auto worst_tick = std::max_element(times.begin(), times.end()) - times.begin() + 1;
    const auto total = std::accumulate(times.begin(), times.end(), 0.0);
    std::sort(times.begin(), times.end());
    const auto median = (times[(intervals - 1) / 2] + times[intervals / 2]) / 2.0;
    const auto p95 = times[(95 * intervals + 99) / 100 - 1]; // nearest rank
    report << intervals << " ticks at " << ticks_per_second << " Hz, "
           << intervals / ticks_per_second << " simulated seconds\n"
           << std::fixed << std::setprecision(4)
           << "Elapsed " << wall << " ms, summed steps " << total << " ms, mean "
           << total / intervals << " ms\n"
           << "Step median " << median << " ms, p95 " << p95 << " ms, max "
           << times.back() << " ms at tick " << worst_tick << ", first " << first << " ms\n"
           << "On far bank " << passed << '/' << mobile_count << ", at exact goal "
           << arrived << '/' << mobile_count << "\nFinal state checksum " << session.state_checksum() << '\n';
}

} // namespace

bool run_nav_benchmark(std::ostream& out, std::string& error) {
    error.clear();
    try {
        std::ostringstream report;
        report.imbue(std::locale::classic());
        report << "Navigation benchmark v1  /  C++20";
#if defined(_MSC_VER)
        report << "  /  MSVC " << _MSC_VER;
#elif defined(__clang__)
        report << "  /  Clang " << __clang_version__;
#elif defined(__GNUC__)
        report << "  /  GCC " << __VERSION__;
#endif
#if defined(NDEBUG)
        report << "  /  NDEBUG";
#else
        report << "  /  assertions enabled";
#endif
        report << "\nSession on one thread, rendering off, no enemies, no warm-up\n"
               << "64 x 64 cells, water at x=31..32 except an 8-cell crossing at y=28..35\n"
               << "100 orders at tick 0, 34 scouts, 33 crawlers, 33 walkers, each goal 48 cells east\n";
        measure(report, crossing());
        for (const bool barrier : {false, true}) {
            report << "\n256 x 192 cells, "
                   << (barrier ? "water at x=127..128 except y=80..111" : "open ground")
                   << "\n24 scouts at tick 0, each goal 249 cells east and 32 cells south\n";
            measure(report, long_route(barrier));
        }
        out << report.str();
        if (!out.good()) throw std::runtime_error("Could not write the benchmark report.");
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

} // namespace sy
