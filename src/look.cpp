#include "look.hpp"

#include <charconv>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>

namespace sy {
namespace fs = std::filesystem;
namespace {
constexpr std::string_view styles[]{"harbour", "plain", "desert", "alpine"};
struct Level { const char* key; int SceneLook::*field; };
struct Color { const char* key; std::uint32_t SceneLook::*field; };
constexpr Level levels[]{
    {"ambient", &SceneLook::ambient}, {"saturation", &SceneLook::saturation},
    {"rain", &SceneLook::rain}, {"fog", &SceneLook::fog}, {"lamp_glow", &SceneLook::lamp_glow}
};
constexpr Color colors[]{
    {"tint", &SceneLook::tint}, {"shadows", &SceneLook::shadows}, {"soil", &SceneLook::soil},
    {"grass", &SceneLook::grass}, {"road", &SceneLook::road}, {"concrete", &SceneLook::concrete},
    {"water", &SceneLook::water}, {"haze", &SceneLook::haze}, {"lamp", &SceneLook::lamp}
};
bool fail(std::string& error, std::string detail) {
    error = std::move(detail);
    return false;
}
} // namespace

SceneLook look_preset(LookPreset preset) noexcept {
    switch (preset) {
    case LookPreset::sunlit_quarry:
        return {142, 110, 0, 55, 25,
                0xfff0d9, 0x382936, 0x9e7b52, 0x777343, 0x777273, 0x998f82,
                0x4f8785, 0xefbd85, 0xf79f5a};
    case LookPreset::cold_dusk:
        return {101, 80, 35, 155, 161,
                0xbecfff, 0x131338, 0x4a5060, 0x324b50, 0x515875, 0x9499ac,
                0x43537a, 0x7c87ce, 0x68daff};
    case LookPreset::neutral_plain:
        return {114, 107, 0, 65, 43,
                0xfffcea, 0x233335, 0x968263, 0x72814c, 0x797571, 0x98958b,
                0x3b7984, 0xbec8a9, 0xffca68, WorldStyle::plain};
    case LookPreset::desert_mesa:
        return {110, 114, 0, 56, 24,
                0xfff3e0, 0x482939, 0xc79b6a, 0xa48549, 0x816b5e, 0xb39f82,
                0x488f91, 0xeca865, 0xffca7a, WorldStyle::desert};
    case LookPreset::alpine_pass:
        return {108, 94, 42, 82, 69,
                0xdeeaff, 0x19304b, 0xb0bac2, 0x608681, 0x636b76, 0x8e9395,
                0x347088, 0xa5c2d5, 0xffb348, WorldStyle::alpine};
    default: return {};
    }
}
bool validate_look(const SceneLook& p, std::string& error) {
    error.clear();
    if (static_cast<unsigned>(p.style) >= std::size(styles))
        return fail(error, "Choose harbour, plain, desert or alpine scenery.");
    for (auto [key, field] : levels) {
        int n = p.*field;
        if (n < 0 || n > 200) return fail(error, std::string(key) + " must be 0 to 200 percent.");
    }
    for (auto [key, field] : colors)
        if (p.*field > 0xffffff) return fail(error, std::string(key) + " needs an RGB colour.");
    return true;
}
bool load_look(const fs::path& path, SceneLook& result, std::string& error) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    auto bytes = file.tellg();
    if (bytes <= 0 || bytes > 4096) return fail(error, "Choose a non-empty .sylook up to 4096 bytes.");
    std::string data(static_cast<std::size_t>(bytes), 0);
    if (!file.seekg(0).read(data.data(), static_cast<std::streamsize>(bytes)))
        return fail(error, "Could not read the scene look.");
    if (data.starts_with("\xef\xbb\xbf")) data.erase(0, 3);
    std::istringstream in(std::move(data));
    in.imbue(std::locale::classic());
    SceneLook staged;
    std::string tag;
    int version{};
    if (!(in >> tag >> version) || tag != "SYLOOK" || (version != 1 && version != 2))
        return fail(error, "Expected SYLOOK 1 or SYLOOK 2.");
    if (version == 2) {
        std::string name;
        if (!(in >> tag >> name) || tag != "style")
            return fail(error, "Expected a scenery style.");
        std::size_t i{};
        while (i < std::size(styles) && styles[i] != name) ++i;
        if (i == std::size(styles)) return fail(error, "Unknown scenery style.");
        staged.style = static_cast<WorldStyle>(i);
    }
    for (auto [key, field] : levels)
        if (!(in >> tag >> staged.*field) || tag != key)
            return fail(error, "Expected a whole percentage for " + std::string(key) + ".");
    for (auto [key, field] : colors) {
        std::string value;
        if (!(in >> tag >> value) || tag != key || value.size() != 6)
            return fail(error, "Expected six RGB digits for " + std::string(key) + ".");
        auto end = value.data() + value.size();
        auto r = std::from_chars(value.data(), end, staged.*field, 16);
        if (r.ec != std::errc{} || r.ptr != end) return fail(error, "Invalid colour for " + tag + ".");
    }
    if (!(in >> tag) || tag != "end" || !(in >> std::ws).eof()) return fail(error, "Expected end of scene look.");
    if (!validate_look(staged, error)) return false;
    result = staged;
    return true;
}
bool save_look(const fs::path& path, const SceneLook& p, std::string& error) {
    if (!validate_look(p, error)) return false;
    if (path.filename().empty()) return fail(error, "Choose a .sylook file.");
    const auto parent = path.parent_path();
    std::error_code ec;
    if (!parent.empty()) fs::create_directories(parent, ec);
    if (ec) return fail(error, "Cannot create the look directory.");
    for (int i = 0; i < 64; ++i) {
        const auto folder = parent / (".sy-look-" + std::to_string(i));
        if (folder == path || !fs::create_directory(folder, ec)) continue;
        auto staged = folder / "scene.sylook";
        std::ofstream out(staged, std::ios::binary);
        out.imbue(std::locale::classic());
        if (p.style == WorldStyle::harbour) out << "SYLOOK 1\n";
        else out << "SYLOOK 2\nstyle " << styles[static_cast<unsigned>(p.style)] << '\n';
        for (auto [key, field] : levels) out << key << ' ' << p.*field << '\n';
        out << std::hex << std::setfill('0') << std::uppercase;
        for (auto [key, field] : colors) out << key << ' ' << std::setw(6) << p.*field << '\n';
        out << "end\n";
        out.close();
        SceneLook checked;
        bool ok = out.good() && load_look(staged, checked, error) && p == checked;
        if (ok) { fs::rename(staged, path, ec); ok = !ec; }
        if (!ok) fs::remove(staged, ec);
        fs::remove(folder, ec);
        return ok || fail(error, "Could not verify or replace the scene look. " + error);
    }
    return fail(error, "Cannot create a staging directory for the scene look.");
}
} // namespace sy
