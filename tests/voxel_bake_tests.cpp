#include "voxel_bake.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iostream>
#include <set>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace sy;
void check(bool ok, const std::string& detail) {
    if (!ok) throw std::runtime_error(detail);
}
VoxelModel parse(std::string_view source) {
    VoxelModel model;
    std::string error;
    check(parse_voxel(source, model, error), error);
    return model;
}
SpriteAtlas render(const VoxelModel& model, int count = 8, VoxelMasks* masks = nullptr) {
    SpriteAtlas a;
    std::string error;
    check(bake_voxel(model, count, a, error, masks), error);
    return a;
}
std::pair<double, double> center(SpriteFrame frame) {
    double weight = 0, u = 0, v = 0;
    for (int y = 0; y < frame.height; ++y) for (int x = 0; x < frame.width; ++x) {
        double alpha = frame.pixels[y * frame.width + x] >> 24;
        weight += alpha;
        u += x * alpha;
        v += y * alpha;
    }
    check(weight > 0, "Missing projected model");
    return {u / weight, v / weight};
}
void projection() {
    const std::string head = "SYVOX 1\nname Slope\nsize 5 1 1\nscale 5 64\npaint 1 FFDDBB light\n";
    auto west = render(parse(head + "dot 1 0 0 0\nend"));
    auto east = render(parse(head + "dot 1 4 0 0\nend"));
    auto [u0, v0] = center(sprite_frame(west, 0, 0));
    auto [u1, v1] = center(sprite_frame(east, 0, 0));
    check(u1 > u0 && v1 > v0 && std::abs((u1 - u0) - 2. * (v1 - v0)) < 1.,
          "East direction is not projected 2:1");
    auto [u2, v2] = center(sprite_frame(east, 1, 0));
    check(std::abs(u2 - east.recipe.pivot_x) < .1 && v2 > v1, "Second facing should point down the image");
    check(west.recipe == east.recipe, "Pivot depends on silhouette");
}
void visibility() {
    const std::string solid = "SYVOX 1\nname Hull\nsize 5 5 5\nscale 5 64\npaint 1 A4A4A4 solid\n"
                              "paint 2 FF0000 light\nbox 1 0 0 0 5 5 5\n";
    auto a = render(parse(solid + "end"));
    auto b = render(parse(solid + "dot 2 2 2 2\nend"));
    check(a == b, "Enclosed voxel leaked through the hull");
    std::set<std::uint32_t> colors;
    for (auto pixel : sprite_frame(a, 0, 0).pixels) if (pixel >> 24 == 255) colors.insert(pixel);
    check(colors.size() >= 3, "Top and side faces lost directional lighting");
    const std::string scene = "SYVOX 1\nname Depth\nsize 4 1 2\nscale 5 64\n"
                              "paint 1 FF0000 light\npaint 2 0011EE light\ndot 1 0 0 0\n";
    VoxelMasks near_mask, far_mask;
    auto two = render(parse(scene + "dot 2 2 0 1\nend"), 8, &near_mask);
    auto one = render(parse(scene + "end"), 8, &far_mask);
    auto removed = render(parse(scene + "dot 2 2 0 1\nbox 0 2 0 1 1 1 1\nend"));
    check(removed == one, "Cutaway did not restore the original model");
    auto front = sprite_frame(two, 1, 0), rear = sprite_frame(one, 1, 0);
    int at = (front.pivot_y - 6) * front.width + front.pivot_x;
    check(front.pixels[at] == 0xff0011ee && rear.pixels[at] == 0xffff0000, "Overlap depth or unlit paint failed");
    std::size_t index = front.pixels.size() + at;
    check(near_mask.depth[index] > far_mask.depth[index], "Visible depth should increase toward the viewer");
}
void check_sample() {
    const auto source = sample_voxel_source();
    auto model = parse(source);
    check(model.name == "Tidebug 7", "Missing sample name");
    VoxelMasks masks;
    auto a = render(model, 8, &masks), b = render(model, 16);
    check(a == render(model), "Repeated turntable changed");
    check(a.width == b.width && a.height == b.height && a.recipe.pivot_x == b.recipe.pivot_x &&
          a.recipe.pivot_y == b.recipe.pivot_y, "Mismatch between eight and sixteen directions");
    check(masks.team.size() == a.pixels.size() && masks.depth.size() == a.pixels.size(), "Wrong mask size");
    check(std::find(masks.team.begin(), masks.team.end(), 255) != masks.team.end(), "No opaque team paint");
    for (std::size_t i = 0; i < a.pixels.size(); ++i) {
        auto alpha = a.pixels[i] >> 24;
        check(masks.team[i] <= alpha && bool(masks.depth[i]) == bool(alpha), "Mask / image coverage mismatch");
    }
    std::set<std::vector<std::uint32_t>> unique;
    auto length = std::size_t(b.width) * b.height;
    for (int i = 0; i < 16; ++i) {
        auto first = b.pixels.begin() + length * i;
        unique.emplace(first, first + length);
        for (int y = 0; y < b.height; ++y) for (int x = 0; x < b.width; ++x)
            if (!x || !y || x == b.width - 1 || y == b.height - 1)
                check(first[y * b.width + x] == 0, "Cropped voxel frame");
        if (i % 2 == 0) {
            auto f = sprite_frame(a, i / 2, 0);
            check(std::equal(f.pixels.begin(), f.pixels.end(), first), "Facings disagree across atlas resolutions");
        }
    }
    check(unique.size() == 16, "Repeated direction in asymmetric vehicle");
    std::cout << model.name << "   " << b.width << " x " << b.height << " px   pivot "
              << b.recipe.pivot_x << ", " << b.recipe.pivot_y << "   " << unique.size() << " unique facings\n";
    std::string error;
    const auto unchanged = model.cells;
    for (const auto& bad : {std::string("SYVOX 2\n"), source + "extra\n", source.substr(0, source.size() - 5),
         std::string("SYVOX 1\nsize 33 3 2\nend"), std::string("SYVOX 1\nsize 1 1 1\ndot 3 0 0 0\nend"),
         std::string("SYVOX 1\nsize 1 1 1\nbox 0 0 0 0 2 1 1\nend"),
         std::string("SYVOX 1\npaint 1 xyz000 light\nend"), std::string(530000, 'x')}) {
        check(!parse_voxel(bad, model, error) && !error.empty() && model.cells == unchanged, "Unsafe malformed load");
    }
    auto good = a;
    check(!bake_voxel(model, 12, a, error) && a == good, "Unsupported direction count");
    model.cells[0] = 255;
    check(!bake_voxel(model, 8, a, error) && a == good, "Unknown palette index");
    for (int n = 0; n < 128; ++n) {
        auto dir = fs::temp_directory_path() / ("sy-voxel-" + std::to_string(n));
        if (!fs::create_directory(dir)) continue;
        auto file = dir / "Tidebug 7.syvox";
        auto bank_file = dir / "test.sysprites";
        std::ofstream(file, std::ios::binary) << source;
        check(load_voxel(file, model, error) && model.cells == unchanged, "Cannot reload editable source");
        SpriteBank bank{}, reread{};
        bank[static_cast<unsigned>(Actor::crawler)] = b;
        check(save_sprites(bank_file, bank, error) && load_sprites(bank_file, reread, error) && bank == reread,
              "Cannot load the baked vehicle in an actor slot");
        fs::remove(file);
        fs::remove(bank_file);
        fs::remove(dir);
        return;
    }
    throw std::runtime_error("No temporary test path.");
}
}
int main() {
    try {
        projection();
        visibility();
        check_sample();
        std::cout << "Projection, visibility, materials, masks, atlas and malformed file checks passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
