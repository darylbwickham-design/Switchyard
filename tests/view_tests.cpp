#include "view_win.hpp"
#include "sample.hpp"
#include "sim.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace {
constexpr int width = 1060, height = 620;
using namespace sy;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Does not need a visible window, a desktop screenshot or an interactive session.
struct Target {
    HDC dc{};
    BITMAPINFO info{};
    HBITMAP dib{};
    HGDIOBJ previous{};
    void* buffer{};
    Target() {
        auto& h = info.bmiHeader;
        h.biSize = sizeof(h);
        h.biWidth = width;
        h.biHeight = -height;
        h.biPlanes = 1;
        h.biBitCount = 32;
        h.biCompression = BI_RGB;
        dc = CreateCompatibleDC(nullptr);
        if (dc) dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &buffer, nullptr, 0);
        if (dib) previous = SelectObject(dc, dib);
    }
    Target(const Target&) = delete;
    Target& operator=(const Target&) = delete;
    ~Target() {
        if (previous) SelectObject(dc, previous);
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
    }
    const std::uint32_t* pixels() const {
        GdiFlush();
        return static_cast<const std::uint32_t*>(buffer);
    }
    void capture(const std::filesystem::path& output) const {
        BITMAPFILEHEADER header{};
        header.bfType = 0x4d42;
        header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
        header.bfSize = header.bfOffBits + width * height * 4;
        std::ofstream file(output, std::ios::binary);
        file.write(reinterpret_cast<const char*>(&header), sizeof(header));
        file.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
        file.write(reinterpret_cast<const char*>(pixels()), width * height * 4);
        file.close();
        check(file.good(), "Could not write the requested BMP capture.");
    }
};

void test_picking(const WorldView& view, const Project& project) {
    // A non-zero origin catches screen/client/viewport coordinate mix-ups.
    constexpr RECT r{33, 88, 33 + width, 88 + height};
    constexpr std::array<std::pair<int, int>, 5> scales{{
        {45, 4}, {80, 7}, {100, 9}, {130, 12}, {230, 21}
    }};
    int cells = 0, actors = 0;
    for (auto [zoom, half_height] : scales) {
        const Camera cam{7, -9, zoom};
        for (int y = 0; y < project.height; ++y) for (int x = 0; x < project.width; ++x) {
            const Cell cell{x, y};
            const int z = project.terrain[project.index(cell)].elevation;
            const POINT pt{
                r.left + width / 2 + cam.pan_x + (2 * (x - y) - 8) * half_height,
                r.top + height / 2 + cam.pan_y + (x + y - z - 27) * half_height
            };
            Camera copy = cam;
            if (!PtInRect(&r, pt) || view.center_from_map(r, project, copy, pt)) continue;
            ++cells;
            check(view.pick(r, project, cam, pt) == cell, "Pointer missed a terrain center.");
            for (auto& a : project.placements) if (a.cell == cell) {
                ++actors;
                check(view.pick_unit(r, project, nullptr, cam, pt) == a.id, "Pointer missed a placement.");
            }
        }
    }
    check(cells > 3000 && actors >= 75, "Insufficient visible hit-test coverage.");
    std::cout << "Picked " << cells << " cells and " << actors << " placements at five zoom levels.\n";
    check(!view.pick(r, project, {}, {0, 0}), "Hit outside the viewport.");
    // A gantry's crossbeam is 2.7 half-tile widths above its base at (22,7).
    const POINT beam{r.left + 728, r.top + 279};
    check(view.pick_unit(r, project, nullptr, {}, beam) == 2, "Gantry silhouette missed.");
    check(view.pick(r, project, {}, beam) != Cell{22, 7}, "Silhouette fixture hit the ground cell.");

    Project stacked = project;
    stacked.placements = {{41, Actor::walker, {15, 11}}, {42, Actor::shed, {16, 12}}};
    const POINT overlap{r.left + 530, r.top + 301};
    check(view.pick_unit(r, stacked, nullptr, {}, overlap) == 42, "The front roof must own overlapping pixels.");
    const POINT bar{overlap.x, overlap.y - 43};
    check(view.pick_unit(r, stacked, nullptr, {}, bar) == 41, "The hidden walker must remain selectable by its bar.");
    Camera pan{83, -24, 130};
    const POINT middle{r.left + 100, r.top + 560};
    check(view.center_from_map(r, project, pan, middle) && !pan.pan_x && !pan.pan_y && pan.zoom == 130,
          "Minimap did not recenter the camera at the current zoom.");
    check(!view.pick(r, project, pan, middle), "Click passed through the minimap.");
}

