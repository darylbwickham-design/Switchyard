#include "landscape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace sy::land {
namespace {
using Ink = std::uint32_t;
enum class Finish {
    sand, ripple, clay, gravel, loam, shale, basalt, mud, salt, snow, ice, moraine,
    flowers, grass, wood, scrub, reed, moss, pine, heath, fern, steppe, stubble, tundra,
    asphalt, dirt_road, causeway, brick, slag, polar,
    sleeper, timber, ballast, freight,
    pad, terrace, slate, deck, plate, bronze, paving, apron,
    ocean, creek, river, lagoon, tarn, brine
};
struct Recipe {
    const char* name;
    Ink base;
    Ink second;
    int relief;
};
constexpr Recipe recipes[]{
    {"Sunbaked ochre",0xc68b56,0x8f482b,19}, {"Dune sand",0xe3b574,0xb27544,12},
    {"Iron wash",0xb6613d,0x712a26,23}, {"Gravel bar",0xa59881,0x6a645c,31},
    {"Forest loam",0x7c6847,0x503724,19}, {"Rust shale",0x99563a,0x552928,27},
    {"Basalt",0x545962,0x2e303b,25}, {"Marsh silt",0x695942,0x32372e,19},
    {"Salt crust",0xe0cfad,0x9e937c,13}, {"Fresh snow",0xd6e6ea,0x7493ac,12},
    {"Wind drift",0xb8d0da,0x617e9e,16}, {"Glacial moraine",0x7b8a97,0x384658,27},

    {"Wildflower meadow",0x789347,0x325237,24}, {"Pasture",0x829544,0x425535,19},
    {"Woodland floor",0x496b3b,0x203f32,24}, {"Sagebrush",0x99914d,0x645030,23},
    {"Riverside reeds",0x637847,0x224842,23}, {"Moss carpet",0x65934f,0x254f41,20},
    {"Snow pines",0x9eb6b0,0x365354,17}, {"Purple heath",0x857a6d,0x4a394b,18},
    {"Fern thicket",0x407455,0x153d36,23}, {"Golden steppe",0xb2a356,0x745334,21},
    {"Stubble field",0xc3a264,0x73472b,18}, {"Tundra",0x889481,0x465761,17},

    {"Tar road",0x54565b,0x2d3034,10}, {"Convoy trail",0xb38959,0x715239,16},
    {"Limestone causeway",0xb4a78d,0x706357,15}, {"Brick street",0x8e6351,0x5c3830,18},
    {"Slag road",0x6c6c69,0x2e3236,18}, {"Polar track",0x899dac,0x53667c,17},

    {"Cinder line",0x5e554b,0x343334,24}, {"Timber line",0x866447,0x423224,23},
    {"Pale ballast",0x9c9583,0x585554,27}, {"Freight siding",0x555e65,0x293338,20},

    {"Concrete yard",0x93938a,0x52565b,13}, {"Limestone terrace",0xc7b698,0x786754,16},
    {"Slate court",0x63727d,0x2f3947,17}, {"Naval deck",0x56636c,0x262c3a,12},
    {"Steel plates",0x768391,0x354451,13}, {"Bronze panels",0xa27b51,0x543b2d,14},
    {"Setts",0x817c72,0x494140,21}, {"Arctic apron",0xadbcc1,0x667786,15},

    {"Deep ocean",0x164361,0x081f39,17}, {"Reed creek",0x3d7464,0x203e3f,16},
    {"River",0x286779,0x16354a,16}, {"Turquoise shallows",0x358f99,0x135669,18},
    {"Glacial lake",0x477d9a,0x223f62,18}, {"Brine pool",0x456674,0x283548,12}
};
static_assert(std::size(recipes) == family_count && int(Finish::brine)+1 == family_count);

constexpr bool known(int id) { return id >= 1 && id <= surface_count; }
constexpr int family(int id) { return (id-1)/variants_per_family; }
constexpr int variant(int id) { return (id-1)%variants_per_family; }
unsigned scramble(unsigned n) {
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}
Ink mix(Ink a, Ink b, unsigned t) {
    constexpr Ink rb = 0xff00ff, g = 0xff00;
    return ((((a&rb)*(256-t) + (b&rb)*t) >> 8) & rb) |
           ((((a&g)*(256-t) + (b&g)*t) >> 8) & g);
}
Ink light(Ink a, int l) {
    auto channel = [l](Ink v) { return std::clamp(int(v & 255)+l,0,255); };
    return (channel(a>>16)<<16) | (channel(a>>8)<<8) | channel(a);
}
int triangle(int x) { return std::abs((x&63)-32); }

// One bank of continuous fields, shared by every biome and scale. All octave
// periods divide the bank dimensions, including the samples around its edges.
struct Field {
    std::int8_t hill, drift, grit, fleck;
};
constexpr int period = 512;
int noise(int x, int y, int size, unsigned seed) {
    const int u = x&(size-1), v = y&(size-1);
    auto value = [&](int a, int b) {
        return int(scramble(unsigned(a&(period-1))*983u + unsigned(b&(period-1))*487u + seed) & 255u) - 128;
    };
    const int x0 = x-u, y0 = y-v;
    const int a = value(x0,y0)*(size-u) + value(x0+size,y0)*u;
    const int b = value(x0,y0+size)*(size-u) + value(x0+size,y0+size)*u;
    return (a*(size-v)+b*v)/(size*size);
}
const Field* atlas() {
    static const auto data = [] {
        std::vector<Field> table(period*period);
        for (int y=0; y<period; ++y) for (int x=0; x<period; ++x) {
            auto& v = table[y*period+x];
            v.hill = std::int8_t((noise(x,y,128,711)*3 + noise(x,y,64,101)*2 + noise(x,y,32,119))/6);
            v.drift = std::int8_t((noise(x,y,32,417)*2 + noise(x,y,16,393) + noise(x,y,8,153))/4);
            v.grit = std::int8_t((noise(x,y,8,813) + noise(x,y,4,303) + noise(x,y,2,339))/3);
            v.fleck = std::int8_t(int(scramble(unsigned(y*period+x)) & 255)-128);
        }
        return table;
    }();
    return data.data();
}
const Field& sample(const Field* table, int x, int y) {
    return table[(y&(period-1))*period + (x&(period-1))];
}
const Field& periodic(const Field* data, int x, int y) {
    static const auto stamp = [data] {
        std::array<Field,64*64> table{};
        for (int b=0; b<64; ++b) for (int a=0; a<64; ++a) {
            auto channel = [&](std::int8_t Field::*member) {
                const int top = sample(data,a,b).*member*(64-a) + sample(data,a-64,b).*member*a;
                const int bottom = sample(data,a,b-64).*member*(64-a) + sample(data,a-64,b-64).*member*a;
                return std::int8_t((top*(64-b)+bottom*b)/4096);
            };
            table[b*64+a] = {channel(&Field::hill),channel(&Field::drift),
                             channel(&Field::grit),channel(&Field::fleck)};
        }
        return table;
    }();
    return stamp[(y&63)*64+(x&63)];
}

// Explicit instances select one of eight relief patterns at eight offsets.
// A shared periodic boundary is independent of the variation. Automatic
// terrain uses continuous world coordinates and never repeats a tile stamp.
struct Material {
    Ink base{}, second{};
    int relief{};
    Finish finish{};
    Tile tile{};
    int variation{-1};
    bool water() const { return tile == Tile::water; }
    bool earth() const { return tile == Tile::grass || tile == Tile::dirt; }
};
Finish automatic(const SceneLook& look, const Terrain& tile) {
    const bool dry = look.style==WorldStyle::desert, cold = look.style==WorldStyle::alpine;
    switch (tile.tile) {
    case Tile::water: return dry ? Finish::lagoon : cold ? Finish::tarn :
                            look.style==WorldStyle::harbour ? Finish::ocean : Finish::river;
    case Tile::grass: return dry ? Finish::scrub : cold ? Finish::pine : Finish::grass;
    case Tile::dirt: return dry ? Finish::sand : cold ? Finish::snow :
                           look.style==WorldStyle::harbour ? Finish::gravel : Finish::loam;
    case Tile::road: return dry ? Finish::dirt_road : cold ? Finish::polar : Finish::asphalt;
    case Tile::rail: return Finish::sleeper;
    case Tile::concrete: return cold ? Finish::apron : Finish::pad;
    }
    return Finish::loam;
}
Material material(const SceneLook& look, const Terrain& t, bool flooded = false) {
    if (flooded && t.low_road) return {0x347f90,0x153342,16,Finish::river,Tile::water};
    const bool explicit_id = known(t.surface) && surface_tile(t.surface)==t.tile;
    auto kind = explicit_id ? Finish(family(t.surface)) : automatic(look,t);
    auto r = recipes[int(kind)];
    if (!explicit_id) {
        switch (t.tile) {
        case Tile::dirt: r.base = look.soil; break;
        case Tile::grass:
            r.base = look.style==WorldStyle::alpine ? mix(look.grass,look.soil,132)
                   : look.style==WorldStyle::desert ? mix(look.grass,look.soil,73) : look.grass;
            break;
        case Tile::road:
            r.base = look.style==WorldStyle::desert ? mix(look.road,look.soil,82) : look.road;
            break;
        case Tile::concrete: r.base = look.concrete; break;
        case Tile::water: r.base = mix(look.water,r.base,72); break;
        case Tile::rail: break;
        }
        r.second = mix(r.second,light(r.base,-43),94);
    }
    return {r.base, r.second, r.relief, kind, t.tile, explicit_id ? variant(t.surface) : -1};
}
int motif(const Field* data, int variant_id, int u, int v, int edge) {
    if (edge < 1) return 0;
    const int n = variant_id & 7;
    const int x = u + n*71, y = v + n*37;
    const auto& t = sample(data,x,y);
    const int a = x - y, b = x + y;
    int value = 0;
    switch (variant_id >> 3) {
    case 0: value = (t.drift*2 + t.grit + t.fleck/3)/9; break;
    case 1: value = triangle(4*a + t.drift/7) / 2 - 8 + t.grit/7; break;
    case 2: value = (triangle(b*2 + t.drift/3) < 3 ? -23 : 3) + t.grit/7; break;
    case 3: value = t.drift/8 + (t.grit > 44 ? 18 : t.grit < -28 ? -10 : 1); break;
    case 4: value = (triangle(x + 3*y + t.grit/5)-16) + t.fleck/8; break;
    case 5: value = ((x*3 + y*5 + t.grit/8)&31) - 15; break;
    case 6: value = (std::abs(t.grit) < 12 ? 12 : -4) - std::abs(t.drift)/7; break;
    case 7: value = t.grit/6 + (t.fleck > 100 ? 22 : t.fleck < -105 ? -22 : 0); break;
    }
    return value*std::min(12,edge)/12;
}

Ink texture(const Field* data, const Material& m, int u, int v, int gx, int gy) {
    const int x = m.variation<0 ? gx : u&63;
    const int y = m.variation<0 ? gy : v&63;
    const auto& f = m.variation<0 ? sample(data,x,y) : periodic(data,x,y);
    const int edge = std::min({u,64-u,v,64-v});
    const int fine = f.grit + f.fleck/3;
    int value = ((f.hill + f.drift + fine)*m.relief) / 102;
    Ink base = m.base;
    if (m.variation>=0) value += motif(data,m.variation,u,v,edge);
    switch (m.tile) {
    case Tile::dirt: {
        const int vein = triangle(x - y*3 + f.drift/4 + fine/13);
        switch (m.finish) {
        case Finish::sand:
        case Finish::ripple:
        case Finish::snow:
        case Finish::ice: {
            const int wave = (x*2 + y*6 + f.drift/3 + f.grit/7)&63;
            const int wind = m.finish==Finish::ripple || m.finish==Finish::ice ? 2 : 1;
            value += ((wave<9 ? wave*3 : 27-(wave-9)/2)-13)*wind/2;
            break;
        }
        case Finish::shale:
        case Finish::basalt:
        case Finish::moraine:
        case Finish::gravel:
            value += f.fleck/9 + (vein<3 ? -20 : vein<6 ? 13 : 0);
            break;
        case Finish::clay:
        case Finish::salt:
        case Finish::mud:
            value += std::abs(f.grit+f.drift/2) < 5 ? -20 : 0;
            break;
        default: value += f.fleck/13; break;
        }
        base = mix(base,m.second,std::clamp(22-f.drift-f.grit/2,0,118));
        break;
    }
    case Tile::grass: {
        const int straw = triangle(8*x - 4*y + f.grit);
        value += straw<6 ? 12 : straw>27 ? -13 : 0;
        if (m.finish==Finish::stubble) value += triangle(y*4)<8 ? 14:-7;
        base = mix(base,m.second,std::clamp(38-f.hill/3-f.drift-f.grit/2,0,144));
        break;
    }
    case Tile::water: {
        const int line = (2*(x+y)+f.drift/7+f.grit/12)&31;
        value = value*2/3 + (line<2 && f.grit>9 ? 24 : line<6 ? -5 : 0);
        base = mix(base,m.second,std::clamp(58-f.hill/2-f.drift/2,0,135));
        break;
    }
    case Tile::concrete: case Tile::road: case Tile::rail: {
        const bool bricks = m.finish==Finish::brick || m.finish==Finish::paving;
        const bool plates = m.finish==Finish::deck || m.finish==Finish::plate || m.finish==Finish::bronze;
        if (bricks || m.finish==Finish::slate || m.finish==Finish::terrace || m.finish==Finish::causeway) {
            const int size = bricks ? 8:16;
            const int a = (x+(y&size))%(size*2), b = y%size;
            value += !a || !b ? -31 : a==1 || b==1 ? 16 : 0;
        } else if (plates) {
            const int a = std::abs((x&31)-16), b = std::abs((y&31)-16);
            value += (a==16 || b==16) ? -31 : a==15 || b==15 ? 16 :
                     a==12 && b==12 ? 29 : (((x+y)&7)==0 ? 6:0);
        } else value += f.fleck/(m.tile==Tile::rail ? 6:17);
        break;
    }
    }
    return light(base,value);
}

// Adjacent appearances are calculated per tile, not per pixel. Neighbour
// heights are separate from material adjacency so a cliff never smears uphill.
struct Edge {
    Material other;
    int height{};
    int width{};
    bool shore{};
};
struct Surroundings {
    Material here;
    std::array<Edge,4> edges; // -x, +x, -y, +y
    bool along_y{};
    bool junction{};
    int elevation{};
};
Surroundings surroundings(const Project& map, const SceneLook& look, Cell c, bool wet) {
    const auto& terrain = map.terrain[map.index(c)];
    Surroundings result{};
    auto& here = result.here;
    here = material(look,terrain,wet);
    result.elevation = terrain.elevation;
    constexpr Cell steps[]{{-1,0},{1,0},{0,-1},{0,1}};
    int links[2]{};
    for (int i=0; i<4; ++i) {
        Cell other{c.x+steps[i].x,c.y+steps[i].y};
        auto& edge=result.edges[i];
        if (!map.contains(other)) {
            edge.other = here;
            edge.height = look.style==WorldStyle::harbour && !here.water() ? -2:0;
            continue;
        }
        const auto& t=map.terrain[map.index(other)];
        edge.other = material(look,t,wet);
        edge.height = t.elevation;
        if (edge.other.tile==here.tile) ++links[i/2];
        edge.shore = here.water()!=edge.other.water();
        if (edge.height!=terrain.elevation || here.finish==edge.other.finish) continue;
        edge.width = edge.shore ? 15 :
            here.earth() && edge.other.earth() ? 25 :
            here.tile==Tile::concrete || edge.other.tile==Tile::concrete ? 3 :
            here.tile==Tile::road || edge.other.tile==Tile::road ? 9:13;
    }
    result.along_y = links[1]>links[0];
    result.junction = links[0]+links[1]>=3;
    return result;
}

Ink transition(Ink color, const Surroundings& tile, const Edge& side, int dist, int jitter, int grit) {
    const auto& other = side.other;
    const int rise = side.height - tile.elevation;
    if (rise > 0) {
        const int occlusion = std::max(0,14+std::min(14,3*rise)-dist+jitter);
        return mix(color,0x1a1b27,std::min(157,occlusion*6));
    }
    if (rise < 0) {
        const int ridge = dist+jitter/3;
        if (ridge<3) return light(color,22+grit/9);
        if (ridge<7) return light(color,-7+grit/15);
        return color;
    }
    if (!side.width || dist>side.width+8) return color;
    const int offset = dist + jitter*std::min(side.width,15)/15;
    if (side.shore) {
        if (tile.here.water()) {
            // Receding capillary waves around a shallow, translucent shelf.
            const int foam = std::abs(offset-4);
            color = mix(color,0x69b6ae,std::clamp((20-offset)*7,0,160));
            if (foam<=1 || (foam<6 && grit>55)) color=mix(color,0xc6ece4,144);
            if (offset<=0) color=mix(color,light(other.base,-35),170);
        } else {
            const auto wet = mix(light(color,-29),other.base,68);
            color=mix(color,wet,std::clamp((11-offset)*15,0,227));
            if (offset<1) color=mix(color,0x9fae97,114);
        }
        return color;
    }
    const int factor = std::clamp(128 - offset*128/side.width,0,241);
    return mix(color,light(other.base,grit/6),factor);
}

Ink sample_ground(const Field* data, const Surroundings& tile, int u, int v, int x, int y) {
    const auto& m = tile.here;
    auto color = texture(data,m,u,v,x,y);
    const int a = u<=32 ? 0:1, b=v<=32 ? 2:3;
    const int du = a ? 64-u:u, dv = b==2 ? v:64-v;
    const auto& f=sample(data,x,y);
    // A displacement sampled in map space has the opposite sign across
    // a common edge. This keeps the two halves of a blend registered.
    const int wobble = (2*f.grit + f.drift + f.fleck/3)/26;
    color = transition(color,tile,tile.edges[a],du,a ? -wobble:wobble,f.grit);
    color = transition(color,tile,tile.edges[b],dv,b==3 ? wobble:-wobble,f.grit);
    if (m.tile==Tile::road && !tile.junction) {
        const int offset = std::abs((tile.along_y ? u:v)-32 + f.drift/69);
        const int length = tile.along_y ? y:x;
        const bool track = m.finish==Finish::dirt_road || m.finish==Finish::polar;
        if (track) {
            if (offset>=9 && offset<=16) color=light(color,((length+offset)&7)<3 ? -19:-8);
            else if (offset==17) color=light(color,10);
        } else if (m.finish==Finish::asphalt || m.finish==Finish::slag) {
            if (offset<=1 && (length&63)<33 && f.fleck<107)
                color=mix(color,0xffdf98,174);
            else if (offset>9 && offset<15) color=light(color,-8);
        }
    }
    if (m.tile==Tile::concrete) {
        const int edge = std::min(du,dv);
        if (edge==0) color=light(color,-29);
        else if (edge==1) color=light(color,16);
    }
    return light(color,tile.elevation*4);
}

void cliff(Raster image, const SceneLook& look, const Surroundings& tile, Cell c, int x, int y, int r) {
    const auto* data=atlas();
    for (const int side : {-1,1}) {
        const int drop=(tile.elevation-tile.edges[side>0 ? 1:3].height)*r;
        if (drop<=0) continue;
        const bool masonry = look.style==WorldStyle::harbour || tile.here.tile==Tile::concrete;
        Ink rock = look.style==WorldStyle::alpine ? 0x758692 :
                   look.style==WorldStyle::desert ? 0xb56a43 : 0x87745b;
        if (masonry) rock=mix(0x485362,tile.here.base,53);
        else rock=mix(rock,tile.here.second,75);
        const int depth = side>0 ? -23:6;
        for (int k=0; k<=2*r; ++k) {
            const int col=x+side*k;
            if (col<0 || col>=image.width) continue;
            const int top=y+r-k/2;
            const int tx=(side>0 ? c.y:c.x)*64 + 64 - k*32/r;
            const auto vein=sample(data,tx,197);
            const int column = (tx+vein.drift/8)&31;
            const int shade = (column<2 ? -25 : column<6 ? 13 : -(column-6)/2) + vein.grit/6;
            for (int j=std::max(0,-top); j<=std::min(drop,image.height-top-1); ++j) {
                const int z=j*32/r;
                const auto& field=sample(data,tx+z/12,z+113);
                const int seam=(z+vein.hill/8+field.drift/12+field.grit/19)&31;
                int detail = field.grit/5 + field.fleck/12 + shade;
                if (masonry) {
                    detail = field.fleck/21 + (((tx+(z/32)*32)&63)<2 ? -23:0);
                    if ((z&31)<2) detail-=22;
                    if ((z&31)==2) detail+=16;
                } else {
                    if (seam<3) detail-=21;
                    else if (seam<7) detail+=13;
                    else if (seam>20) detail-=(seam-20)*2;
                    if ((vein.drift+field.grit/4)>48) detail-=11;
                }
                if (j<=1) detail+=20;
                const int under=std::min(70,38*j/drop+std::max(0,24-(drop-j)*32/r));
                image.pixels[(top+j)*image.width+col] = light(rock,depth+detail-under);
            }
        }
    }
}
} // namespace

