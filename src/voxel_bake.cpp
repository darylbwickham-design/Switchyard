#include "voxel_bake.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>
#include <utility>

namespace sy {

std::string sample_voxel_source() {
    return R"vox(SYVOX 1
# Tidebug 7, an amphibious survey rig. A mast leans over its port track.
# Width, depth and height in voxels. Positive X is the nose, Z points up.
name "Tidebug 7"
size 24 16 18
# Pixels per voxel, then pixels per full ground tile.
scale 4 60
# Paint ID, RGB hex, material. Paint 0 carves air.
paint 1 182630 solid
paint 2 36434B solid
paint 3 69747B solid
paint 4 AAC1BE solid
paint 5 258B83 team
paint 6 6ECBB1 team
paint 7 DC8538 solid
paint 8 FFC95B solid
paint 9 DCE0CA solid
paint 10 243E54 solid
paint 11 FFE6A6 light
paint 12 FF6131 light
paint 13 4694A9 solid
paint 14 13202A solid

# A box specifies paint ID, X Y Z and three positive extents.
# Components overlap in drawing order. Each dot is a single voxel.
# Twin tread housings with clipped ends and steel roller bands.
box 1 3 1 0 17 4 5
box 1 3 11 0 17 4 5
box 1 2 1 1 19 4 3
box 1 2 11 1 19 4 3
box 3 4 1 1 15 1 3
box 3 4 14 1 15 1 3
box 2 5 1 1 3 1 3
box 2 10 1 1 3 1 3
box 2 15 1 1 3 1 3
box 2 5 14 1 3 1 3
box 2 10 14 1 3 1 3
box 2 15 14 1 3 1 3
dot 4 6 1 2
dot 4 11 1 2
dot 4 16 1 2
dot 4 6 14 2
dot 4 11 14 2
dot 4 16 14 2
box 2 2 3 3 19 10 3
box 7 2 1 5 19 14 2
box 5 4 1 5 9 14 2
box 6 4 1 6 1 14 1
box 6 6 1 6 1 14 1
box 2 21 3 4 2 10 2
box 8 21 4 6 1 8 1
box 11 21 3 6 1 2 1
box 11 21 11 6 1 2 1
box 12 1 2 5 1 2 1
box 12 1 12 5 1 2 1

# Starboard cab, stepped windscreens, two roof beacon strips.
box 7 11 5 7 9 8 3
box 8 12 5 8 7 8 2
box 10 12 5 9 7 8 3
box 13 18 6 10 1 6 2
box 13 14 5 10 3 8 2
box 7 15 5 9 1 8 3
box 7 18 9 9 1 1 3
box 9 12 5 12 7 8 1
box 5 13 6 13 4 5 1
box 8 17 6 13 1 5 1
dot 11 17 6 14
dot 11 17 10 14

# Slatted engine radiator and rear service ladder.
box 3 3 5 7 7 8 2
box 1 3 6 9 7 6 1
box 3 4 6 9 1 6 1
box 3 6 6 9 1 6 1
box 3 8 6 9 1 6 1
box 4 2 8 6 1 1 4
box 4 2 11 6 1 1 4
box 4 2 9 7 1 2 1
box 4 2 9 9 1 2 1

# Rotating hydrophone boom, offset hard port.
box 5 5 2 7 5 3 3
box 3 6 2 10 3 3 2
box 4 7 3 12 1 1 4
box 2 5 2 15 9 3 1
box 8 6 2 16 7 3 1
box 14 12 1 14 3 3 3
box 13 14 1 15 1 3 1
dot 12 7 3 17
end
)vox";
}

namespace {
constexpr std::size_t source_limit = 512u * 1024;
bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}
bool valid_size(int x, int y, int z) {
    return x > 0 && x <= 32 && y > 0 && y <= 32 && z > 0 && z <= 24;
}
int index(const VoxelModel& model, int x, int y, int z) {
    return (z * model.depth + y) * model.width + x;
}
} // namespace