void test_render(WorldView& view, const Project& project, const wchar_t* capture) {
    Target target;
    check(target.previous && target.buffer, "Cannot create the in-memory GDI target.");
    constexpr RECT r{0, 0, width, height};
    auto draw = [&](const Snapshot* state, bool rain) {
        view.draw(target.dc, r, project, state, {}, std::nullopt, 6, !state, rain);
    };
    draw(nullptr, true);
    if (capture) target.capture(capture);
    std::vector<std::uint32_t> original(target.pixels(), target.pixels() + width * height);
    check(std::adjacent_find(original.begin(), original.end(), std::not_equal_to<>()) != original.end(),
          "The viewport was blank.");
    draw(nullptr, false);
    check(!std::equal(original.begin(), original.end(), target.pixels()), "Rain toggle had no visible effect.");
    draw(nullptr, true);
    check(std::equal(original.begin(), original.end(), target.pixels()), "Identical inputs changed the viewport.");
    const std::array<Cell, 1> closed{{{8, 10}}};
    view.draw(target.dc, r, project, nullptr, {}, std::nullopt, 6, true, true, closed);
    check(!std::equal(original.begin(), original.end(), target.pixels()), "Authored closure was invisible.");
    auto revised = project;
    revised.actor_stats[static_cast<std::size_t>(Actor::walker)].range = 3;
    view.draw(target.dc, r, revised, nullptr, {}, std::nullopt, 6, true, true);
    check(!std::equal(original.begin(), original.end(), target.pixels()), "Weapon range change did not update the overlay.");
    // Replace a cargo pallet with a tall alpha cutout. The upper pixel is well
    // outside the tile and the transparent lower half must not capture clicks.
    SpriteBank bank{};
    auto& custom = bank[static_cast<std::size_t>(Actor::crate)].emplace();
    std::string error;
    constexpr std::array<std::uint32_t, 4> mask{0xffff0000, 0xffff0000, 0, 0};
    check(bake_sprite(mask, 2, 2, {1, 1, 1, 1, 1, 1}, custom, error), "Invalid sprite test fixture.");
    view.set_sprites(&bank);
    draw(nullptr, true);
    check(!std::equal(original.begin(), original.end(), target.pixels()), "Custom art did not affect output.");
    check(view.pick_unit(r, project, nullptr, {}, {530, 273}) == 12, "Missed custom sprite above its cell.");
    check(view.pick_unit(r, project, nullptr, {}, {530, 304}) != 12, "Transparent pixel captured a pointer.");
    view.set_sprites(nullptr);
    draw(nullptr, true);
    check(std::equal(original.begin(), original.end(), target.pixels()), "Failed to restore default art.");
    Session session(project);
    check(session.set_feeds(charge_and_sentry), "Cannot set up flood fixture.");
    for (int i = 0; i < project.flood_ticks; ++i) session.step();
    check(session.snapshot().flooded, "Expected a flooded road.");
    draw(&session.snapshot(), true);
    check(!std::equal(original.begin(), original.end(), target.pixels()), "Preview did not update in play mode.");
    std::vector<std::uint32_t> flooded(target.pixels(), target.pixels() + width * height);
    auto dry = session.snapshot();
    dry.flooded = false;
    draw(&dry, true);
    check(!std::equal(flooded.begin(), flooded.end(), target.pixels()), "Changing just the flood state had no effect.");
}

// Approximate the 1240 x 805 Studio layout, including a nonzero viewport
// origin. The surrounding pixels let us test clipping of drag previews.
constexpr RECT studio{23, 24, 1009, 596};
constexpr POINT midpoint{(studio.left + studio.right) / 2, (studio.top + studio.bottom) / 2};

