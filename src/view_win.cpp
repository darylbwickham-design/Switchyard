#include "view_win.hpp"
#include "landscape.hpp"
#include <algorithm>
#include <cmath>
#include <utility>

namespace sy {
namespace {

// Tiny opaque pixel-art rasterizer. The buffer is in top-down Windows DIB order.
// Drawing into a one-pixel viewport also gives us exact sprite hit testing.
using Ink = std::uint32_t;
constexpr Ink shadow = 0x101a22, edge = 0x182837, amber = 0xffbe59, mint = 0x7dffca,
              scarlet = 0xff6551, cyan = 0x8edaff, pearl = 0xffefbd;
struct Point { int x{}, y{}; };
int rnd(double u) { return static_cast<int>(std::floor(u + .5)); }

std::uint32_t hash(std::uint32_t v) {
    v ^= v >> 16;
    v *= 0x7feb352d;
    v ^= v >> 15;
    v *= 0x846ca68b;
    return v ^ (v >> 16);
}
Ink shade(Ink ink, int d) {
    const auto adjust = [d](Ink v) { return std::clamp(static_cast<int>(v & 255) + d, 0, 255); };
    return (adjust(ink >> 16) << 16) | (adjust(ink >> 8) << 8) | adjust(ink);
}
Ink blend(Ink a, Ink b, unsigned opacity) {
    constexpr unsigned rb = 0xff00ff, g = 0x00ff00;
    const auto inv = 256u - opacity;
    return ((((a & rb) * inv + (b & rb) * opacity) >> 8) & rb)
         | ((((a & g) * inv + (b & g) * opacity) >> 8) & g);
}
struct Canvas {
    int w, h;
    std::vector<Ink> pixels;
    SceneLook look{};
    std::uint32_t brush_id{}, hit{};
    int light(int power) const { return std::clamp(power * look.lamp_glow / 100, 0, 256); }
    explicit Canvas(int width, int height)
        : w(width), h(height), pixels(static_cast<std::size_t>(w) * h) {}

