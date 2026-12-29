#include "look.hpp"
#include "view_win.hpp"
#include "sample.hpp"
#include "starter.hpp"

#include <algorithm>
#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace sy;
using Image = std::vector<std::uint32_t>;
constexpr int width = 740, height = 414;
constexpr RECT area{0, 0, width, height};
void check(bool ok, const std::string& detail) {
    if (!ok) throw std::runtime_error(detail);
}

struct Capture {
    HDC dc{CreateCompatibleDC(nullptr)};
    BITMAPINFO info{};
    HBITMAP dib{};
    HGDIOBJ previous{};
    void* data{};
    WorldView view;
    Project project{make_brinehook()};
    Capture() {
        auto& h = info.bmiHeader;
        h.biSize = sizeof(h);
        h.biWidth = width;
        h.biHeight = -height;
        h.biPlanes = 1;
        h.biBitCount = 32;
        h.biCompression = BI_RGB;
        if (dc) dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (dib) previous = SelectObject(dc, dib);
    }
    ~Capture() {
        if (previous) SelectObject(dc, previous);
        if (dib) DeleteObject(dib);
        if (dc) DeleteDC(dc);
    }
    Capture(const Capture&) = delete;
    Capture& operator=(const Capture&) = delete;
    Image draw(const SceneLook* look, bool rain = true, const Camera& camera = {}) {
        check(previous && data, "Cannot create offscreen target.");
        view.set_look(look);
        view.draw(dc, area, project, nullptr, camera, {}, 0, false, rain);
        GdiFlush();
        auto* pixels = static_cast<std::uint32_t*>(data);
        return Image(pixels, pixels + width * height);
    }
    std::vector<std::uint32_t> hits() const {
        std::vector<std::uint32_t> values;
        for (int y = 0; y < height; y += 17) for (int x = 0; x < width; x += 19) {
            POINT p{x, y};
            auto cell = view.pick(area, project, {}, p);
            values.push_back(cell ? 1 + static_cast<unsigned>(project.index(*cell)) : 0);
            values.push_back(view.pick_unit(area, project, nullptr, {}, p));
        }
        return values;
    }
    void montage(const fs::path& file, const Image& storm, const Image& quarry, const Image& dusk) {
        auto h = info.bmiHeader;
        h.biHeight = -3 * height;
        BITMAPFILEHEADER header{};
        header.bfType = 0x4d42;
        header.bfOffBits = sizeof(header) + sizeof(h);
        header.bfSize = header.bfOffBits + width * 3 * height * 4;
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(&header), sizeof(header));
        out.write(reinterpret_cast<const char*>(&h), sizeof(h));
        for (auto* img : {&storm, &quarry, &dusk})
            out.write(reinterpret_cast<const char*>(img->data()), width * height * 4);
        out.close();
        check(out.good(), "Cannot write the requested look montage.");
    }
};

void scene(const wchar_t* path) {
    Capture c;
    const auto original = c.project;
    auto storm = look_preset(LookPreset::storm_industrial);
    auto quarry = look_preset(LookPreset::sunlit_quarry);
    auto dusk = look_preset(LookPreset::cold_dusk);
    const auto first = c.draw(nullptr);
    const auto hits = c.hits();
    check(storm == SceneLook{} && c.draw(&storm) == first, "Default profile changed the scene.");
    const auto second = c.draw(&quarry);
    check(c.hits() == hits, "Sunlight changed the picking results.");
    const auto third = c.draw(&dusk);
    check(c.hits() == hits && c.project == original, "Dusk changed the map or picking results.");
    check(first != second && second != third && first != third, "Duplicate look presets.");
    if (path) c.montage(path, first, second, third);
    check(c.draw(&quarry, false) == second, "Zero rain profile should stay dry.");
    auto changed = storm;
    changed.rain = 0;
    check(c.draw(&changed) == c.draw(&storm, false), "Global rain override disagrees with the profile.");
    for (auto key : {&SceneLook::saturation, &SceneLook::fog, &SceneLook::lamp_glow, &SceneLook::ambient,
                     &SceneLook::rain}) {
        changed = storm;
        changed.*key = 0;
        check(c.draw(&changed) != first, "A percentage did not affect the image.");
    }
    for (auto key : {&SceneLook::soil, &SceneLook::road, &SceneLook::grass, &SceneLook::concrete, &SceneLook::water,
                     &SceneLook::haze, &SceneLook::tint, &SceneLook::shadows, &SceneLook::lamp}) {
        changed = storm;
        changed.*key = 0xc24769;
        check(c.draw(&changed) != first, "A colour did not affect the image.");
    }
    check(c.draw(nullptr) == first, "Reset changed the default output.");
}