bool validate_voxel(const VoxelModel& model, std::string& error) {
    error.clear();
    if (model.name.empty() || model.name.size() > 96 || model.name.find_first_not_of(' ') == std::string::npos ||
        std::any_of(model.name.begin(), model.name.end(), [](unsigned char c) { return c < 32 || c == 127; }))
        return fail(error, "Give the model a name of 1 to 96 bytes.");
    if (!valid_size(model.width, model.depth, model.height) ||
        model.cells.size() != std::size_t(model.width) * model.depth * model.height)
        return fail(error, "Use up to 32 x 32 x 24 cells.");
    if (model.pixels_per_voxel < 1 || model.pixels_per_voxel > 5 ||
        model.tile_width < 1 || model.tile_width > 2048)
        return fail(error, "Use 1 to 5 pixels per voxel and a tile width of 1 to 2048.");
    if (model.palette[0].defined) return fail(error, "Paint zero is reserved for air.");
    for (const auto& paint : model.palette)
        if (paint.rgb > 0xffffff || unsigned(paint.finish) > unsigned(VoxelFinish::light))
            return fail(error, "Invalid paint colour or material.");
    bool visible = false;
    for (auto id : model.cells) if (id) {
        if (id >= model.palette.size() || !model.palette[id].defined) return fail(error, "Undefined voxel paint.");
        visible = true;
    }
    return visible || fail(error, "The model has no solid voxels.");
}

bool parse_voxel(std::string_view source, VoxelModel& output, std::string& error) {
    if (source.size() > source_limit) return fail(error, "Voxel file exceeds 512 KiB.");
    if (source.starts_with("\xef\xbb\xbf")) source.remove_prefix(3);
    VoxelModel m;
    bool header = false, done = false, scale = false, named = false;
    int line = 0, painted = 0;
    auto reject = [&](std::string message) {
        return fail(error, "Voxel line " + std::to_string(line) + " - " + message);
    };
    while (!source.empty()) {
        ++line;
        auto end = source.find('\n');
        auto s = source.substr(0, end);
        source.remove_prefix(end == source.npos ? source.size() : end + 1);
        if (s.size() > 512 || s.find('\0') != s.npos) return reject("Invalid or oversized line.");
        std::istringstream in{std::string(s)};
        in.imbue(std::locale::classic());
        std::string tag;
        if (!(in >> tag) || tag[0] == '#') continue;
        if (done) return reject("Unexpected entry after end.");
        if (!header) {
            int version{};
            if (tag != "SYVOX" || !(in >> version) || version != 1) return reject("Expected SYVOX 1.");
            header = true;
        } else if (tag == "name") {
            if (named || !(in >> std::quoted(m.name))) return reject("Expected one model name.");
            named = true;
        } else if (tag == "size") {
            if (!m.cells.empty() || !(in >> m.width >> m.depth >> m.height) ||
                !valid_size(m.width, m.depth, m.height)) return reject("Declare one size up to 32 x 32 x 24.");
            m.cells.resize(std::size_t(m.width) * m.depth * m.height);
        } else if (tag == "scale") {
            if (scale || !(in >> m.pixels_per_voxel >> m.tile_width)) return reject("Expected one pair of scale values.");
            scale = true;
        } else if (tag == "paint") {
            int id{};
            std::string rgb, type;
            if (!(in >> id >> rgb >> type) || id < 1 || id >= int(m.palette.size()) ||
                m.palette[id].defined || rgb.size() != 6) return reject("Use a unique paint ID 1 to 63 and RRGGBB.");
            auto& p = m.palette[id];
            auto parsed = std::from_chars(rgb.data(), rgb.data() + rgb.size(), p.rgb, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != rgb.data() + rgb.size()) return reject("Invalid paint colour.");
            if (type == "team") p.finish = VoxelFinish::team;
            else if (type == "light") p.finish = VoxelFinish::light;
            else if (type != "solid") return reject("Use solid, team or light.");
            p.defined = true;
        } else if (tag == "box" || tag == "dot") {
            int id{}, x{}, y{}, z{}, w{1}, d{1}, h{1};
            if (!(in >> id >> x >> y >> z) || (tag == "box" && !(in >> w >> d >> h)))
                return reject("Use a paint ID, integer coordinates and dimensions for a box.");
            if (id < 0 || id >= int(m.palette.size()) || (id && !m.palette[id].defined))
                return reject("Define the paint before using it.");
            if (x < 0 || y < 0 || z < 0 || !valid_size(w, d, h) ||
                x > m.width - w || y > m.depth - d || z > m.height - h) return reject("Voxel outside the declared size.");
            painted += w * d * h;
            if (painted > 2'000'000) return reject("Too many voxel edits in this source.");
            for (int k = z; k < z + h; ++k) for (int j = y; j < y + d; ++j)
                std::fill_n(m.cells.begin() + index(m, x, j, k), w, static_cast<std::uint8_t>(id));
        } else if (tag == "end") done = true;
        else return reject("Unknown command.");
        if (!(in >> std::ws).eof()) return reject("Unexpected trailing fields.");
    }
    if (!done) return fail(error, "Missing end of voxel source.");
    if (!validate_voxel(m, error)) return false;
    output = std::move(m);
    return true;
}
bool load_voxel(const std::filesystem::path& file, VoxelModel& output, std::string& error) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    auto length = in.tellg();
    if (length <= 0 || length > static_cast<std::streamoff>(source_limit))
        return fail(error, "Choose a non-empty .syvox file up to 512 KiB.");
    std::string bytes(static_cast<std::size_t>(length), 0);
    if (!in.seekg(0).read(bytes.data(), static_cast<std::streamsize>(length))) return fail(error, "Cannot read voxel source.");
    return parse_voxel(bytes, output, error);
}

