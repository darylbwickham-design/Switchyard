#include "rts_player_win.hpp"

#include "audio_win.hpp"
#include "arsenal.hpp"
#include "rts_behaviors.hpp"
#include "duel.hpp"
#include "rts_checkpoint.hpp"
#include "rts_travel.hpp"
#include "ui_scale.hpp"
#include "group_orders.hpp"
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <string_view>
#include <utility>

namespace sy {
namespace {
using namespace rts;
using Text = std::wstring;
using Clock = std::chrono::steady_clock;
using Color = COLORREF;

constexpr Color night = RGB(11, 19, 26), panel = RGB(19, 31, 40), raised = RGB(29, 45, 55);
constexpr Color line = RGB(54, 76, 85), white = RGB(238, 244, 238), quiet = RGB(158, 184, 192);
constexpr Color mint = RGB(79, 229, 194), coral = RGB(255, 105, 89), gold = RGB(255, 196, 86);
constexpr Color team(int side) { return side == human ? mint : coral; }
int round_int(double n) { return int(std::lround(n)); }

Text wide(std::string_view s) {
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    Text result(n, L' ');
    if (n) MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), result.data(), n);
    return result;
}
Text number(int value) { return std::to_wstring(value); }
Text clock_label(int tick) {
    const int seconds = tick / ticks_per_second;
    return number(seconds / 60) + (seconds % 60 < 10 ? L":0" : L":") + number(seconds % 60);
}
Text seconds(int ticks) {
    return number((ticks + ticks_per_second - 1) / ticks_per_second) + L"s";
}
RECT box(int x, int y, int w, int h) { return {x, y, x + w, y + h}; }
RECT between(POINT a, POINT b) {
    return {std::min(a.x, b.x), std::min(a.y, b.y), std::max(a.x, b.x) + 1, std::max(a.y, b.y) + 1};
}
void fill(HDC dc, RECT r, Color c) {
    SetDCBrushColor(dc, c);
    FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void border(HDC dc, RECT r, Color c) {
    SetDCBrushColor(dc, c);
    FrameRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}
void stroke(HDC dc, POINT a, POINT b, Color c) {
    auto old = SelectObject(dc, GetStockObject(DC_PEN));
    SetDCPenColor(dc, c);
    MoveToEx(dc, a.x, a.y, nullptr);
    LineTo(dc, b.x, b.y);
    SelectObject(dc, old);
}
void facet(HDC dc, Color c, std::initializer_list<POINT> points) {
    auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
    auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, c);
    Polygon(dc, points.begin(), int(points.size()));
    SelectObject(dc, brush);
    SelectObject(dc, pen);
}
void label(HDC dc, HFONT font, RECT area, const Text& text, Color color, UINT align = DT_LEFT) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.c_str(), int(text.size()), &area,
              DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS | align);
    SelectObject(dc, old);
}
void meter(HDC dc, int x, int y, int width, int height, int value, int limit, Color color) {
    fill(dc, box(x - 1, y - 1, width + 2, height + 2), night);
    fill(dc, box(x, y, width, height), line);
    const int used = std::clamp(MulDiv(value, width, std::max(1, limit)), 0, width);
    if (used) fill(dc, box(x, y, used, height), color);
}
struct Typeface {
    HFONT font;
    explicit Typeface(int height, int weight = FW_MEDIUM, const wchar_t* face = L"Segoe UI")
        : font(CreateFontW(-height, 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, face)) {}
    ~Typeface() { if (font) DeleteObject(font); }
    operator HFONT() const noexcept { return font; }
};

// The renderer and the vector overlay share a top-down surface. Shade terrain
// directly on it so explored tiles keep the authored textures beneath the fog.
struct Surface {
    HDC dc{CreateCompatibleDC(nullptr)};
    HBITMAP bitmap{};
    HGDIOBJ previous{};
    std::uint32_t* pixels{};
    int width{}, height{};
    void reset() {
        if (bitmap) {
            SelectObject(dc, previous);
            DeleteObject(bitmap);
        }
        bitmap = nullptr;
        pixels = nullptr;
    }
    bool resize(int w, int h) {
        if (!dc || w < 1 || h < 1) return false;
        if (bitmap && w == width && h == height) return true;
        reset();
        BITMAPINFO info{};
        auto& header = info.bmiHeader;
        header.biSize = sizeof(header);
        header.biWidth = width = w;
        header.biHeight = -(height = h);
        header.biPlanes = 1;
        header.biBitCount = 32;
        header.biCompression = BI_RGB;
        void* bytes{};
        bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bytes, nullptr, 0);
        if (!bitmap) return false;
        pixels = static_cast<std::uint32_t*>(bytes);
        previous = SelectObject(dc, bitmap);
        return true;
    }
    ~Surface() {
        reset();
        if (dc) DeleteDC(dc);
    }
};

void ore(HDC dc, POINT p, int d, Cell cell) {
    const int x = p.x, y = p.y;
    if (d <= 3) {
        fill(dc, box(x - 2, y - 2, 5, 5), night);
        fill(dc, box(x - 1, y - 1, 3, 3), gold);
        return;
    }
    unsigned seed=(cell.x*31147u+cell.y*33257u);
    auto random=[&](int limit) {
        seed=seed*1664525u+1013904223u;
        return int((seed>>8)%std::max(1,limit));
    };
    for (int i=0; i<23; ++i) {
        int a=x+random(3*d)-3*d/2;
        int b=y+random(d)-d/2;
        int r=std::max(2,d/5+random(d/3));
        facet(dc,RGB(57,37,25),{{a-r,b},{a,b-r/3},{a+r,b},{a,b+r/2}});
        facet(dc,RGB(134,77,38),{{a-r,b},{a,b-r/2},{a+r,b-1},{a,b+1}});
    }
    auto shard = [&](int a,int b,int height,int lean) {
        const int r = std::max(2, height / 5);
        POINT peak{a+lean,b-height}, cap{a+lean*3/4,b-height+r*2};
        POINT l{cap.x-r,cap.y-r/2},right{cap.x+r,cap.y-r/2};
        facet(dc,RGB(125,57,25),{{a-r,b-1},l,peak,right,{a+r,b-1},{a,b+r/2}});
        facet(dc,RGB(253,179,30),{l,cap,{a,b+r/2},{a-r,b-1}});
        facet(dc,RGB(180,77,17),{cap,right,{a+r,b-1},{a,b+r/2}});
        facet(dc,RGB(255,237,136),{peak,cap,l});
        facet(dc,RGB(251,158,31),{peak,right,cap});
        facet(dc,RGB(224,116,24),{l,cap,{a-r,b-r/2}});
        stroke(dc,peak,l,RGB(255,251,201));
        stroke(dc,cap,{a,b},RGB(255,213,73));
    };
    shard(x-d*3/4,y+d/6,d+random(d),-d/2);
    shard(x+d*3/4,y+d/5,d+random(d),d/2);
    shard(x,y+d/2,2*d+random(d/2),random(d)-d/2);
    for (int i=0;i<5;++i)
        shard(x+random(2*d)-d,y+random(d/3)+d/3,d/2+random(d/2),random(d/2)-d/4);
}

void pennant(HDC dc, POINT point, int side, int d, bool mobile_unit) {
    const Color color = team(side);
    const int x = point.x, y = point.y;
    if (d < 4) {
        fill(dc, box(x - 2, y - 2, 5, 5), night);
        fill(dc, box(x - 1, y - 1, 3, 3), color);
        return;
    }
    const int r = std::clamp(d / 2, 3, 9);
    const int a = x - (mobile_unit ? 1 : 2) * d, b = y - (mobile_unit ? 1 : 2) * d;
    stroke(dc, {a - 1, b}, {a - 1, b - 3*r}, night);
    stroke(dc, {a, b}, {a, b - 3*r}, white);
    if (side == human) {
        fill(dc, box(a, b - 3*r, 3*r + 1, 2*r), night);
        fill(dc, box(a + 1, b - 3*r + 1, 3*r - 1, 2*r - 2), color);
        fill(dc, box(a + r, b - 3*r + 1, 1, 2*r - 2), night);
    } else {
        facet(dc, night, {{a, b - 3*r - 1}, {a + 4*r, b - 2*r}, {a, b - r + 1}});
        facet(dc, color, {{a + 1, b - 3*r + 1}, {a + 3*r, b - 2*r}, {a + 1, b - r - 1}});
    }
}

// Match the inset in WorldView for markers, cursor exclusion and fog.
struct Radar {
    RECT area{};
    POINT center{};
    double scale{};
    Radar(RECT viewport, const Project& p) {
        const int w = viewport.right - viewport.left, h = viewport.bottom - viewport.top;
        if (w < 500 || h < 340) return;
        const int width = std::clamp(w / 6, 114, 208), height = width / 2 + 8;
        area = box(viewport.left + 12, viewport.bottom - 12 - height, width, height);
        center = {area.left + width / 2, area.top + height / 2};
        scale = double(width - 16) / (p.width + p.height);
    }
    POINT at(const Project& p, Cell c) const {
        const double x = c.x - .5 * (p.width - 1), y = c.y - .5 * (p.height - 1);
        return {center.x + round_int((x-y)*scale), center.y + round_int((x+y)*scale/2)};
    }
    Cell cell(const Project& p, POINT pt) const {
        const double x = (pt.x - center.x) / (2 * scale), y = (pt.y - center.y) / scale;
        return {std::clamp(round_int((p.width - 1) * .5 + x + y), 0, p.width - 1),
                std::clamp(round_int((p.height - 1) * .5 + y - x), 0, p.height - 1)};
    }
    void dot(HDC dc, const Project& p, Cell c, Color color, int r) const {
        if (!scale) return;
        const auto pt = at(p, c);
        fill(dc, box(pt.x-r, pt.y-r, 2*r+1, 2*r+1), color);
    }
};

bool on_screen(RECT viewport, POINT p, int margin) {
    InflateRect(&viewport, margin, margin);
    return PtInRect(&viewport, p) != FALSE;
}
void clip_world(HDC dc, RECT viewport, const Radar& radar) {
    IntersectClipRect(dc, viewport.left, viewport.top, viewport.right, viewport.bottom);
    const auto& r = radar.area;
    if (radar.scale) ExcludeClipRect(dc, r.left - 2, r.top - 2, r.right + 2, r.bottom + 2);
}

// The painted atlas uses straight alpha. Windows' alpha blender needs BGRA
// premultiplied by coverage, so keep a reusable staging bitmap on this thread.
bool painted_sprite(HDC dc, POINT pt, int half, const SpriteBank* bank, const Type& t,
                    int side, int heading, int tick) {
    if (!bank || t.art) return false;
    const auto& override_slot = (*bank)[std::size_t(rts_actor(t,side))];
    if (!override_slot) return false;
    const auto source = sprite_frame(*override_slot,heading,tick);
    if (!source.tile_width || source.pixels.empty()) return false;
    thread_local Surface scratch;
    if (!scratch.resize(source.width,source.height)) return false;
    GdiFlush();
    for (std::size_t i=0; i<source.pixels.size(); ++i) {
        const auto pixel = source.pixels[i];
        const auto a = pixel>>24;
        scratch.pixels[i] = a<<24 | ((((pixel&0xff00ff)*(a+1))>>8)&0xff00ff)
                                  | ((((pixel&0xff00)*(a+1))>>8)&0xff00);
    }
    const int w = std::max(1,MulDiv(2*half,source.width,source.tile_width));
    const int h = std::max(1,MulDiv(2*half,source.height,source.tile_width));
    AlphaBlend(dc,pt.x-MulDiv(w,source.pivot_x,source.width),pt.y-MulDiv(h,source.pivot_y,source.height),
               w,h,scratch.dc,0,0,source.width,source.height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    return true;
}

void draw_asset(HDC dc, const Type& t, int side, int heading, POINT pt, int d, int tick,
                const SpriteBank* bank) {
    if (d<4) { pennant(dc,pt,side,d,mobile(t.role)); return; }
    if (!painted_sprite(dc,pt,2*d,bank,t,side,heading,tick))
        art::draw_model(dc,t.art ? int(t.art) : art::default_model(t),side,heading,pt.x,pt.y,2*d,tick);
}

void ring(HDC dc, POINT center, int radius, Color color, int tick, int parts = 48) {
    const double theta=6.283185307179586/parts;
    auto point=[&](double t) {
        return POINT{center.x+round_int(std::cos(t)*radius),center.y+round_int(std::sin(t)*radius*.5)};
    };
    for (int i=0;i<parts;++i) {
        double t=(i+tick%120/120.)*theta;
        const auto a=point(t),b=point(t+.73*theta);
        stroke(dc,{a.x,a.y+1},{b.x,b.y+1},night);
        stroke(dc,a,b,color);
    }
}
bool zone(const Goal& goal) { return goal.kind==1 || goal.kind==3; }
void draw_zone(HDC dc, const Goal& goal, RECT viewport, const Project& p, const WorldView& view,
               const Camera& camera, int tick) {
    if (!zone(goal) || !p.contains(goal.center)) return;
    const auto center=view.cell_center(viewport,p,camera,goal.center);
    const auto radius=round_int(2.82842712*view.pitch(viewport,p,camera)*std::clamp(goal.radius,1,64));
    if (!on_screen(viewport,center,radius+30)) return;
    const Color beacon=goal.kind==1 ? gold : RGB(108,217,255);
    ring(dc,center,radius,beacon,tick,64);
    for (int s : {-1,1}) {
        const int x=center.x+radius*s;
        stroke(dc,{x,center.y},{x,center.y-22},night);
        stroke(dc,{x+1,center.y},{x+1,center.y-22},beacon);
        facet(dc,beacon,{{x,center.y-22},{x+s*11,center.y-18},{x,center.y-14}});
    }
}
void radar_zone(HDC dc, const Radar& radar, const Goal& goal, const Project& p) {
    if (!radar.scale || !zone(goal) || !p.contains(goal.center)) return;
    const auto center=radar.at(p,goal.center);
    auto mark=box(center.x-4,center.y-4,9,9);
    border(dc,mark,gold);
    InflateRect(&mark,1,1);
    border(dc,mark,night);
}
} // namespace