    void span(int x, int r, int y, Ink c, unsigned a = 256) {
        if (y < 0 || y >= h) return;
        x = std::max(x, 0);
        r = std::min(r, w - 1);
        if (x > r) return;
        hit = brush_id;
        auto* p = pixels.data() + y * w;
        if (a == 256) std::fill(p + x, p + r + 1, c);
        else for (; x <= r; ++x) p[x] = blend(p[x], c, a);
    }
    void dot(int x, int y, Ink c, unsigned a = 256) {
        if (x < 0 || y < 0 || x >= w || y >= h) return;
        hit = brush_id;
        auto& p = pixels[y * w + x];
        p = a == 256 ? c : blend(p, c, a);
    }
    void rect(int x, int y, int width, int height, Ink c, unsigned a = 256) {
        for (int i = std::max(y, 0); i < std::min(h, y + height); ++i)
            span(x, x + width - 1, i, c, a);
    }
    void line(Point p, Point q, Ink c, unsigned a = 256, int thickness = 1) {
        int dx = std::abs(q.x - p.x), sx = p.x < q.x ? 1 : -1;
        int dy = -std::abs(q.y - p.y), sy = p.y < q.y ? 1 : -1;
        int e = dx + dy;
        for (;;) {
            if (thickness == 1) dot(p.x, p.y, c, a);
            else rect(p.x - thickness / 2, p.y - thickness / 2, thickness, thickness, c, a);
            if (p.x == q.x && p.y == q.y) break;
            const int e2 = e * 2;
            if (e2 >= dy) { e += dy; p.x += sx; }
            if (e2 <= dx) { e += dx; p.y += sy; }
        }
    }
    void oval(Point p, int rx, int ry, Ink c, unsigned a = 256) {
        rx = std::max(rx, 1);
        ry = std::max(ry, 1);
        for (int i = -ry; i <= ry; ++i) {
            int b = rnd(rx * std::sqrt(1. - double(i * i) / double(ry * ry)));
            span(p.x - b, p.x + b, p.y + i, c, a);
        }
    }
    void glow(Point p, int r, Ink c, int opacity) {
        if (w == 1 || r <= 0) return;
        for (int y = std::max(-p.y, -r); y <= std::min(r, h - p.y - 1); ++y) {
            for (int x = std::max(-p.x, -r); x <= std::min(r, w - p.x - 1); ++x) {
                double k = 1. - double(x * x + y * y) / double(r * r);
                if (k > 0) dot(p.x + x, p.y + y, c, rnd(opacity * k * k));
            }
        }
    }
    // Convex quads, including thin rails and the three visible sides of a box.
    void quad(Point p, Point q, Point r, Point s, Ink c, unsigned a = 256) {
        const Point points[5]{p, q, r, s, p};
        const int bottom = std::min(h, std::max({p.y, q.y, r.y, s.y}));
        for (int y = std::max(0, std::min({p.y, q.y, r.y, s.y})); y < bottom; ++y) {
            int l = w, right = -1;
            for (int i = 0; i < 4; ++i) {
                auto u = points[i], v = points[i + 1];
                if (u.y > v.y) std::swap(u, v);
                if (y < u.y || y >= v.y) continue;
                int x = u.x + (v.x - u.x) * (y - u.y) / (v.y - u.y);
                l = std::min(l, x);
                right = std::max(right, x);
            }
            span(l, right, y, c, a);
        }
    }
    void present(HDC dest, RECT area) const {
        BITMAPINFO info{};
        auto& h1 = info.bmiHeader;
        h1.biSize = sizeof(h1);
        h1.biWidth = w;
        h1.biHeight = -h;
        h1.biPlanes = 1;
        h1.biBitCount = 32;
        h1.biCompression = BI_RGB;
        SetDIBitsToDevice(dest, area.left, area.top, w, h, 0, 0, 0, h,
                          pixels.data(), &info, DIB_RGB_COLORS);
    }
};

bool large_map(const Project& m) { return m.width > 64 || m.height > 64; }
int overview_width(int w, int h) {
    return w < 500 || h < 340 ? 0 : std::clamp(w / 6, 114, 208);
}
double fit_pitch(RECT rect, const Project& m) {
    int w = rect.right - rect.left, h = rect.bottom - rect.top;
    auto fit = std::min((w - 14) * .5, h - 38.) / std::max(1, m.width + m.height);
    // A tall rectangle runs toward the bottom left. Reserve space at the
    // upper-right corner of the inset so its far edge remains selectable.
    const int inset = overview_width(w, h);
    if (inset && large_map(m) && m.height > m.width) {
        const int right = 12 + inset, top = h - 20 - inset / 2;
        fit = std::min(fit, (top - h * .5 + (w * .5 - right) * .5 - 9.) / m.height);
    }
    return std::max(.5, fit);
}
struct Iso {
    int dx, dy, ox, oy;
    double pitch;
    bool strategic;
    Iso(RECT rect, const Project& m, const Camera& cam) {
        int w = rect.right - rect.left, h = rect.bottom - rect.top;
        const double fit = fit_pitch(rect, m);
        if (large_map(m) || (cam.zoom <= 45 && fit < 2)) {
            // Large maps need an absolute tactical scale. Scaling only the
            // fitted pitch would leave a 256-cell field locked at 4px tiles.
            dy = std::clamp((std::clamp(cam.zoom, 45, 600) - 30) / 10, 1, 80);
            pitch = dy == 1 ? std::min(1.85, fit) : double(dy);
            dy = int(std::ceil(pitch));
            strategic = dy <= 3;
        } else {
            dy = std::clamp(rnd(fit * std::clamp(cam.zoom, 20, 600) / 100.), 2, 80);
            if (cam.zoom <= 100) dy = std::min(dy, std::max(2, int(fit)));
            pitch = dy;
            strategic = false;
        }
        dx = 2 * dy;
        ox = w / 2 + cam.pan_x - rnd((m.width - m.height) * pitch);
        oy = h / 2 + cam.pan_y - int((m.width + m.height - 2) * pitch / 2);
    }
    Point at(double x, double y, double elevation = 0.) const {
        return {ox + rnd((x - y) * 2 * pitch), oy + rnd((x + y - elevation) * pitch)};
    }
    Point at(const Project& m, Cell c) const {
        return at(c.x, c.y, m.terrain[m.index(c)].elevation);
    }
};

// The row index x+y is monotonic in screen Y and 2*x-row in X. Keep the
// original painter order, padding the depth interval for all seven elevation
// steps and the front face of any visible cliff.
template<class Draw>
void visible_cells(const Canvas& b, const Iso& iso, const Project& m, Draw&& draw) {
    int begin = std::max(0, int(-iso.oy / iso.pitch) - 15);
    int end = std::min(m.width + m.height - 1, int((b.h - iso.oy) / iso.pitch) + 14);
    double l = -iso.ox / (iso.pitch * 2.);
    double r = (b.w - iso.ox) / (iso.pitch * 2.);
    for (int row = begin; row < end; ++row) {
        int x0 = std::max({0, row + 1 - m.height, int((l + row) * .5) - 3});
        int x1 = std::min({m.width - 1, row, int((r + row) * .5) + 3});
        for (int x = x0; x <= x1; ++x) draw(Cell{x, row - x});
    }
}

// This inset uses the same orientation as the main map. Invert the transform
// per pixel to keep a single narrow road visible even on larger projects.
struct Overview {
    int x{}, y{}, w{}, h{};
    double scale{};
    Overview(RECT area, const Project& m) {
        int width = area.right - area.left, height = area.bottom - area.top;
        w = overview_width(width, height);
        if (!w) return;
        h = w / 2 + 8;
        x = 12;
        y = height - 12 - h;
        scale = double(w - 16) / std::max(1, m.width + m.height);
    }
    bool contains(RECT area, POINT cursor) const {
        int u = cursor.x - area.left, v = cursor.y - area.top;
        return u >= x && u < x + w && v >= y && v < y + h;
    }
    Point center() const { return {x + w / 2, y + h / 2}; }
    void draw(Canvas& b, const Project& m, const Camera& cam, const Iso& iso,
              const std::vector<Unit>& list, bool flooded, std::uint32_t selected,
              std::span<const std::uint32_t> group) const {
        if (scale <= 0.) return;
        const Point mid = center();
        b.rect(x - 2, y - 2, w + 4, h + 4, shadow, 239);
        b.rect(x, y, w, h, 0x537381);
        b.rect(x + 1, y + 1, w - 2, h - 2, 0x10202b);
        Ink colors[]{0x524d42, 0xb7b6a0, 0xc79762, 0x173949, 0x73828a, 0x385946};
        if (b.look.style != WorldStyle::harbour) {
            colors[0] = shade(b.look.soil, -48);
            colors[1] = shade(b.look.road, 41);
            colors[3] = shade(b.look.water, -28);
            colors[4] = shade(b.look.concrete, -18);
            colors[5] = shade(b.look.grass, -37);
        }
        for (int v = y + 4; v < y + h - 4; ++v) for (int u = x + 4; u < x + w - 4; ++u) {
            double du = (u - mid.x) / (2. * scale), dv = (v - mid.y) / scale;
            Cell c{rnd((m.width - 1) * .5 + dv + du), rnd((m.height - 1) * .5 + dv - du)};
            if (!m.contains(c)) continue;
            auto t = m.terrain[m.index(c)];
            Ink k = t.low_road && flooded ? 0x40c4e9 : t.surface ?
                land::base_color(b.look,t) : colors[static_cast<int>(t.tile)];
            b.dot(u, v, shade(k, 8 * t.elevation));
        }
        for (auto& u : list) {
            if (!u.hp || u.kind == Actor::crate) continue;
            double a = u.x256 / 256. - .5 * (m.width - 1);
            double f = u.y256 / 256. - .5 * (m.height - 1);
            Point p{mid.x + rnd((a - f) * scale), mid.y + rnd((a + f) * scale / 2.)};
            bool ally = u.kind == Actor::walker || u.kind == Actor::crawler || u.kind == Actor::scout;
            bool foe = u.kind == Actor::raider || u.kind == Actor::enemy_walker;
            Ink c = ally ? mint : foe ? scarlet : u.kind == Actor::train ? pearl : amber;
            const bool active = u.id == selected || std::ranges::find(group, u.id) != group.end();
            if (list.size() > 48 && large_map(m) && !active) {
                b.dot(p.x, p.y, u.kind == Actor::shed ? shadow : c);
                continue;
            }
            int q = active ? 2 : 1;
            if (u.kind == Actor::shed) { b.rect(p.x - 2, p.y - 2, 5, 5, 0x2b3743); continue; }
            b.rect(p.x - q - 1, p.y - q - 1, q * 2 + 3, q * 2 + 3, shadow);
            b.rect(p.x - q, p.y - q, q * 2 + 1, q * 2 + 1, c);
        }
        auto left = [&](int screen) {
            return std::clamp(mid.x + rnd((screen - b.w * .5 - cam.pan_x) * scale / (2 * iso.pitch)), x + 3, x + w - 4);
        };
        auto top = [&](int screen) {
            return std::clamp(mid.y + rnd((screen - b.h * .5 - cam.pan_y) * scale / (2 * iso.pitch)), y + 3, y + h - 4);
        };
        int l = left(0), r = left(b.w), t = top(0), bottom = top(b.h);
        for (int v : {t, bottom}) b.line({l, v}, {r, v}, cyan, 143);
        for (int u : {l, r}) b.line({u, t}, {u, bottom}, cyan, 143);
    }
};

// Draw in local world coordinates. One unit is the half-width of a terrain diamond.
struct Model {
    Canvas& b;
    Point origin;
    double scale;
    bool flip{};
    int heading{};
    Point at(double x, double y, double z = 0.) const {
        if (heading) {
            constexpr double diag = .7071067811865475;
            constexpr double cosines[]{1., diag, 0., -diag, -1., -diag, 0., diag};
            const double c = cosines[heading & 7], s = cosines[(heading + 6) & 7];
            double u = c * x - s * y;
            y = s * x + c * y;
            x = u;
        }
        return {origin.x + rnd((x - y) * scale) * (flip ? -1 : 1),
                origin.y + rnd(((x + y) * .5 - z) * scale)};
    }
    int px(double n) const { return std::max(1, rnd(n * scale)); }
    void wire(double x, double y, double z, double x1, double y1, double z1,
              Ink c, double thickness = .045, unsigned alpha = 256) const {
        b.line(at(x, y, z), at(x1, y1, z1), c, alpha, px(thickness));
    }
    void slab(double x, double y, double z, double u, double v, Ink c, unsigned a = 256) const {
        b.quad(at(x, y, z), at(u, y, z), at(u, v, z), at(x, v, z), c, a);
    }
    void box(double x, double y, double z, double u, double v, double top, Ink c) const {
        Point back = at(x, y, top), right = at(u, y, top), front = at(u, v, top), left = at(x, v, top);
        // Draw only the two faces turned toward the camera, even at diagonal headings.
        Point roof[]{back, right, front, left, back};
        Point base[]{at(x, y, z), at(u, y, z), at(u, v, z), at(x, v, z), at(x, y, z)};
        for (int i = 0; i < 4; ++i) {
            Point a = roof[i], q = roof[i + 1];
            if (flip ? a.x >= q.x : a.x <= q.x) continue;
            bool bright = (q.y < a.y) != flip;
            b.quad(base[i], base[i + 1], q, a, shade(c, bright ? -28 : -46));
            b.line(base[i], base[i + 1], shade(c, -54));
            b.line(a, base[i], shade(c, -15));
        }
        b.quad(back, right, front, left, c);
        for (int i = 0; i < 4; ++i) {
            auto a = roof[i], q = roof[i + 1];
            if (flip ? a.x >= q.x : a.x <= q.x) continue;
            b.line(a, q, shade(c, (q.y < a.y) != flip ? 35 : 14));
        }
    }
    void tube(double x, double y, double bottom, double top, double radius, Ink c) const {
        int r = px(radius), yr = px(radius * .47);
        Point h = at(x, y, top), l = at(x, y, bottom);
        b.oval(l, r, yr, shade(c, -54));
        for (int i = -r; i <= r; ++i) {
            double t = double(i) / r;
            int delta = rnd(yr * std::sqrt(1. - t * t));
            auto tint = shade(c, rnd(-23. - t * 28. - std::abs(t) * 23.));
            b.line({l.x + i, h.y + delta}, {l.x + i, l.y + delta}, tint);
        }
        b.oval(h, r, yr, shade(c, 32));
        b.oval({h.x, h.y - 1}, r, yr, c);
    }
    void lamp(double x, double y, double z, Ink c, double reach = .57) const {
        Point p = at(x, y, z);
        b.glow(p, px(reach), c, b.light(95));
        int r = px(.07);
        b.rect(p.x - r, p.y - r, r * 2 + 1, r * 2 + 1, c);
        b.dot(p.x, p.y, pearl);
    }
};

bool adjacent(const Project& m, Cell pos, Tile t) {
    return m.contains(pos) && m.terrain[m.index(pos)].tile == t;
}
bool along_y(const Project& m, Cell p, Tile t) {
    return int(adjacent(m, {p.x, p.y - 1}, t)) + adjacent(m, {p.x, p.y + 1}, t)
         > int(adjacent(m, {p.x - 1, p.y}, t)) + adjacent(m, {p.x + 1, p.y}, t);
}
void sea(Canvas& b, int phase) {
    for (int y = 0; y < b.h; ++y) {
        Ink c = blend(b.look.water, 0x0c202c, y * 256u / b.h);
        b.span(0, b.w - 1, y, shade(c, int(hash(y) % 7) - 3));
        for (int i = 0; i < b.w / 42; ++i) {
            unsigned n = hash(y * 239 + i);
            int x = int((n + phase / 4) % b.w);
            b.span(x, x + (n >> 21) % 27, y, (n & 128) ? 0x9ab4cb : 0x000e17, 8 + (n >> 27));
        }
    }
}

// The surrounding landscape is anchored to the map. None of these pixels
// participates in selection, navigation or the simulation.
void stone(const Model& g, unsigned seed, Ink color, bool snow = false) {
    auto& b = g.b;
    const auto p = g.origin;
    const int w = g.px(.48+(seed&15)*.029);
    const int h = g.px(.29+((seed>>4)&15)*.024);
    const int ridge = int((seed>>8)%(w+1))-w/2;
    const Point a{p.x-w,p.y}, d{p.x-w*3/5,p.y-h*4/5}, f{p.x+ridge,p.y-h};
    const Point q{p.x+w*3/4,p.y-h*2/3}, r{p.x+w,p.y};
    const Point tip{p.x-ridge/2,p.y-h/2}, foot{p.x+ridge/3,p.y+h/3};
    b.oval({p.x+w/3,p.y+h/5},w+w/4,std::max(1,h/3),shadow,91);
    b.quad(a,d,tip,foot,shade(color,-13));
    b.quad(tip,q,r,foot,shade(color,-43));
    b.quad(d,f,q,tip,snow ? 0xdbeaf1:shade(color,19));
    b.line(d,tip,snow ? 0xc2d6e5:shade(color,32));
    b.line(tip,foot,shade(color,-27));
    if (w>5) {
        b.line(a,d,shade(color,3));
        b.line({p.x+w/2,p.y-h/4},r,shade(color,-52));
        b.line(f,q,snow ? 0xffffff:shade(color,42),168);
    }
}

void fir(const Model& g, unsigned seed) {
    auto& b=g.b;
    const int h=g.px(2.11+(seed&7)*.09);
    auto p=g.origin;
    b.oval(g.at(.33,-.11),g.px(1.02),g.px(.37),0x223448,89);
    b.line(p,{p.x,p.y-h},0x382f2d,255,g.px(.105));
    b.line({p.x-1,p.y},{p.x-1,p.y-h*2/3},0x6c5945);
    const Ink needle=shade(0x254c49,int(seed%22)-9);
    // Each layer droops toward the outer twigs. Flecks along the sunward
    // ridge of each limb keep the snow cap separate from the dark needles.
    for (int tier=0;tier<8;++tier) {
        const int tip=p.y-h*(34+tier*9)/100;
        const int reach=std::max(2,h*(26-2*tier)/100);
        for (int j=0;j<13;++j) {
            const unsigned n=hash(seed+tier*137+j);
            int arm=(int(n%201)-100)*reach/100;
            if (j==0 || j==1) arm=j ? -reach:reach;
            const int cy=tip+h*(9+int(n%10))/100+std::abs(arm)/4;
            const int depth=std::max(1,h*(5+int(n%4))/100);
            const int width=std::max(1,h*(3+int((n>>5)%4))/100);
            const int offset=p.x+arm;
            Ink leaf=shade(needle,tier*3+int(n%20)-(arm>0 ? 26:9));
            const Ink snow=shade(arm<0 ? 0xd4e9ef:0x85a6bb,int((n>>8)%24)-12);
            b.quad({p.x,tip-depth},{offset+width,cy},{offset,cy+depth},{offset-width,cy},leaf);
            b.line({p.x,tip},{offset,cy},leaf,255,width);
            if ((n&7)>0) {
                b.line({p.x,tip-depth/2},{offset,cy-depth/3},snow,221,std::max(1,width/2));
                b.line({offset-width/2,cy-depth/3},{offset+width/2,cy-depth/3},snow,191);
            }
            b.dot(offset,cy+depth,shade(leaf,-11));
        }
    }
}

void broadleaf(const Model& g, unsigned seed) {
    auto& b = g.b;
    b.oval(g.at(.36, -.15), g.px(1.06), g.px(.42), shadow, 96);
    g.wire(0, 0, 0, .07, 0, 1.32, 0x473a28, .17);
    for (int side : {-1, 1})
        g.wire(0, 0, .54, .34 * side, -.12 * side, 1.28, 0x503f2e, .12);
    const Ink foliage = blend(0x516836, b.look.grass, seed % 126);
    for (int k = 0; k < 11; ++k) {
        const auto n = hash(seed + k);
        double x = (int(n % 101) - 50) * .012;
        Point crown{g.origin.x + rnd(x * g.scale),
                    g.origin.y - g.px(1.1 + .09 * k - .57 * std::abs(x))};
        const int radius = g.px(.33 + (n >> 19) % 24 * .01);
        const int lightness = k * 4 - 23 + int((n / 67) % 16);
        b.oval(crown, radius, radius, shade(foliage, lightness - 28));
        b.oval({crown.x - radius / 6, crown.y - radius / 4}, radius * 4 / 5, radius * 3 / 4,
               shade(foliage, lightness + 14));
        for (int j = 0; j < radius; ++j) {
            auto s = hash(n + j);
            int u = crown.x + int(s % (radius * 2)) - radius;
            int v = crown.y - int((s >> 11) % radius);
            b.span(u, u + radius / 4, v, (s & 8) ? 0xb3b859 : 0x4c5e36, 130);
        }
    }
}

void yucca(const Model& g, unsigned seed) {
    g.b.oval(g.at(.21, -.03), g.px(.56), g.px(.18), 0x6b4130, 110);
    for (int i = -4; i <= 4; ++i) {
        double t = .14 * i;
        const Ink leaf = (i & 1) ? 0x777640 : 0x455738;
        g.wire(0, 0, .04, t * .54, -.36 * t, .41 + hash(seed + i) % 23 * .013, leaf, .12);
    }
    g.wire(0, 0, .13, .04, .10, 1., 0x786944, .063);
    g.wire(.04, .10, 1., .04, .10, 1.27, 0xebca87, .14);
}

void dune(const Model& g, unsigned seed) {
    const int radius = g.px(2.7 + (seed % 100) * .015);
    const double h = g.scale * (.44 + .005 * ((seed >> 11) % 90));
    const auto sand = g.b.look.soil;
    const auto shade_side = blend(sand, 0x894831, 136);
    for (int x = -radius; x <= radius; ++x) {
        const double t = double(x) / radius, k = 1 - t * t;
        const int height = rnd(k * h);
        const int y = g.origin.y - rnd(h * (.35 * t + .40 * std::sin(t * 3.15)));
        for (int j = -height; j <= height; ++j) {
            int amount = (height - std::abs(j)) * 135 / std::max(1, height);
            g.b.dot(g.origin.x + x, y + j, j > 0 ? shade_side : shade(sand, 32), amount);
        }
        g.b.dot(g.origin.x + x, y, shade(sand, 52), rnd(k * 169));
    }
}

// A broken tableland in the desert, a steep snow-covered crag in the mountains.
// Render overlapping tapered facets, then vary the strata on the exposed faces.
void outcrop(const Model& g, unsigned seed, bool snow) {
    auto& b = g.b;
    const int radius = g.px(2.09 + seed % 13 * .09);
    const int height = g.px((snow ? 3.35 : 1.68) + (seed >> 7) % 25 * .094);
    const double crown = snow ? .06 + ((seed >> 8) % 27) * .01 : .57;
    const double lean = snow ? (int(seed % 71) - 35) * .01 : -.11;
    auto point = [&](int i, bool top) {
        const double angle = (i % 12) * 3.141592653589793 / 6.;
        const auto n = hash(seed + i % 12);
        const double r = radius * (top ? crown : 1.) * (.83 + (n % 20) / 100.);
        return Point{g.origin.x + rnd(std::cos(angle) * r) + (top ? rnd(radius * lean) : 0),
                     g.origin.y + rnd(std::sin(angle) * r * .46) - (top ? height + int(n % (height / 9 + 1)) : 0)};
    };
    b.oval(g.at(.64, -.25), rnd(radius * 1.12), radius / 2, shadow, 68);
    const Ink rock = snow ? 0x8896a5 : 0xb86943;
    for (int i = 0; i < 6; ++i) {
        const auto n = hash(seed + i);
        const auto a = point(i, false), c = point(i + 1, false);
        const auto q = point(i, true), p = point(i + 1, true);
        int light = int(n % 21) - 12 + (i < 3 ? -35 : 15);
        const Ink face = shade(rock, light);
        b.quad(a, c, p, q, face);
        auto lerp = [](Point base, Point tip, double k) {
            return Point{base.x + rnd((tip.x - base.x) * k), base.y + rnd((tip.y - base.y) * k)};
        };
        if (snow) {
            auto u = lerp(a, q, .37 + (n % 22) * .01), v = lerp(c, p, .61 + (n % 13) * .01);
            b.quad(u, v, p, q, shade(0xc1d0dc, light));
            b.quad(lerp(u, v, .55), lerp(a, q, .24), u, q, shade(0xdbe3ed, light), 193);
            b.line(a, q, shade(rock, light + 37), 172);
        } else {
            for (double k : {.13, .21, .41, .46, .77, .92}) {
                auto u = lerp(a, q, k), v = lerp(c, p, k);
                b.line(u, v, shade(face, k == .41 || k == .92 ? 34 : -28), 188, g.px(.073));
            }
            b.line(lerp(a, q, .61), q, shade(face, -34), 159, g.px(.10));
        }
    }
    auto summit = point(0, true);
    for (int i = 1; i < 11; ++i) {
        auto next = point(i + 1, true);
        b.quad(summit, point(i, true), next, summit, snow ? 0xe2edf1 : 0xda9562);
    }
    for (int i = 0; i < 7; ++i)
        stone({b, point(i, false), .24 * g.scale + (hash(i + seed) % 21) * .012 * g.scale}, seed + i, rock, snow);
}

void countryside(Canvas& b, const Iso& iso, const Project& m) {
    const bool alpine = b.look.style == WorldStyle::alpine;
    const bool desert = b.look.style == WorldStyle::desert;
    const Ink base = desert ? b.look.soil : alpine ? blend(b.look.soil, 0xd3dee5, 121) : b.look.grass;
    // Subtle broad patches rather than extending the playable tile grid.
    const int spacing = std::max(12, 3 * iso.dx);
    auto noise = [](int x, int y) { return int(hash(913u * x + 7999u * y) % 33) - 16; };
    for (int y = 0; y < b.h; ++y) {
        double v = double(2 * (y - iso.oy)) / spacing;
        int row = int(std::floor(v));
        double fraction = v - row;
        auto sample = [&](int col) {
            return noise(col, row) * (1. - fraction) + noise(col, row + 1) * fraction;
        };
        const int first_column = int(std::floor(-double(iso.ox) / spacing));
        int x = iso.ox + first_column * spacing;
        double left = sample(first_column);
        for (int col = first_column; x < b.w; ++col, x += spacing) {
            double right = sample(col + 1);
            double slope = (right - left) / spacing;
            for (int i = 0; i < spacing; i += 4)
                b.span(x + i, x + std::min(i + 3, spacing - 1), y, shade(base, rnd(left + i * slope)));
            left = right;
        }
    }
    // Lattice coordinates survive panning. Bound the density at far zoom.
    const int stride = std::max(6, iso.dx);
    const int row_step = stride / 2;
    const int first = -iso.oy / row_step - 3, last = (b.h - iso.oy) / row_step + 14;
    const int left = -iso.ox / stride - 6, right = (b.w - iso.ox) / stride + 6;
    for (int row = first; row <= last; ++row) for (int col = left; col <= right; ++col) {
        auto n = hash(6791u * row + 17117u * col);
        const int u = col * stride + int(n % stride);
        const int v = row * row_step + int((n >> 8) % row_step);
        double x = .5 * (double(v) / iso.dy + double(u) / iso.dx);
        double y = .5 * (double(v) / iso.dy - double(u) / iso.dx);
        const double d = std::max({-x, -y, x - m.width + 1., y - m.height + 1.});
        if (d < .35) continue;
        Point p{iso.ox + u, iso.oy + v};
        auto prop = [&](double scale) { return Model{b, p, std::max(1., iso.dx * scale)}; };
        const double scale = .56 + ((n >> 13) % 66) * .01;
        // Neighbouring cells share a seed so groves and scree form clusters.
        const unsigned patch = hash(((row + 32768) / 6) * 7651u + ((col + 32768) / 7) * 991u);
        if (desert) {
            if (n % 27 == 0) dune(prop(scale), n);
            if (d > 2.6 && n % 83 == 2) outcrop(prop(scale), n, false);
            else if (n % 25 == 0) yucca(prop(scale * .76), n);
            else if (n % 9 == 3) stone(prop(scale * .4), n, 0xaf7246);
        } else if (alpine) {
            if (d > 2.8 && n % 76 == 0) {
                outcrop(prop(scale), n, true);
                p.x += rnd(iso.dx * scale * ((n & 128) ? 1.85 : -1.7));
                p.y += rnd(iso.dy * scale);
                outcrop(prop(scale * .63), hash(n + 417), true);
            }
            else if (n % (patch % 4 == 0 ? 3 : 14) == 1) fir(prop(scale), n);
            else if (n % 8 == 2) stone(prop(scale * .69), n, 0x718390, true);
        } else {
            if (n % (patch % 4 == 1 ? 4 : 27) == 0) broadleaf(prop(scale), n);
            else if (n % 23 == 2) stone(prop(scale * .54), n, 0x857d67);
            else {
                int len = iso.dy * int(n % 4 + 1) / 3;
                b.line(p, {p.x + len, p.y - len / 2}, (n & 16) ? 0xecd874 : 0x3c5a2d, 68);
            }
        }
    }
    // Keep out-of-bounds land quieter than the field, with more haze at the rear.
    for (int y = 0; y < b.h; ++y) {
        const double t = double(y) / b.h;
        b.span(0, b.w - 1, y, b.look.shadows, rnd(47 + t * 41));
        b.span(0, b.w - 1, y, b.look.haze, std::min(256, rnd((127 - t * 104) * b.look.fog * .01)));
    }
}

void ripples(Canvas& b, const Iso& iso, const Project& m, Cell c, int phase) {
    const auto p=iso.at(m,c);
    const unsigned n=hash(c.x*8593+c.y*7949+59);
    const int count=std::clamp(iso.dy/2,2,13);
    for (int j=0; j<count; ++j) {
        const auto k=hash(n+j);
        const int y=int(k%(2*iso.dy-1))-iso.dy+1;
        const int half=iso.dx-2*std::abs(y);
        const int x=int((k/7 + phase/3)%(half*2))-half;
        const int opacity=95-std::abs(int((k+phase*2u)&127)-64);
        b.span(p.x+x,p.x+std::min(half,x+int((k>>19)%iso.dy)),p.y+y,
               (k&32) ? 0xc6e8de : 0x0f2e43,opacity);
    }
}

void ground(Canvas& b, const Iso& iso, const Project& m, Cell cell, bool wet) {
    const auto& t = m.terrain[m.index(cell)];
    Point p = iso.at(m, cell);
    const int dx = iso.dx, dy = iso.dy;
    if (p.x + dx < 0 || p.x - dx >= b.w || p.y + 12 * dy < 0 || p.y - dy >= b.h) return;
    const bool water = t.tile == Tile::water || (t.low_road && wet);
    const bool inland = b.look.style != WorldStyle::harbour;
    const bool desert = b.look.style == WorldStyle::desert;
    const auto n = hash((cell.x + 1) * 853 + (cell.y + 1) * 193);
    const Ink tiles[]{b.look.soil, b.look.road, 0x594c41, 0x2b6574, b.look.concrete, b.look.grass};
    if (iso.strategic) {
        // Whole-map view: draw the terrain, elevation and route distinctions
        // at pixel scale, without vegetation, ripples or subpixel road details.
        Ink color = t.surface ? land::base_color(b.look,t) : tiles[static_cast<int>(t.tile)];
        if (water && (!t.surface || t.low_road)) color = t.low_road ? 0x347f90 : b.look.water;
        else if (t.tile == Tile::rail) color = 0xba8a59;
        else if (t.tile == Tile::road) color = shade(color, 30);
        color = shade(color, int(n % 7) - 3 + t.elevation * 6);
        if (t.elevation) {
            for (int side : {-1, 1}) {
                Cell next{cell.x + (side == 1), cell.y + (side == -1)};
                int depth = t.elevation - (m.contains(next) ? m.terrain[m.index(next)].elevation : 0);
                if (depth <= 0) continue;
                int drop = rnd(depth * iso.pitch);
                b.quad({p.x + side * dx, p.y}, {p.x, p.y + dy},
                       {p.x, p.y + dy + drop}, {p.x + side * dx, p.y + drop},
                       shade(color, side == 1 ? -49 : -32));
            }
        }
        for (int y = -dy; y < dy; ++y) {
            int length = dx - 2 * std::abs(y);
            b.span(p.x - length, p.x + length, p.y + y, color);
        }
        return;
    }
    land::draw_cell({b.pixels.data(),b.w,b.h},m,b.look,cell,p.x,p.y,dy,wet);
    const Ink top = land::base_color(b.look,t);
    Point r{p.x+dx,p.y}, f{p.x,p.y+dy}, l{p.x-dx,p.y};
    Model g{b,p,double(dx)};
    if (water) {
        if (t.low_road && wet) {
            for (bool flip : {false,true}) for (int side : {-1,1}) {
                Cell other{cell.x+(flip?side:0),cell.y+(flip?0:side)};
                if (m.contains(other) && m.terrain[m.index(other)].low_road) continue;
                g.flip=flip;
                g.wire(-.45,.48*side,.01,.43,.48*side,.01,0xb1e2e9,.04,138);
                if ((cell.x+cell.y)%2==0) {
                    g.wire(0.,.43*side,0.,0.,.43*side,.34,edge,.14);
                    g.wire(0.,.43*side,.16,0.,.43*side,.24,amber,.14);
                }
            }
        }
        return;
    }
    if (t.tile == Tile::rail) {
        g.flip = along_y(m, cell, t.tile);
        for (double x : {-.38, -.12, .12, .38}) {
            g.wire(x, -.46, 0, x, .46, 0, 0x302d2d, .14);
            g.wire(x - .03, -.43, .015, x - .03, .43, .015, 0x73604e, .045);
        }
        for (double y : {-.27, .27}) {
            g.wire(-.5, y, 0, .5, y, 0, 0x1b2530, .135);
            g.wire(-.5, y, .075, .5, y, .075, 0xb7b8ab, .055);
        }
    } else if (t.tile == Tile::concrete) {
        b.line(l, f, edge, 101);
        b.line(r, f, edge, 110);
        if (n % 4 == 1) {
            for (int i = 0; i < 4; ++i)
                g.wire(-.16 + i * .09, -.16, 0., -.16 + i * .09, .16, 0., edge);
        }
    } else if (t.tile == Tile::road && inland && !t.low_road) {
        // Rutted sand and slush on the connecting routes. Broad road surfaces
        // only get edge detail, so yards read as a single traversable patch.
        for (bool flip : {false, true}) {
            g.flip = flip;
            for (int side : {-1, 1}) {
                Cell next{cell.x + (flip ? side : 0), cell.y + (flip ? 0 : side)};
                if (adjacent(m, next, Tile::road) || adjacent(m, next, Tile::rail)) continue;
                g.wire(-.5, .46 * side, 0, .5, .46 * side, 0, b.look.soil, .13, 165);
                auto other = Cell{cell.x - (flip ? side : 0), cell.y - (flip ? 0 : side)};
                Ink paint = desert ? 0x5a392e : 0x283241;
                if (!adjacent(m, other, Tile::road))
                    g.wire(-.5, .21 * side, 0, .5, .21 * side, 0, paint, .17, 60);
                if (!desert && (cell.x + cell.y) % 3 == 0)
                    g.wire(-.15, .36 * side, 0, .16, .36 * side, 0, 0xffdc81, .061, 157);
                for (int j = 0; j < 3; ++j) {
                    auto k = hash(n + j + side);
                    auto pt = g.at(.01 * (int(k % 87) - 43), (.35 + .01 * (k % 14)) * side);
                    b.span(pt.x, pt.x + g.px(.08), pt.y, k & 256 ? b.look.soil : paint, 133);
                }
            }
        }
    } else if (t.tile == Tile::road) {
        for (bool flip : {false, true}) {
            g.flip = flip;
            for (int side : {-1, 1}) {
                Cell next{cell.x + (flip ? side : 0), cell.y + (flip ? 0 : side)};
                if (adjacent(m, next, Tile::road) || adjacent(m, next, Tile::rail)) continue;
                g.wire(-.5, .48 * side, 0, .5, .48 * side, 0, 0x253342, .15);
                g.wire(-.47, .46 * side, .06, .47, .46 * side, .06, 0x94a3a3, .075);
                g.wire(-.38, .32 * side, 0, .30, .32 * side, 0, t.low_road ? 0x7ed7e3 : 0xf4ce6a, .055, 186);
            }
        }
        g.flip = along_y(m, cell, t.tile);
        for (double s : {-.16, .16}) g.wire(-.5, s, 0., .5, s, 0., shadow, .15, 43);
    }
    // Revetments follow painted coastlines, so lakes and canals can be redrawn.
    for (bool flip : {false, true}) for (int side : {-1, 1}) {
        Cell q{cell.x + (flip ? side : 0), cell.y + (flip ? 0 : side)};
        if (!adjacent(m, q, Tile::water)) continue;
        g.flip = flip;
        if (inland && (t.tile==Tile::road || t.tile==Tile::rail)) {
            // A one-tile crossing receives a steel parapet on both banks.
            const double lip=.455*side;
            g.wire(-.5,lip,0.,.5,lip,0.,0x282e37,.16);
            g.wire(-.5,lip,.12,.5,lip,.12,0x494e51,.11);
            g.wire(-.5,lip,.18,.5,lip,.18,0xb5b7a1,.052);
            for (double k : {-.38,.14}) {
                g.wire(k,lip,.02,k,lip,.28,0x303a44,.09);
                g.wire(k,lip,.22,k,lip,.29,0xf8c963,.09);
            }
            continue;
        }
        if (inland) {
            g.wire(-.5, .47 * side, 0., .5, .47 * side, 0., blend(top, b.look.water, 131), .17);
            for (int j = 0; j < 4; ++j) {
                auto k = hash(n + j * 19 + side);
                auto s = g.at(-.4 + j * .24, (.39 + (k % 12) * .01) * side);
                b.oval(s, g.px(.035 + (k % 11) * .01), g.px(.04), shade(top, int(k % 71) - 39));
            }
            continue;
        }
        g.wire(-.5, .45 * side, -.04, .5, .45 * side, -.04, edge, .14);
        g.wire(-.5, .45 * side, .03, .5, .45 * side, .03, 0x67757c, .12);
        g.wire(-.44, .45 * side, .07, .44, .45 * side, .07, 0xa2a59a, .055);
        if ((q.x + q.y) % 3 == 0) {
            g.tube(0., .41 * side, .1, .24, .135, 0x414857);
            g.tube(0., .41 * side, .24, .32, .15, 0xc39c4b);
        }
    }
}

void train(const Model& g, bool powered) {
    for (int car = -1; car <= 1; ++car) {
        double x = car * 2.1;
        g.box(x - 1.04, -.3, .04, x + 1.04, .3, .26, 0x404850);
        for (double ax : {-.75, -.52, .52, .75}) {
            auto p = g.at(x + ax, .32, .14);
            g.b.oval(p, g.px(.14), g.px(.14), shadow);
            g.b.oval(p, g.px(.065), g.px(.065), 0x7c817a);
        }
        g.box(x - 1., -.42, .21, x + 1., .42, .92, 0x388084);
        g.box(x - .99, -.42, .39, x + .99, .42, .79, 0xc4c4ac);
        g.wire(x - 1., .43, .37, x + .99, .43, .37, amber, .07);
        for (int i = 0; i < 6; ++i) {
            double a = x - .89 + i * .30;
            g.wire(a, .44, .60, a + .17, .44, .60, edge, .21);
            g.wire(a, .44, .6, a + .14, .44, .6, i == 2 ? amber : pearl, .115);
        }
        g.box(x - .89, -.31, .92, x + .89, .31, 1.01, 0x7d9298);
        for (int i = -3; i <= 3; ++i) g.wire(x + i * .22, -.26, 1.02, x + i * .22, .26, 1.02, 0x43565d);
        g.box(x - .43, -.23, 1.02, x + .04, .23, 1.14, 0x506166);
        if (car == 1) {
            g.wire(x + 1., -.28, .62, x + 1., .28, .62, shadow, .24);
            for (double s : {-.23, .23}) g.lamp(x + 1., s, .36, pearl);
            g.wire(x + 1.04, -.37, .13, x + 1.04, .37, .13, 0xb2482e, .17);
        }
        if (powered) g.b.glow(g.at(x, .46, .64), g.px(1.4), 0xffb64a, g.b.light(42));
    }
}

void gantry(const Model& g, bool powered) {
    constexpr Ink frame = 0xd57737, rim = 0xf9ad49;
    for (double side : {-1.3, 1.3}) {
        g.box(side - .24, -.54, 0, side + .24, .54, .28, 0x5c686d);
        for (double s : {-.47, .47}) {
            g.wire(side, s, .28, side, s * .32, 2.5, edge, .26);
            g.wire(side, s, .28, side, s * .32, 2.5, frame, .15);
            g.wire(side - .045, s, .28, side - .045, s * .32, 2.5, rim);
        }
        for (int i = 1; i <= 5; ++i) {
            double y = .49 - .05 * i;
            g.wire(side, y, i * .38, side, -y, i * .38, frame, .085);
        }
    }
    g.box(-1.62, -.27, 2.48, 1.62, .27, 2.89, frame);
    g.wire(-1.6, .28, 2.68, 1.60, .28, 2.68, edge, .19);
    for (int i = -7; i < 7; ++i) {
        double x = i * .22;
        g.wire(x, .29, 2.62, x + .15, .29, 2.77, rim);
    }
    g.box(-1.28, -.33, 2.9, -.42, .33, 3.41, 0x7d8c87);
    g.wire(-1.22, .34, 3.18, -.56, .34, 3.18, powered ? amber : edge, .15);
    for (double q : {-.02, .49}) g.wire(q, .13, 2.48, q, .13, 1.56, shadow, .074);
    g.box(-.13, -.17, 1.34, .60, .23, 1.63, 0x818e88);
    for (double s : {-1.47, 1.47}) {
        g.lamp(s, .12, 2.95, powered ? amber : scarlet);
        if (powered) g.lamp(s, .22, 2.42, pearl, 1.1);
    }
    if (powered) g.lamp(.22, .22, 1.29, cyan, 1.06);
}

void shed(const Model& g, std::uint32_t id) {
    const auto style = g.b.look.style;
    const bool harbour = style == WorldStyle::harbour, desert = style == WorldStyle::desert;
    const bool snow = style == WorldStyle::alpine;
    Ink roof = id % 2 ? 0x697f88 : 0x8b7064;
    if (!harbour) roof = snow ? 0xcbd6dd : desert ? 0xd1b58e : 0x628571;
    Ink walls = harbour ? 0x875747 : snow ? 0x8e5b3e : desert ? 0xcd915f : 0xa37e5b;
    g.box(-1.63, -1.15, 0, 1.63, 1.15, .24, desert ? 0x967054 : 0x727979);
    g.box(-1.49, -1., .24, 1.49, 1., 1.34, walls);
    if (snow) for (int i = 0; i < 6; ++i) {
        const double z = .36 + .165 * i;
        g.wire(-1.40, 1., z, 1.40, 1., z, 0x322827, .042, 142);
    }
    for (int i = -4; i <= 4; ++i) {
        double x = i * .31;
        if (!harbour && !(i % 3)) {
            g.wire(x, 1.01, .32, x, 1.01, 1.24, shade(walls, -10), .21);
            continue;
        }
        g.wire(x, 1.01, .89, x, 1.01, 1.15, edge, .235);
        g.wire(x, 1.01, .9, x, 1.01, 1.10, desert ? 0x458cac : (i + id) % 4 ? amber : 0x5f777b, .15);
        if ((i % 3) == 0) g.wire(x + .155, 1.01, .22, x + .155, 1.01, 1.3, 0x343941, .095);
    }
    for (int i = 0; i < 6; ++i)
        g.wire(1.51, -.60, .28 + i * .137, 1.51, .60, .28 + i * .137, i % 2 ? edge : 0x48535b, .133);
    g.box(-1.57, -1.08, 1.29, 1.57, 1.08, 1.46, roof);
    if (harbour || style == WorldStyle::plain) {
        for (int i = -7; i <= 7; ++i)
            g.wire(i * .2, -1., 1.47, i * .2, 1., 1.47, shade(roof, -24));
    } else if (snow) {
        // Snow packs gather against the roof vents and above the entrance.
        for (int i = -6; i < 7; ++i) {
            auto n = hash(i + id * 631);
            g.b.oval(g.at(i * .21, .68, 1.48), g.px(.17), g.px(.10), (n & 1) ? 0xeaf3fd : 0xdbe4f1);
        }
    } else {
        g.wire(-1.38, .89, 1.48, 1.38, .89, 1.48, 0xf2d3a4, .11);
        g.wire(1.39, .89, 1.48, 1.39, -.86, 1.48, 0xf2d3a4, .11);
    }
    g.box(-1.26, -.46, 1.46, .69, .33, 1.72, desert ? 0x324457 : shade(roof, 24));
    if (desert) {
        // Inset photovoltaic panels on the desert shelter.
        for (int i = 0; i < 5; ++i) for (int j = 0; j < 2; ++j) {
            double x = -1.21 + .38 * i, y = -.42 + .38 * j;
            g.slab(x, y, 1.73, x + .29, y + .27, (i + j) % 2 ? 0x43819e : 0x567a99);
        }
    }
    for (int i = -4; i <= 1; ++i)
        g.wire(.25 * i, .34, 1.59, .25 * i + .12, .34, 1.59, 0x203841, .10);
    for (double y : {-.68, -.08}) {
        g.tube(.99, y, 1.46, 1.71, .29, 0x929d9b);
        g.tube(.99, y, 1.71, 1.73, .22, edge);
    }
    g.tube(-1.32, -.73, 1.45, 3.06, .23, harbour ? 0x9b6652 : desert ? 0xd9b688 : 0x677078);
    for (double z : {2.21, 2.75}) g.tube(-1.32, -.73, z, z + .18, .24, harbour ? 0xbec1ab : 0x344451);
    g.tube(-1.32, -.73, 3.06, 3.2, .28, harbour ? 0x41474d : roof);
    g.lamp(1.50, 0, 1.18, amber, .97);
}

void machinery(const Model& g, Actor kind, bool on, int phase, int facing) {
    if (kind == Actor::pump) {
        g.box(-1.08, -.90, .01, 1.08, .90, .35, 0x7a8585);
        for (double s : {-.54, .54}) {
            g.tube(s, -.21, .32, 1.34, .65, 0x398988);
            g.tube(s, -.21, .85, .99, .67, 0xc2c9ae);
            g.tube(s, -.21, 1.32, 1.49, .67, 0x9caeaa);
            g.tube(s, -.21, 1.49, 1.52, .51, shadow);
            for (int i = 0; i < 6; ++i) {
                double theta = 1.0472 * i + (on ? phase * .18 : 0.);
                g.wire(s, -.21, 1.54, s + .31 * std::cos(theta), -.21 + .31 * std::sin(theta),
                       1.54, on ? 0x79bdaf : 0x596166, .09);
            }
            g.wire(s, .22, .75, s, .79, .75, edge, .27);
            g.wire(s, .79, .75, s, .79, .24, edge, .27);
            g.wire(s, .22, .78, s, .79, .78, 0xd6974c, .18);
            g.wire(s, .79, .78, s, .79, .24, 0xba6f39, .18);
        }
        g.lamp(.9, .73, .41, on ? mint : scarlet, .72);
    } else if (kind == Actor::sentry) {
        g.box(-.68, -.68, 0, .68, .68, .28, 0x8f9694);
        g.tube(0, 0, .28, .63, .72, 0x53626a);
        g.tube(0, 0, .63, 1.39, .39, 0x6e797e);
        g.tube(0, 0, 1.39, 1.64, .72, 0x607374);
        Model gun = g;
        gun.heading = on && phase ? (facing + 4) & 7 : 0;
        gun.box(-.35, -.48, 1.64, .35, .48, 2.04, 0xb2af90);
        for (double s : {-.25, .25}) {
            gun.wire(-.17, s, 1.84, -1.22, s, 1.84, shadow, .19);
            gun.wire(-.17, s, 1.90, -1.22, s, 1.90, 0x97a29f, .05);
        }
        gun.lamp(.12, .17, 2.07, on ? mint : scarlet, .72);
    } else {
        g.box(-.55, -.45, 0, .55, .45, .8, 0xb98842);
        for (int i = -1; i <= 1; ++i) {
            g.tube(i * .31, 0, .8, 1.08, .17, edge);
            g.tube(i * .31, 0, 1.08, 1.2, .11, 0xc7d2c6);
        }
        g.lamp(0, .46, .55, amber);
    }
}

void vehicle(const Model& g, const Unit& u) {
    bool enemy = u.kind == Actor::raider || u.kind == Actor::enemy_walker;
    Ink hull = enemy ? 0xdf5747 : 0x44a895;
    Ink lights = enemy ? scarlet : cyan;
    const bool nose = u.facing <= 2;
    const double first_side = u.facing >= 2 && u.facing <= 5 ? 1. : -1.;
    if (u.kind == Actor::walker || u.kind == Actor::enemy_walker) {
        for (double s : {first_side * .32, -first_side * .32}) {
            double stride = std::sin((u.x256 + 2 * u.y256) * .0122718463) * s * .56;
            g.box(-.23 + stride, s - .14, 0., .33 + stride, s + .14, .16, 0x566367);
            g.wire(-.06 + stride, s, .13, .21 + stride, s, .54, shadow, .18);
            g.wire(.21 + stride, s, .54, -.08, s, .88, 0x343f48, .26);
            g.box(.04 + stride, s - .12, .37, .30 + stride, s + .12, .64, hull);
            g.wire(.08 + stride, s, .63, .23 + stride, s, .66, 0xfac457, .065);
        }
        auto arm = [&](double s) {
            g.box(-.29, s - .15, .88, .32, s + .15, 1.28, 0x91a39b);
            g.wire(-.12, s - .14, 1.3, -.12, s + .14, 1.3, hull, .115);
            g.wire(.21, s, 1., .84, s, 1., shadow, .21);
            g.wire(.23, s, 1.05, .78, s, 1.05, 0x667377, .08);
            g.wire(.64, s, 1.04, .76, s, 1.04, 0x9a9b88, .115);
        };
        arm(first_side * .54);
        g.box(-.39, -.35, .84, .41, .35, 1.38, hull);
        g.box(-.22, -.29, 1.38, .23, .29, 1.5, 0xa6b6a5);
        for (double x : {-.13, 0., .13}) g.wire(x, -.19, 1.51, x, .19, 1.51, edge, .052);
        if (nose) {
            g.wire(.42, -.23, 1.2, .42, .23, 1.2, shadow, .18);
            g.wire(.42, -.17, 1.2, .42, .17, 1.2, lights, .075);
        } else {
            for (double z : {.99, 1.12, 1.25}) g.wire(-.41, -.19, z, -.41, .19, z, edge, .063);
        }
        arm(-first_side * .54);
        g.wire(-.29, -.23, 1.39, -.32, -.23, 1.89, shadow);
        g.b.dot(g.at(-.32, -.23, 1.89).x, g.at(-.32, -.23, 1.89).y, lights);
    } else {
        bool medic = u.kind == Actor::crawler;
        for (double s : {-.31, .31}) {
            g.box(-.55, s - .11, .05, .56, s + .11, .29, 0x25323e);
            for (double x : {-.37, 0., .37}) g.b.oval(g.at(x, s + .11, .17), g.px(.09), g.px(.11), 0x6b7378);
        }
        g.box(-.57, -.32, .27, .63, .32, .5, hull);
        g.box(.08, -.30, .50, .38, .30, .76, 0x536878);
        if (nose) g.wire(.4, -.21, .62, .4, .21, .62, 0x233344, .13);
        g.box(-.58, -.34, .47, .04, .34, .8, medic ? 0xcbd5bf : hull);
        if (medic) {
            g.wire(-.45, 0, .82, -.08, 0, .82, 0x137555, .11);
            g.wire(-.27, -.18, .82, -.27, .18, .82, 0x137555, .11);
        } else {
            g.tube(-.18, 0, .8, .96, .21, edge);
            g.wire(-.18, 0., .9, .57, 0., .9, shadow, .09);
        }
        if (nose) {
            g.lamp(.64, .22, .39, lights, .39);
            g.lamp(.64, -.22, .39, lights, .39);
        } else {
            for (double y : {-.24, .24}) g.lamp(-.59, y, .39, scarlet, .26);
        }
    }
}

// The far quay is scenery. Its colour is submerged in haze before any interactive
// geometry is drawn, and never participates in picking or simulation.
void plume(const Model& g, Point start, int phase, unsigned seed, Ink c) {
    for (int j = 19; j >= 0; --j) {
        const double t = ((j * 6 + phase + seed) % 120) / 120.;
        auto n = hash(seed + j);
        double drift = t * t * 2.9 + t * (n % 31) / 53.;
        Point q{start.x - rnd(drift * g.scale), start.y - rnd(2.5 * t * g.scale)};
        int r = g.px(.16 + .7 * t);
        g.b.oval(q, r, (r * 2) / 3, c, rnd((1. - t) * 53));
    }
}

void distant_quay(Canvas& b, const Project& m, const Iso& iso, int phase) {
    for (bool flip : {false, true}) {
        const int span = flip ? m.height : m.width;
        if (span < 10) continue;
        auto spot = [&](double t, double d) {
            return flip ? iso.at(-d, t) : iso.at(t, -d);
        };
        Model deck{b, spot(0., 5.), double(iso.dx), flip};
        deck.box(1., -6.6, -.6, span + 8., 1., 0., 0x46545b);
        for (int i = 4; i < span + 8; i += 4) {
            Model g{b, spot(i, 6.), double(iso.dx), flip};
            Point p = g.at(0., 0.);
            if (p.x < -9 * iso.dx || p.x > b.w + iso.dx * 9 || p.y < -iso.dy * 6) continue;
            if ((i / 4 + int(flip)) % 3 == 1) {
                for (double x : {-1.25, 1.25}) {
                    g.tube(x, -.86, 0., 3.8, 1.42, 0x707979);
                    g.tube(x, -.86, 2.82, 3.11, 1.44, 0xb4613a);
                    g.tube(x, -.86, 3.82, 4., 1., 0x394558);
                    g.wire(x - .41, .03, .05, x - .41, .03, 4., 0x2e3742, .12);
                }
                g.wire(-1.3, -.82, 4., 1.4, -.82, 4., 0x222f36, .22);
            } else if ((i / 4 + int(flip)) % 3 == 2) {
                for (double x : {-1.35, 1.35}) {
                    g.wire(x, -.82, 0., x * .62, .18, 3.6, 0x2d3334, .41);
                    g.wire(x, 1.3, 0., x * .62, .18, 3.6, 0x875340, .38);
                }
                g.box(-1.43, -.55, 3.58, 1.43, .84, 4.01, 0xa26e4d);
                g.box(-.29, -.25, 4., .69, .68, 4.7, 0x495363);
                g.wire(-1.01, 0., 4., -.97, 0., 6.47, edge, .22);
                g.wire(-1.01, 0., 6.47, .2, 0., 4.03, edge, .16);
                g.wire(-.97, 0., 6.47, .61, 3.78, 5.54, shadow, .08);
                g.wire(-.97, 0., 4.01, .68, 4., 5.65, 0xa47249, .24);
                g.wire(.68, 4., 5.65, .68, 4., 2.74, shadow, .056);
                g.lamp(-.97, 0., 6.47, scarlet);
            } else {
                shed(g, i);
                plume(g, g.at(-1.32, -.73, 3.2), phase, i, 0x96b1c6);
            }
            g.lamp(-1.06, 1.79, .13, amber, 1.19);
            auto light = g.at(-1.06, 1.79, .13);
            for (int k = 0; k < 27; ++k) {
                int len = int(hash(i * k + phase / 4) % (iso.dx / 2)) + 1;
                b.span(light.x - len, light.x + len, light.y + 5 + k * 2, amber, b.light(111 - k * 4));
            }
        }
    }
    for (int y = 0; y < b.h; ++y) {
        double t = double(y) / b.h;
        auto amount = std::min(256, rnd(152. - 125. * t) * b.look.fog / 100);
        b.span(0, b.w - 1, y, blend(b.look.haze, 0x102a37, rnd(230 * t)), amount);
    }
}

void light_pole(const Model& g) {
    Ink glow = g.b.look.lamp;
    g.tube(0., 0., .0, .19, .19, 0x596065);
    g.wire(0., 0., .18, 0., 0., 1.7, shadow, .105);
    g.wire(-.04, 0., .23, -.04, 0., 1.7, 0x899495);
    g.wire(0., 0., 1.7, .18, .3, 1.92, shadow, .113);
    g.wire(.06, .13, 1.93, .32, .49, 1.93, edge, .19);
    const auto lamp = g.at(.21, .35, 1.85);
    auto foot = g.at(.21, .35);
    for (int y = lamp.y; y <= foot.y; ++y) {
        double k = double(y - lamp.y) / (foot.y - lamp.y);
        int radius = rnd(g.scale * k);
        g.b.span(lamp.x - radius, lamp.x + radius, y, glow, g.b.light(rnd(46. - k * 37.)));
    }
    g.b.oval(foot, g.px(.94), g.px(.35), glow, g.b.light(36));
    g.b.glow(foot, g.px(1.59), glow, g.b.light(55));
    g.lamp(.21, .35, 1.82, amber, 1.09);
}

void lights(Canvas& b, const Iso& iso, const Project& m) {
    std::vector<std::uint8_t> occupied(m.terrain.size());
    for (const auto& obj : m.placements) {
        for (int dy = -1; dy <= 1; ++dy) for (int dx = -1; dx <= 1; ++dx) {
            Cell c{obj.cell.x + dx, obj.cell.y + dy};
            if (m.contains(c)) occupied[m.index(c)] = 1;
        }
    }
    auto illuminate = [&](Cell c) {
        auto [x, y] = c;
        if (!x || !y || x >= m.width - 1 || y >= m.height - 1 || occupied[m.index(c)]) return;
        auto t = m.terrain[m.index(c)].tile;
        if (!(t == Tile::dirt || t == Tile::grass || t == Tile::concrete)) return;
        const bool rail = adjacent(m, {x, y + 1}, Tile::rail);
        const bool road = adjacent(m, {x, y + 1}, Tile::road);
        if (!((road && x % 8 == 7) || (rail && x % 8 == 3 && !adjacent(m, {x, y - 1}, Tile::rail)))) return;
        Model g{b, iso.at(m, c), double(iso.dx)};
        g.origin = g.at(.35, .31);
        light_pole(g);
    };
    if (large_map(m)) visible_cells(b, iso, m, illuminate);
    else for (int y = 1; y < m.height - 1; ++y) for (int x = 1; x < m.width - 1; ++x) illuminate({x,y});
}

// Tufts have a dark foot and a few lit blades, all planted on one facet.
void bunch(const Model& g, unsigned seed, Ink green, Ink bloom) {
    auto& b = g.b;
    const int count = 5 + seed%5;
    const int w = g.px(.51), rise = g.px(.7);
    auto p = g.origin;
    b.oval({p.x+w/4,p.y},w, std::max(1,rise/4),shadow,74);
    for (int i=0; i<count; ++i) {
        const unsigned n = hash(seed+i);
        int x = p.x + int(n%(2*w+1)) - w;
        int y = p.y - 1 - int((n>>7)%rise);
        auto tint = shade(green,int(n%64)-24-(x-p.x)*11/w);
        b.line({p.x+(x-p.x)/3,p.y},{x,y},tint,235);
        if (bloom && (n&7)==1) {
            b.dot(x,y-1,shade(bloom,24));
            b.dot(x+1,y,bloom);
        } else b.dot(x,y,shade(tint,24));
    }
}

void grove(const Model& g, unsigned seed, Ink leaves) {
    auto& b = g.b;
    auto p = g.origin;
    int scale = g.px(1.);
    b.oval({p.x+scale/2,p.y},scale,scale/3,0x192426,102);
    b.oval(p,scale/2,scale/5,0x141c1d,119);
    g.wire(.0,.0,.0,.0,.04,1.14,0x423226,.14);
    g.wire(.0,.04,.0,.0,.08,1.14,0x75523b,.06);
    for (int i=0; i<21; ++i) {
        const unsigned h=hash(seed+37*i);
        const double t=i*.87;
        const double spread=.74-std::min(.5,i*.025);
        const int offset=rnd(spread*scale*std::sin(t));
        const int cy=p.y - rnd((.88 + i*.055 + spread*.32*std::cos(t))*scale);
        const int cx=p.x + offset;
        int width=std::max(1,scale*(28+int(h%29))/100);
        const int height=std::max(2,width*4/5);
        const int lit=2*i-offset*24/scale+int(h%20)-38;
        for (int a=-height; a<=height; ++a) {
            const int len=rnd(width*std::sqrt(std::max(0.,1.-a*a/double(height*height))));
            const auto k=hash(h+a);
            const int value=lit-26*a/height;
            b.span(cx-len, cx+len,cy+a,shade(leaves,value-12));
            b.span(cx-len-int(k%2),cx-len/3,cy+a,shade(leaves,value+int(k%16)));
            if (len>0) {
                const int q=cx-len+int((k>>7)%(2*len));
                b.span(q,q+int(k%3),cy+a,shade(leaves,value+int((k>>11)%35)-13));
            }
        }
    }
}

void field_details(Canvas& b, const Iso& iso, const Project& m) {
    if (iso.dy<4) return;
    visible_cells(b,iso,m,[&](Cell c) {
        const auto& terrain=m.terrain[m.index(c)];
        if (terrain.tile!=Tile::grass && terrain.tile!=Tile::dirt) return;
        const auto p=iso.at(m,c);
        if (p.x < -3*iso.dx || p.x>b.w+3*iso.dx || p.y < -iso.dx || p.y>b.h+5*iso.dx) return;
        const bool grass=terrain.tile==Tile::grass;
        const unsigned n=hash(c.x*1993+c.y*2153+7344+terrain.surface*17u);
        const int f=terrain.surface ? (terrain.surface-1)/land::variants_per_family : -1;
        const bool desert = f==15 || (f<0 && b.look.style==WorldStyle::desert);
        const bool snow=f==18 || f==23 || (f>=9 && f<=11) || (f<0 && b.look.style==WorldStyle::alpine);
        const bool grove_patch = f==14 || f==18 || f==20;
        const auto base = land::base_color(b.look,terrain);
        bool shore = false, cliff = false;
        for (auto step : {Cell{1,0},Cell{0,1},Cell{-1,0},Cell{0,-1}}) {
            Cell other{c.x+step.x,c.y+step.y};
            if (!m.contains(other)) continue;
            auto& neighbour=m.terrain[m.index(other)];
            shore |= neighbour.tile==Tile::water;
            cliff |= std::abs(terrain.elevation-neighbour.elevation)>=1;
        }
        Model ground_model{b,p,double(iso.dx)};
        // Small debris clusters concentrate on slopes and the waterline.
        if ((cliff && n%4!=0) || shore || (!grass && n%7==1)) {
            int patches = cliff ? 2 : shore ? 4:2;
            for (int k=0; k<patches; ++k) {
                const auto q=hash(n+607*k);
                Model g=ground_model;
                g.origin=g.at((int(q%89)-44)*.01,(int((q>>7)%89)-44)*.01);
                g.scale=std::max(2.,iso.dx*(.06+((q>>13)%18)*.01));
                Ink rock=desert ? 0x9d5e3a : snow ? 0x8899a8 : 0x797161;
                stone(g,q,shade(rock,int((q>>19)%43)-20),snow && q%3);
            }
        }
        if (grass || (shore && !snow)) {
            int count=(grass ? 3:1) + (f==12 || f==16 || f==19 ? 4:0);
            for (int i=0; i<count; ++i) {
                const auto k=hash(n+97*i);
                Model g=ground_model;
                g.origin=g.at((int(k%91)-45)*.01,(int((k>>7)%91)-45)*.01);
                g.scale=iso.dx*(.11+((k>>15)%20)*.01)*(f==16 ? 1.75:1.);
                Ink green=desert ? 0x817847 : snow ? 0x627976 : shade(base,-15);
                Ink blossom=f==12 ? (k%3 ? 0xffcf56:0xe7ebe2) : f==19 ? 0xcf91dd :
                            f==16 ? 0xefcc7a : k%7==1 ? 0xeacf74 : 0;
                bunch(g,k,green,blossom);
            }
        }
        const bool tree=grass && (grove_patch ? n%5<3 : f<0 ? n%(desert ? 3:9)==1 : f==15 && n%4==1);
        if (tree) {
            Model g=ground_model;
            g.origin=g.at((int(n%40)-20)*.01,(int((n>>8)%40)-20)*.01);
            g.scale*= (grove_patch ? .70:.38)+((n>>17)%38)*.01;
            if (desert) { g.scale*=1.38; yucca(g,n); }
            else if (snow) fir(g,n);
            else grove(g,n,blend(base,0x486133,140));
        } else if (!grass && n%23==1) {
            auto g=ground_model;
            g.scale*=.37+.23*((n>>13)%3);
            stone(g,n,desert ? 0xb4794a : snow ? 0x7d90a1 : 0x887559,snow);
        }
    });
}

void atmosphere(Canvas& b, const Iso& iso, bool rain) {
    // Value tables apply ambient and colour balance before the HUD is drawn.
    // The neutral table is bypassed to preserve the storm scene exactly.
    const auto& look = b.look;
    const bool grade = look.ambient != 100 || look.tint != 0xffffff || look.saturation != 100;
    const int brightness = 19 + (rain ? 28 * look.rain / 100 : 0);
    Ink table[3][256]{};
    if (grade) for (int i = 0; i < 3; ++i) {
        int shift = i * 8;
        auto tint = (look.tint >> shift) & 255u;
        for (int v = 0; v < 256; ++v) {
            auto out = (v * look.ambient * tint + 12750u) / 25500u;
            table[i][v] = std::min(255u, out) << shift;
        }
    }
    std::vector<int> falloff(b.w);
    for (int x = 0; x < b.w; ++x) {
        double t = (2. * x - b.w) / b.w;
        falloff[x] = rnd(t * t * 50.);
    }
    for (int y = 0; y < b.h; ++y) {
        double v = (2. * y - b.h) / b.h;
        int vertical = rnd(v * v * 53.);
        std::uint32_t row = hash(y - iso.oy);
        for (int x = 0; x < b.w; ++x) {
            auto& c = b.pixels[y * b.w + x];
            unsigned grain = hash(row + x - iso.ox);
            int intensity = (int(c >> 16) + int((c >> 8) & 255) + int(c & 255)) / 3;
            int darkness = std::max(0, brightness + falloff[x] + vertical + 65 - intensity);
            c = blend(c, look.shadows, darkness);
            if (grade) {
                int r = int(c >> 16), g = int((c >> 8) & 255), blue = int(c & 255);
                int luminance = (54 * r + 183 * g + 19 * blue + 128) / 256;
                auto channel = [&](int value) {
                    return std::clamp(luminance + (value - luminance) * look.saturation / 100, 0, 255);
                };
                c = table[2][channel(r)] | table[1][channel(g)] | table[0][channel(blue)];
            }
            c = shade(c, int(grain % 13) - 6);
        }
    }
}

using Sprites = std::vector<Unit>;
void show_range(Canvas& b, const Iso& iso, const Project& m, const Unit& unit) {
    int reach = m.stats(unit.kind).range;
    if (!reach || !unit.hp) return;
    const bool enemy = unit.kind == Actor::raider || unit.kind == Actor::enemy_walker;
    Ink c = enemy ? scarlet : unit.kind == Actor::crawler ? mint : pearl;
    // Sim measures squared distance between integral cells. Draw the exact boundary.
    auto inside = [&](int x, int y) { return x * x + y * y <= reach * reach; };
    for (int y = -reach; y <= reach; ++y) for (int x = -reach; x <= reach; ++x) {
        Cell cell{unit.cell.x + x, unit.cell.y + y};
        if (!m.contains(cell) || !inside(x, y)) continue;
        Model g{b, iso.at(m, cell), double(iso.dx)};
        for (int s : {-1, 1}) {
            if (!inside(x + s, y))
                g.wire(.5 * s, -.37, 0., .5 * s, .37, 0., c, .05, 156);
            if (!inside(x, y + s))
                g.wire(-.37, .5 * s, 0., .37, .5 * s, 0., c, .05, 156);
        }
    }
}
Sprites sprites(const Project& m, const Snapshot* snap) {
    Sprites list;
    list.reserve(snap ? snap->units.size() : m.placements.size());
    if (snap) list = snap->units;
    else for (auto& t : m.placements)
        list.push_back({t.id, t.kind, t.cell, t.cell.x * 256, t.cell.y * 256});
    std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) {
        return a.x256 + a.y256 < b.x256 + b.y256;
    });
    return list;
}
Point anchor(const Project& m, const Iso& iso, const Unit& u) {
    return iso.at(u.x256 / 256., u.y256 / 256., m.terrain[m.index(u.cell)].elevation);
}
const SpriteAtlas* override_for(const SpriteBank* bank, const Unit& unit) {
    if (!bank || !unit.hp) return nullptr;
    const auto& slot = (*bank)[static_cast<std::size_t>(unit.kind)];
    return slot ? &*slot : nullptr;
}