namespace {
// The camera's horizontal, vertical and depth vectors form an orthonormal
// basis. A ground step along east or south projects with a 2:1 slope at
// heading zero. +Z always points up the image.
constexpr double q = .7071067811865475244;
constexpr double altitude = .86602540378443864676;
constexpr double c22 = .9238795325112867561, s22 = .38268343236508977173;
constexpr double cosine[16]{1, c22, q, s22, 0, -s22, -q, -c22, -1, -c22, -q, -s22, 0, s22, q, c22};
constexpr int samples = 2;

struct Point {
    double x{}, y{}, depth{};
    Point operator+(Point p) const noexcept { return {x + p.x, y + p.y, depth + p.depth}; }
    Point operator*(double scale) const noexcept { return {x * scale, y * scale, depth * scale}; }
};
struct Sample {
    double depth{-std::numeric_limits<double>::infinity()};
    std::uint32_t rgb{};
    bool team{};
};
struct FrameGeometry {
    int width, height, x, y;
    double far, near_distance;
};
FrameGeometry geometry(const VoxelModel& m) {
    // Bound the entire turntable, never a single image. Every frame has the
    // same ground origin even if its forward boom changes the silhouette.
    const double radius = .5 * std::hypot(m.width, m.depth);
    int rx = int(std::ceil(radius * m.pixels_per_voxel)) + 2;
    int ry = int(std::ceil(.5 * radius * m.pixels_per_voxel)) + 2;
    int up = int(std::ceil((.5 * radius + altitude * m.height) * m.pixels_per_voxel)) + 2;
    return {2 * rx + 1, up + ry + 1, rx, up, -altitude * radius, altitude * radius + .5 * m.height};
}
std::uint32_t shade(VoxelPaint paint, double illumination) {
    if (paint.finish == VoxelFinish::light) return paint.rgb;
    auto component = [&](unsigned shift) {
        double value = ((paint.rgb >> shift) & 255) * illumination;
        return std::min(255u, static_cast<unsigned>(value + .5)) << shift;
    };
    return component(16) | component(8) | component(0);
}
void face(std::vector<Sample>& surface, int w, int h, Point origin, Point a, Point b,
          std::uint32_t rgb, bool team) {
    double determinant = a.x * b.y - b.x * a.y;
    if (std::abs(determinant) < 1e-10) return;
    const double inv = 1. / determinant;
    Point end_a = origin + a, end_b = origin + b, opposite = end_a + b;
    int x0 = std::max(0, int(std::floor(std::min({origin.x, end_a.x, end_b.x, opposite.x}))));
    int y0 = std::max(0, int(std::floor(std::min({origin.y, end_a.y, end_b.y, opposite.y}))));
    int x1 = std::min(w, int(std::ceil(std::max({origin.x, end_a.x, end_b.x, opposite.x}))));
    int y1 = std::min(h, int(std::ceil(std::max({origin.y, end_a.y, end_b.y, opposite.y}))));
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        double dx = x + .5 - origin.x, dy = y + .5 - origin.y;
        double u = (dx * b.y - dy * b.x) * inv;
        double v = (dy * a.x - dx * a.y) * inv;
        if (u < -1e-9 || v < -1e-9 || u > 1. + 1e-9 || v > 1. + 1e-9) continue;
        double depth = origin.depth + u * a.depth + v * b.depth;
        auto& sample = surface[y * w + x];
        if (depth > sample.depth) sample = {depth, rgb, team};
    }
}