Snapshot rts_preview(const rts::Definition& def) {
    Snapshot result;
    result.feeds = 7;
    std::uint32_t index = 0;
    for (const auto& start : def.starts) {
        ++index;
        auto* t = rts::find_type(def, start.type);
        if (!t) continue;
        const auto c = start.cell;
        result.units.push_back({index, rts_actor(*t, start.side), c,
                                c.x * 256, c.y * 256, t->hp, t->hp, start.side ? 4 : 0});
    }
    return result;
}

void draw_rts_overlay(HDC dc, RECT viewport, const Project& p, const rts::Definition& def,
                      const WorldView& view, const Camera& camera, const SpriteBank* bank) {
    const Radar radar(viewport, p);
    const auto saved = SaveDC(dc);
    clip_world(dc, viewport, radar);
    const int d = std::max(1, round_int(view.pitch(viewport, p, camera)));
    draw_zone(dc,def.goal,viewport,p,view,camera,0);
    for (const auto& deposit : def.deposits) if (p.contains(deposit.cell)) {
        auto pt = view.cell_center(viewport, p, camera, deposit.cell);
        if (on_screen(viewport, pt, 3*d)) ore(dc, pt, d, deposit.cell);
    }
    struct Piece { POINT point; const Type* type; int side; };
    std::vector<Piece> pieces;
    for (const auto& start : def.starts) if (p.contains(start.cell)) {
        const auto pt = view.cell_center(viewport,p,camera,start.cell);
        const auto* kind = rts::find_type(def,start.type);
        if (kind && on_screen(viewport,pt,9*d)) pieces.push_back({pt,kind,start.side});
    }
    std::stable_sort(pieces.begin(),pieces.end(),[](const Piece& a,const Piece& b) {
        return a.point.y<b.point.y;
    });
    for (auto& piece : pieces)
        draw_asset(dc,*piece.type,piece.side,piece.side ? 4 : 0,piece.point,d,0,bank);
    RestoreDC(dc, saved);
    for (const auto& dp : def.deposits) if (p.contains(dp.cell)) radar.dot(dc, p, dp.cell, gold, 1);
    for (const auto& s : def.starts) if (p.contains(s.cell)) radar.dot(dc, p, s.cell, team(s.side), 2);
    radar_zone(dc,radar,def.goal,p);
}

namespace {

enum class Button { pause, speed, home, fit, audio, exit, replay, structures, units, recipe,
                    earlier, later, halt, refund, army, gatherers, next_factory, focus, walk, strike, mine,
                    controls, save, load, resume, abort, focus_queue, undo_queue, member, more_members };
struct Hit { RECT bounds; Button button; Id type{}; bool enabled{true}; };
enum class TargetMode { automatic, walk, strike, mine };
struct Spark {
    int tick;
    Cell from, to;
    int side;
    bool burst;
    Weapon weapon{};
    bool airborne{};
    Color accent() const {
        if (burst) return RGB(255,107,32);
        switch (weapon) {
        case Weapon::chain:
        case Weapon::frost: return RGB(57,194,255);
        case Weapon::emp: return RGB(188,109,255);
        case Weapon::fire:
        case Weapon::blast:
        case Weapon::mortar: return RGB(255,137,31);
        default: return team(side);
        }
    }
};
struct Match {
    Project map;
    const Definition& def;
    std::unique_ptr<World> game;
    int network{};
    std::string address;
    Duel duel;
    OrderLog history;
    std::optional<Restore> restoring;
    int local_side() const { return network == 2 ? computer : human; }
    int rival_side() const { return network == 2 ? human : computer; }
    Result local_result() const {
        const auto outcome = state().result;
        if (network != 2) return outcome;
        return outcome == Result::victory ? Result::defeat : outcome == Result::defeat ? Result::victory : outcome;
    }
    const State& state() const { return game->state(); }
    const Economy& cash() const { return state().sides[local_side()]; }
    const Type& type(Id id) const { return *find_type(def, id); }
    const Entity* unit(Id id) const {
        const auto& all = state().entities;
        auto it = std::ranges::find(all, id, &Entity::id);
        return it == all.end() || it->hp <= 0 ? nullptr : &*it;
    }
    int sight(Cell c) const {
        return !map.contains(c) ? 0 : !def.fog ? 2 : state().visibility[local_side()][map.index(c)];
    }
    bool seen(const Entity& e) const {
        return e.hp > 0 && (e.side == local_side() ||
               (sight(e.cell) == 2 && !rts::cloaked(state(),e.id,local_side())));
    }
    bool playing() const { return state().result == Result::playing; }
    bool ready(Id id) const {
        return !id || std::ranges::any_of(state().entities, [this,id](const Entity& e) {
            return e.side == local_side() && e.type == id && !e.construction && e.hp > 0;
        });
    }
    WorldView view;
    GameAudio sound;
    Camera camera;
    Surface surface;
    Typeface title{23, FW_BOLD}, body{16, FW_SEMIBOLD}, small{14, FW_NORMAL}, mono{16, FW_BOLD, L"Consolas"};
    Snapshot frame;
    HWND hwnd{}, owner{};
    RECT board{};
    POINT mouse{-1,-1}, pan_start{};
    std::optional<POINT> anchor;
    bool panning{}, scrolling{}, paused{}, train_tab{};
    int half_steps{2}, first{}, rows{1}, roster_offset{};
    TargetMode target_mode{};
    bool guide{}, before_guide{}, opening{true};
    Id shown_queue{}, pressed_unit{};
    UiScale ui;
    int map_wheel{}, list_wheel{};
    Typeface heading{18,FW_BOLD}, caption{13,FW_SEMIBOLD}, readout{18,FW_BOLD,L"Consolas"};
    static RECT layout(int width,int height) {
        const int sidebar_width=std::clamp(width/4,270,328);
        return {0,height>=660?62:54,width-sidebar_width,height-(height>=660?54:42)};
    }
    void clear_tools() {
        target_mode=TargetMode::automatic;
        placement=0;
    }
    void open_guide(bool show){
        if(show==guide)return;
        if(show){
            before_guide=paused;if(!network)paused=true;
            clear_tools();directions={};anchor.reset();scrolling=panning=false;
            if(hwnd && GetCapture()==hwnd)ReleaseCapture();
        }
        else if(!network){paused=before_guide;last=Clock::now();}
        guide=show;buttons.clear();
    }
    void start_on_order() {
        if(!network && opening && paused && !state().tick){paused=false;last=Clock::now();}
        opening=false;
    }
    Id placement{};
    std::vector<Id> selection;
    std::array<std::vector<Id>, 9> groups;
    std::vector<Hit> buttons;
    std::vector<Spark> flashes;
    Text information;
    bool warning{};
    Clock::time_point last{}, until{};
    Clock::duration elapsed{};
    TravelView travel;
    std::optional<Cell> marker;
    Color marker_color{mint};
    int marked_at{};
    std::array<bool, 4> directions{};
    std::optional<Result> result;

