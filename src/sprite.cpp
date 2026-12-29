#include "sprite.hpp"
#include <algorithm>
#include <bit>
#include <fstream>
#include <cstdlib>
#include <locale>
#include <sstream>
#include <utility>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>
#endif

namespace sy {
namespace fs = std::filesystem;
namespace {

// Persist semantic names. Reordering the native actor values must not silently
// reassign every sprite in an existing project.
constexpr std::pair<Actor, std::string_view> roles[]{
    {Actor::walker, "walker"}, {Actor::crawler, "crawler"}, {Actor::scout, "scout"},
    {Actor::train, "train"}, {Actor::gantry, "gantry"}, {Actor::pump, "pump"},
    {Actor::sentry, "sentry"}, {Actor::breaker, "breaker"}, {Actor::raider, "raider"},
    {Actor::enemy_walker, "enemy_walker"}, {Actor::shed, "shed"}, {Actor::crate, "crate"}
};
static_assert(std::size(roles) == actor_count);
constexpr std::size_t image_pixels = 4u * 1024 * 1024;
constexpr std::size_t bank_pixels = 16u * 1024 * 1024;
constexpr std::size_t source_limit = 32u * 1024 * 1024;

bool fail(std::string& error, std::string reason) {
    error = std::move(reason);
    return false;
}
bool image_bounds(int w, int h) {
    return w >= 1 && h >= 1 && w <= 4096 && h <= 4096 && std::size_t(w) * h <= image_pixels;
}
bool valid_recipe(const SpriteRecipe& s) {
    return (s.directions == 1 || s.directions == 4 || s.directions == 8 ||
            s.directions == 16 || s.directions == 32) &&
           s.frames >= 1 && s.frames <= 64 && s.frame_ticks >= 1 && s.frame_ticks <= 1200 &&
           s.tile_width >= 1 && s.tile_width <= 2048;
}
std::size_t pixel_count(const SpriteAtlas& a) {
    const auto& s = a.recipe;
    if (!valid_recipe(s) || a.width < 1 || a.height < 1 || a.width > 1024 || a.height > 1024 ||
        s.pivot_x < 0 || s.pivot_x >= a.width || s.pivot_y < 0 || s.pivot_y >= a.height ||
        !image_bounds(a.width * s.frames, a.height * s.directions)) return 0;
    return std::size_t(a.width) * a.height * s.frames * s.directions;
}
bool validate_atlas(const SpriteAtlas& a, std::string& error) {
    const auto n = pixel_count(a);
    if (!n || a.pixels.size() != n)
        return fail(error, "Check frame layout, dimensions and pivot coordinates.");
    const auto stride = std::size_t(a.width) * a.height;
    for (std::size_t offset = 0; offset < n; offset += stride) {
        auto first = a.pixels.begin() + offset;
        if (std::none_of(first, first + stride, [](auto v) { return (v >> 24) != 0; }))
            return fail(error, "Transparent frame " + std::to_string(offset / stride + 1) +
                               " would make the actor invisible.");
    }
    return true;
}

// Portable input for 24-bit, uncompressed BMPs. Resolve row padding and
// signed heights here. PNGs and 32-bit BMPs use Windows Imaging Component.
bool bmp24(const fs::path& file, const SpriteRecipe& recipe, SpriteAtlas& result, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    unsigned char header[54]{};
    if (!in.read(reinterpret_cast<char*>(header), sizeof(header))) return fail(error, "Truncated image file.");
    auto word = [&](int pos) { return std::uint32_t(header[pos]) | (std::uint32_t(header[pos + 1]) << 8); };
    auto dword = [&](int pos) { return word(pos) | (word(pos + 2) << 16); };
    if (word(0) != 0x4d42 || dword(14) < 40 || word(26) != 1 || word(28) != 24 || dword(30) ||
        dword(10) < 54 || dword(10) > source_limit)
        return fail(error, "Expected an uncompressed 24-bit BMP.");
    int w = std::bit_cast<std::int32_t>(dword(18));
    int h = std::bit_cast<std::int32_t>(dword(22));
    if (h < -4096 || !image_bounds(w, std::abs(h))) return fail(error, "Invalid bitmap dimensions.");
    bool top_down = h < 0;
    h = std::abs(h);
    std::vector<std::uint32_t> pixels(std::size_t(w) * h);
    std::vector<unsigned char> row((w * 3 + 3) & ~3);
    in.seekg(dword(10));
    for (int y = 0; y < h; ++y) {
        if (!in.read(reinterpret_cast<char*>(row.data()), static_cast<std::streamsize>(row.size())))
            return fail(error, "Incomplete bitmap row.");
        int offset = (top_down ? y : h - 1 - y) * w;
        for (int x = 0; x < w; ++x) {
            auto p = row.data() + 3 * x;
            pixels[offset + x] = 0xff000000u | (p[2] << 16) | (p[1] << 8) | p[0];
        }
    }
    return bake_sprite(pixels, w, h, recipe, result, error);
}

#if defined(_WIN32)
bool decode_wic(const fs::path& file, const SpriteRecipe& recipe, SpriteAtlas& result, std::string& error) {
    using Microsoft::WRL::ComPtr;
    struct Apartment {
        HRESULT status{CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)};
        ~Apartment() { if (SUCCEEDED(status)) CoUninitialize(); }
    } com;
    if (FAILED(com.status) && com.status != RPC_E_CHANGED_MODE) return fail(error, "Could not start the image decoder.");
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICFormatConverter> convert;
    UINT count{}, w{}, h{};
    GUID kind{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetContainerFormat(&kind)) || (kind != GUID_ContainerFormatPng && kind != GUID_ContainerFormatBmp) ||
        FAILED(decoder->GetFrameCount(&count)) || count != 1 || FAILED(decoder->GetFrame(0, &frame)) ||
        FAILED(frame->GetSize(&w, &h)))
        return fail(error, "Choose one PNG or BMP sprite sheet.");
    if (w > 4096 || h > 4096 || !image_bounds(int(w), int(h)))
        return fail(error, "Sheet must fit 4096 px per axis and 4,194,304 pixels total.");
    std::vector<std::uint32_t> pixels(std::size_t(w) * h);
    if (FAILED(factory->CreateFormatConverter(&convert)) ||
        FAILED(convert->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone,
                                   nullptr, 0., WICBitmapPaletteTypeCustom)) ||
        FAILED(convert->CopyPixels(nullptr, 4 * w, 4 * w * h, reinterpret_cast<BYTE*>(pixels.data()))))
        return fail(error, "The sheet could not be decoded as BGRA pixels.");
    return bake_sprite(pixels, int(w), int(h), recipe, result, error);
}
#endif