void blit_sprite(Canvas& b, Point p, int tile_size, const SpriteFrame& frame) {
    if (frame.pixels.empty()) return;
    const double scale = double(tile_size) / frame.tile_width;
    const int width = std::max(1, rnd(frame.width * scale));
    const int height = std::max(1, rnd(frame.height * scale));
    // A pivot denotes a pixel, so align its center exactly as the workbench does.
    int left = p.x - (frame.pivot_x * 2 + 1) * width / (2 * frame.width);
    int top = p.y - (frame.pivot_y * 2 + 1) * height / (2 * frame.height);
    // Clip before scaling, particularly for one-pixel hit tests at high zoom.
    for (int y = std::max(0, top); y < std::min(b.h, top + height); ++y) {
        const auto row = (y - top) * frame.height / height;
        for (int x = std::max(0, left); x < std::min(b.w, left + width); ++x) {
            auto col = (x - left) * frame.width / width;
            auto pixel = frame.pixels[row * frame.width + col];
            auto alpha = pixel >> 24;
            if (alpha) b.dot(x, y, pixel & 0xffffff, alpha + 1);
        }
    }
}
void models(Canvas& b, Iso iso, const Project& m, const Snapshot* snap, const Sprites& list,
            const SpriteBank* bank) {
    const auto feeds = snap ? snap->feeds : m.initial_feeds;
    for (auto& u : list) {
        Point p = anchor(m, iso, u);
        if (iso.strategic) {
            if (!u.hp) continue;
            b.brush_id = u.id;
            bool own = u.kind == Actor::walker || u.kind == Actor::crawler || u.kind == Actor::scout;
            bool foe = u.kind == Actor::raider || u.kind == Actor::enemy_walker;
            const int radius = own || foe || u.kind == Actor::train ? iso.dy : 0;
            b.rect(p.x - radius - 1, p.y - radius - 1, 2 * radius + 3, 2 * radius + 3, shadow);
            b.rect(p.x - radius, p.y - radius, 2 * radius + 1, 2 * radius + 1,
                   own ? mint : foe ? scarlet : u.kind == Actor::train ? pearl : amber);
            continue;
        }
        if (auto* atlas = override_for(bank, u)) {
            b.brush_id = u.id;
            blit_sprite(b, p, iso.dx * 2, sprite_frame(*atlas, u.facing, snap ? snap->tick : 0));
            continue;
        }
        int extent = 5 * iso.dx;
        if (p.x < -extent || p.x > b.w + extent || p.y < -extent || p.y > b.h + extent) continue;
        Model g{b, p, double(iso.dx)};
        b.brush_id = u.id;
        if (!u.hp) {
            if (b.w == 1) continue;
            g.box(-.44, -.33, 0, .47, .33, .19, 0x372e2e);
            g.lamp(.17, 0., .18, 0xfa5c28, .43);
            continue;
        }
        switch (u.kind) {
        case Actor::train:
            g.flip = along_y(m, u.cell, Tile::rail);
            train(g, (feeds & bit(Load::gantry)) != 0);
            break;
        case Actor::gantry:
            g.flip = along_y(m, u.cell, Tile::rail);
            gantry(g, (feeds & bit(Load::gantry)) != 0);
            break;
        case Actor::pump:
        case Actor::breaker:
        case Actor::sentry:
            machinery(g, u.kind, (feeds & bit(u.kind == Actor::pump ? Load::pump : Load::sentry)) != 0,
                      snap ? snap->tick : 0, u.facing);
            break;
        case Actor::shed: shed(g, u.id); break;
        case Actor::crate: {
            Ink rust = u.id % 2 ? 0xb87544 : 0x8d6247;
            if (b.look.style != WorldStyle::harbour)
                rust = b.look.style == WorldStyle::desert ? 0x787148 : 0x967452;
            g.box(-.57, -.39, .01, .57, .39, .61, rust);
            for (int i = -2; i <= 2; ++i)
                g.wire(i * .18, .4, .1, i * .18, .4, .54, shade(rust, -45), .068);
            for (double i : {-.4, .4}) g.wire(i, -.39, .62, i, .39, .62, 0xb6ac8f, .078);
            if (b.look.style == WorldStyle::alpine) g.slab(-.37, -.32, .63, .31, .24, 0xe0e6e8);
            break;
        }
        default:
            g.heading = u.facing;
            vehicle(g, u);
            break;
        }
    }
    b.brush_id = 0;
}