    Match(HWND parent, const Project& p, const SceneLook& look, const SpriteBank& sprites, const Definition& definition)
        : map(p), def(definition), owner(parent) {
        map.placements.clear();
        map.waves.clear();
        map.mission.reset();
        visuals = &sprites;
        view.set_sprites(&sprites);
        view.set_look(&look);
    }
    const SpriteBank* visuals{};
    POINT center(Cell cell) const { return view.cell_center(board, map, camera, cell); }
    int d() const { return std::max(1, round_int(view.pitch(board, map, camera))); }
    POINT project_motion(Cell reference, TravelPoint at) const {
        auto point = center(reference);
        const double pitch = view.pitch(board, map, camera);
        const double x = at.x-reference.x, y = at.y-reference.y;
        const double z = at.z-map.terrain[map.index(reference)].elevation;
        point.x += round_int((x-y) * 2 * pitch);
        point.y += round_int((x+y-z) * pitch);
        return point;
    }
    POINT anchor_of(const Entity& e) const {
        return project_motion(e.cell,travel.position(map,e));
    }
    const Entity* primary() const { return selection.empty() ? nullptr : unit(selection.front()); }
    const Entity* producer(Id type_id) const {
        const auto* selected = primary();
        if (selected && selected->type == type_id && !selected->construction && selected->side == local_side())
            return selected;
        const Entity* best{};
        for (const auto& e : state().entities)
            if (e.type == type_id && !e.construction && e.hp && e.side == local_side() &&
                (!best || best->queue.size() > e.queue.size())) best = &e;
        return best;
    }
    void tell(Text message, bool error = false) {
        information = std::move(message);
        warning = error;
        until = Clock::now() + std::chrono::seconds(4);
    }
    void ping(Cell cell, Color color) {
        marker = cell;
        marker_color = color;
        marked_at = state().tick;
    }
    void synchronize() {
        frame.tick = state().tick;
        frame.feeds = 7;
        frame.units.clear();
        for (auto& e : state().entities) if (seen(e)) {
            const auto& t = type(e.type);
            if (mobile(t.role)) travel.record(map,e,state().tick);
            frame.units.push_back({e.id, rts_actor(t, e.side), e.cell, e.x256, e.y256, e.hp, t.hp, e.facing});
        }
        travel.finish(state().tick);
        std::erase_if(selection, [&](Id id) { const auto* e = unit(id); return !e || !seen(*e); });
        if(target_mode!=TargetMode::automatic&&!can_target(target_mode))clear_tools();
    }
    void home() {
        for (auto& e : state().entities) if (e.side == local_side() && type(e.type).role == Role::headquarters) {
            view.fit_map(board, map, camera);
            while (camera.zoom < 230 && d() < 16) camera.zoom += 10;
            camera.zoom = std::min(camera.zoom, 230);
            view.center_cell(board, map, camera, e.cell);
            return;
        }
    }
    void reset() {
        game = std::make_unique<World>(map, def);
        if (network) duel.open(network == 1,*game,address);
        else history = OrderLog(*game);
        restoring.reset();
        selection.clear();
        groups = {};
        flashes.clear();
        anchor.reset();
        marker.reset();
        panning = scrolling = train_tab = false;
        opening=!network; guide=false; clear_tools();shown_queue=pressed_unit=0;
        paused = !network;
        first = 0;
        half_steps = 2;
        placement = 0;
        travel.clear();
        elapsed = {};
        last = Clock::now();
        home();
        synchronize();
        for (const auto& e : state().entities) if (e.side == local_side() && type(e.type).role == Role::harvester) {
            selection.push_back(e.id);
            break;
        }
        tell(selection.empty() ? L"Build a factory, train a harvester and send it to amber ore." :
             L"Harvester selected. Right-click amber ore to start collecting.");
        buttons.clear();
    }
    void choose(std::vector<Id> ids, bool additive, bool group) {
        clear_tools();
        roster_offset=0;until={};warning=false;
        if (!additive || !group || (primary() && primary()->side != local_side())) selection.clear();
        if (group) std::erase_if(selection, [&](Id id) {
            const auto* e = unit(id);
            return !e || !mobile(type(e->type).role);
        });
        for (Id id : ids) {
            const auto* e = unit(id);
            if (!e || !seen(*e) || (group && (e->side != local_side() || !mobile(type(e->type).role)))) continue;
            if (selection.size() >= max_control_group) break;
            if (std::ranges::find(selection, id) == selection.end()) selection.push_back(id);
        }
        const auto* e = primary();
        if (e && e->side == local_side() && !mobile(type(e->type).role)) {
            first = 0;
            train_tab = type(e->type).role == Role::factory;
        }
        placement = 0;
    }
    void focus_unit(Id id) {
        if(const auto* e=unit(id);e&&seen(*e))view.center_cell(board,map,camera,e->cell);
    }
    void target_order(TargetMode intent) {
        if (target_mode==intent) {clear_tools();return;}
        if(!can_target(intent)){tell(L"Select a suitable unit for this order.",true);return;}
        placement=0;target_mode=intent;
    }
    bool can_target(TargetMode intent) const {
        return std::ranges::any_of(selection,[&](Id id){
            auto* e=unit(id); if(!e || e->side!=local_side() || e->construction)return false;
            const auto& t=type(e->type);
            return intent==TargetMode::strike ? t.damage>0 :
                   intent==TargetMode::mine ? t.role==Role::harvester : mobile(t.role);
        });
    }
    void select_role(Role role) {
        std::vector<Id> ids;
        for (auto& e : state().entities)
            if (e.side == local_side() && type(e.type).role == role && e.hp) ids.push_back(e.id);
        if (ids.empty()) { tell(L"No available units of that role.", true); return; }
        choose(std::move(ids), false, true);
        if (auto* e = primary()) view.center_cell(board, map, camera, e->cell);
    }
    void next_factory() {
        auto* current = primary();
        const Entity* next{};
        for (const auto& e : state().entities) {
            if (e.side != local_side() || e.construction || type(e.type).role != Role::factory) continue;
            if (!next) next = &e;
            if (!current || e.id > current->id) { next = &e; break; }
        }
        if (!next) { tell(L"Build a factory first.", true); return; }
        choose({next->id}, false, false);
        view.center_cell(board, map, camera, next->cell);
    }
    bool issue_order(const Order& order, std::string& reason) {
        if (restoring) { reason = "Wait for the quicksave to load, or press Esc to cancel."; return false; }
        if (network) return duel.submit(order,reason);
        return history.issue(*game,order,reason);
    }
    std::filesystem::path save_file() const {
        wchar_t path[32768]{};
        const auto size=GetEnvironmentVariableW(L"LOCALAPPDATA",path,DWORD(std::size(path)));
        if (!size || size>=std::size(path)) return {};
        return std::filesystem::path(path)/L"Switchyard"/L"RTS"/(std::to_wstring(history.origin())+L".syquick");
    }
    void quicksave(bool load) {
        if (network) { tell(L"Quicksaves are available in solo matches.",true); return; }
        const auto path=save_file();
        std::error_code error;
        std::string reason;
        if (path.empty()) { tell(L"Local save folder unavailable.",true); return; }
        placement = 0;
        if (load) {
            const auto size=std::filesystem::file_size(path,error);
            if (error) { tell(L"No quicksave for this map and ruleset.",true); return; }
            if (size>OrderLog::max_bytes) { tell(L"Quicksave file is too large.",true); return; }
            std::ifstream in(path,std::ios::binary);
            std::string bytes(std::size_t(size),'\0');
            if (!in.read(bytes.data(),std::streamsize(size)) || in.peek()!=std::char_traits<char>::eof()) {
                tell(L"Could not read the quicksave.",true);
                return;
            }
            if (!restoring.emplace().begin(map,def,bytes,reason)) {
                restoring.reset();
                tell(wide(reason),true);
            }
            return;
        }
        const auto bytes=history.checkpoint(*game,reason);
        if (bytes.empty()) { tell(wide(reason),true); return; }
        std::filesystem::create_directories(path.parent_path(),error);
        wchar_t staging[MAX_PATH]{};
        if (error || !GetTempFileNameW(path.parent_path().c_str(),L"syq",0,staging)) {
            tell(L"Could not prepare the local save folder.",true);
            return;
        }
        std::ofstream out(staging,std::ios::binary|std::ios::trunc);
        out.write(bytes.data(),std::streamsize(bytes.size()));
        out.close();
        if (!out || !MoveFileExW(staging,path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
            DeleteFileW(staging);
            tell(L"Could not write the quicksave. Previous save retained.",true);
            return;
        }
        tell(L"Saved at "+clock_label(state().tick)+L"   ·   F9 loads this match");
    }
    void restore_slice() {
        const auto until_time=Clock::now()+std::chrono::milliseconds(12);
        std::string reason;
        do {
            if (!restoring->advance(reason)) {
                restoring.reset();
                tell(wide(reason),true);
                return;
            }
            if (!restoring->ready()) continue;
            restoring->commit(game,history);
            restoring.reset();
            selection.clear();
            groups = {};
            flashes.clear();
            buttons.clear();
            marker.reset();
            clear_tools();shown_queue=0;opening=false;
            result.reset();
            paused=true;
            travel.clear();
            elapsed={};
            last=Clock::now();
            if (GetCapture()==hwnd) ReleaseCapture();
            synchronize();
            home();
            tell(L"Loaded at "+clock_label(state().tick)+L"   ·   Space resumes");
            return;
        } while (Clock::now()<until_time);
    }
    const Entity* source_for(const Type& t,std::string* reason=nullptr) const {
        const auto* preferred=producer(t.producer);
        if(!preferred){if(reason)*reason="Build "+type(t.producer).name+" first.";return nullptr;}
        std::string why;
        auto accepts=[&](const Entity& e){
            return game->can_issue(local_side(),{Command::train,e.id,{},t.id},why);
        };
        if(accepts(*preferred))return preferred;
        if(reason)*reason=why;
        // Never silently redirect a player's explicitly selected factory.
        if(primary()==preferred)return nullptr;
        for(const auto& e:state().entities)
            if(e.side==local_side()&&e.type==t.producer&& &e!=preferred&&accepts(e))return &e;
        return nullptr;
    }
    void order_recipe(Id id) {
        target_mode=TargetMode::automatic;
        const auto& t = type(id);
        if (!mobile(t.role)) {
            if (placement == id) { placement = 0; return; }
            if (!ready(t.prerequisite)) { tell(L"Requires " + wide(type(t.prerequisite).name), true); return; }
            if (cash().credits < t.cost) { tell(L"Insufficient credits.", true); return; }
            placement = id;
            tell(L"Choose an open site near your base.");
            return;
        }
        std::string why;
        auto* source = source_for(t,&why);
        if (!source) { tell(wide(why), true); return; }
        const Id factory = source->id;
        if (!issue_order({Command::train, factory, {}, t.id}, why)) { tell(wide(why), true); return; }
        shown_queue=factory;
        // Training from the side panel should not disband the current squad.
        if (!primary() || primary()->side!=local_side()) selection={factory};
        start_on_order();
        tell((network ? L"Requested " : L"Queued ") + wide(t.name) + L" at " + wide(type(t.producer).name) + L".");
        sound.play(EventKind::transfer_started);
    }
    void place(Cell cell) {
        std::string reason;
        if (!issue_order({Command::build, 0, cell, placement}, reason)) {
            tell(wide(reason), true);
            return;
        }
        tell((network ? L"Requested " : L"Building ") + wide(type(placement).name) + L".");
        start_on_order();
        ping(cell, mint);
        sound.play(EventKind::transfer_started);
        synchronize();
        for (const auto& e : state().entities)
            if (e.side == local_side() && e.cell == cell && e.type == placement) selection = {e.id};
        if (!(GetKeyState(VK_SHIFT) & 0x8000)) placement = 0;
    }
    void cancel_job(Id factory=0) {
        const auto* selected = factory?unit(factory):primary();
        if (!selected || selected->side != local_side()) { tell(L"Select a construction site or factory.", true); return; }
        std::string why;
        if (issue_order({Command::cancel, selected->id}, why)) {
            tell(network ? L"Cancellation requested." : L"Cancelled production. Credits refunded.");
            synchronize();
        } else tell(wide(why), true);
    }
    const Deposit* deposit_at(POINT pt) const {
        const int radius = d();
        const auto cell = view.pick(board, map, camera, pt);
        const Deposit* best{};
        int best_distance = 3*radius;
        for (auto& node : state().deposits) {
            if (!node.amount || !sight(node.cell)) continue;
            if (cell == node.cell) return &node;
            const auto base = center(node.cell);
            const int distance = std::abs(int(pt.x - base.x)) + std::abs(int(pt.y - base.y) + radius);
            if (distance < best_distance && distance <= 3*radius/2) { best = &node; best_distance = distance; }
        }
        return best;
    }
    struct VisiblePiece { const Entity* source; POINT point; };
    std::vector<VisiblePiece> draw_order() const {
        std::vector<VisiblePiece> list;
        const int margin=10*d();
        for (const auto& e : state().entities) if (seen(e)) {
            auto pt=anchor_of(e);
            if (on_screen(board,pt,margin)) list.push_back({&e,pt});
        }
        std::stable_sort(list.begin(),list.end(),[](const VisiblePiece& a, const VisiblePiece& b) {
            return a.point.y < b.point.y;
        });
        return list;
    }
    Id under_cursor(POINT pt) const {
        const Radar radar(board,map);
        if (!PtInRect(&board,pt) || PtInRect(&radar.area,pt)) return 0;
        // Render each candidate at a one-pixel clip, front to back. This also
        // follows the pivot and transparent holes of imported sprite artwork.
        thread_local Surface hit;
        const auto list=draw_order();
        const int r=d();
        if (hit.resize(1,1)) for (auto it=list.rbegin(); it!=list.rend(); ++it) {
            const auto& e=*it->source;
            const auto& t=type(e.type);
            const POINT relative{it->point.x-pt.x,it->point.y-pt.y};
            if (std::abs(relative.x)>10*r || std::abs(relative.y)>10*r) continue;
            GdiFlush();
            hit.pixels[0]=0x00ff00ffu;
            draw_asset(hit.dc,t,e.side,e.facing,relative,r,state().tick,visuals);
            GdiFlush();
            if ((hit.pixels[0]&0xffffffu)!=0xff00ffu) return e.id;
        }
        // The simulation's occupied cell trails a moving unit by up to a tile.
        // Use the rendered ground diamond for clicks below the sprite.
        for(auto it=list.rbegin();it!=list.rend();++it)
            if (std::abs(it->point.x-pt.x)+2*std::abs(it->point.y-pt.y)<=2*r) return it->source->id;
        return 0;
    }
    void direct(POINT pt, bool stop = false) {
        const auto requested=target_mode;
        if (selection.empty() || !primary() || primary()->side != local_side()) {
            tell(L"Select one of your units first.", true);
            return;
        }
        std::string why;
        int accepted = 0;
        const auto submit = [&](Order order) { if (issue_order(order, why)) ++accepted; };
        if (stop) {
            for (auto id : selection) submit({Command::stop, id});
            tell(accepted ? L"Halted selected units." : wide(why), !accepted);
            return;
        }
        const Radar radar(board, map);
        const bool mini = PtInRect(&radar.area, pt) != FALSE;
        auto cell = mini ? std::optional<Cell>{radar.cell(map, pt)} : view.pick(board, map, camera, pt);
        const auto* enemy = mini ? nullptr : unit(under_cursor(pt));
        const auto* deposit = mini ? nullptr : deposit_at(pt);
        Text message;
        Color color = mint;
        if(requested==TargetMode::strike&&(!enemy||enemy->side==local_side())){
            tell(L"Choose a visible enemy to attack.",true);return;
        }
        if(requested==TargetMode::mine&&!deposit){
            tell(L"Choose an amber ore field.",true);return;
        }
        if (enemy && enemy->side != local_side() && requested!=TargetMode::walk && requested!=TargetMode::mine) {
            const Id target = enemy->id;
            cell = enemy->cell;
            color = coral;
            message = L"Attacking " + wide(type(enemy->type).name);
            for (auto id : selection) submit({Command::attack, id, {}, target});
        } else if (deposit && requested!=TargetMode::walk && can_target(TargetMode::mine)) {
            cell = deposit->cell;
            color = gold;
            message = L"Harvesting ore";
            for (auto id : selection) submit({Command::harvest, id, *cell});
        } else if (cell) {
            message = L"Moving";
            for (const auto& move : plan_skirmish_move(map, def, state(), selection, *cell,local_side()))
                submit({Command::move, move.actor, move.destination});
        }
        if (!accepted) { tell(why.empty() ? L"Choose an open, traversable tile." : wide(why), true); return; }
        start_on_order();
        clear_tools();
        if (cell) ping(*cell, color);
        if (paused) message=L"Paused   /   "+message+L" on resume";
        const int skipped=int(selection.size())-accepted;
        if (skipped) message+=L"    ·    "+number(accepted)+L" ordered, "+number(skipped)+L" unable to follow";
        else if(accepted>1)message+=L"    ·    "+number(accepted)+L" units";
        tell(message);
    }

    // Rebuild only on a sight or camera change. Starting with a covered field
    // also hides off-map scenery where it touches an unexplored map boundary.
    std::vector<std::uint8_t> mask, known;
    std::vector<std::uint32_t> haze;
    int mask_w{}, mask_h{};
    Camera fog_camera;
    void prepare_mask() {
        const int w = board.right-board.left, h = board.bottom-board.top;
        if (mask_w == w && mask_h == h && fog_camera.pan_x == camera.pan_x &&
            fog_camera.pan_y == camera.pan_y && fog_camera.zoom == camera.zoom &&
            known == state().visibility[local_side()]) return;
        known = state().visibility[local_side()];
        fog_camera = camera;
        mask_w = w;
        mask_h = h;
        mask.assign(std::size_t(w)*h, 0);
        haze.resize(mask.size());
        const int r = int(std::ceil(view.pitch(board, map, camera)));
        for (int y = 0; y < map.height; ++y) for (int x = 0; x < map.width; ++x) {
            const Cell c{x, y};
            const int level = sight(c);
            if (!level) continue;
            const auto p = center(c);
            const int u = p.x - board.left, v = p.y - board.top;
            if (u+2*r < 0 || u-2*r >= w || v-r >= h || v+8*r < 0) continue;
            const int z = map.terrain[map.index(c)].elevation;
            const auto drop = [&](Cell next) {
                return std::max(0, z - (map.contains(next) ? int(map.terrain[map.index(next)].elevation) : 0));
            };
            const int left = drop({x,y+1}), right = drop({x+1,y});
            for (int j = -r; j <= r + std::max(left,right)*r; ++j) {
                if (v+j < 0 || v+j >= h) continue;
                const int half = j < 0 ? 2*(j+r) : 2*r;
                auto* row = mask.data() + (v+j)*w;
                for (int i = std::max(0,u-half); i < std::min(w,u+half+1); ++i)
                    if (j*2 <= 2*r*(1+(i<u ? left:right))-std::abs(i-u))
                        row[i] = std::max<std::uint8_t>(row[i], level == 2 ? 255 : 87);
            }
        }
        const int extent = std::clamp(r*2, 2, 40);
        auto blur = [&](int count, int stride, int start, const auto& input, auto& output) {
            auto sample = [&](int i) { return input[start + stride*std::clamp(i,0,count-1)]; };
            int sum = 0;
            for (int i = -extent; i <= extent; ++i) sum += sample(i);
            for (int i = 0; i < count; ++i) {
                output[start + i*stride] = std::uint8_t(sum/(extent*2+1));
                sum += sample(i+extent+1)-sample(i-extent);
            }
        };
        std::vector<std::uint8_t> scratch(mask.size());
        for (int y = 0; y < h; ++y) blur(w,1,y*w,mask,scratch);
        for (int x = 0; x < w; ++x) blur(h,w,x,scratch,mask);
        for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
            const int u = x - camera.pan_x, v = y - camera.pan_y;
            const bool grid = !((u+2*v)&63) || !((u-2*v)&63);
            const unsigned texture = ((unsigned(u)*20483u) ^ (unsigned(v)*397u))%4;
            const unsigned fog = 0x0c1a24 + 0x010101*(texture + (grid ? 6 : 0));
            const auto i = y*w+x;
            const auto inverse = 256u-mask[i];
            haze[i] = (((fog & 0xff00ff)*inverse >> 8) & 0xff00ff) +
                      (((fog & 0xff00)*inverse >> 8) & 0xff00);
        }
    }
    void shade(const Radar& radar) {
        if (!def.fog) return;
        prepare_mask();
        GdiFlush();
        for (int y = board.top; y < board.bottom; ++y) {
            auto* row = surface.pixels + y*surface.width;
            for (int x = board.left; x < board.right; ++x) {
                if (y >= radar.area.top-2 && y < radar.area.bottom+2 &&
                    x >= radar.area.left-2 && x < radar.area.right+2) continue;
                const int i = (y-board.top)*mask_w+x-board.left;
                const unsigned alpha = mask[i];
                if (alpha == 255) continue;
                const unsigned rgb = row[x];
                row[x] = haze[i] + (((rgb & 0xff00ff)*alpha >> 8) & 0xff00ff) +
                         (((rgb & 0xff00)*alpha >> 8) & 0xff00);
            }
        }
        if (!radar.scale) return;
        for (int y = radar.area.top + 1; y < radar.area.bottom - 1; ++y)
            for (int x = radar.area.left + 1; x < radar.area.right - 1; ++x) {
                auto& pixel = surface.pixels[y*surface.width+x];
                const double u = (x-radar.center.x)/(2*radar.scale);
                const double v = (y-radar.center.y)/radar.scale;
                const auto level = sight({round_int((map.width-1)*.5+u+v), round_int((map.height-1)*.5+v-u)});
                if (std::abs(u+v) > map.width*.5 || std::abs(v-u) > map.height*.5) pixel = 0x0b141e;
                else if (!level) pixel = 0x1b303e;
                else if (level == 1) pixel = ((pixel >> 2) & 0x3f3f3f) + 0x0a1420;
            }
    }
    void combat_fx() {
        for (const auto& shot : state().shots) {
            if (sight(shot.from)!=2 || sight(shot.to)!=2) continue;
            const auto* actor=unit(shot.actor);
            if (actor && !seen(*actor)) continue;
            const auto skill=actor ? type(actor->type).behavior : 0;
            flashes.push_back({state().tick,shot.from,shot.to,shot.side,false,behavior(skill).weapon,is_air(skill)});
        }
        if (!flashes.empty() && flashes.back().tick==state().tick) sound.play(EventKind::shot);
        for (const auto& u : frame.units) if (!unit(u.id) && sight(u.cell)==2) {
            flashes.push_back({state().tick,u.cell,u.cell,0,true});
            sound.play(EventKind::destroyed);
        }
        std::erase_if(flashes,[&](const auto& fx) {return state().tick-fx.tick>(fx.burst ? 9:3);});
    }
    // Add light to the actual precomposited battlefield. The bitmap is BGRX,
    // with a top-down stride. Respect the same clip as the vector effects.
    void battle_light(const Radar& radar, POINT point, int radius, Color color, int intensity) {
        if (radius<2 || intensity<1 || !on_screen(board,point,radius)) return;
        const int limit=radius*radius;
        const int x0=std::max(board.left,point.x-radius), x1=std::min(board.right,point.x+radius+1);
        const int y0=std::max(board.top,point.y-radius), y1=std::min(board.bottom,point.y+radius+1);
        for (int y=y0;y<y1;++y) for (int x=x0;x<x1;++x) {
            const int dx=x-point.x, dy=y-point.y, d2=dx*dx+dy*dy;
            if (d2>=limit || (x>=radar.area.left && x<radar.area.right &&
                              y>=radar.area.top && y<radar.area.bottom)) continue;
            const int falloff=(limit-d2)*256/limit;
            const int value=(intensity*falloff*falloff)>>16;
            auto& px=surface.pixels[y*surface.width+x];
            auto add=[&](int shift,int component) {
                return unsigned(std::min(255,int((px>>shift)&255)+(value*component>>8)))<<shift;
            };
            px=add(16,GetRValue(color))|add(8,GetGValue(color))|add(0,GetBValue(color));
        }
    }
    void preview_building(HDC dc, Cell cell, bool valid, int r) const {
        const auto p=center(cell);
        const auto col=valid ? mint : coral;
        const auto& design=type(placement);
        if (valid && design.range)
            ring(dc,p,round_int(2.82842712*r*design.range),col,state().tick,60);
        // Compose against exactly the same patch so atlas sprites and models
        // retain their original alpha, shadows and authored pivot as a ghost.
        thread_local Surface stamp;
        const int half=8*r;
        RECT rect=box(p.x-half,p.y-half,2*half,2*half);
        if (IntersectRect(&rect,&rect,&board) && stamp.resize(2*half,2*half)) {
            const int x=rect.left,y=rect.top,w=rect.right-x,h=rect.bottom-y;
            if (BitBlt(stamp.dc,0,0,w,h,dc,x,y,SRCCOPY)) {
                draw_asset(stamp.dc,design,local_side(),0,{p.x-x,p.y-y},r,state().tick,visuals);
                AlphaBlend(dc,x,y,w,h,stamp.dc,0,0,w,h,{AC_SRC_OVER,0,BYTE(valid ? 178:90),0});
            }
        }
        view.draw_brush_outline(dc,board,map,camera,cell,cell,true,!valid);
        for (int s : {-1,1}) for (int v : {-1,1})
            stroke(dc,{p.x+2*s*r,p.y},{p.x,p.y+v*r},col);
        stroke(dc,{p.x-5,p.y},{p.x+6,p.y},col);
        stroke(dc,{p.x,p.y-5},{p.x,p.y+6},col);
    }
    void hover_feedback(HDC dc,const Radar& radar){
        if(guide||!playing()||restoring||panning||scrolling||anchor||placement||
           !PtInRect(&board,mouse)||PtInRect(&radar.area,mouse))return;
        const auto* e=unit(under_cursor(mouse));
        const auto* node=deposit_at(mouse);
        const auto dest=view.pick(board,map,camera,mouse);
        const int r=d();
        Text message;
        Color tint=mint;
        if(target_mode==TargetMode::walk || (!e && !node && target_mode==TargetMode::automatic)){
            if(!dest||!can_target(TargetMode::walk))return;
            const auto pos=center(*dest);
            if(target_mode==TargetMode::walk){
                int accepted=0;
                std::string why;
                for(const auto& move:plan_skirmish_move(map,def,state(),selection,*dest,local_side())){
                    if(!game->can_issue(local_side(),{Command::move,move.actor,move.destination},why))continue;
                    ++accepted;
                    if(auto tile=center(move.destination);on_screen(board,tile,2*r))
                        ring(dc,tile,r,mint,0,16);
                }
                message=accepted?L"Move   ·   "+number(accepted)+L" of "+number(int(selection.size())):L"Blocked";
                tint=!accepted?coral:accepted<int(selection.size())?gold:mint;
            }
            for(int a:{-1,1})for(int b:{-1,1}){
                stroke(dc,{pos.x+a*2*r,pos.y+1},{pos.x,pos.y+b*r+1},night);
                stroke(dc,{pos.x+a*2*r,pos.y},{pos.x,pos.y+b*r},tint);
            }
        }else if(e&&target_mode!=TargetMode::mine){
            const bool friendly=e->side==local_side();
            tint=team(e->side);
            const auto& t=type(e->type);
            const auto p=anchor_of(*e);
            const int edge=std::max(9,r*(mobile(t.role)?2:3));
            const int h=std::max(12,r*(mobile(t.role)?3:4));
            for(int a:{-1,1})for(int b:{-1,1}){
                const int x=p.x+edge*a,y=p.y+(b<0?-h:r);
                fill(dc,box(x-(a>0?7:0),y,9,2),tint);
                fill(dc,box(x,y-(b>0?7:0),2,9),tint);
            }
            const bool armed=can_target(TargetMode::strike);
            message=wide(t.name)+L"    ·    "+number(e->hp)+L" HP";
            if(!friendly&&armed)message+=(target_mode==TargetMode::strike?L"    ·    Attack":L"    ·    Right-click to attack");
        }else if(node){
            tint=gold;message=number(node->amount)+L" ore";
            if(can_target(TargetMode::mine))message+=target_mode==TargetMode::mine?L"    ·    Gather":L"    ·    Right-click to gather";
            else message+=L"    ·    G selects harvesters";
        }
        if(!message.empty()){
            SIZE size{};auto old=SelectObject(dc,small.font);
            GetTextExtentPoint32W(dc,message.c_str(),int(message.size()),&size);SelectObject(dc,old);
            const int w=std::min<int>(size.cx+24,board.right-board.left-24);
            const int left=std::clamp<int>(mouse.x+15,board.left+8,board.right-w-8);
            const int y=mouse.y+47<board.bottom?mouse.y+17:mouse.y-40;
            fill(dc,box(left,y,w,27),night);fill(dc,box(left,y,3,27),tint);
            label(dc,small,box(left+10,y,w-15,27),message,white);
        }
    }
    void draw_battle(HDC dc) {
        const auto hover = view.pick(board, map, camera, mouse);
        const Radar radar(board, map);
        const int r = d();
        Snapshot landscape;
        landscape.tick=state().tick;
        view.draw(dc, board, map, &landscape, camera, std::nullopt, 0, false, true);
        shade(radar);
        int saved = SaveDC(dc);
        clip_world(dc, board, radar);
        draw_zone(dc,def.goal,board,map,view,camera,state().tick);
        for (const auto& deposit : state().deposits) if (deposit.amount && sight(deposit.cell)) {
            POINT p = center(deposit.cell);
            if (on_screen(board, p, 3*r)) ore(dc, p, r, deposit.cell);
        }
        const auto pieces=draw_order();
        // A destination is not a path. Trace only sampled, visible positions
        // behind the unit. In particular, never draw a shortcut through water.
        if (r>=4 && selection.size()<=8) for (auto id:selection) {
            const auto* e=unit(id);
            if (!e || e->side!=local_side()) continue;
            const auto it=travel.tracks.find(id);
            if (it==travel.tracks.end()) continue;
            const auto& track=it->second;
            const auto tint=e->action==Command::harvest?gold:mint;
            for (int j=0;j<track.count;++j) {
                const auto& mark=track.trail[j];
                const int age=state().tick-mark.at;
                if (age>2*ticks_per_second) continue;
                const auto dot=project_motion(e->cell,mark.point);
                if(!on_screen(board,dot,3))continue;
                fill(dc,box(dot.x-2,dot.y-2,4,4),night);
                fill(dc,box(dot.x-1,dot.y-1,2,2),age>ticks_per_second?quiet:tint);
            }
            if ((e->action==Command::move || e->action==Command::harvest) && map.contains(e->destination)) {
                const auto goal=center(e->destination);
                if(on_screen(board,goal,2*r))ring(dc,goal,r,tint,state().tick,16);
            }
        }
        for (const auto& piece : pieces) {
            const auto& e=*piece.source;
            const auto& t=type(e.type);
            if (std::ranges::find(selection,e.id)!=selection.end()) {
                const int outer=std::max(7,(mobile(t.role)?2:3)*r);
                ring(dc,piece.point,outer+1,night,0,20);
                ring(dc,piece.point,outer,gold,0,20);
                for(int a:{-1,1})fill(dc,box(piece.point.x+outer*a-2,piece.point.y-2,5,5),gold);
                if (selection.size()==1 && t.range && e.side==local_side())
                    ring(dc,piece.point,round_int(2.82842712*r*t.range),team(e.side),state().tick,60);
            }
            draw_asset(dc,t,e.side,e.facing,piece.point,r,state().tick,visuals);
        }
        for (const auto& piece : pieces) {
            const auto& e=*piece.source;
            const auto& t=type(e.type);
            const auto pt=piece.point;
            const bool fixed = !mobile(t.role);
            const bool selected = std::ranges::find(selection, e.id) != selection.end();
            if (r>3 && (fixed || selected || e.hp<t.hp || e.side==rival_side() || e.shield ||
                       e.disabled || e.burn || e.slowed || e.concealed)) {
                const int range = std::clamp(r*3, 18, 54);
                const int y = pt.y + (fixed ? 2*r : r) + 3;
                meter(dc, pt.x-range/2, y, range, 3, e.hp, t.hp, team(e.side));
                if (e.construction)
                    meter(dc, pt.x-range/2, y+5, range, 3, t.ticks-e.construction, t.ticks, gold);
                else if (!e.queue.empty() && e.side == local_side()) {
                    const auto total = type(e.queue.front()).ticks;
                    meter(dc, pt.x-range/2, y+5, range, 3, total-e.production, total, gold);
                }
                if (e.shield) meter(dc,pt.x-range/2,y-4,range,2,e.shield,t.hp/2,RGB(93,204,255));
                if (r>=6 && (e.burn || e.disabled || e.slowed || e.concealed)) {
                    const Color ink=e.disabled ? gold : e.burn ? coral : RGB(129,222,255);
                    RECT tag=box(pt.x-24,y+9,48,17);
                    fill(dc,tag,night);
                    label(dc,small,tag,e.disabled ? L"EMP" : e.burn ? L"FIRE" :
                          e.slowed ? L"SLOW" : L"VEIL",ink,DT_CENTER);
                }
                if (r >= 7 && ((selected && selection.size()==1) || e.construction) && !placement) {
                    const int top = pt.y - (fixed ? 5 : is_air(t.behavior) ? 6 : 4)*r - 19;
                    const int w = std::clamp(int(t.name.size())*8 + 16, 45, 124);
                    const RECT plaque = box(pt.x-w/2, top, w, 18);
                    if (std::ranges::none_of(pieces,[&](const auto& other) {
                        if (other.source==&e) return false;
                        return std::abs(other.point.x-pt.x)<w/2+2*r &&
                               other.point.y>top-r && other.point.y<top+4*r+18;
                    })) {
                        fill(dc, plaque, night);
                        label(dc, small, plaque, wide(t.name), team(e.side), DT_CENTER);
                    }
                }
            }
            if (selected && e.side == local_side() && e.action == Command::attack && mobile(t.role)
                && map.contains(e.destination) && selection.size() <= 8) {
                const auto dest = center(e.destination);
                for (int i = 1; i < 18; ++i) {
                    const int j = i*4 + (state().tick/2) % 4;
                    const int x = pt.x + (dest.x-pt.x)*j/72;
                    const int y = pt.y + (dest.y-pt.y)*j/72;
                    fill(dc, box(x, y, 2, 2), coral);
                }
            }
        }
        if (!flashes.empty()) GdiFlush();
        for (const auto& fx : flashes) {
            const int age=state().tick-fx.tick;
            auto a=center(fx.from), b=center(fx.to);
            a.y-=fx.airborne ? 3*r : r;
            b.y-=r;
            const int radius=std::min(r,28);
            battle_light(radar,b,fx.burst ? 3*radius : radius*3/2,fx.accent(),
                         fx.burst ? 350-34*age : 175-40*age);
            if (!fx.burst) battle_light(radar,a,radius,fx.accent(),120-age*45);
        }
        for (const auto& fx : flashes) {
            const int age = state().tick - fx.tick;
            auto a = center(fx.from), b = center(fx.to);
            a.y -= fx.airborne ? 3*r : r;
            b.y -= r;
            if (!fx.burst && age <= 2) {
                const bool bolt=fx.weapon==Weapon::chain || fx.weapon==Weapon::emp;
                const int length=bolt ? 9 : fx.weapon==Weapon::mortar ? 12 : 1;
                POINT last_pt=a;
                for (int i=1;i<=length;++i) {
                    POINT p{a.x+(b.x-a.x)*i/length,a.y+(b.y-a.y)*i/length};
                    if (bolt && i<length) {
                        p.x+=((i*13+fx.tick*3+age)%7-3)*r/7;
                        p.y+=((i*15+fx.tick+7*age)%11-5)*r/8;
                    } else if (fx.weapon==Weapon::mortar)
                        p.y-=r*i*(length-i)/9;
                    stroke(dc,{last_pt.x,last_pt.y-1},{p.x,p.y-1},fx.accent());
                    stroke(dc,{last_pt.x,last_pt.y+1},{p.x,p.y+1},fx.accent());
                    stroke(dc,last_pt,p,white);
                    last_pt=p;
                }
            }
            const int size = fx.burst ? r*(age+3)/3 : std::max(4,r*(age+4)/6);
            for (int i = 0; i < 13; ++i) {
                const double mag=size*(i%2 ? 0.45 : 1.0);
                const int xx = round_int(std::cos(i*.483+fx.tick) * mag);
                const int yy = round_int(std::sin(i*.483+fx.tick) * mag);
                const int inner=std::min(9,age+3);
                stroke(dc,{b.x+xx*inner/10,b.y+yy*inner/10},{b.x+xx,b.y+yy},
                       i%3 ? fx.accent() : white);
            }
            if (age<3) fill(dc,box(b.x-2,b.y-2,5,5),white);
        }
        if (marker && state().tick - marked_at < 22) {
            const auto p = center(*marker);
            const int size = r + (22-state().tick + marked_at) / 2;
            for (int s : {-1,1}) for (int t : {-1,1})
                stroke(dc, {p.x+size*s*2,p.y}, {p.x,p.y+size*t}, marker_color);
        }
        if (placement && hover && !PtInRect(&radar.area,mouse)) {
            bool allowed=false;
            for (int y = -5; y <= 5; ++y) for (int x = -5; x <= 5; ++x) {
                Cell c{hover->x + x, hover->y + y};
                if (!map.contains(c)) continue;
                std::string reason;
                const bool valid = game->can_issue(local_side(), {Command::build, 0, c, placement}, reason);
                if (!x && !y) allowed=valid;
                else if (valid) {
                    auto p = center(c);
                    fill(dc, box(p.x-1,p.y-1,3,3), mint);
                }
            }
            preview_building(dc,*hover,allowed,r);
        }
        if (anchor) {
            auto area = between(*anchor, mouse);
            border(dc, area, night);
            InflateRect(&area, -1, -1);
            border(dc, area, mint);
        }
        hover_feedback(dc,radar);
        RestoreDC(dc, saved);
        if (radar.scale) {
            const double scale = radar.scale / (2*view.pitch(board, map, camera));
            const int x = radar.center.x - round_int(camera.pan_x*scale);
            const int y = radar.center.y - round_int(camera.pan_y*scale);
            const int half_w = std::max(3, round_int((board.right-board.left)*scale*.5));
            const int half_h = std::max(3, round_int((board.bottom-board.top)*scale*.5));
            RECT limits = radar.area;
            InflateRect(&limits, -3, -3);
            RECT camera_bounds{x-half_w,y-half_h,x+half_w,y+half_h};
            if (IntersectRect(&camera_bounds, &camera_bounds, &limits)) border(dc, camera_bounds, quiet);
        }
        for (auto& ore_node : state().deposits)
            if (ore_node.amount && sight(ore_node.cell)) radar.dot(dc, map, ore_node.cell, gold, 1);
        for (auto& e : state().entities) if (seen(e)) {
            const bool hq = type(e.type).role == Role::headquarters;
            radar.dot(dc, map, e.cell, team(e.side), hq ? 3 : 1);
        }
        radar_zone(dc,radar,def.goal,map);
    }
    void tick(Clock::time_point now=Clock::now()) {
        const auto delta = now-last;
        last = now;
        const auto amount = std::clamp<Clock::duration>(delta,{},std::chrono::milliseconds(250));
        const int pan = std::max(1, int(std::chrono::duration_cast<std::chrono::milliseconds>(amount).count()) / 2);
        camera.pan_x += (int(directions[0]) - int(directions[2])) * pan;
        camera.pan_y += (int(directions[1]) - int(directions[3])) * pan;
        if (restoring) { restore_slice(); return; }
        if (!playing()) return;
        if (network) {
            if (!duel.poll() || !duel.running()) return;
        } else if (paused || IsIconic(hwnd)) return;
        constexpr Clock::duration step = std::chrono::milliseconds(2000 / ticks_per_second);
        // Preserve fractional time between draws. A slow paint or window drag
        // must not consume an entire short trip in a single solo frame.
        const auto scaled = amount * half_steps;
        elapsed += network ? scaled : std::min(scaled,step*2);
        if (network==2) elapsed=std::min(elapsed,step*2);
        int received=0;
        while ((network==2 ? received<3 : elapsed>=step) && playing()) {
            auto before = cash();
            if (network) {
                if (!duel.advance(*game)) break;
            } else game->step();
            ++received;
            elapsed-=std::min(elapsed,step);
            combat_fx();
            if (cash().produced > before.produced || cash().built > before.built) {
                sound.play(EventKind::transfer_ended);
                tell(cash().built > before.built ? L"Construction complete." : L"Unit ready.");
            }
            synchronize();
            if (!playing()) {
                placement = 0;
                sound.play(EventKind::outcome);
                buttons.clear();
                if (GetCapture() == hwnd) ReleaseCapture();
            }
        }
        travel.fraction=playing()?std::min(1.,double(elapsed.count())/double(step.count())):1.;
    }