// The sidecar stores short UTF-8 headers plus exact little-endian BGRA planes.
// Readers verify the declared pixel count before reserving any frame buffer.
bool write_bank(const fs::path& path, const SpriteBank& bank) {
    std::ofstream out(path, std::ios::binary);
    out.imbue(std::locale::classic());
    out << "SYSPRITES 1 " << std::count_if(bank.begin(), bank.end(), [](auto& a) { return a.has_value(); }) << '\n';
    for (auto [kind, tag] : roles) {
        const auto& slot = bank[static_cast<std::size_t>(kind)];
        if (!slot) continue;
        const auto& a = *slot;
        const auto& r = a.recipe;
        out << tag << ' ' << a.width << ' ' << a.height << ' ' << r.directions << ' ' << r.frames << ' '
            << r.frame_ticks << ' ' << r.pivot_x << ' ' << r.pivot_y << ' ' << r.tile_width << '\n';
        if constexpr (std::endian::native == std::endian::little)
            out.write(reinterpret_cast<const char*>(a.pixels.data()), static_cast<std::streamsize>(4 * a.pixels.size()));
        else for (auto pixel : a.pixels) for (int i = 0; i < 4; ++i) out.put(char(pixel >> (8 * i)));
        out.put('\n');
    }
    out << "end\n";
    out.close();
    return out.good();
}
} // namespace