std::string surface_name(int id) {
    if (!known(id)) return id ? "Unknown surface" : "Automatic";
    const int n=variant(id)+1;
    return std::string(recipes[family(id)].name)+(n<10 ? " 0" : " ")+std::to_string(n);
}
std::string surface_family(int id) {
    return known(id) ? recipes[family(id)].name : id ? "Unknown" : "Automatic";
}
Tile surface_tile(int id) noexcept {
    if (!known(id)) return Tile::dirt;
    const int f=family(id);
    return f<12 ? Tile::dirt : f<24 ? Tile::grass : f<30 ? Tile::road :
           f<34 ? Tile::rail : f<42 ? Tile::concrete : Tile::water;
}
Ink base_color(const SceneLook& look, const Terrain& tile) noexcept {
    return material(look,tile).base;
}
Ink surface_pixel(int id, int u, int v) {
    if (!known(id)) return 0;
    Terrain t{surface_tile(id),0,false,std::uint16_t(id)};
    u=std::clamp(u,0,64); v=std::clamp(v,0,64);
    return texture(atlas(), material({},t), u,v,u,v);
}
void draw_cell(Raster image, const Project& map, const SceneLook& look, Cell c,
               int x, int y, int r, bool flooded) {
    if (!image.pixels || r<1 || r>256 || !map.contains(c) || map.width>max_map_size || map.height>max_map_size ||
        map.terrain.size()!=std::size_t(map.width)*map.height ||
        x < -2*r || x >= image.width+2*r || y < -11*r || y >= image.height+r) return;
    const auto tile=surroundings(map,look,c,flooded);
    cliff(image,look,tile,c,x,y,r);
    const Field* fields=atlas();
    for (int j=std::max(-r,-y); j<=std::min(r,image.height-y-1); ++j) {
        auto* row=image.pixels+(y+j)*image.width;
        const int half=2*(r-std::abs(j));
        for (int i=std::max(-half,-x); i<=std::min(half,image.width-x-1); ++i) {
            const int u=((2*r+2*j+i)*16+r/2)/r;
            const int v=((2*r+2*j-i)*16+r/2)/r;
            row[x+i]=sample_ground(fields,tile,u,v,c.x*64+u,c.y*64+v);
        }
    }
}