void spawn_markers(Canvas& b, const Iso& iso, const Project& m, const Snapshot* snap) {
    if (m.waves.empty()) return;
    std::vector<bool> marked(m.terrain.size());
    for (const auto& w : m.waves) {
        if (!m.contains(w.entry)) continue;
        if (snap && (w.at_tick <= snap->tick || w.at_tick > snap->tick + 5 * ticks_per_second)) continue;
        auto i = m.index(w.entry);
        if (marked[i]) continue;
        marked[i] = true;
        Point p = iso.at(m, w.entry);
        int half = std::clamp(iso.dx / 3, 4, 12);
        int bob = snap ? rnd(std::sin(snap->tick * .31) * 2.) : 0;
        for (int k : {0, 1}) {
            int y = p.y - 1 - k * half + bob;
            for (int s : {-1, 1}) {
                b.line({p.x, y}, {p.x + s * half, y - half / 2}, shadow, 195, 4);
                b.line({p.x, y}, {p.x + s * half, y - half / 2}, snap ? scarlet : amber, 256, 2);
            }
        }
    }
}

struct HealthBar {
    int x, y, length;
};
std::optional<HealthBar> bar_for(const Unit& u, Point p, int d, const SpriteBank* bank) {
    if (!u.hp) return std::nullopt;
    bool walker = u.kind == Actor::walker || u.kind == Actor::enemy_walker;
    bool train_car = u.kind == Actor::train;
    if (!walker && !train_car && u.kind != Actor::scout && u.kind != Actor::crawler && u.kind != Actor::raider)
        return std::nullopt;
    int length = std::clamp(d, 16, 40) * (train_car ? 2 : 1);
    int rise = rnd(d * (walker ? 2.05 : 1.49));
    if (const auto* atlas = override_for(bank, u))
        rise = rnd((atlas->recipe.pivot_y * 2. * d) / std::max(1, atlas->recipe.tile_width));
    return HealthBar{p.x - length / 2, p.y - rise - 7, length};
}
void overlay(Canvas& b, const Project& m, const Iso& iso, const Sprites& list,
             const Snapshot* snap, std::uint32_t selected, std::span<const std::uint32_t> group, const SpriteBank* bank) {
    for (auto& u : list) {
        if (!u.hp) continue;
        Point p = anchor(m, iso, u);
        bool own = u.kind == Actor::walker || u.kind == Actor::crawler || u.kind == Actor::scout;
        bool foe = u.kind == Actor::raider || u.kind == Actor::enemy_walker;
        bool active = u.id == selected || std::ranges::find(group, u.id) != group.end();
        Ink c = u.stalled ? amber : foe ? scarlet : own ? mint : pearl;
        int d = iso.dx;
        if (iso.strategic && !active) continue;
        if (active || own || foe) {
            if (active) { b.oval(p, d + 3, d / 2 + 3, shadow, 60); }
            for (int x : {-1, 1}) for (int y : {-1, 1}) {
                const int size = active ? d + 3 : d;
                Point a{p.x + x * size, p.y};
                Point z{p.x + x * size / 2, p.y + y * size / 4};
                b.line(a, z, shadow, 210, active ? 4 : 2);
                b.line(a, z, active ? 0xffffbc : c, 256, active ? 2 : 1);
            }
        }
        if (iso.strategic) continue;
        const auto bar = bar_for(u, p, d, bank);
        if (!bar) continue;
        auto [x, y, l] = *bar;
        b.rect(x - 1, y - 1, l + 2, 5, shadow);
        b.rect(x, y, l, 3, 0x442f36);
        b.rect(x, y, std::max(1, l * u.hp / std::max(1, u.max_hp)), 3, c);
        if (u.stalled) {
            b.rect(p.x - 2, y - 12, 5, 10, shadow);
            b.rect(p.x - 1, y - 11, 3, 5, amber);
            b.rect(p.x - 1, y - 5, 3, 2, amber);
        }
    }
    if (!snap) return;
    for (auto& e : snap->events) {
        if (e.kind == EventKind::destroyed && m.contains(e.cell)) {
            auto p = iso.at(m, e.cell);
            b.glow(p, 2 * iso.dx, 0xff7c31, 184);
            for (int i = 0; i < 13; ++i) {
                double a = i * .4833;
                int r = iso.dy + int(hash(i) % iso.dx);
                int x = rnd(std::cos(a) * r), y = rnd(std::sin(a) * r);
                b.line({p.x + x / 2, p.y + y / 2}, {p.x + x, p.y + y}, amber);
            }
            continue;
        }
        if (e.kind != EventKind::shot || !m.contains(e.cell)) continue;
        for (auto& u : list) if (u.id == e.actor) {
            auto start = anchor(m, iso, u);
            auto impact = iso.at(m, e.cell);
            start.y -= iso.dy;
            impact.y -= iso.dy;
            b.line(start, impact, amber, 205, 2);
            b.glow(impact, iso.dx, amber, 175);
            b.oval(impact, 3, 3, pearl);
        }
    }
}
} // namespace