    void button(HDC dc, Button action, RECT area, const Text& text, bool active = false, bool enabled=true) {
        const bool hot = enabled && PtInRect(&area, mouse) != FALSE;
        fill(dc, area, active ? RGB(23,86,82) : hot ? RGB(45,69,79) : raised);
        const auto trim=team(local_side());
        if (active && local_side()!=human) fill(dc,area,RGB(93,46,45));
        stroke(dc,{area.left+1,area.top+1},{area.right-1,area.top+1},line);
        stroke(dc,{area.left+1,area.bottom-2},{area.right-1,area.bottom-2},night);
        border(dc, area, hot || active ? trim : line);
        if(active)fill(dc,box(area.left,area.bottom-3,area.right-area.left,3),trim);
        label(dc,caption,area,text,enabled?(active?white:RGB(222,237,238)):RGB(114,137,146),DT_CENTER);
        buttons.push_back({area,action,0,enabled});
    }
    void portrait(HDC dc, RECT area, const Type& t, int side) {
        const int saved=SaveDC(dc);
        IntersectClipRect(dc,area.left,area.top,area.right,area.bottom);
        const int x=area.left,y=area.top,w=area.right-x,h=area.bottom-y;
        fill(dc,area,RGB(26,43,52));
        for (int i=0; i<w+h; i+=9)
            stroke(dc,{x+i,y},{x+i-h,y+h},RGB(37,55,62));
        const bool moving=mobile(t.role);
        const int size=(moving ? 11 : 7)*std::min(w*42/55,h)/42;
        draw_asset(dc,t,side,1,{x+w/2,y+h*(moving ? 63:65)/100},size,0,visuals);
        border(dc,area,line);
        RestoreDC(dc,saved);
    }
    const Entity* production_line() const {
        auto visible=[&](const Entity* e){return e&&e->side==local_side()&&!e->queue.empty();};
        if(visible(primary()))return primary();
        if(auto* e=unit(shown_queue);visible(e))return e;
        for(const auto& e:state().entities)if(visible(&e))return &e;
        return nullptr;
    }
    bool waiting(const Entity& e) const {
        auto it=travel.tracks.find(e.id);
        return e.action==Command::move && !e.disabled && it!=travel.tracks.end() &&
               it->second.destination==e.destination && it->second.still_ticks>=2*ticks_per_second;
    }
    Text activity(const Entity& e) const {
        const auto& t=type(e.type);
        if(e.side!=local_side())return L"Enemy   /   "+wide(def.factions[e.side].name);
        if(e.construction)return L"Building   ·   "+seconds(e.construction);
        if(e.disabled)return L"Disabled   ·   "+seconds(e.disabled);
        if(t.power<0&&cash().demand>cash().supply)return L"Offline   ·   Build power";
        if(!e.queue.empty())return L"Training "+wide(type(e.queue.front()).name);
        if(e.action==Command::attack){
            auto* target=unit(e.target);
            return target&&seen(*target)?L"Attacking "+wide(type(target->type).name):L"Engaging";
        }
        if(e.action==Command::harvest)return e.cargo?L"Returning ore   ·   "+number(e.cargo):L"Gathering ore";
        if(waiting(e))return L"Waiting for a route";
        if(e.action==Command::move)return L"Moving to "+number(e.destination.x)+L", "+number(e.destination.y);
        if(mobile(t.role))return t.role==Role::harvester ? L"Idle   ·   Cargo "+number(e.cargo) :
            L"Ready   ·   "+number(t.damage)+L" dmg   ·   "+number(t.range)+L" range";
        if(t.role==Role::factory)return L"Ready to train";
        if(t.power)return Text(t.power>0?L"+":L"")+number(t.power)+L" power";
        return wide(role_name(t.role));
    }
    void selection_card(HDC dc,int x,int y,int w) {
        const auto* e=primary();
        const bool owned=e&&e->side==local_side(),group=selection.size()>1;
        const Color trim=e?team(e->side):quiet;
        const int pic=w<260?62:78;
        const int tx=x+pic+10,tw=w-pic-10;
        if(!e){
            label(dc,heading,box(x,y,w,27),L"Select a unit",white);
            label(dc,small,box(x,y+27,w,20),L"Click a unit or drag around a squad.",quiet);
            label(dc,small,box(x,y+47,w,20),L"Shift adds or removes a unit.",quiet);
        }else{
            const auto& t=type(e->type);
            auto face=box(x,y,pic,68);
            portrait(dc,face,t,e->side);
            if(PtInRect(&face,mouse))border(dc,face,trim);
            buttons.push_back({face,Button::focus});
            int hp=0,maximum=0,moving=0,fighting=0,working=0,stalled=0;
            for(auto id:selection)if(auto* u=unit(id)){
                hp+=u->hp;maximum+=type(u->type).hp;
                moving+=u->action==Command::move;fighting+=u->action==Command::attack;
                working+=u->action==Command::harvest;stalled+=waiting(*u);
            }
            auto name=group?number(int(selection.size()))+L" units":wide(t.name);
            Text status;
            if (group) {
                auto part=[&](int n,const Text& action){
                    if(n)status+=(status.empty()?L"":L"  /  ")+number(n)+L" "+action;
                };
                part(stalled,L"waiting");part(moving-stalled,L"moving");part(fighting,L"fighting");part(working,L"mining");
                if(status.empty())status=L"Awaiting orders";
                else part(int(selection.size())-moving-fighting-working,L"idle");
            }else status=activity(*e);
            label(dc,heading,box(tx,y-2,tw,25),name,white);
            label(dc,small,box(tx,y+22,tw,21),status,e->side==local_side()?quiet:coral);
            auto health=number(hp)+L" / "+number(maximum);
            label(dc,caption,box(tx,y+42,tw,19),health,trim);
            meter(dc,tx,y+64,tw,4,hp,maximum,trim);
        }
        const int by=y+79;
        if(placement||target_mode!=TargetMode::automatic){
            const Text mode=placement?L"Place "+wide(type(placement).name):
                target_mode==TargetMode::walk?L"Move to a cell":target_mode==TargetMode::strike?L"Target an enemy":L"Select ore";
            label(dc,body,box(x,by,w-94,32),mode,gold);
            button(dc,Button::abort,box(x+w-89,by,89,32),L"Cancel  Esc");
        }else if(owned&&can_target(TargetMode::walk)){
            const bool attack=can_target(TargetMode::strike),mine=can_target(TargetMode::mine);
            int slots=2+attack+mine, pos=0;
            auto command=[&](Button b,const Text& name){
                int start=(w+5)*pos/slots;
                ++pos;
                button(dc,b,box(x+start,by,(w+5)*pos/slots-start-5,32),name);
            };
            command(Button::walk,L"Move");
            if(attack)command(Button::strike,L"Attack");
            if(mine)command(Button::mine,L"Gather");
            command(Button::halt,L"Stop");
        }else if(owned&&e->construction){
            meter(dc,x,by+12,w-117,6,type(e->type).ticks-e->construction,type(e->type).ticks,gold);
            button(dc,Button::refund,box(x+w-106,by,106,32),L"Cancel site");
        }else if(owned&&can_target(TargetMode::strike)){
            button(dc,Button::strike,box(x,by,(w-6)/2,32),L"Attack");
            button(dc,Button::halt,box(x+(w+6)/2,by,w-(w+6)/2,32),L"Stop");
        }else{
            button(dc,Button::home,box(x,by,(w-6)/2,32),L"Headquarters");
            button(dc,Button::next_factory,box(x+(w+6)/2,by,w-(w+6)/2,32),L"Next factory");
        }
    }
    void queue_card(HDC dc,int x,int y,int w) {
        auto* q=production_line();
        if(!q){
            fill(dc,box(x,y,w,63),night);
            label(dc,body,box(x+11,y+6,w-22,22),L"Production queue empty",quiet);
            label(dc,small,box(x+11,y+29,w-22,23),L"Choose an available unit to train.",quiet);
            return;
        }
        const auto& front=type(q->queue.front());
        auto area=box(x,y,w-78,60);
        fill(dc,area,PtInRect(&area,mouse)?raised:night);
        buttons.push_back({area,Button::focus_queue,q->id});
        const bool offline=cash().supply<cash().demand&&type(q->type).power<0;
        label(dc,body,box(x+8,y+3,w-98,22),wide(front.name),white);
        label(dc,caption,box(x+8,y+25,w-98,20),number(int(q->queue.size()))+L"/8 queued   ·   "+
              (offline?L"Low power":q->production>1?seconds(q->production):L"Clear exit"),offline?coral:quiet);
        meter(dc,x+8,y+49,w-96,4,front.ticks-q->production,front.ticks,team(local_side()));
        button(dc,Button::undo_queue,box(x+w-72,y,72,60),L"Cancel");
        buttons.back().type=q->id;
    }
    void sidebar(HDC dc) {
        const int x=board.right+12, y=board.top+12, w=surface.width-x-12;
        fill(dc,{board.right,board.top,surface.width,board.bottom},panel);
        fill(dc,box(board.right,board.top,1,board.bottom-board.top),line);
        selection_card(dc,x,y,w);
        const int mid=(w-5)/2;
        button(dc,Button::structures,box(x,y+124,mid,35),L"Build   B",!train_tab);
        button(dc,Button::units,box(x+mid+5,y+124,w-mid-5,35),L"Train   T",train_tab);
        const int top=y+169, quick=board.bottom-46;
        const int qy=quick-72;
        const int bottom=train_tab?qy-6:quick-10;
        std::vector<const Type*> list;
        for(const auto& t:def.types)
            if(t.role!=Role::headquarters&&mobile(t.role)==train_tab&&(t.faction==-1||t.faction==local_side()))
                list.push_back(&t);
        const int count=int(list.size()), room=bottom-top;
        const int row=std::clamp(room/std::max(1,std::min(count,9)),46,60);
        const bool paged=count*row>room;
        rows=std::max(1,(room-(paged?36:0))/row);
        first=std::clamp(first,0,std::max(0,count-rows));
        const int end=std::min(count,first+rows);
        for(int i=first;i<end;i++){
            const auto& t=*list[i];
            const int ty=top+row*(i-first);
            const RECT rc=box(x,ty,w,row-4);
            const bool active=placement==t.id, hot=PtInRect(&rc,mouse)!=FALSE;
            Text why;
            if(!ready(t.producer))why=L"Build "+wide(type(t.producer).name);
            else if(!ready(t.prerequisite))why=L"Needs "+wide(type(t.prerequisite).name);
            else if(t.cost>cash().credits)why=number(t.cost-cash().credits)+L" credits short";
            else if(train_tab){
                std::string reason;
                if(!source_for(t,&reason))why=is_naval(t.behavior)&&reason.find("water")!=std::string::npos?
                    L"Needs coastal factory":wide(reason);
            }
            const bool permitted=why.empty();
            fill(dc,rc,active?RGB(23,76,73):hot?RGB(39,60,69):night);
            if(active||hot)border(dc,rc,active?team(local_side()):quiet);
            const int pw=row-2;
            portrait(dc,box(x+4,ty+3,pw,row-10),t,local_side());
            const int left=x+pw+13,costwidth=std::max(44,12+int(number(t.cost).size())*10);
            label(dc,body,box(left,ty+2,x+w-left-costwidth-9,(row-6)/2),wide(t.name),permitted?white:quiet);
            label(dc,mono,box(x+w-8-costwidth,ty+2,costwidth,(row-6)/2),number(t.cost),t.cost>cash().credits?coral:gold,DT_RIGHT);
            Text details=seconds(t.ticks);
            if(t.power)details+=Text(L"    ")+(t.power>0?L"+":L"")+number(t.power)+L" power";
            if(t.damage)details+=L"    "+number(t.damage)+L" dmg";
            if(t.behavior&&train_tab)details+=L"    "+wide(behavior_option_name(4,behavior_choice(t.behavior,4)));
            label(dc,small,box(left,ty+(row-4)/2,x+w-left-7,(row-6)/2),permitted?details:why,permitted?quiet:gold);
            buttons.push_back({rc,Button::recipe,t.id,permitted||active});
        }
        if(!count)label(dc,small,box(x,top,w,29),L"No designs for this faction.",quiet);
        if(paged){
            int nav=bottom-33;
            button(dc,Button::earlier,box(x,nav,76,30),L"Previous",false,first>0);
            button(dc,Button::later,box(x+w-76,nav,76,30),L"Next",false,end<count);
            label(dc,small,box(x+76,nav,w-152,30),number(first+1)+L"–"+number(end)+L" / "+number(count),quiet,DT_CENTER);
        }
        if(train_tab)queue_card(dc,x,qy,w);
        else if(bottom-top-count*row>80&&production_line())queue_card(dc,x,qy,w);
        fill(dc,box(x,quick-6,w,1),line);
        int pos=0;
        for(const auto& [action,name]:std::initializer_list<std::pair<Button,const wchar_t*>>{
                {Button::army,L"Army  A"},{Button::gatherers,L"Ore  G"},{Button::next_factory,L"Bay  Tab"}}){
            const int start=(w+4)*pos/3;
            ++pos;button(dc,action,box(x+start,quick,(w+4)*pos/3-start-4,36),name);
        }
    }
    Text objective() const {
        const auto& g=def.goal;
        const auto* target=find_type(def,g.type);
        const auto target_name=target ? wide(target->name) : Text(L"units");
        const int done=std::min(state().progress,g.amount);
        switch(g.kind) {
        case 1: return L"Hold zone   " + clock_label(done) + L" / " + clock_label(g.amount);
        case 2: return L"Harvest   " + number(done) + L" / " + number(g.amount);
        case 3: return L"Extract   " + number(done) + L" / " + number(g.amount) + L"   " + target_name;
        case 4: return L"Survive   " + clock_label(done) + L" / " + clock_label(g.amount);
        case 5: return L"Destroy enemy targets   /   " + target_name;
        default: return L"Destroy all enemy headquarters";
        }
    }
    void banner(HDC dc,int width) {
        const auto accent=team(local_side());
        const bool compact=width<1150;
        const int strip=compact?300:380;
        const int controls=width-strip;
        const int credits=compact?82:112,power=compact?90:128,clock=compact?69:90;
        const int start=controls-credits-power-clock;
        const int offset=compact?15:56;
        if(!compact){
            facet(dc,accent,{{13,12},{43,12},{43,31},{28,45},{13,31}});
            facet(dc,night,{{15,14},{41,14},{41,30},{28,42},{15,30}});
            for(int y:{18,25})facet(dc,accent,{{18,y},{28,y+6},{38,y},{38,y+4},{28,y+10},{18,y+4}});
        }else fill(dc,box(0,0,4,board.top-1),accent);
        const int margin=(board.top-52)/2;
        const auto faction=wide(def.factions[local_side()].name);
        label(dc,heading,box(offset,margin,start-offset-12,25),compact?wide(map.title):wide(map.title)+L"    /    "+faction,white);
        label(dc,small,box(offset,margin+23,start-offset-12,23),objective(),quiet);
        if(def.goal.kind>=1&&def.goal.kind<=4)meter(dc,offset,board.top-6,start-offset-15,3,state().progress,def.goal.amount,accent);
        const int limit=def.goal.kind==4?def.goal.amount:def.goal.kind?def.goal.deadline:0;
        const bool running_out=limit>0;
        const int delta=running_out?std::max(0,limit-state().tick):state().tick;
        auto stat=[&](int px,int size,const Text& name,const Text& value,Color ink){
            fill(dc,box(px-9,margin+7,1,37),line);
            label(dc,caption,box(px,margin+2,size-10,19),name,quiet);
            label(dc,compact?mono:readout,box(px,margin+20,size-10,26),value,ink);
        };
        stat(start,credits,L"CREDITS",number(cash().credits),gold);
        const bool brownout=cash().demand>cash().supply;
        stat(start+credits,power,brownout?L"LOW POWER":L"POWER",number(cash().demand)+L"/"+number(cash().supply),brownout?coral:mint);
        stat(start+credits+power,clock,running_out?L"LEFT":L"TIME",clock_label(delta),running_out&&delta<600?coral:white);
        int bx=controls;
        auto top=[&](Button b,int size,const Text& name,bool active=false){
            button(dc,b,box(bx,board.top/2-17,size,34),name,active);bx+=size+5;
        };
        top(Button::home,compact?37:45,L"HQ");
        top(Button::fit,compact?38:45,L"Fit");
        if(!compact)top(Button::audio,58,sound.enabled()?L"Mute":L"Sound");
        if(network){
            label(dc,caption,box(bx,board.top/2-16,114,32),network==1?L"DUEL   /   HOST":L"DUEL   /   GUEST",accent,DT_CENTER);
            bx+=119;
        }else{
            top(Button::speed,43,half_steps==1?L"½×":half_steps==2?L"1×":L"2×");
            top(Button::pause,72,paused?(opening?L"Begin":L"Resume"):L"Pause",paused);
        }
        top(Button::controls,width-bx-10,L"Menu  F1");
    }
    Text button_help(const Hit& hit) const {
        switch(hit.button){
        case Button::recipe:{
            const auto& t=type(hit.type);
            if(!hit.enabled){
                if(!ready(t.producer))return L"Requires "+wide(type(t.producer).name);
                if(!ready(t.prerequisite))return L"Requires "+wide(type(t.prerequisite).name);
                if(t.cost>cash().credits)return L"Gather "+number(t.cost-cash().credits)+L" more credits to afford "+wide(t.name)+L".";
                std::string why;
                if(mobile(t.role)&&!source_for(t,&why))return wide(why);
            }
            Text text=wide(t.name)+L"    ·    "+number(t.hp)+L" HP";
            if(t.damage)text+=L"    ·    "+number(t.damage)+L" damage    ·    "+number(t.range)+L" range";
            if(t.producer)text+=L"    ·    "+wide(type(t.producer).name);
            if(t.behavior)text+=L"    ·    "+wide(behavior_name(t.behavior));
            return text;
        }
        case Button::member:{
            auto* e=unit(hit.type);
            if(!e)return {};
            return wide(type(e->type).name)+L"   ·   "+number(e->hp)+L" HP   ·   "+activity(*e);
        }
        case Button::more_members:return L"View the next members of this squad.";
        case Button::focus:return L"Center on your selection  [C]";
        case Button::focus_queue:return L"Select the factory and center on its queue.";
        case Button::undo_queue:{
            const auto* e=unit(hit.type);
            if(e&&!e->queue.empty())return L"Cancel the most recent "+wide(type(e->queue.back()).name)+L" and refund "+number(type(e->queue.back()).cost)+L" credits.";
            return L"Cancel the newest job.";
        }
        case Button::walk:return L"Move  [V]     Choose a destination on the map.";
        case Button::mine:return L"Gather  [E]     Send selected harvesters to an amber ore field.";
        case Button::strike:return L"Attack  [D]     Choose a visible enemy.";
        case Button::halt:return L"Stop  [S]     Cancel the current movement or target order.";
        case Button::army:return L"Select up to 32 fighters and center the camera on the first  [A].";
        case Button::gatherers:return L"Select harvesters and center the camera on the first  [G].";
        case Button::home:return L"Return to headquarters  [H]";
        case Button::fit:return L"Fit the whole map  [F]";
        case Button::pause:return paused?L"Start the simulation  [Space]":L"Pause and plan orders  [Space]";
        case Button::speed:return L"Cycle through half, double and normal speed.";
        case Button::controls:return L"Controls, sound, save, load and exit  [F1]";
        case Button::next_factory:return L"Select the next completed factory  [Tab].";
        case Button::structures:return L"Choose a building, then place it near your base  [B].";
        case Button::units:return L"Train a unit without losing your current selection  [T].";
        default:return {};
        }
    }
    void guide_panel(HDC dc) {
        buttons.clear();
        const int left=(surface.width-600)/2,top=(surface.height-436)/2;
        const auto area=box(left,top,600,436);
        fill(dc,box(left+6,top+8,600,436),night);fill(dc,area,panel);border(dc,area,line);
        fill(dc,box(left,top,600,4),team(local_side()));
        const int x=left+24,w=552;
        label(dc,title,box(x,top+17,w,34),network?L"Duel controls":L"Match menu",white);
        label(dc,small,box(x,top+53,w,24),network?L"The match continues while this menu is open.":L"Simulation paused   /   "+wide(map.title),gold);
        int y=top+87;
        for(auto [keys,action]:std::initializer_list<std::pair<const wchar_t*,const wchar_t*>>{
            {L"Left click or drag",L"Select a unit or squad. Shift toggles a unit."},
            {L"Double-click",L"Select visible friendly units of the same type."},
            {L"Right click",L"Move, harvest ore or attack an enemy."},
            {L"V   /   D   /   E   /   S",L"Move, attack, gather or stop."},
            {L"Ctrl + 1–9   /   1–9",L"Store or recall a group. Recall twice to center."},
            {L"Arrows   /   Wheel",L"Pan or zoom. Drag the minimap to navigate."},
            {L"Esc   /   C",L"Cancel a command or center on selection."},
            {L"B   /   T   /   X",L"Build, train or cancel the last job."}}){
            fill(dc,box(x,y,w,1),line);
            label(dc,body,box(x,y,180,29),keys,mint);
            label(dc,small,box(x+181,y,w-181,29),action,white);
            y+=29;
        }
        button(dc,Button::audio,box(x,top+331,176,34),sound.enabled()?L"Mute   M":L"Enable sound   M");
        if(!network){
            button(dc,Button::save,box(x+188,top+331,176,34),L"Quick save   F6");
            button(dc,Button::load,box(x+376,top+331,176,34),L"Quick load   F9");
        }
        button(dc,Button::exit,box(x,top+378,176,38),L"Leave match");
        button(dc,Button::resume,box(x+188,top+378,364,38),L"Back to match    Esc",true);
    }
    // Reserve space in the existing footer, keeping every terrain cell clickable.
    int squad_strip(HDC dc,int width,int height) {
        const int count=int(selection.size());
        if(count<2 || !playing() || guide || restoring)return width;
        const int h=height-board.bottom-8;
        const int stride=h+15,slots=std::max(3,(width*45/100)/stride);
        const bool pages=count>slots;
        const int per_page=slots-int(pages);
        if(!pages || roster_offset>=count)roster_offset=0;
        const int end=std::min(count,roster_offset+per_page);
        const int left=width-8-stride*(std::min(count,per_page)+int(pages));
        const int y=board.bottom+4;
        for(int i=roster_offset;i<end;i++){
            const auto* e=unit(selection[i]);
            if(!e)continue;
            const auto& t=type(e->type);
            const int x=left+(i-roster_offset)*stride;
            const auto card=box(x,y,stride-5,h);
            portrait(dc,card,t,e->side);
            const auto tint=(waiting(*e)||e->action==Command::attack)?coral:e->action==Command::harvest?gold:
                            e->action==Command::move?mint:quiet;
            fill(dc,box(x+2,y+2,5,5),tint);
            meter(dc,x+4,y+h-6,stride-13,3,e->hp,t.hp,e->hp*3<t.hp?coral:team(e->side));
            if(PtInRect(&card,mouse))border(dc,card,white);
            buttons.push_back({card,Button::member,e->id});
        }
        if(pages){
            button(dc,Button::more_members,box(left+per_page*stride,y,stride-5,h),
                   number(1+roster_offset/per_page)+L"/"+number((count+per_page-1)/per_page));
            buttons.back().type=Id(end>=count?0:end);
        }
        return left;
    }
    void draw_hud(HDC dc) {
        const int width=surface.width,height=surface.height;
        fill(dc,box(0,0,width,board.top),panel);
        fill(dc,box(0,board.top-1,width,1),line);
        banner(dc,width);
        sidebar(dc);
        fill(dc,box(0,board.bottom,width,height-board.bottom),night);
        fill(dc,box(0,board.bottom,width,1),line);
        const int hint_end=squad_strip(dc,width,height);
        Text hint;
        Color accent=mint;
        for(auto& hit:buttons)if(PtInRect(&hit.bounds,mouse)){
            hint=button_help(hit);if(!hit.enabled)accent=gold;break;
        }
        if(hint.empty()){
            if(warning&&Clock::now()<until){hint=information;accent=coral;}
            else if(placement){
                hint=L"Place "+wide(type(placement).name)+L"    /    ";
                const auto cell=view.pick(board,map,camera,mouse);
                std::string reason;
                if(cell&&!game->can_issue(local_side(),{Command::build,0,*cell,placement},reason)){
                    hint+=wide(reason);accent=coral;
                }else hint+=L"Left-click to build   ·   Shift repeats   ·   Right-click cancels";
            }else if(target_mode!=TargetMode::automatic){
                hint=target_mode==TargetMode::walk?L"Click terrain to move":target_mode==TargetMode::mine?L"Click an amber ore field":L"Click a visible enemy to attack";
                hint+=L"    /    Esc or right-click cancels";accent=gold;
            }else if(Clock::now()<until)hint=information;
            else if(cash().supply<cash().demand){hint=L"Low power    /    Add a generator to bring facilities online.";accent=coral;}
            else if(const auto* node=deposit_at(mouse);node&&PtInRect(&board,mouse)){
                hint=number(node->amount)+L" ore    /    Select a harvester and right-click this field.";accent=gold;
            }else if(primary()&&primary()->side==local_side()&&type(primary()->type).role==Role::factory)
                hint=L"Click a unit to train it. Select the queue to find the factory.";
            else if(def.goal.kind==1)hint=L"Hold the marked zone with mobile units. Enemy units interrupt the count.";
            else if(def.goal.kind==3)hint=L"Move all designated units into the marked extraction zone.";
            else hint=L"Right-click ground to move, ore to harvest or an enemy to attack.";
        }
        const int h=height-board.bottom;
        fill(dc,box(12,board.bottom+8,3,h-16),accent);
        label(dc,body,box(24,board.bottom+2,hint_end-38,h/2),hint,accent);
        label(dc,small,box(24,board.bottom+h/2,hint_end-38,h/2-2),hint_end<width?
              L"Portrait centers and selects    ·    Shift-click removes    ·    F1 help":
              L"Shift + click toggles units    ·    Drag selects    ·    C centers    ·    Arrows pan    ·    Wheel zooms    ·    F1 controls",quiet);
        if(guide&&playing()){guide_panel(dc);return;}
        if(paused&&playing()&&!network&&!restoring){
            const int w=opening?346:308;
            auto rect=box((board.right-w)/2,board.top+10,w,32);
            fill(dc,rect,night);border(dc,rect,gold);
            label(dc,body,rect,opening?L"Ready    ·    Give an order or press Space":L"Paused    ·    Press Space to resume",gold,DT_CENTER);
            buttons.push_back({rect,Button::pause});
        }
        if (playing()) return;
        buttons.clear();
        const int x = (width-410)/2, y = (height-232)/2;
        const auto result_color = local_result() == Result::victory ? mint : local_result() == Result::draw ? gold : coral;
        auto card = box(x, y, 410, 232);
        fill(dc, card, panel);
        border(dc, card, result_color);
        fill(dc, box(x, y, 410, 4), result_color);
        label(dc, title, box(x+15, y+16, 380, 39),
              local_result() == Result::victory ? L"Victory" : local_result() == Result::draw ? L"Draw" : L"Defeat",
              result_color, DT_CENTER);
        label(dc, body, box(x+15, y+56, 380, 26), wide(map.title) + L"   /   " + clock_label(state().tick), white, DT_CENTER);
        label(dc, small, box(x+18, y+93, 374, 28),
              number(cash().harvested) + L" credits harvested    ·    " + number(cash().produced) +
              L" trained    ·    " + number(cash().built) + L" built", quiet, DT_CENTER);
        if (!network) button(dc, Button::replay, box(x+24, y+157, 174, 46), L"Play again");
        button(dc, Button::exit, box(x+(network ? 118:212), y+157, 174, 46), L"Continue", true);
    }
    void draw_net_bar(HDC dc) {
        if (!restoring && (!network || duel.running() || !playing())) return;
        auto area = box(12,board.top+12,board.right-24,38);
        fill(dc,area,night);
        border(dc,area,gold);
        const auto message = restoring ? L"Restoring "+number(restoring->progress())+L"%   ·   Esc to cancel"
                                       : wide(duel.status()) + L"   ·   Esc to leave";
        label(dc,body,area,message,gold,DT_CENTER);
    }
    void paint(HDC target) {
        RECT client{};
        GetClientRect(hwnd, &client);
        if (ui.width < 810 || ui.height < 510 || !surface.resize(ui.width,ui.height)) {
            fill(target, client, night);
            label(target, body, client, L"Enlarge the window to see the battlefield.", white, DT_CENTER);
            return;
        }
        buttons.clear();
        draw_battle(surface.dc);
        draw_hud(surface.dc);
        draw_net_bar(surface.dc);
        ui.present(target,surface.dc);
    }