#ifdef _WIN32
void draw_sample(HDC dc, int id, int x, int y, int half_tile_width) {
    if (!dc || !known(id) || half_tile_width<2) return;
    const int r=std::min(128,half_tile_width/2);
    const int width=4*r+1,height=2*r+1;
    Project p;
    p.width=1; p.height=1;
    p.terrain.push_back({surface_tile(id),0,false,std::uint16_t(id)});
    std::vector<Ink> data(width*height);
    SceneLook look;
    look.style=WorldStyle::plain;
    draw_cell({data.data(),width,height},p,look,{0,0},2*r,r,r,false);
    if (surface_tile(id)==Tile::rail) {
        for (int j=-r; j<=r; ++j) {
            const int half=2*(r-std::abs(j));
            for (int i=-half; i<=half; ++i) {
                int v=std::abs((2*j-i)*16/r), u=(2*j+i)*16/r+32;
                auto& pixel=data[(j+r)*width+i+2*r];
                if (v<28 && (u&15)<5) pixel=0x4a392b;
                if (std::abs(v-17)<=3) pixel=v>=17 ? 0xe0d2b4:0x363d41;
            }
        }
    }
    BITMAPINFO info{};
    auto& h=info.bmiHeader;
    h.biSize=sizeof(h); h.biWidth=width; h.biHeight=-height;
    h.biPlanes=1; h.biBitCount=32; h.biCompression=BI_RGB;
    const POINT path[]{{x,y-r},{x+2*r+1,y},{x,y+r+1},{x-2*r,y}};
    const int saved=SaveDC(dc);
    if (!saved) return;
    auto region=CreatePolygonRgn(path,4,WINDING);
    if (region) {
        ExtSelectClipRgn(dc,region,RGN_AND);
        SetDIBitsToDevice(dc,x-2*r,y-r,width,height,0,0,0,height,data.data(),&info,DIB_RGB_COLORS);
        DeleteObject(region);
    }
    RestoreDC(dc,saved);
}
#endif

} // namespace sy::land