void WorldView::draw(HDC dc, RECT rect, const Project& m, const Snapshot* snap,
                     const Camera& cam, std::optional<Cell> hover, std::uint32_t selected,
                     bool show_low, bool rain, std::span<const Cell> closed_by_rules,
                     std::span<const std::uint32_t> selected_group) {
    int width = rect.right - rect.left, height = rect.bottom - rect.top;
    if (width <= 0 || height <= 0) return;
    Canvas b(width, height);
    if (look_) {
        b.look = *look_;
        b.look.ambient = std::clamp(b.look.ambient, 0, 200);
        b.look.saturation = std::clamp(b.look.saturation, 0, 200);
        b.look.rain = std::clamp(b.look.rain, 0, 200);
        b.look.fog = std::clamp(b.look.fog, 0, 200);
        b.look.lamp_glow = std::clamp(b.look.lamp_glow, 0, 200);
    }
    Iso iso(rect, m, cam);
    int phase = snap ? snap->tick : 0;
    const bool harbour = b.look.style == WorldStyle::harbour;
    const bool wet = snap && snap->flooded;
    const Landscape key{width,height,m.width,m.height,iso.ox,iso.oy,iso.dx,b.look,iso.pitch};
    if (ground_key_ == key && ground_wet_ == wet && ground_cells_ == m.terrain &&
        rendered_ground_.size() == b.pixels.size()) {
        b.pixels = rendered_ground_;
    } else {
        if (iso.strategic) {
            const auto ground_ink = b.look.style == WorldStyle::plain ? b.look.grass : b.look.soil;
            const auto distant = blend(harbour ? b.look.water : ground_ink, b.look.shadows, 142);
            for (int y = 0; y < b.h; ++y)
                b.span(0, b.w - 1, y, blend(distant, b.look.haze, 40 * (b.h - y) / b.h));
        } else if (harbour) {
            sea(b,0);
            distant_quay(b,m,iso,0);
        } else if (landscape_ == key && background_.size() == b.pixels.size()) {
            b.pixels = background_;
        } else {
            countryside(b,iso,m);
            background_ = b.pixels;
            landscape_ = key;
        }
        visible_cells(b,iso,m,[&](Cell c) { ground(b,iso,m,c,wet); });
        if (!iso.strategic) field_details(b,iso,m);
        ground_cells_ = m.terrain;
        rendered_ground_ = b.pixels;
        ground_wet_ = wet;
        ground_key_ = key;
    }
    visible_cells(b,iso,m,[&](Cell c) {
        const auto& t = m.terrain[m.index(c)];
        if (!iso.strategic && (t.tile == Tile::water || (t.low_road && wet)))
            ripples(b,iso,m,c,phase);
        if (show_low && t.low_road) {
            Model g{b, iso.at(m, c), double(iso.dx)};
            g.slab(-.5, -.5, 0., .5, .5, cyan, 63);
            g.wire(-.5, .5, 0., .5, .5, 0., cyan, .035, 147);
            g.wire(.5, -.5, 0., .5, .5, 0., cyan, .035, 147);
        } else if (snap && !wet && snap->road_remaining && t.low_road) {
            double progress = 1. - double(snap->road_remaining) / std::max(1, m.flood_ticks);
            Model g{b, iso.at(m, c), double(iso.dx)};
            g.flip = along_y(m, c, Tile::road);
            for (int side : {-1,1}) {
                double waterline = side * (.5 - .4 * progress);
                g.slab(-.5, side * .5, 0., .5, waterline, 0x46b3d5, 126);
                g.wire(-.4, waterline, 0., .31, waterline, 0., 0xace1f0, .051, 112);
            }
        }
    });
    for (const auto cell : closed_by_rules) {
        if (!m.contains(cell)) continue;
        Model gate{b, iso.at(m, cell), double(iso.dx)};
        if (gate.origin.x < -iso.dx || gate.origin.x >= b.w + iso.dx ||
            gate.origin.y < -iso.dy || gate.origin.y >= b.h + iso.dy) continue;
        gate.slab(-.47, -.47, 0., .47, .47, 0xc6481b, 104);
        for (const auto stripe : {-.31, -.1, .11, .32})
            gate.wire(-.42, stripe, 0., .42, stripe, 0., amber, .062, 192);
        gate.wire(-.47, -.47, 0., .47, -.47, 0., scarlet, .068);
        gate.wire(-.47, .47, 0., .47, .47, 0., scarlet, .068);
    }
    if (harbour && !iso.strategic) lights(b, iso, m);
    auto list = sprites(m, snap);
    for (auto& u : list) {
        auto p = anchor(m, iso, u);
        int radius = u.kind == Actor::shed ? 3 : u.kind == Actor::gantry || u.kind == Actor::pump ? 2 : 1;
        if (!iso.strategic && p.x >= -4 * iso.dx && p.x < b.w + 4 * iso.dx &&
            p.y >= -3 * iso.dy && p.y < b.h + 3 * iso.dy)
            b.oval({p.x + iso.dy / 2, p.y}, iso.dx * radius, iso.dy * radius, shadow, 98);
        if (u.id == selected) show_range(b, iso, m, u);
    }
    if (hover && m.contains(*hover)) {
        Model h{b, iso.at(m, *hover), double(iso.dx)};
        h.slab(-.5, -.5, 0, .5, .5, pearl, 56);
        for (double s : {-.5, .5}) {
            h.wire(s, -.5, 0., s, .5, 0., pearl, .082);
            h.wire(-.5, s, 0., .5, s, 0., pearl, .082);
        }
    }
    models(b, iso, m, snap, list, sprites_);
    if (!iso.strategic) for (const auto& u : list) {
        if (override_for(sprites_, u)) continue;
        Model g{b, anchor(m, iso, u), double(iso.dx)};
        if (g.origin.x < -9 * iso.dx || g.origin.x > b.w + 9 * iso.dx ||
            g.origin.y < -9 * iso.dx || g.origin.y > b.h + 9 * iso.dx) continue;
        if (!u.hp) {
            plume(g, g.at(0., 0., .16), phase, u.id, 0x28232a);
        } else if (u.kind == Actor::shed && harbour) {
            plume(g, g.at(-1.32, -.73, 3.2), phase, u.id, 0x95a9b0);
            b.glow(g.at(0., 1.1, .92), g.px(2.23), 0xf5943c, b.light(44));
        } else if (u.kind == Actor::pump && ((snap ? snap->feeds : m.initial_feeds) & bit(Load::pump))) {
            plume(g, g.at(-.54, -.21, 1.54), phase * 2, u.id, 0xbcdde3);
            b.glow(g.at(0., 0., 1.45), g.px(1.84), 0x66ffde, b.light(29));
        } else if (u.kind == Actor::train && u.hp) {
            g.flip = along_y(m, u.cell, Tile::rail);
            auto beam = g.at(3.08, 0., .4);
            b.quad(beam, g.at(3.08, .25, .4), g.at(5., .78), g.at(5., -.74), pearl, b.light(41));
            b.glow(g.at(3.09, 0., .39), g.px(1.44), amber, b.light(77));
        }
    }
    atmosphere(b, iso, rain);
    if (rain) {
        int drops = (b.w * b.h / 880) * b.look.rain / 100;
        for (int i = 0; i < drops; ++i) {
            auto n = hash(i + 853);
            if (b.look.style == WorldStyle::alpine) {
                int drift = rnd(5 * std::sin((phase + i) * .035));
                int x = int(((n + unsigned(phase / 2)) % b.w + b.w + drift) % b.w);
                int y = int((n / 83 + phase * (1 + n % 3)) % b.h);
                b.dot(x, y, 0xe3f9ff, 63 + n % 168);
                if (n % 5 == 0) {
                    b.dot(x + 1, y, 0xe3f9ff, 116);
                    b.dot(x, y - 1, 0xe3f9ff, 121);
                }
                continue;
            }
            int x = int((n - phase * 3u) % b.w), y = int((n / 83 + phase * (8 + n % 7)) % b.h);
            b.line({x, y}, {x - 2, y + 5 + int(n % 7)}, 0xb3d5ec, 32 + n % 42);
        }
    }
    spawn_markers(b, iso, m, snap);
    overlay(b, m, iso, list, snap, selected, selected_group, sprites_);
    Overview(rect, m).draw(b, m, cam, iso, list, snap && snap->flooded, selected, selected_group);
    b.present(dc, rect);
}