    void finish() {
        if (!playing()) result = local_result();
        else if (!network || duel.running()) {
            const bool was_paused = paused;
            if (!network) paused = true;
            const auto answer = MessageBoxW(hwnd, network ? L"Disconnect and end the match for both players?"
                                                         : L"Leave the current match? Progress will be lost.",
                                            L"Leave match", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
            paused = was_paused;
            last = Clock::now();
            if (answer != IDYES) return;
        }
        DestroyWindow(hwnd);
    }
    void activate(Button b, Id id = 0) {
        if (restoring && b != Button::exit) return;
        if (network && (b == Button::pause || b == Button::speed || b == Button::replay)) {
            tell(L"Pause, restart and speed are unavailable during a duel.");
            return;
        }
        if (!playing() && b != Button::replay && b != Button::exit) return;
        switch (b) {
        case Button::home: home(); break;
        case Button::fit: view.fit_map(board, map, camera); break;
        case Button::speed: half_steps = half_steps == 2 ? 1 : half_steps == 1 ? 4 : 2; break;
        case Button::pause: opening=false;paused = !paused; last = Clock::now(); break;
        case Button::controls: open_guide(!guide);break;
        case Button::resume: open_guide(false);break;
        case Button::save: open_guide(false);quicksave(false);break;
        case Button::load: open_guide(false);quicksave(true);break;
        case Button::member:
            if(std::ranges::find(selection,id)!=selection.end()&&unit(id)){
                choose({id},false,false);focus_unit(id);
            }
            break;
        case Button::more_members: roster_offset=int(id);break;
        case Button::focus: if(primary())focus_unit(primary()->id);break;
        case Button::focus_queue: if (unit(id)) {choose({id},false,false);focus_unit(id);}break;
        case Button::undo_queue: cancel_job(id);break;
        case Button::walk: target_order(TargetMode::walk);break;
        case Button::strike: target_order(TargetMode::strike);break;
        case Button::mine: target_order(TargetMode::mine);break;
        case Button::abort: clear_tools();break;
        case Button::audio: sound.set_enabled(!sound.enabled()); break;
        case Button::exit: finish(); return;
        case Button::replay: reset(); break;
        case Button::structures:
        case Button::units: train_tab = b == Button::units; first = 0; clear_tools(); break;
        case Button::recipe: order_recipe(id); break;
        case Button::earlier: first = std::max(0,first-rows); break;
        case Button::later: first += rows; break;
        case Button::refund: {
            const auto* e=primary();
            if(e&&e->side==local_side()&&(e->construction||!e->queue.empty()))cancel_job();
            else if(auto* q=production_line())cancel_job(q->id);
            else tell(L"There is no job to cancel.",true);
            break;
        }
        case Button::halt: clear_tools();direct({}, true); break;
        case Button::army: select_role(Role::fighter); break;
        case Button::gatherers: select_role(Role::harvester); break;
        case Button::next_factory: next_factory(); break;
        }
    }
    void key(WPARAM code) {
        if (restoring) {
            if (code == VK_ESCAPE) {
                restoring.reset();
                tell(L"Load cancelled. Current match retained.");
            }
            return;
        }
        if(playing() && code==VK_F1) { activate(Button::controls);return; }
        if(guide&&playing()){
            if(code=='M')activate(Button::audio);
            if(code==VK_ESCAPE||code==VK_RETURN)open_guide(false);
            if(code==VK_F6)activate(Button::save);
            if(code==VK_F9)activate(Button::load);
            return;
        }
        if (code == VK_F9 || (code == VK_F6 && playing())) { quicksave(code == VK_F9); return; }
        if (!playing()) {
            if (code == VK_ESCAPE || code == VK_RETURN) finish();
            return;
        }
        if (code >= '1' && code <= '9') {
            auto& group = groups[code-'1'];
            if (GetKeyState(VK_CONTROL) & 0x8000) {
                group.clear();
                for (auto id : selection) {
                    auto e = unit(id);
                    if (e && e->side == local_side() && mobile(type(e->type).role)) group.push_back(id);
                }
                tell(L"Group " + number(int(code-'0')) + L"   /   " + number(int(group.size())) + L" units");
            } else if (!group.empty()) {
                const auto previous=selection;
                choose(group, false, true);
                group=selection;
                if (previous==selection && primary()) view.center_cell(board,map,camera,primary()->cell);
            }
            return;
        }
        switch (code) {
        case VK_ESCAPE:
            if (network && !duel.running()) finish();
            else if (hwnd && GetCapture() == hwnd) ReleaseCapture();
            else if (placement||target_mode!=TargetMode::automatic) clear_tools();
            else if (!selection.empty()) selection.clear();
            else if (network) finish();
            else activate(Button::pause);
            break;
        case 'V': activate(Button::walk);break;
        case 'D': activate(Button::strike);break;
        case 'E': activate(Button::mine);break;
        case 'C': activate(Button::focus);break;
        case 'H': activate(Button::home); break;
        case 'F': activate(Button::fit); break;
        case 'M': activate(Button::audio); break;
        case VK_SPACE: activate(Button::pause); break;
        case 'B': activate(Button::structures); break;
        case 'T': activate(Button::units); break;
        case 'X': activate(Button::refund); break;
        case 'S': activate(Button::halt); break;
        case 'A': activate(Button::army); break;
        case 'G': activate(Button::gatherers); break;
        case VK_TAB: activate(Button::next_factory); break;
        }
    }
    void left_down(POINT pt, bool twice, bool shift=false) {
        for (auto hit : buttons) {
            if (PtInRect(&hit.bounds, pt)) {
                if(hit.button==Button::member && shift){
                    std::erase(selection,hit.type);until={};clear_tools();
                }else if(hit.enabled)activate(hit.button, hit.type);
                return;
            }
        }
        if (!playing() || guide || restoring || !PtInRect(&board, pt)) return;
        if(target_mode!=TargetMode::automatic){direct(pt);return;}
        if (view.center_from_map(board, map, camera, pt)) {
            scrolling = true;
            SetCapture(hwnd);
            return;
        }
        if (placement) {
            if (auto cell = view.pick(board, map, camera, pt)) place(*cell);
            return;
        }
        if (twice && !shift) {
            auto* hit = unit(under_cursor(pt));
            if (hit && hit->side == local_side() && mobile(type(hit->type).role)) {
                std::vector<Id> ids;
                for (const auto& e : state().entities)
                    if (e.type == hit->type && e.side == local_side() && PtInRect(&board, anchor_of(e))) ids.push_back(e.id);
                choose(std::move(ids), false, true);
                return;
            }
        }
        pressed_unit=under_cursor(pt);
        anchor = pt;
        if(hwnd)SetCapture(hwnd);
    }
    void left_up(POINT pt, bool shift) {
        if (anchor && playing()&&!guide) {
            auto area = between(*anchor, pt);
            if (area.right-area.left > 5 || area.bottom-area.top > 5) {
                std::vector<Id> picked;
                const Radar inset(board,map);
                for(const auto& e:state().entities) if(e.side==local_side() && seen(e)) {
                    auto at=anchor_of(e);
                    RECT sprite=box(at.x-d(),at.y-2*d(),2*d()+1,2*d()+1),overlap{};
                      if(PtInRect(&board,at)&&!PtInRect(&inset.area,at)&&IntersectRect(&overlap,&sprite,&area))picked.push_back(e.id);
                  }
                  choose(std::move(picked),shift,true);
                  if(!selection.empty())tell(number(int(selection.size()))+L" selected    ·    Right-click to give an order.");
            } else {
                const Id id=pressed_unit?pressed_unit:under_cursor(pt);
                const auto* e=unit(id);
                if (e&&seen(*e)){
                    if(shift&&std::ranges::find(selection,id)!=selection.end())std::erase(selection,id);
                    else choose({id}, shift, shift && e->side == local_side() && mobile(type(e->type).role));
                    until={};
                }else if(!shift){selection.clear();until={};}
            }
            pressed_unit=0;anchor.reset();
        }
        if (!panning && GetCapture() == hwnd) ReleaseCapture();
    }
    void resize_view(int width,int height) {
        ui.resize(width,height,850,530);
        RECT next=layout(ui.width,ui.height);
        if(board.right>board.left&&board.bottom>board.top&&next.right>0&&next.bottom>next.top){
            const double old=view.pitch(board,map,camera);
            const double scale=view.pitch(next,map,camera)/std::max(.01,old);
            camera.pan_x=round_int(camera.pan_x*scale);
            camera.pan_y=round_int(camera.pan_y*scale);
        }
        board=next;buttons.clear();anchor.reset();mouse={-1,-1};
    }
    void wheel(POINT pt,int delta) {
        if(guide||anchor||pt.y<board.top||pt.y>=board.bottom)return;
        const bool catalogue=pt.x>=board.right;
        int& remainder=catalogue?list_wheel:map_wheel;
        remainder+=delta;
        const int steps=remainder/WHEEL_DELTA;
        remainder%=WHEEL_DELTA;
        if(catalogue)first=std::max(0,first-steps);
        else if(steps)view.zoom_at(board,map,camera,pt,steps);
    }
    LRESULT handle(UINT msg, WPARAM w, LPARAM l) {
        POINT pt{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
        if(msg>=WM_MOUSEFIRST && msg<=WM_MOUSELAST && msg!=WM_MOUSEWHEEL)pt=ui.logical(pt);
        switch (msg) {
        case WM_CREATE: {
            RECT r{};
            GetClientRect(hwnd, &r);
            resize_view(r.right,r.bottom);
            reset();
            if (!SetTimer(hwnd, 1, 15, nullptr)) return -1;
            return 0;
        }
        case WM_DESTROY: KillTimer(hwnd, 1); return 0;
        case WM_CLOSE: finish(); return 0;
        case WM_GETMINMAXINFO:
            reinterpret_cast<MINMAXINFO*>(l)->ptMinTrackSize = {884, 592};
            return 0;
        case WM_SIZE:
            if (w != SIZE_MINIMIZED) resize_view(LOWORD(l),HIWORD(l));
            break;
        case WM_PAINT: {
            PAINTSTRUCT paint_info{};
            HDC dc = BeginPaint(hwnd, &paint_info);
            paint(dc);
            EndPaint(hwnd, &paint_info);
            return 0;
        }
        case WM_ERASEBKGND: return 1;
        case WM_TIMER:
            if (w == 1) tick();
            break;
        case WM_KILLFOCUS:
            directions = {};
            if (GetCapture() == hwnd) ReleaseCapture();
            break;
        case WM_KEYDOWN:
            if(ui.key(w)){
                resize_view(ui.client_width,ui.client_height);
                tell(L"Interface scale   ·   "+number(MulDiv(ui.client_width,100,std::max(1,ui.width)))+L"%    ·    Ctrl+0 resets");
            }
            else if (!guide && w >= VK_LEFT && w <= VK_DOWN) directions[w-VK_LEFT] = true;
            else if (!(l & (1u << 30))) key(w);
            break;
        case WM_KEYUP:
            if (w >= VK_LEFT && w <= VK_DOWN) directions[w-VK_LEFT] = false;
            break;
        case WM_CAPTURECHANGED:
            anchor.reset();
            scrolling = panning = false;
            break;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            if (!panning) left_down(pt, msg == WM_LBUTTONDBLCLK, (w & MK_SHIFT)!=0);
            break;
        case WM_LBUTTONUP:
            left_up(pt, (w & MK_SHIFT) != 0);
            break;
        case WM_RBUTTONDOWN:
            if (GetCapture() == hwnd) ReleaseCapture();
            else if(guide)open_guide(false);
            else if(placement||target_mode!=TargetMode::automatic)clear_tools();
            else if(playing() && !restoring && PtInRect(&board,pt))direct(pt);
            break;
        case WM_MBUTTONDOWN:
            if (!guide && playing() && PtInRect(&board, pt) && !anchor && !scrolling) {
                panning = true;
                pan_start = pt;
                SetCapture(hwnd);
            }
            break;
        case WM_MBUTTONUP:
            if (panning && GetCapture() == hwnd) ReleaseCapture();
            break;
        case WM_MOUSEMOVE:
            mouse = pt;
            if (scrolling) view.center_from_map(board, map, camera, pt);
            if (panning) {
                camera.pan_x += pt.x-pan_start.x;
                camera.pan_y += pt.y-pan_start.y;
                pan_start = pt;
            }
            // The timer invalidates the next frame. Coalesce high-rate motion.
            return 0;
        case WM_MOUSEWHEEL: {
            ScreenToClient(hwnd, &pt);
            wheel(ui.logical(pt),GET_WHEEL_DELTA_WPARAM(w));
            break;
        }
        default: return DefWindowProcW(hwnd, msg, w, l);
        }
        if (IsWindow(hwnd)) InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    static LRESULT CALLBACK dispatch(HWND window, UINT msg, WPARAM w, LPARAM l) {
        auto* self = reinterpret_cast<Match*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (msg == WM_NCCREATE) {
            self = static_cast<Match*>(reinterpret_cast<CREATESTRUCTW*>(l)->lpCreateParams);
            self->hwnd = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(window, msg, w, l);
        try { return self->handle(msg, w, l); }
        catch (const std::exception& ex) {
            if (msg == WM_CREATE) return -1;
            KillTimer(window, 1);
            MessageBoxW(window, wide(ex.what()).c_str(), L"Match interrupted", MB_ICONERROR);
            DestroyWindow(window);
            return 0;
        }
    }
    std::optional<Result> run() {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = dispatch;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"Switchyard.Rts.Match";
        if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return {};
        MONITORINFO info{};
        info.cbSize = sizeof(info);
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY), &info);
        const auto& work = info.rcWork;
        const int width = std::min<int>(ui.initial(1360), work.right - work.left);
        const int height = std::min<int>(ui.initial(860), work.bottom - work.top);
        auto window = CreateWindowExW(0, wc.lpszClassName, wide(map.title).c_str(), WS_OVERLAPPEDWINDOW,
            (work.left+work.right-width)/2, (work.top+work.bottom-height)/2, width, height,
            owner, nullptr, instance, this);
        if (!window) return {};
        bool restore = owner && IsWindowEnabled(owner);
        if (restore) EnableWindow(owner, FALSE);
        ShowWindow(window, SW_SHOW);
        MSG message{};
        while (IsWindow(window)) {
            const auto received = GetMessageW(&message, nullptr, 0, 0);
            if (received <= 0) {
                if (!received) PostQuitMessage(int(message.wParam));
                if (IsWindow(window)) DestroyWindow(window);
                break;
            }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (restore && IsWindow(owner)) {
            EnableWindow(owner, TRUE);
            SetActiveWindow(owner);
        }
        return result;
    }
};
} // namespace

std::optional<rts::Result> play_rts(HWND owner, const Project& project, const SceneLook& look,
                                    const SpriteBank& sprites, const rts::Definition& source,
                                    int network, std::string address) {
    auto def = source;
    def.duel = network != 0;
    if (def.duel) def.goal = {};
    std::string error;
    if (!rts::validate(project, def, error)) {
        MessageBoxW(owner, wide(error).c_str(), L"Cannot start match", MB_ICONERROR);
        return {};
    }
    Match match(owner, project, look, sprites, def);
    match.network = network;
    match.address = std::move(address);
    return match.run();
}

} // namespace sy
