#include "sprite_gpu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using namespace sy;
using Ink = std::uint32_t;
constexpr Ink red = 0xffff0000, green = 0xff00ff00, blue = 0xff0000ff, white = 0xffffffff;
constexpr int width = 13, height = 9; // not divisible by typical row alignment
constexpr GpuRect full{0, 0, width, height};
constexpr GpuRect sub{2, 1, 8, 6};
void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
void near(Ink pixel, Ink expected) {
    for (int shift : {0, 8, 16, 24}) {
        int a = (pixel >> shift) & 255, b = (expected >> shift) & 255;
        check(std::abs(a - b) <= 1, "Colour mismatch. Received " + std::to_string(pixel) +
                                    ", expected " + std::to_string(expected));
    }
}
void exercise() {
    SpriteGpu gpu;
    std::string error;
    GpuSprite uploaded;
    std::vector<Ink> pixels{0x12345678};
    check(!gpu.compose(full, 0, {}, error) && !error.empty(), "Accepted drawing before initialization");
    check(!gpu.upload({}, uploaded, error), "Accepted upload before initialization");
    check(!gpu.initialize(-1, height, GpuBackend::warp, error), "Accepted negative texture size");
    check(!gpu.initialize(4097, height, GpuBackend::warp, error), "Accepted oversized texture");
    check(gpu.initialize(width, height, GpuBackend::warp, error), error);
    check(gpu.is_warp(), "Test must run on the software rasterizer");
    check(!gpu.readback(pixels, error) && pixels == std::vector<Ink>{0x12345678}, "Read before first frame");
    {
        // The GPU copy must still work after all source pixels are released.
        std::array<Ink, 8> colors{blue, blue, red, green, blue, blue, blue, white};
        SpriteAtlas atlas;
        check(bake_sprite(colors, 4, 2, {1, 2, 1}, atlas, error), error);
        check(gpu.upload(sprite_frame(atlas, 0, 1), uploaded, error), error);
    }
    check(uploaded.valid(), "Upload returned an invalid texture");
    check(!gpu.upload({2, 2, 0, 0, 1, {}}, uploaded, error) && uploaded.valid(),
          "A rejected upload must preserve the old texture");
    auto draw = [&](GpuRect viewport, Ink bg, std::span<const GpuDraw> items) {
        check(gpu.compose(viewport, bg, items, error), error);
        check(gpu.readback(pixels, error), error);
        check(pixels.size() == width * height, "Unexpected packed row count");
    };
    constexpr Ink background = 0xff162534;
    constexpr Ink expected[]{red, green, blue, white};
    const std::array commands{GpuDraw{uploaded, {1, 1, 4, 4}}};
    draw(sub, background, commands);
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        Ink wanted = background;
        if (x >= 3 && x < 7 && y >= 2 && y < 6) wanted = expected[(x - 3) / 2 + 2 * ((y - 2) / 2)];
        check(pixels[y * width + x] == wanted, "Viewport offset, nearest sampling or readback pitch");
    }
    const auto first = pixels;
    const std::array cropped{
        GpuDraw{uploaded, {-2, -2, 4, 4}},
        GpuDraw{uploaded, {6, 4, 4, 4}},
        GpuDraw{uploaded, {std::numeric_limits<int>::max(), 0, 20, 20}}
    };
    draw(sub, 0, cropped);
    for (int y = 0; y < height; ++y) for (int x = 0; x < width; ++x) {
        auto chosen = Ink{0};
        if (x >= 2 && x < 4 && y >= 1 && y < 3) chosen = white;
        if (x >= 8 && x < 10 && y >= 5 && y < 7) chosen = red;
        check(pixels[y * width + x] == chosen, "Viewport clip or out-of-bounds sprite");
    }
    auto solid = [&](Ink value) {
        GpuSprite t;
        check(gpu.upload({1, 1, 0, 0, 1, {&value, 1}}, t, error), error);
        return t;
    };
    const GpuDraw red_half{solid(0x80ff0000), full}, blue_half{solid(0x800000ff), full};
    const GpuDraw invisible{solid(0x00ff00ff), full};
    draw(full, blue, std::array{red_half, invisible});
    for (auto pixel : pixels) near(pixel, 0xff80007f);
    draw(full, 0, std::array{blue_half, red_half});
    for (auto pixel : pixels) near(pixel, 0xc0aa0055);
    draw(full, 0, std::array{red_half, blue_half});
    for (auto pixel : pixels) near(pixel, 0xc05500aa);
    draw(full, 0x8040b166, {});
    for (auto pixel : pixels) near(pixel, 0x8040b166);
    draw(sub, background, commands);
    check(pixels == first, "Draw results changed when commands were repeated");
    check(!gpu.compose({1, 0, width, height}, 0, {}, error), "Invalid viewport accepted");
    check(!gpu.compose(full, 0, std::array{GpuDraw{uploaded, {1, 0, 0, 2}}}, error), "Zero-width command accepted");
    check(!gpu.compose(full, 0, std::array{red_half, GpuDraw{}}, error), "Missing texture accepted");
    check(gpu.readback(pixels, error) && pixels == first, "Partial failed draw changed the prior frame");
    check(gpu.initialize(1, 1, GpuBackend::warp, error), error);
    check(!gpu.compose({0, 0, 1, 1}, white, commands, error), "Old device texture was accepted");
    check(gpu.compose({0, 0, 1, 1}, green, {}, error), error);
    check(gpu.readback(pixels, error) && pixels == std::vector<Ink>{green}, "Resized output");
}
} // namespace

int main() {
    try {
        exercise();
        std::cout << "D3D11 WARP passed upload, placement, sampling, clipping, alpha, layering and readback.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "D3D11 sprite test failed. " << e.what() << '\n';
        return 1;
    }
}