void WorldView::draw_brush_outline(HDC dc, RECT rect, const Project& m, const Camera& cam,
                                   Cell start, Cell end, bool rectangle, bool blocked) const {
    if (!m.contains(start) || !m.contains(end)) return;
    Iso iso(rect, m, cam);
    auto at = [&](Cell c, double u = 0., double v = 0.) {
        auto p = iso.at(c.x + u, c.y + v, m.terrain[m.index(c)].elevation);
        return POINT{rect.left + p.x, rect.top + p.y};
    };
    POINT path[5]{at(start), at(end)};
    int count = 2;
    if (rectangle || start == end) {
        const auto x = std::minmax(start.x, end.x), y = std::minmax(start.y, end.y);
        path[0] = at({x.first, y.first}, -.5, -.5);
        path[1] = at({x.second, y.first}, .5, -.5);
        path[2] = at({x.second, y.second}, .5, .5);
        path[3] = at({x.first, y.second}, -.5, .5);
        path[4] = path[0];
        count = 5;
    }
    const int saved = SaveDC(dc);
    if (!saved) return;
    IntersectClipRect(dc, rect.left, rect.top, rect.right, rect.bottom);
    Overview inset(rect, m);
    if (inset.w) ExcludeClipRect(dc, rect.left + inset.x - 2, rect.top + inset.y - 2,
                               rect.left + inset.x + inset.w + 2, rect.top + inset.y + inset.h + 2);
    SetBkMode(dc, TRANSPARENT);
    auto shadow_pen = CreatePen(PS_SOLID, 3, RGB(12, 24, 32));
    auto marker = CreatePen(PS_DOT, 1, blocked ? RGB(255, 115, 104) : RGB(255, 238, 131));
    if (shadow_pen) { SelectObject(dc, shadow_pen); Polyline(dc, path, count); }
    if (marker) { SelectObject(dc, marker); Polyline(dc, path, count); }
    RestoreDC(dc, saved);
    if (shadow_pen) DeleteObject(shadow_pen);
    if (marker) DeleteObject(marker);
}