std::string_view sprite_role(Actor kind) noexcept {
    for (auto [actor, name] : roles) if (kind == actor) return name;
    return {};
}
bool bake_sprite(std::span<const std::uint32_t> source, int w, int h, const SpriteRecipe& recipe,
                 SpriteAtlas& result, std::string& error) {
    error.clear();
    if (!valid_recipe(recipe)) return fail(error, "Use 1, 4, 8, 16 or 32 rows and 1 to 64 frames.");
    if (!image_bounds(w, h) || source.size() != std::size_t(w) * h)
        return fail(error, "Sheet dimensions exceed limits or do not match its pixels.");
    if (w % recipe.frames || h % recipe.directions)
        return fail(error, "Sheet width must divide evenly by frame count and height by direction count.");
    SpriteAtlas a{recipe, w / recipe.frames, h / recipe.directions, {}};
    if (a.recipe.pivot_x == -1) a.recipe.pivot_x = a.width / 2;
    if (a.recipe.pivot_y == -1) a.recipe.pivot_y = a.height - 1;
    if (!pixel_count(a)) return fail(error, "Use frames up to 1024 x 1024 and a pivot within one frame.");
    a.pixels.resize(source.size());
    auto out = a.pixels.begin();
    for (int row = 0; row < recipe.directions; ++row)
        for (int col = 0; col < recipe.frames; ++col)
            for (int y = 0; y < a.height; ++y) {
                auto start = source.begin() + (row * a.height + y) * w + col * a.width;
                out = std::copy_n(start, a.width, out);
            }
    if (!validate_atlas(a, error)) return false;
    result = std::move(a);
    return true;
}
bool import_sprite(const fs::path& file, const SpriteRecipe& recipe, SpriteAtlas& result, std::string& error) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (ec || size < 8 || size > source_limit) return fail(error, "Choose an image file up to 32 MB.");
#if defined(_WIN32)
    unsigned char header[30]{};
    std::ifstream input(file, std::ios::binary);
    input.read(reinterpret_cast<char*>(header), sizeof(header));
    if (header[0] == 0x89 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G')
        return decode_wic(file, recipe, result, error);
    if (header[0] == 'B' && header[1] == 'M' && header[28] == 32)
        return decode_wic(file, recipe, result, error);
#endif
    return bmp24(file, recipe, result, error);
}
SpriteFrame sprite_frame(const SpriteAtlas& a, int facing, int tick) noexcept {
    const auto n = pixel_count(a);
    if (!n || n != a.pixels.size()) return {};
    const auto& r = a.recipe;
    int row = (((facing & 7) * r.directions + 4) / 8) % r.directions;
    int frame = std::max(0, tick) / r.frame_ticks % r.frames;
    std::size_t size = std::size_t(a.width) * a.height;
    return {a.width, a.height, r.pivot_x, r.pivot_y, r.tile_width,
            std::span{a.pixels}.subspan((row * r.frames + frame) * size, size)};
}
bool validate_sprites(const SpriteBank& bank, std::string& error) {
    error.clear();
    std::size_t count = 0;
    for (auto& slot : bank) if (slot) {
        if (!validate_atlas(*slot, error)) return false;
        count += slot->pixels.size();
        if (count > bank_pixels) return fail(error, "Sprites exceed the 64 MiB bank limit.");
    }
    return true;
}
bool load_sprites(const fs::path& file, SpriteBank& result, std::string& error) {
    std::ifstream in(file, std::ios::binary);
    char line[256]{};
    if (!in.getline(line, sizeof(line))) return fail(error, "Missing sprite header.");
    std::istringstream header(line);
    header.imbue(std::locale::classic());
    std::string tag;
    int version{}, amount{};
    if (!(header >> tag >> version >> amount) || tag != "SYSPRITES" || version != 1 ||
        amount < 0 || amount > int(actor_count) || !(header >> std::ws).eof())
        return fail(error, "Invalid sprite bank version or actor count.");
    SpriteBank bank{};
    std::size_t total = 0;
    for (int i = 0; i < amount; ++i) {
        if (!in.getline(line, sizeof(line))) return fail(error, "Missing sprite record.");
        std::istringstream record(line);
        record.imbue(std::locale::classic());
        SpriteAtlas a;
        auto& r = a.recipe;
        if (!(record >> tag >> a.width >> a.height >> r.directions >> r.frames >> r.frame_ticks >>
              r.pivot_x >> r.pivot_y >> r.tile_width) || !(record >> std::ws).eof())
            return fail(error, "Malformed sprite recipe.");
        auto role = std::find_if(std::begin(roles), std::end(roles), [&](auto& pair) { return pair.second == tag; });
        if (role == std::end(roles)) return fail(error, "Unknown sprite role.");
        auto& slot = bank[static_cast<std::size_t>(role->first)];
        if (slot) return fail(error, "Duplicate sprite role.");
        auto count = pixel_count(a);
        if (!count || count > bank_pixels - total) return fail(error, "Invalid sprite dimensions or bank limit.");
        total += count;
        a.pixels.resize(count);
        if constexpr (std::endian::native == std::endian::little)
            in.read(reinterpret_cast<char*>(a.pixels.data()), static_cast<std::streamsize>(4 * count));
        else for (auto& pixel : a.pixels)
            for (int j = 0; j < 4; ++j) pixel |= std::uint32_t(in.get()) << (j * 8);
        if (!in || in.get() != '\n') return fail(error, "Truncated sprite pixels.");
        slot = std::move(a);
    }
    if (!in.getline(line, sizeof(line)) || std::string_view(line) != "end" || in.peek() != EOF)
        return fail(error, "Invalid end of sprite bank.");
    if (!validate_sprites(bank, error)) return false;
    result = std::move(bank);
    return true;
}
bool save_sprites(const fs::path& file, const SpriteBank& bank, std::string& error) {
    if (!validate_sprites(bank, error)) return false;
    if (file.filename().empty()) return fail(error, "Choose a sprite bank filename.");
    std::error_code ec;
    auto parent = file.parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);
    if (ec) return fail(error, "Cannot create sprite bank directory.");
    for (int i = 0; i < 64; ++i) {
        const auto stage = parent / (".sy-atlas-" + std::to_string(i));
        if (stage == file || !fs::create_directory(stage, ec)) continue;
        const auto temp = stage / "atlas.sysprites";
        SpriteBank verified;
        bool ok = write_bank(temp, bank) && load_sprites(temp, verified, error) && verified == bank;
        if (ok) { fs::rename(temp, file, ec); ok = !ec; }
        if (!ok) fs::remove(temp, ec);
        fs::remove(stage, ec);
        return ok || fail(error, "Could not verify or replace the sprite bank. " + error);
    }
    return fail(error, "Cannot create a sprite staging directory.");
}
} // namespace sy
