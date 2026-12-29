#include "sprite.hpp"

#include <array>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace sy;
void check(bool ok, const char* text) {
    if (!ok) throw std::runtime_error(text);
}
struct Temp {
    fs::path dir;
    Temp() {
        for (int i = 0; i < 100; ++i) {
            auto path = fs::temp_directory_path() / ("sy-sprite-" + std::to_string(i));
            if (fs::create_directory(path)) { dir = path; return; }
        }
        throw std::runtime_error("No temporary directory available.");
    }
    ~Temp() {
        std::error_code ec;
        for (auto* name : {"art.png", "art.bmp", "test.sysprites", "copy.sysprites"}) fs::remove(dir / name, ec);
        fs::remove(dir, ec);
    }
};
std::string bytes(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    check(file.good(), "Cannot read fixture");
    return {std::istreambuf_iterator<char>(file), {}};
}

void exercise() {
    Temp tmp;
    std::string error;
    SpriteAtlas sheet;
    std::array<std::uint32_t, 64> src{};
    for (std::size_t i = 0; i < src.size(); ++i) src[i] = 0xab000000u + std::uint32_t(i);
    // Four pixels across: two independent 2 x 2 frames. Eight facing rows.
    check(bake_sprite(src, 4, 16, {8, 2, 5}, sheet, error), "Cannot split sheet");
    auto frame = sprite_frame(sheet, 3, 5);
    check(frame.width == 2 && frame.height == 2 && frame.pivot_x == 1 && frame.pivot_y == 1, "Frame geometry");
    check(frame.pixels.size() == 4 && frame.pixels[0] == src[26] && frame.pixels[1] == src[27] &&
          frame.pixels[2] == src[30] && frame.pixels[3] == src[31], "Row/column frame slicing");
    check(sprite_frame(sheet, 3, 4).pixels[0] == src[24], "Early frame advance");
    check(sprite_frame(sheet, 11, 10).pixels[0] == src[24], "Direction and animation loop");
    check(sprite_frame(sheet, -1, 0).pixels[0] == src[56], "Direction wrap");
    auto prior = sheet;
    for (SpriteRecipe s : {SpriteRecipe{0}, SpriteRecipe{5}, SpriteRecipe{8, 3}, SpriteRecipe{8, 2, 0},
                           SpriteRecipe{8, 2, 1, 2, 0}, SpriteRecipe{8, 2, 3, 1, 1, 0}}) {
        check(!bake_sprite(src, 4, 16, s, sheet, error) && !error.empty() && prior == sheet, "Invalid recipe accepted");
    }
    std::array<std::uint32_t, 64> clear{};
    check(!bake_sprite(clear, 4, 16, {}, sheet, error), "Invisible image accepted");
    check(!bake_sprite(src, 4096, 4096, {}, sheet, error), "Invalid sheet accepted");
    check(sprite_frame({}, 0, 0).pixels.empty(), "Invalid frame access");
    SpriteBank bank{};
    bank[static_cast<std::size_t>(Actor::walker)] = sheet;
    check(sprite_role(Actor::walker) == "walker" && sprite_role(Actor::enemy_walker) == "enemy_walker", "Actor role");

    // Bottom-up, two 24-bit pixels per row, with padding. Top left is red.
    unsigned char bmp[70]{};
    bmp[0] = 'B'; bmp[1] = 'M'; bmp[2] = 70; bmp[10] = 54; bmp[14] = 40;
    bmp[18] = 2; bmp[22] = 2; bmp[26] = 1; bmp[28] = 24;
    bmp[54] = 255; bmp[64] = 255; bmp[66] = 255;
    const auto bitmap = tmp.dir / "art.bmp";
    std::ofstream(bitmap, std::ios::binary).write(reinterpret_cast<const char*>(bmp), sizeof(bmp));
    check(import_sprite(bitmap, {}, sheet, error) && sheet.pixels[0] == 0xffff0000 &&
          sheet.pixels[1] == 0xff00ff00 && sheet.pixels[2] == 0xff0000ff, "BMP decoding");
    bank[static_cast<std::size_t>(Actor::sentry)] = sheet;
    std::ofstream(bitmap, std::ios::binary).write(reinterpret_cast<const char*>(bmp), 57);
    check(!import_sprite(bitmap, {}, sheet, error), "Truncated BMP accepted");
#ifdef _WIN32
    // Original two-pixel PNG fixture. Opaque red followed by half-transparent green.
    constexpr unsigned char png[]{
        137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,1,8,6,0,0,0,244,34,127,138,
        0,0,0,20,73,68,65,84,120,1,1,9,0,246,255,0,255,0,0,255,0,255,0,128,16,121,3,126,54,160,
        104,96,0,0,0,0,73,69,78,68,174,66,96,130
    };
    const auto image = tmp.dir / "art.png";
    std::ofstream(image, std::ios::binary).write(reinterpret_cast<const char*>(png), sizeof(png));
    check(import_sprite(image, {}, sheet, error) && sheet.pixels[0] == 0xffff0000 &&
          sheet.pixels[1] == 0x8000ff00, "PNG alpha decoding");
    bank[static_cast<std::size_t>(Actor::gantry)] = sheet;
#endif
    const auto file = tmp.dir / "test.sysprites", copy = tmp.dir / "copy.sysprites";
    check(save_sprites(file, bank, error), "Cannot save sprite bank");
    SpriteBank result{};
    check(load_sprites(file, result, error) && result == bank, "Sprite package changed in transit");
    check(save_sprites(copy, result, error), "Cannot save copy");
    auto good = bytes(file);
    check(good == bytes(copy), "Sprite package was not reproducible");
    auto bad = bank;
    bad[0]->recipe.frame_ticks = 0;
    check(!save_sprites(file, bad, error) && bytes(file) == good, "Invalid save replaced intact bank");
    for (const auto& broken : {good.substr(0, good.size() / 2), good + "extra", std::string("SYSPRITES 42 0\n"),
        std::string("SYSPRITES 1 1\nwalker 1024 1024 32 32 1 0 0 32\n"), std::string("SYSPRITES 1 1000000\n")}) {
        std::ofstream(file, std::ios::binary) << broken;
        check(!load_sprites(file, result, error) && result == bank, "Malformed load damaged active sprite bank");
    }
}
}
int main() {
    try {
        exercise();
        std::cout << "Sprite imports, pixel layout, pivots, facing, animation and packaging checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