bool WorldView::center_from_map(RECT rect, const Project& m, Camera& cam, POINT pt) const {
    Overview inset(rect, m);
    if (!inset.contains(rect, pt)) return false;
    const auto center = inset.center();
    const double du = (pt.x - rect.left - center.x) / (2 * inset.scale);
    const double dv = (pt.y - rect.top - center.y) / inset.scale;
    // Clamp in map space, not screen space. A slender rectangular map occupies
    // only a diagonal slice of the minimap, and the corners otherwise select air.
    const double hx = (m.width - 1) * .5, hy = (m.height - 1) * .5;
    const double x = std::clamp(dv + du, -hx, hx), y = std::clamp(dv - du, -hy, hy);
    const auto pitch = Iso(rect, m, cam).pitch;
    cam.pan_x = rnd((y - x) * 2 * pitch);
    cam.pan_y = rnd(-(x + y) * pitch);
    return true;
}

POINT WorldView::cell_center(RECT rect, const Project& m, const Camera& cam, Cell cell) const {
    const auto elevation = m.contains(cell) ? m.terrain[m.index(cell)].elevation : 0;
    const auto point = Iso(rect, m, cam).at(cell.x, cell.y, elevation);
    return {rect.left + point.x, rect.top + point.y};
}

double WorldView::pitch(RECT rect, const Project& m, const Camera& cam) const {
    return Iso(rect, m, cam).pitch;
}