void direction(const VoxelModel& m, const FrameGeometry& g, int angle, std::span<std::uint32_t> pixels,
               VoxelMasks* masks, std::size_t offset) {
    const double c = cosine[angle], s = cosine[(angle + 12) % 16];
    const double k = samples * m.pixels_per_voxel;
    Point axis[]{
        {(c - s) * q * k, (c + s) * q * .5 * k, (c + s) * q * altitude},
        {-(c + s) * q * k, (c - s) * q * .5 * k, (c - s) * q * altitude},
        {0., -altitude * k, .5}
    };
    double toward_light[]{-.35 * c + .45 * s, .35 * s + .45 * c, .82};
    const int w = g.width * samples, h = g.height * samples;
    std::vector<Sample> surface(std::size_t(w) * h);
    const Point pivot{(g.x + .5) * samples, (g.y + .5) * samples, 0.};
    for (int z = 0; z < m.height; ++z) for (int y = 0; y < m.depth; ++y) for (int x = 0; x < m.width; ++x) {
        auto id = m.cells[index(m, x, y, z)];
        if (!id) continue;
        const auto& paint = m.palette[id];
        auto base = pivot + axis[0] * (x - m.width * .5) + axis[1] * (y - m.depth * .5) + axis[2] * z;
        for (int i = 0; i < 3; ++i) {
            if (std::abs(axis[i].depth) < 1e-10) continue;
            int sign = axis[i].depth > 0. ? 1 : -1;
            int neighbor[]{x, y, z};
            neighbor[i] += sign;
            int u = neighbor[0], v = neighbor[1], t = neighbor[2];
            if (u >= 0 && u < m.width && v >= 0 && v < m.depth && t >= 0 && t < m.height &&
                m.cells[index(m, u, v, t)]) continue;
            auto p = sign > 0 ? base + axis[i] : base;
            auto rgb = shade(paint, .54 + .6 * std::max(0., sign * toward_light[i]));
            face(surface, w, h, p, axis[(i + 1) % 3], axis[(i + 2) % 3], rgb, paint.finish == VoxelFinish::team);
        }
    }
    for (int y = 0; y < g.height; ++y) for (int x = 0; x < g.width; ++x) {
        unsigned count = 0, team = 0, red = 0, green = 0, blue = 0;
        double closest = g.far;
        for (int sy = 0; sy < samples; ++sy) for (int sx = 0; sx < samples; ++sx) {
            const auto& sample = surface[(y * samples + sy) * w + x * samples + sx];
            if (!std::isfinite(sample.depth)) continue;
            ++count;
            if (sample.team) ++team;
            red += sample.rgb >> 16;
            green += (sample.rgb >> 8) & 255;
            blue += sample.rgb & 255;
            closest = std::max(closest, sample.depth);
        }
        if (!count) continue;
        auto coverage = [](unsigned n) {
            constexpr unsigned total = samples * samples;
            return (n * 255u + total / 2) / total;
        };
        int i = y * g.width + x;
        pixels[i] = (coverage(count) << 24) | ((red / count) << 16) | ((green / count) << 8) | (blue / count);
        if (masks) {
            masks->team[offset + i] = static_cast<std::uint8_t>(coverage(team));
            double t = std::clamp((closest - g.far) / (g.near_distance - g.far), 0., 1.);
            masks->depth[offset + i] = static_cast<std::uint8_t>(1 + std::round(t * 254.));
        }
    }
}
} // namespace

bool bake_voxel(const VoxelModel& m, int directions, SpriteAtlas& output, std::string& error, VoxelMasks* masks) {
    if (!validate_voxel(m, error)) return false;
    if (directions != 8 && directions != 16) return fail(error, "Choose 8 or 16 directions.");
    const auto g = geometry(m);
    const std::size_t stride = std::size_t(g.width) * g.height;
    std::vector<std::uint32_t> pixels(stride * directions);
    VoxelMasks layers;
    if (masks) {
        layers.team.resize(pixels.size());
        layers.depth.resize(pixels.size());
    }
    for (int i = 0; i < directions; ++i) {
        std::size_t offset = i * stride;
        direction(m, g, 16 * i / directions, std::span(pixels).subspan(offset, stride),
                  masks ? &layers : nullptr, offset);
    }
    SpriteRecipe recipe{directions, 1, 1, g.x, g.y, m.tile_width};
    if (!bake_sprite(pixels, g.width, g.height * directions, recipe, output, error)) return false;
    if (masks) *masks = std::move(layers);
    return true;
}
} // namespace sy