void landscapes(const wchar_t* capture) {
    Capture c;
    auto field = make_starter(Starter::blank);
    auto sand = make_starter(Starter::copper_mesa);
    auto snow = make_starter(Starter::white_pass);
    check(field.look.style == WorldStyle::plain && sand.look.style == WorldStyle::desert &&
          snow.look.style == WorldStyle::alpine,
          "Wrong scenery in a preset.");
    c.project = field.project;
    auto a = c.draw(&field.look);
    c.project = sand.project;
    auto b = c.draw(&sand.look);
    check(c.draw(&sand.look, false) == b, "The desert preset must be dry by default.");
    c.project = snow.project;
    auto d = c.draw(&snow.look);
    auto dry = c.draw(&snow.look, false);
    snow.look.rain = 100;
    check(c.draw(&snow.look) != dry && c.draw(&snow.look, false) == dry, "Snow intensity did not respect the weather switch.");
    check(a != b && b != d && a != d, "Inland presets produced identical scenes.");
    if (capture) c.montage(capture, a, b, d);
    const auto base = c.draw(nullptr);
    auto hits = c.hits();
    SceneLook custom;
    Image previous = base;
    for (auto style : {WorldStyle::plain, WorldStyle::desert, WorldStyle::alpine}) {
        custom.style = style;
        auto rendered = c.draw(&custom);
        check(rendered != base && rendered != previous, "Changing scenery alone did not change the scene.");
        check(c.hits() == hits && c.project == snow.project, "Scenery modified the map or its picking.");
        check(c.draw(&custom) == rendered, "Scenery changed at a fixed tick.");
        previous = std::move(rendered);
    }
    check(c.draw(nullptr) == base, "Removing style did not restore the default.");
    // Reusing the view for pans, edits, and an entirely different map must
    // match a fresh offscreen view with exactly the same inputs.
    auto fresh = [&c](const SceneLook& look, Camera cam) {
        Capture other;
        other.project = c.project;
        check(c.draw(&look, true, cam) == other.draw(&look, true, cam), "Stale landscape after scene change.");
    };
    fresh(snow.look, {7, -9, 135});
    fresh(snow.look, {});
    snow.look.haze = 0xffd872;
    fresh(snow.look, {});
    c.project.terrain[c.project.index({4, 14})] = {Tile::water};
    fresh(snow.look, {});
    c.project = field.project;
    fresh(snow.look, {});
}

void files() {
    for (int i = 0; i < 100; ++i) {
        auto dir = fs::temp_directory_path() / ("sy-look-" + std::to_string(i));
        if (!fs::create_directory(dir)) continue;
        auto file = dir / "Dusk test.sylook";
        std::string error;
        auto p = look_preset(LookPreset::cold_dusk);
        p.grass = 0x000202;
        p.fog = 0;
        p.lamp_glow = 200;
        SceneLook loaded;
        check(save_look(file, {}, error) && save_look(file, p, error), error);
        check(load_look(file, loaded, error) && loaded == p, "Profile round trip failed.");
        for (auto style : {WorldStyle::plain, WorldStyle::desert, WorldStyle::alpine, WorldStyle::harbour}) {
            auto edited = p;
            edited.style = style;
            check(save_look(file, edited, error) && load_look(file, loaded, error) && loaded == edited,
                  "Scenery setting did not round trip.");
            std::ifstream saved(file, std::ios::binary);
            std::string header;
            std::getline(saved, header);
            check(header == (style == WorldStyle::harbour ? "SYLOOK 1" : "SYLOOK 2"), "Unexpected scene version.");
        }
        auto bad_style = p;
        bad_style.style = static_cast<WorldStyle>(255);
        check(!save_look(file, bad_style, error), "Unknown scenery setting accepted.");
        for (int n : {-1, 201}) {
            auto bad = p;
            bad.ambient = n;
            check(!save_look(file, bad, error), "Invalid percentage saved.");
        }
        auto bad = p;
        bad.shadows = 0xff000000;
        check(!save_look(file, bad, error) && load_look(file, loaded, error) && loaded == p,
              "Invalid shadow colour damaged the saved profile.");
        std::ifstream in(file, std::ios::binary);
        std::string source{std::istreambuf_iterator<char>(in), {}};
        in.close();
        auto invalid_hex = source;
        invalid_hex.replace(invalid_hex.find("000202"), 6, "0002zz");
        auto invalid_style = std::string("SYLOOK 2\nstyle nowhere\n") + source.substr(source.find('\n') + 1);
        for (auto& invalid : {std::string("SYLOOK 5"), source + "stray", invalid_hex, invalid_style,
                              source.substr(0, 37), std::string(5000, 'q')}) {
            std::ofstream(file, std::ios::binary) << invalid;
            check(!load_look(file, loaded, error) && loaded == p && !error.empty(), "Malformed profile was not isolated.");
        }
        fs::remove(file);
        fs::remove(dir);
        return;
    }
    throw std::runtime_error("No temporary test directory.");
}
}
int wmain(int argc, wchar_t** argv) {
    const bool profiles = argc == 3 && std::wstring_view(argv[1]) == L"--capture";
    const bool inland = argc == 3 && std::wstring_view(argv[1]) == L"--landscapes";
    if (argc != 1 && !profiles && !inland) {
        std::cerr << "Usage: look_tests.exe [--capture profiles.bmp | --landscapes scenes.bmp]\n";
        return 2;
    }
    try {
        files();
        scene(profiles ? argv[2] : nullptr);
        landscapes(inland ? argv[2] : nullptr);
        std::cout << "Scene profile files, colour controls, presets, default image and picking passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
