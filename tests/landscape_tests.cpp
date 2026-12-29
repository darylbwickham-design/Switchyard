#include "landscape.hpp"

#include <algorithm>
#include <array>
#include <iostream>
#include <set>
#include <stdexcept>

using namespace sy;
using namespace sy::land;

namespace {
void require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

void catalog() {
    std::set<std::string> names, families;
    std::set<std::uint64_t> signatures;
    std::array<int,6> counts{};
    for (int id=1; id<=surface_count; ++id) {
        const int base=1+((id-1)/variants_per_family)*variants_per_family;
        require(surface_tile(id)==surface_tile(base), "Variation changes terrain class");
        ++counts[std::size_t(surface_tile(id))];
        require(names.insert(surface_name(id)).second,"Duplicate authoring label");
        families.insert(surface_family(id));
        std::uint64_t digest=14695981039346656037ull;
        for (int y=1; y<64; y+=4) for (int x=1; x<64; x+=4)
            digest=(digest^surface_pixel(id,x,y))*1099511628211ull;
        require(signatures.insert(digest).second,"Repeated terrain material");
        const int adjacent=base+((id-base+1)%variants_per_family);
        for (int k=0; k<=64; ++k) {
            require(surface_pixel(id,0,k)==surface_pixel(adjacent,64,k),"Mismatched west/east edge");
            require(surface_pixel(id,k,0)==surface_pixel(adjacent,k,64),"Mismatched north/south edge");
        }
    }
    require(families.size()==family_count,"Incorrect number of surface families");
    require(std::all_of(counts.begin(),counts.end(),[](int n) { return n>0; }),"Missing terrain class");
    require(!surface_pixel(0,32,32) && !surface_pixel(surface_count+1,0,0),"Bad catalog bounds");
}

void raster() {
    Project map;
    map.width=4;
    map.height=3;
    map.terrain.assign(12,Terrain{});
    map.terrain[1].elevation=7;
    map.terrain[2].tile=Tile::water;
    map.terrain[3].tile=Tile::grass;
    map.terrain[4].tile=Tile::road;
    map.terrain[4].low_road=true;
    map.terrain[5].surface=125;
    map.terrain[6]={Tile::concrete,2,false,2247};
    map.terrain[7]={Tile::rail,1,false,1955};
    constexpr int w=217,h=113;
    constexpr unsigned guard=0xff112233;
    std::vector<unsigned> pixels(w*h+16,guard);
    auto draw=[&](int scale,bool wet) {
        std::fill(pixels.begin()+8,pixels.end()-8,0);
        for (int y=0; y<map.height; ++y) for (int x=0; x<map.width; ++x) {
            int u=w/2+(x-y)*2*scale;
            int v=23+(x+y-map.terrain[map.index({x,y})].elevation)*scale;
            draw_cell({pixels.data()+8,w,h},map,{}, {x,y},u,v,scale,wet);
        }
        require(std::count(pixels.begin(),pixels.end(),guard)==16,"Clipped raster wrote outside viewport");
    };
    for (int scale : {1,2,8,12,40,80,256}) draw(scale,false);
    draw(13,false);
    auto before=pixels;
    draw(13,true);
    require(before!=pixels,"Flooding did not change the surface");
    draw(13,false);
    require(before==pixels,"Terrain generation is nondeterministic");
    map.terrain[5].surface=401;
    draw(13,false);
    require(before!=pixels,"Explicit paint ignored");
    const auto intact=pixels;
    draw_cell({pixels.data()+8,w,h},map,{}, {-1,-1},5,9,2,false);
    map.terrain.clear();
    draw_cell({pixels.data()+8,w,h},map,{}, {0,0},5,9,2,false);
    require(intact==pixels,"Invalid draw did not fail closed");
}
} // namespace
int main() {
    try {
        catalog();
        raster();
        std::cout << surface_count << " terrain variations, shared edges and raster tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