void test_marquee() {
    WorldView view;
    Project project;
    project.width = 36;
    project.height = 22;
    project.terrain.resize(static_cast<std::size_t>(project.width * project.height));
    const Cell lead{11, 8};
    project.terrain[project.index(lead)].elevation = 2;
    Snapshot frame;
    frame.units = {{1, Actor::walker, lead, lead.x * 256, lead.y * 256},
                   {2, Actor::crawler, {16, 13}, 16 * 256, 13 * 256},
                   {3, Actor::scout, lead, lead.x * 256, lead.y * 256, 0}};
    const RECT viewport{14, 19, 885, 550};
    Camera camera;
    view.center_cell(viewport, project, camera, lead);
    const POINT middle{(viewport.left + viewport.right) / 2, (viewport.top + viewport.bottom) / 2};
    const RECT around_lead{middle.x - 5, middle.y - 5, middle.x + 6, middle.y + 6};
    check(view.units_in_box(viewport, project, frame, camera, around_lead) == std::vector<std::uint32_t>{1},
          "Marquee missed the elevated unit, included a dead unit or ignored its size.");
    check(view.units_in_box(viewport, project, frame, camera, {0, 0, 10, 10}).empty(), "Marquee selected outside the map viewport.");
    const auto fitted = view.units_in_box(viewport, project, frame, camera, viewport);
    check(std::ranges::find(fitted, 1u) != fitted.end() && std::ranges::find(fitted, 2u) != fitted.end(),
          "Full view marquee missed a live unit.");
}