void WorldView::center_cell(RECT rect, const Project& m, Camera& cam, Cell cell) const {
    if (!m.contains(cell)) return;
    const auto center = Iso(rect, m, cam).at(m, cell);
    cam.pan_x += (rect.right - rect.left) / 2 - center.x;
    cam.pan_y += (rect.bottom - rect.top) / 2 - center.y;
}

void WorldView::fit_map(RECT rect, const Project& m, Camera& cam) const {
    cam = {};
    const double fit = fit_pitch(rect, m);
    if (fit < 2) cam.zoom = 45;
    else if (large_map(m)) cam.zoom = std::min(230, int(fit) * 10 + 30);
}

void WorldView::zoom_at(RECT rect, const Project& m, Camera& cam, POINT cursor, int wheel_steps) const {
    if (!wheel_steps || !PtInRect(&rect, cursor)) return;
    Iso before(rect, m, cam);
    int next = std::clamp(cam.zoom + std::clamp(wheel_steps, -20, 20) * 10, 45, 230);
    if (next == cam.zoom) return;
    cam.zoom = next;
    Iso after(rect, m, cam);
    if (before.pitch == after.pitch) return;
    const auto center = Overview(rect, m).contains(rect, cursor);
    const int x = center ? (rect.right - rect.left) / 2 : cursor.x - rect.left;
    const int y = center ? (rect.bottom - rect.top) / 2 : cursor.y - rect.top;
    // Scale relative to the world point under the cursor, including any pan.
    cam.pan_x += x - after.ox - rnd((x - before.ox) * after.pitch / before.pitch);
    cam.pan_y += y - after.oy - rnd((y - before.oy) * after.pitch / before.pitch);
}

std::optional<Cell> WorldView::pick(RECT rect, const Project& m, const Camera& cam, POINT pt) const {
    if (!PtInRect(&rect, pt) || Overview(rect, m).contains(rect, pt)) return std::nullopt;
    Iso iso(rect, m, cam);
    const int x = pt.x - rect.left, y = pt.y - rect.top;
    std::optional<Cell> result;
    int nearest = -1;
    int distance = iso.dx;
    // Invert the flat diamond coordinate, then test the small neighbourhood
    // capable of overlapping it across elevations 0..7. Keep original tie order.
    const auto u = (x - iso.ox) / (2. * iso.pitch), v = (y - iso.oy) / iso.pitch;
    const int left = int(std::floor((v + u) * .5)), top = int(std::floor((v - u) * .5));
    for (int cy = std::max(0, top - 2); cy <= std::min(m.height - 1, top + 6); ++cy)
        for (int cx = std::max(0, left - 2); cx <= std::min(m.width - 1, left + 6); ++cx) {
        auto p = iso.at(m, {cx, cy});
        int d = std::abs(x - p.x) + 2 * std::abs(y - p.y);
        if (d < distance || (d == distance && cx + cy > nearest)) {
            nearest = cx + cy;
            distance = d;
            result = Cell{cx, cy};
        }
    }
    return result;
}

std::uint32_t WorldView::pick_unit(RECT rect, const Project& m, const Snapshot* snap,
                                  const Camera& cam, POINT pt) const {
    if (!PtInRect(&rect, pt) || Overview(rect, m).contains(rect, pt)) return 0;
    Iso iso(rect, m, cam);
    iso.ox -= pt.x - rect.left;
    iso.oy -= pt.y - rect.top;
    Canvas one(1, 1);
    if (look_) one.look.style = look_->style;
    auto list = sprites(m, snap);
    // A visible health bar remains a valid target when a roof hides the unit.
    if (!iso.strategic) for (auto u = list.rbegin(); u != list.rend(); ++u) {
        auto bar = bar_for(*u, anchor(m, iso, *u), iso.dx, sprites_);
        if (bar && bar->x <= 1 && bar->x + bar->length >= 0 && bar->y <= 1 && bar->y >= -3)
            return u->id;
    }
    models(one, iso, m, snap, list, sprites_);
    if (one.hit) return one.hit;
    auto cell = pick(rect, m, cam, pt);
    for (const auto& u : list) if (u.hp && u.cell == cell && !override_for(sprites_, u)) return u.id;
    return 0;
}

std::vector<std::uint32_t> WorldView::units_in_box(RECT viewport, const Project& project, const Snapshot& frame,
                                                 const Camera& camera, RECT box) const {
    std::vector<std::uint32_t> units;
    RECT clipped{};
    if (!IntersectRect(&clipped, &viewport, &box)) return units;
    const Iso iso(viewport, project, camera);
    const Overview inset(viewport, project);
    for (const auto& unit : frame.units) {
        if (unit.hp <= 0) continue;
        const auto ground = anchor(project, iso, unit);
        const POINT position{ground.x + viewport.left, ground.y + viewport.top};
        if (PtInRect(&clipped, position) && !inset.contains(viewport, position)) units.push_back(unit.id);
    }
    return units;
}
} // namespace sy