void test_large() {
    Target target;
    check(target.previous && target.buffer, "Cannot allocate offscreen map test target.");
    WorldView view;
    auto look = look_preset(LookPreset::neutral_plain);
    view.set_look(&look);
    for (auto [w, h] : {std::pair{256, 256}, {256, 32}, {12, 256}, {169, 107}}) {
        Project m;
        m.width = w;
        m.height = h;
        m.terrain.assign(static_cast<std::size_t>(w * h), Terrain{Tile::grass});
        const std::array<Cell, 4> corners{{{0, 0}, {w - 1, 0}, {0, h - 1}, {w - 1, h - 1}}};
        for (int i = 0; i < 4; ++i)
            m.placements.push_back({unsigned(i + 1), Actor::walker, corners[i]});
        m.waves.push_back({100, Actor::raider, {w - 1, h - 1}});
        Camera fit{23, -11, 230};
        view.fit_map(studio, m, fit);
        check(!fit.pan_x && !fit.pan_y, "Fit did not reset pan.");
        for (auto c : corners) {
            auto test = fit;
            view.center_cell(studio, m, test, c);
            POINT p{midpoint.x - test.pan_x, midpoint.y - test.pan_y};
            check(PtInRect(&studio, p) && view.pick(studio, m, fit, p) == c, "Corner clipped in fitted view.");
            check(view.pick_unit(studio, m, nullptr, fit, p) != 0, "Missing unit in overview.");
            Camera tactical{};
            view.center_cell(studio, m, tactical, c);
            check(view.pick(studio, m, tactical, midpoint) == c, "Lost squad when centering the tactical camera.");
            check(view.pick_unit(studio, m, nullptr, tactical, midpoint) != 0, "Missing corner placement.");
        }
        Camera cam{};
        Cell center{w / 2, h / 2};
        view.center_cell(studio, m, cam, center);
        const POINT cursor{midpoint.x + 42, midpoint.y + 7};
        const auto selected = view.pick(studio, m, cam, cursor);
        check(selected == Cell{center.x + 2, center.y - 1}, "Unexpected tactical scale.");
        view.zoom_at(studio, m, cam, cursor, 13);
        check(cam.zoom == 230 && view.pick(studio, m, cam, cursor) == selected, "Zoom moved the cursor target.");
        check(view.pick(studio, m, cam, midpoint) != center, "Large map could not zoom in.");
        view.zoom_at(studio, m, cam, cursor, -13);
        check(cam.zoom == 100 && view.pick(studio, m, cam, cursor) == selected, "Zoom-out lost its anchor.");
        // Click opposite corners of the inset, including empty space around narrow fields.
        for (POINT p : {POINT{studio.left + 14, studio.bottom - 14}, POINT{studio.left + 173, studio.bottom - 99}}) {
            check(view.center_from_map(studio, m, cam, p), "Minimap did not consume its corner.");
            check(view.pick(studio, m, cam, midpoint).has_value(), "Minimap centered outside the map.");
        }
        // A top surface seven levels up must still be found by the bounded inverse pick.
        m.terrain[m.index(center)].elevation = 7;
        view.center_cell(studio, m, cam, center);
        check(view.pick(studio, m, cam, midpoint) == center, "Missed an elevated cell.");
        auto render = [&](const Camera& camera) {
            view.draw(target.dc, studio, m, nullptr, camera, {}, 0, false, false);
            GdiFlush();
        };
        render(fit);
        std::vector<std::uint32_t> overview(target.pixels(), target.pixels() + width * height);
        render(cam);
        check(!std::equal(overview.begin(), overview.end(), target.pixels()), "Tactical and fitted frames were identical.");
        render(fit);
        check(std::equal(overview.begin(), overview.end(), target.pixels()), "Fit after panning changed rendering.");
        for (bool rectangle : {false, true}) {
            render(cam);
            std::vector<std::uint32_t> before(target.pixels(), target.pixels() + width * height);
            const Cell start = rectangle ? Cell{center.x - 3, center.y - 1} : corners[0];
            const Cell end = rectangle ? Cell{center.x + 3, center.y + 2} : corners[3];
            view.draw_brush_outline(target.dc, studio, m, cam, start, end, rectangle);
            auto now = target.pixels();
            int modified = 0;
            for (int i = 0; i < width * height; ++i) if (before[i] != now[i]) {
                POINT changed{i % width, i / width};
                check(PtInRect(&studio, changed), "Brush preview escaped the viewport.");
                ++modified;
            }
            check(modified > 20, "Brush outline was invisible.");
        }
        if (w == 256 && h == 256) {
            // Report timing without a machine-specific failure threshold.
            using Clock = std::chrono::steady_clock;
            auto profile = [&](Camera camera) {
                render(camera);
                const auto start = Clock::now();
                for (int i = 0; i < 5; ++i) render(camera);
                return std::chrono::duration<double, std::milli>(Clock::now() - start).count() / 5;
            };
            auto start = Clock::now();
            int found = 0;
            for (int i = 0; i < 5000; ++i)
                found += bool(view.pick(studio, m, cam, {midpoint.x + i % 227, midpoint.y - i % 129}));
            check(found > 4900, "Tactical viewport has holes in its pick coverage.");
            auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
            std::cout << "256x256 at 986x572, fitted " << profile(fit) << " ms, tactical " << profile(cam)
                      << " ms, 5000 cell picks " << elapsed << " ms.\n";
        }
    }
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    const bool capture = (argc == 3 || argc == 5) && std::wstring_view(argv[1]) == L"--capture";
    const bool skin = argc == 5 && std::wstring_view(argv[3]) == L"--sprites";
    if (argc != 1 && (!capture || (argc == 5 && !skin))) {
        std::cerr << "Usage: view_tests.exe [--capture viewport.bmp [--sprites bank.sysprites]]\n";
        return 2;
    }
    try {
        const auto project = sy::make_brinehook();
        sy::WorldView view;
        test_picking(view, project);
        test_render(view, project, capture && !skin ? argv[2] : nullptr);
        test_marquee();
        test_large();
        if (skin) {
            sy::SpriteBank bank;
            std::string error;
            if (!sy::load_sprites(argv[4], bank, error)) throw std::runtime_error(error);
            Target frame;
            check(frame.previous && frame.buffer, "Cannot create the in-memory GDI target.");
            view.set_sprites(&bank);
            view.draw(frame.dc, {0, 0, width, height}, project, nullptr, {}, std::nullopt, 8, true, true);
            frame.capture(argv[2]);
        }
        std::cout << "Offscreen viewport, selection, weather, minimap and playtest checks passed.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << ex.what() << '\n';
        return 1;
    }
}
