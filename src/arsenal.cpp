#include "arsenal.hpp"
#include "rts_behaviors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <unordered_map>
#include <vector>

namespace sy::art {
namespace {
using Ink = std::uint32_t; // straight 0xRRGGBB until resolve
constexpr double pi=std::numbers::pi;
constexpr const char* families[]{"Armor","Utility","Walkers","Aircraft","Naval","Infantry","Structures","Props","Village","Adventure"};
constexpr const char* bases[][8]{
    {"Kestrel","Hornbill","Ridgecat","Helix","Peregrine","Bison","Rockslide","Redoubt"},
    {"Dredger","Overland","Iron mule","Prospector","Salt ox","Granite","Landtrain","Tundra"},
    {"Heron","Jerboa","Ibex","Glasswing","Mastiff","Scarab","Mantle","Crag spider"},
    {"Swift","Cormorant","Seabat","Stingray","Kitewing","Hammer fin","Osprey","Broadtail"},
    {"Skiff","Clipper","Foil","Picket boat","Corvette","Twin hull","Monitor","Fleet tender"},
    {"Surveyor","Ranger","Sapper","Sentinel","Miner","Warden","Pathfinder","Heavy guard"},
    {"Command post","Power station","Ore mill","Assembly bay","Turret","Barracks","Signal array","Launch silo"},
    {"Container yard","Storage tank","Relay mast","Crystal seam","Barricade","Floodlights","Loading crane","Vent stack"},
    {"Cottage","Townhouse","Forge","Windmill","Watchtower","Shop","Chapel","Barn"},
    {"Oak","Pine","Palm","Ruins","Chest","Obelisk","Camp","Well"}
};
static_assert(std::size(families)==std::size(bases) && std::size(families)*models_per_family==model_count);
constexpr const char* kits[]{"Arc","Dune","Harbor","Vale","Rook","Frost","Flint","Solar"};
struct Variant {
    int family,base,kit,load;
    explicit Variant(int id) : family((id-1)/512),base((id-1)&7),kit(((id-1)>>3)&7),load(((id-1)>>6)&7) {}
};
bool valid(int id) { return 1<=id && id<=model_count; }
int code(int family,int base,int kit,int load) { return 1+512*family+base+8*kit+64*load; }

struct V {
    double x{},y{},z{};
    V()=default;
    V(auto a,auto b,auto c) : x(double(a)),y(double(b)),z(double(c)) {}
    V operator+(V b) const { return {x+b.x,y+b.y,z+b.z}; }
    V operator-(V b) const { return {x-b.x,y-b.y,z-b.z}; }
    V operator*(double s) const { return {x*s,y*s,z*s}; }
    double dot(V b) const { return x*b.x+y*b.y+z*b.z; }
    V cross(V b) const { return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x}; }
    V unit() const { return *this*(1./std::sqrt(std::max(1e-20,dot(*this)))); }
};
int channel(double f) { return std::clamp(int(f+.5),0,255); }
Ink rgb(double r,double g,double b) { return Ink(channel(r)<<16|channel(g)<<8|channel(b)); }
double red(Ink c) { return (c>>16)&255; }
double green(Ink c) { return (c>>8)&255; }
double blue(Ink c) { return c&255; }
Ink grade(Ink c,double m) { return rgb(red(c)*m,green(c)*m,blue(c)*m); }
constexpr Ink tire=0x282d37,iron=0x46505c,steel=0x838e94,silver=0xc7d0cb,cream=0xe1d4ac,
              brass=0xb1763f,rust=0xc66632,amber=0xffb427,glass=0x195b78,carbon=0x192331,
              blue_light=0x67eefa,white_light=0xfff4bf,red_light=0xff4e28;
constexpr Ink lantern=0xffb521;
constexpr int cartographer=3070,keeper=3071,lighthouse=4605;
bool luminous(Ink c) { return c==blue_light || c==white_light || c==red_light || c==lantern; }
constexpr Ink paints[]{0xb9af89,0xd79947,0x869db2,0x929d78,0xb0a89c,0xc4d1cf,0x7a8d91,0xddc778};

// Model coordinates are in thirty-seconds of a ground tile. Closed
// extrusions share one winding rule, including chamfers and barrel caps.
struct Triangle { V a,b,c; Ink paint; };
struct Mesh : Variant {
    std::vector<Triangle> faces;
    Ink team,paint,trim;
    int phase;
    Mesh(int id,int side,int motion) : Variant(id), team(side ? 0xe84d36 : 0x18bfaf),
        paint(paints[kit]), trim(side ? 0xff9a62 : 0x7af5d8), phase(motion) { faces.reserve(1500); }
    void tri(V a,V b,V c,Ink shade) { faces.push_back({a,b,c,shade}); }
    void quad(V a,V b,V c,V d,Ink shade) {
        tri(a,b,c,shade);
        tri(a,c,d,shade);
    }
    void connect(const V* lower,const V* upper,int count,Ink shade,Ink top,bool base_cap=true) {
        for (int i=0;i<count;++i) {
            const int j=(i+1)%count;
            quad(lower[i],lower[j],upper[j],upper[i],shade);
        }
        for (int i=1;i<count-1;++i) {
            if (top) tri(upper[0],upper[i],upper[i+1],top);
            if (base_cap) tri(lower[0],lower[i+1],lower[i],shade);
        }
    }
    // Box origin is the center of the footprint on its lower plane.
    void box(double x,double y,double z,double dx,double dy,double h,Ink shade,
             double chamfer=0,double taper=0,Ink top=0) {
        double a=dx*.5,b=dy*.5;
        if (a<=0 || b<=0 || h<=0) return;
        const double inset=std::clamp(taper,0.,std::min(a,b)*.93);
        const double r=std::min(chamfer,std::min(a,b)*.88);
        V lo[8],hi[8];
        auto ring=[&](V* dst,double w,double d,double cut,double t) {
            dst[0]={x-w+cut,y-d,t}; dst[1]={x+w-cut,y-d,t};
            dst[2]={x+w,y-d+cut,t}; dst[3]={x+w,y+d-cut,t};
            dst[4]={x+w-cut,y+d,t}; dst[5]={x-w+cut,y+d,t};
            dst[6]={x-w,y+d-cut,t}; dst[7]={x-w,y-d+cut,t};
        };
        if (r<.08) {
            auto corners=[&](V* dst,double w,double d,double t) {
                dst[0]={x-w,y-d,t}; dst[1]={x+w,y-d,t}; dst[2]={x+w,y+d,t}; dst[3]={x-w,y+d,t};
            };
            corners(lo,a,b,z); corners(hi,a-inset,b-inset,z+h);
            connect(lo,hi,4,shade,top ? top : shade);
        } else {
            ring(lo,a,b,r,z);
            ring(hi,a-inset,b-inset,std::max(.15,r-inset*.4),z+h);
            connect(lo,hi,8,shade,top ? top : shade);
        }
    }
    void tube(V a,V b,double radius,Ink shade,double end=-1,int count=8,Ink cap=0) {
        if (end<0) end=radius;
        const auto axis=(b-a).unit();
        auto u=axis.cross(std::abs(axis.z)>.85 ? V{0,1,0} : V{0,0,1}).unit();
        auto v=axis.cross(u);
        V lo[16],hi[16];
        const double angle=2*pi/count,co=std::cos(angle),si=std::sin(angle);
        for (int i=0;i<count;++i) {
            lo[i]=a+u*radius;
            hi[i]=b+u*end;
            auto next=u*co+v*si;
            v=v*co-u*si;
            u=next;
        }
        connect(lo,hi,count,shade,cap ? cap : shade);
    }
    void round(double x,double y,double z,double radius,double h,Ink c,double end=-1,Ink top=0,int n=12) {
        tube({x,y,z},{x,y,z+h},radius,c,end,n,top);
    }
    void plate(std::initializer_list<V> points,double h,Ink top,Ink rim) {
        V lo[12],hi[12]; int n=0;
        for (auto p:points) { lo[n]=p;hi[n++]=p+V{0,0,h}; }
        if ((hi[1]-hi[0]).cross(hi[2]-hi[0]).z<0) {
            std::reverse(lo,lo+n);std::reverse(hi,hi+n);
        }
        connect(lo,hi,n,rim,top);
    }
    void grille(double x,double y,double z,double dx,double dy,int n) {
        box(x,y,z,dx,dy,.4,carbon);
        for (int i=0;i<n;++i) box(x+dx*((i+.5)/n-.5),y,z+.4,dx*.47/n,dy*.92,.4,steel);
    }
    void aerial(double x,double y,double z,double h) {
        round(x,y,z,1.15,2.8,iron,.72);
        tube({x,y,z+2.5},{x,y,z+h},.39,silver,.22,5);
        round(x,y,z+h-1,.63,1.2,red_light);
    }
    void stack(double x,double y,double z,double r,double h) {
        round(x,y,z,r*1.2,h*.24,iron,r);
        round(x,y,z+h*.22,r,h*.71,steel,.75*r);
        round(x,y,z+h*.62,r*.95,h*.12,rust);
        round(x,y,z+h*.88,r*.94,h*.12,iron,-1,silver);
        round(x,y,z+h,.68*r,.18,carbon);
    }
    void turret(double x,double y,double z,double scale,int style,int weapon);
    void chassis(bool truck);
    void walker();
    void aircraft();
    void naval();
    void soldier();
    void structure();
    void prop();
    void village();
    void adventure();
    void navigator(bool elder);
    void beacon();
    void build() {
        const int id=code(family,base,kit,load);
        if(id==lighthouse) return beacon();
        if(id==cartographer || id==keeper) return navigator(id==keeper);
        switch (family) {
        case 0: case 1: chassis(family==1); break;
        case 2: walker(); break;
        case 3: aircraft(); break;
        case 4: naval(); break;
        case 5: soldier(); break;
        case 6: structure(); break;
        case 7: prop(); break;
        case 8: village(); break;
        case 9: adventure(); break;
        }
    }
};

void Mesh::turret(double x,double y,double z,double s,int style,int weapon) {
    const double w=s*(style==2 || style==6 ? 17:style==1 ? 11:14);
    const double h=s*(style==5 ? 4:style==3 ? 9:6);
    round(x,y,z,w*.45,s*1.7,iron,-1,steel);
    z+=s*1.6;
    if (style==1 || style==4) {
        round(x,y,z,w*.54,h,paint,w*.38);
        round(x,y,z+h*.37,w*.51,h*.23,team,w*.45);
    } else {
        const double l=s*(style==7 ? 17:style==0 ? 14:11);
        box(x,y,z,l,w,h,team,w*.2,s*1.45,paint);
        box(x-s*.8,y,z+h,l*.68,3*s,.46*s,team);
        if (style==7) grille(x-l*.31,y,z+h,3*s,w*.60,3);
        if (style==2 || style==6) for (int k:{-1,1})
            box(x+s,y+k*w*.48,z+h*.32,s*(style==2 ? 9:13),s*3.4,s*4,iron,s,s,team);
    }
    if (style==3 || style==4 || style==6) {
        round(x-2*s,y,z+h,3*s,2*s,iron,-1,team);
        box(x-1*s,y,z+h+2*s,4*s,3*s,1.6*s,glass,1*s,.5*s,blue_light);
    } else {
        round(x-2*s,y-2*s,z+h,2.1*s,.92*s,iron,-1,silver);
        box(x+1.7*s,y+2*s,z+h,s*2,s*2.4,s*1.4,carbon,0,0,blue_light);
    }
    if (style==0 || style==6 || style==7) aerial(x-4*s,y+3*s,z+h*.8,(7+style*.4)*s);
    const double gun=z+h*.57;
    box(x+5*s,y,gun-2*s,4*s,6*s,4*s,iron,s);
    if (weapon==3 || weapon==6) {
        const int n=weapon==3 ? 3:4;
        for (int side:{-1,1}) {
            auto b=y+side*w*.43;
            box(x+2*s,b,gun-1.7*s,9*s,n*1.65*s,5.2*s,iron,s,.6*s,team);
            for (int row=0;row<2;++row) for(int i=0;i<n;++i) {
                const double d=b+s*(i-(n-1)*.5)*1.45;
                tube({x+5*s,d,gun+row*1.8*s},{x+7*s,d,gun+row*1.8*s},.66*s,carbon,-1,6,
                     weapon==3 ? rust:amber);
            }
        }
        if (weapon==3) return;
    }
    const int count=weapon==1 || weapon==5 ? 2 : weapon==7 ? 3 : 1;
    const double l=(weapon==2 ? 24 : weapon==4 ? 13 : weapon==6 ? 16 : 19)*s;
    const double radius=(weapon==4 ? 2.4 : weapon==2 ? 1.35 : count==1 ? 1.1:.78)*s;
    for (int i=0;i<count;++i) {
        const auto b=y+(i-(count-1)*.5)*(weapon==5 ? 5.2:2.6)*s;
        const double rise=(weapon==5 ? 8:weapon==4 ? 4:.6)*s;
        auto at=[&](double f){return V{x+5*s+(l-5*s)*f,b,gun+rise*f};};
        tube(at(0),at(1),radius,iron);
        tube(at(0),at(.44),radius*1.46,steel,radius*1.25);
        tube(at(.73),at(.8),radius*1.24,weapon==2 ? team:silver);
        tube(at(.85),at(1),radius*1.4,steel,-1,8,carbon);
        tube(at(1),at(1.02),radius*.79,carbon);
    }
}

void Mesh::chassis(bool truck) {
    const double l=(truck ? 34:27)+3*(base%3)+(base==7 ? 6:0), w=(truck ? 19:18)+2*(base/2);
    const bool wheels=(base==1 || base==3 || base==5 || (truck && base==6));
    const int axle=base==1 ? 2:base==5 ? 4:3;
    const double tire_size=wheels ? (base==1 ? 5:4.2):3.4;
    const double deck=wheels ? 10:8;
    box(0,0,2,l-3,w*.75,deck-3,carbon,3);
    for (int side:{-1,1}) {
        const double y=side*w*.41;
        if (wheels) {
            for (int i=0;i<axle;++i) {
                const double x=(i/double(axle-1)-.5)*(l-2*tire_size-1),r=tire_size;
                tube({x,y-2.5,r},{x,y+2.5,r},r,tire,-1,12);
                tube({x,y+side*2.45,r},{x,y+side*2.95,r},r*.68,steel,-1,8,iron);
                tube({x,y+side*2.95,r},{x,y+side*3.3,r},r*.32,team);
                for (int j=-2;j<=2;++j) {
                    double a=j*.56;
                    box(x+std::sin(a)*r,y,r+std::cos(a)*r-.45,.85,4.8,.85,iron);
                }
            }
        } else if (base==4) {
            for (int d:{-1,1}) {
                box(d*l*.255,y,1,l*.46,6.4,3,carbon,2);
                box(d*l*.255,y,4,l*.44,6,4,team,2,1,paint);
                box(d*l*.255,y+side*3.1,3,l*.33,.7,1,blue_light);
            }
        } else {
            const double outer=y+side*2.7;
            box(0,y,.3,l,5.8,6,carbon,2);
            for(int i=0;i<5;++i) {
                const auto x=(i-2)*(l-6)/4;
                tube({x,outer,3.1},{x,outer+side*.56,3.1},2.7,tire,-1,10,iron);
                tube({x,outer+side*.56,3.1},{x,outer+side*.87,3.1},1.12,steel,-1,6);
            }
            for (int i=1;i<int(l/2);++i) box(-l*.5+i*2,y,6.15,1,5.95,1,iron);
        }
        if (!wheels || base==5) {
            box(0,y,deck-1.85,l,5.8,2,paint,1);
            for (int k:{-1,1}) box(k*l*.27,y,deck-1,l*.18,6,1.65,team,.7,.34);
        }
    }
    box(0,0,deck-4,l*.96,w*.75,5,paint,3.2,1.7);
    const auto nose=l*.47;
    for (int side:{-1,1}) {
        box(nose-.75,side*w*.26,deck-1.85,2.1,3.8,1.55,carbon);
        box(nose+.36,side*w*.26,deck-1.5,.4,2.5,.93,white_light);
        box(-nose,side*w*.25,deck-1,.7,2,1.1,red_light);
    }
    if (!truck) {
        grille(-l*.31,0,deck+1,l*.22,w*.42,5);
        box(l*.28,0,deck+1,l*.24,w*.58,1.7,team,2,1,paint);
        box(l*.28,0,deck+2.69,l*.17,2,.4,team);
        if (base==7 || base==2) for (int i:{-1,1}) {
            box(-l*.33,i*w*.33,deck,l*.26,4,3.4,iron,1,.7,team);
            tube({-l*.47,i*w*.33,deck+1.4},{-l*.57,i*w*.33,deck+1.4},1.32,iron,-1,8,carbon);
        }
        turret(base==0 ? 2:base==7 ? -4:0,0,deck+1,base==1 ? .84:base>=6 ? 1.19:1.,kit,load);
        return;
    }
    // High cab with a continuous inset windshield and asymmetric work deck.
    const auto cab=l*.265;
    box(cab,-1,deck,10,13,4,team,1.6,.7);
    box(cab,-1,deck+4,9,12,4.3,glass,1.3,.84);
    box(cab-.25,-1,deck+8.25,8.7,11.6,1.5,paint,1.2,.56,team);
    box(cab+4,-1,deck+3,1,1,5.35,steel);
    box(cab,4.7,deck+3,.9,.9,5.5,iron);
    box(cab,-3.4,deck+9.75,5.3,2.1,.4,cream);
    stack(cab-4,6.6,deck,1.25,12);
    const auto bx=-l*.16;
    if (kit==1 || kit==5) {
        for (int k : {-1,1}) {
            tube({bx-9,k*4.5,deck+5},{bx+8,k*4.5,deck+5},4.35,kit==1 ? cream:steel,-1,12,iron);
            for (int j:{-1,1}) tube({bx+j*5,k*4.5,deck+5},{bx+j*5+1.4,k*4.5,deck+5},4.56,team,-1,12);
        }
        if (kit==5) {
            // Raised circulation bank with a pair of filling ports.
            box(bx,0,deck+7,12,7,5.4,steel,1,.55,team);
            grille(bx,0,deck+12.4,9,5,4);
            for (int k:{-1,1}) round(bx-6,k*4.5,deck+9,1.62,3.2,iron,-1,amber);
        }
    } else if (kit==3 || kit==7) {
        round(bx,0,deck+1,6,4,iron,4.5,team);
        auto tip=V{bx-11,0,deck+(kit==3 ? 19:13)};
        tube({bx+3,0,deck+6},tip,2.9,amber,1.65,6);
        tube(tip,tip-V{0,0,8},.47,iron);
        box(bx-11,0,tip.z-10,3,5,3,team);
        if(kit==7) box(bx,-5,deck+6,14,4,4,steel,1);
    } else {
        const double h=5+kit;
        box(bx,0,deck+1,l*.52,w*.83,h,iron,1.5,0,carbon);
        for (int side:{-1,1}) {
            box(bx,side*w*.413,deck+1,l*.53,1.65,h+1.6,kit==4 ? team:amber,1);
            for (int i=-2;i<=2;++i) box(bx+i*l*.10,side*w*.444,deck+1,1.35,1.25,h+2,team);
        }
        if (kit==0 || kit==4) for (int i=-1;i<=1;++i) for(int k:{-1,1})
            round(bx+i*4.7,k*3.3,deck+1+h,3,1.5+((i+2*k+5)%3),kit==0 ? amber:steel,.65,cream,5);
        else {
            box(bx,0,deck+h,l*.48,w*.72,3,paint,1,.9);
            grille(bx,0,deck+h+3,l*.4,w*.38,6);
        }
    }
    for(int side:{-1,1}) {
        double t=nose+3+(load&3)*1.6;
        tube({nose-4,side*6,deck-3},{t,side*6,3},1.1,iron);
        if(load&1) box(t,side*5,1,7,1.8,2,amber,.5);
        if(load&2) tube({nose-1,side*5,6},{t+2,side*4,9},1.25,team);
        if(load&4) stack(cab-5,side*8,deck,1.5,15+side*2);
    }
    if(!(load&1)) {
        const double t=nose+3+(load&3)*1.6;
        box(t,0,.5,3.8,w*.95,5.2,amber,.7,.42);
        for(int i=-3;i<=3;++i) box(t+1.9,i*2.25,.7,1.1,1.2,2.1,iron);
    }
}

void Mesh::walker() {
    const int pairs=base<4 ? 1 : base<7 ? 2 : 3;
    const double gait=std::sin(phase*pi*.5);
    const double hip=(pairs==1 ? 18 : 10)+2*(base%3)+std::abs(gait);
    const double shoulder=hip+8+(base&1)*2;
    const double span=6+pairs*2+(base&1), reach=base==6 ? 10:7;
    for(int i=0;i<pairs;++i) for(int sign:{-1,1}) {
        const double x=(i-(pairs-1)*.5)*2*reach;
        const double step=gait*sign*(i%2 ? 1:-1), lift=std::max(step*2.,0.);
        const V ankle{x+step*3,sign*span,3+lift};
        const V knee{x+(base%2?-5:5)+step*1.5,sign*(span+2),hip*.58+lift};
        const V joint{x*.65,sign*5,hip};
        box(ankle.x+1,ankle.y,lift,10,6,2.2,tire,1.5,.45);
        box(ankle.x+1,ankle.y,lift+2,9,5.7,2.9,paint,1.5,1,team);
        tube(ankle,knee,1.9,steel,2.6);
        tube(ankle+V{1.9,sign,0},knee+V{1.9,sign,0},.67,silver);
        tube(knee,joint,2.5,paint,3.1,6);
        tube(knee-V{0,sign*2.9,0},knee+V{0,sign*3.2,0},3.2,iron,-1,8,team);
        tube(knee+V{0,sign*3.2,0},knee+V{0,sign*3.7,0},1.43,silver);
    }
    const double depth=9+(pairs-1)*reach*1.3;
    box(0,0,hip-2.5,depth,13,6.5,iron,2,1);
    round(0,0,hip+2,5.5,3,team,4.8);
    const double width=13+(kit%3)*2, h=6+2*(kit%4);
    box(0,0,hip+4,15,width,h,paint,3.6,2);
    box(5,0,hip+5,7,10,h*.68,glass,1.7,1.1);
    box(5,0,hip+4+h*.67,8,11,2.2,team,1.6,.8);
    box(8.3,0,hip+5+h*.38,1.1,5.6,1.1,blue_light);
    grille(-2.8,0,hip+4+h,4.4,8,4);
    if (kit%2) aerial(-5,4,hip+3+h,9);
    if (kit>=4) for(int sign:{-1,1}) stack(-7,sign*4,hip+4,1.5,9+(kit-4)*3);
    for (int sign:{-1,1}) {
        const double arm=sign*(width*.5+2), z=shoulder+h*.28;
        tube({0,0,z},{0,arm,z},2.8,iron);
        box(0,arm,z-2,10,7,6,team,1.8,1,paint);
        box(1,arm,z+4,4.3,3.6,.6,team);
        const V breech{1,arm+sign,z-4-gait*sign};
        tube({0,arm,z},breech,2.3,steel);
        if (load==3 || load==6 || (load==4 && sign<0)) {
            box(3,arm,z-4,10,7,8,carbon,1.5,.5,team);
            for (int j=0;j<3;++j) for (int k:{-1,1})
                tube({7,arm+k*1.5,z+(j-1)*2.2},{9,arm+k*1.5,z+(j-1)*2.2},.94,iron,-1,6,amber);
            if (load==3) continue;
        }
        const double length=10+2.3*(load%4);
        tube(breech-V{4,0,0},breech+V{5,0,0},3.25,iron,2.35,8,team);
        const int n=(load==1 || load==5 || load==7) ? 2:1;
        for(int j=0;j<n;++j) {
            auto start=breech+V{3,(j-.5*(n-1))*2.7,0};
            auto end=start+V{length,0,load>=5 ? 4:0};
            tube(start,end,n==1 ? 1.52:1.,steel);
            tube(end-V{2,0,.3},end+V{.8,0,.1},n==1 ? 1.93:1.23,iron,-1,8,carbon);
        }
    }
}

void Mesh::aircraft() {
    const double z=14+std::sin(phase*pi*.5)*.7;
    const double nose=18+base%3*4, span=17+(base/2)*3, sweep=base==1 ? 2:base==4 ? -5:-7;
    const double tail=-17-(base%2)*6;
    plate({{nose,0,z},{8,5.2,z},{tail+2,3.4,z},{tail+2,-3.4,z},{8,-5.2,z}},4.2,paint,iron);
    tube({tail,0,z+2.4},{6,0,z+2.4},2.6,paint,4.9,10);
    tube({6,0,z+2.4},{nose,0,z+2.4},4.9,paint,.6,10,iron);
    tube({1,0,z+5},{8,0,z+5},2.95,glass,3.7);
    tube({8,0,z+5},{nose*.72,0,z+3.5},3.7,glass,1.);
    tube({7,0,z+5},{8,0,z+5},3.81,team);
    const int rotors=base==6 ? 2:base==7 ? 1:0;
    for(int sign:{-1,1}) {
        const double y=sign*span,wing=11+kit%4*2.4,tip=sweep+kit%3*2;
        plate({{10,sign*3,z+1},{tip,y,z+1},{tip-wing*.36,y,z+1},{-wing,sign*3,z+1}},2,paint,iron);
        plate({{tip+(10-tip)*.19,y*.84,z+3},{tip,y,z+3},{tip-wing*.36,y,z+3},
               {(tip-wing*.36)*.81-wing*.19,y*.84,z+3}},.55,team,team);
        box(tip-2,y,z+2,2.5,1.3,2,sign>0 ? red_light:blue_light);
        const double b=sign*(6.5+1.4*(kit%3));
        if (kit<4 || base==5) {
            tube({tail+3,b,z+3},{5,b,z+3},3.4,steel,2.6,10,carbon);
            tube({tail+2,b,z+3},{tail+4,b,z+3},3.63,iron,-1,10,team);
            tube({tail+1.7,b,z+3},{tail+2.3,b,z+3},2.4,team,-1,10);
        } else {
            round(-6,b,z-1,4.7,6,iron,4,team,14);
            round(-6,b,z+5,3.1,.45,carbon);
            for(int i=0;i<4;++i) {
                const auto a=phase*.39+pi*.5*i;
                tube({-6,b,z+5.45},{-6+2.9*std::cos(a),b+2.9*std::sin(a),z+5.45},.5,steel);
            }
        }
        const double fin=kit>=4 ? sign*2.2:b;
        plate({{tail+8,fin,z+4},{tail-2,fin+sign*6,z+4},{tail-3,fin,z+4}},1.1,team,iron);
        const V a{tail,fin,z+4},d{tail+9,fin,z+4},c{tail+2,fin+2*sign,z+10+kit*.5},e{tail-2,fin+2*sign,z+10+kit*.5};
        for(auto off:{0.,.65}) quad(a+V{0,off,0},d+V{0,off,0},c+V{0,off,0},e+V{0,off,0},team);
        tube(a,e,.57,iron);tube(c,e,.67,silver);tube(c,d,.56,team);
        const double pylon=y*.68;
        if (load<4 || load==7) {
            for (int i=0;i<1+load%3;++i) {
                const double by=pylon+sign*(i-1)*2.9,bx=tip+5+load;
                tube({bx-12,by,z},{bx,by,z},1.35,steel);
                tube({bx,by,z},{bx+3,by,z},1.35,load==7 ? red_light:amber,.18,6);
            }
        } else {
            box(tip,pylon,z-4,11+load,5,6,iron,1.5,.8,team);
            tube({tip+6,pylon,z-1},{tip+load*2.2,pylon,z-1},1.7,steel,-1,8,carbon);
        }
    }
    for(int r=0;r<rotors;++r) {
        const auto x=rotors==2 ? sweep:0.,y=rotors==2 ? (r ? span:-span):0.,rad=rotors==2 ? 10.:19.;
        round(x,y,z+2,2,9,steel,1.25,team);
        for(int i=0;i<3;++i) {
            double a=i*2*pi/3+phase*pi/6;
            auto pt=[&](double t,double side) { return V{x+t*std::cos(a)-side*std::sin(a),y+t*std::sin(a)+side*std::cos(a),z+10}; };
            plate({pt(1,-.4),pt(rad,-.25),pt(rad,1.7),pt(2,1.1)},.58,iron,steel);
            tube(pt(rad-1.8,.6),pt(rad,.6),.87,amber);
        }
    }
}

void Mesh::naval() {
    const double l=20+base*1.9,w=8+base*.63;
    auto hull=[&](double y,double r) {
        for (int i=0;i<3;++i) {
            double z=i==0 ? 0:i==1 ? 3:4.5,s=i==0 ? r-.85:r;
            Ink c=i==0 ? iron:i==1 ? team:steel;
            plate({{l,y,z},{l*.53,y+s,z},{-l*.83,y+s,z},{-l,y+s*.68,z},
                   {-l,y-s*.68,z},{-l*.83,y-s,z},{l*.53,y-s,z}},i==0 ? 3:1.5,c,c);
        }
    };
    if (base==2 || base==5) {
        for(int sign:{-1,1}) hull(sign*w*.65,w*.44);
        box(-4,0,4,l*1.53,w*1.48,2.3,iron,1.7,0,steel);
    } else hull(0,w);
    for(int sign:{-1,1}) {
        tube({-l*.77,sign*(w-.3),6},{l*.42,sign*(w-.3),6},.6,silver);
        for(int k=0;k<3;++k) box(-l*.62+k*4,sign*(w-1.5),6,2,2,1.5,iron);
        box(0,sign*(w-2),6,5,2,1.4,sign>0 ? red_light:blue_light);
    }
    const double x=-l*.19,b=9+2*(kit%3),h=5+kit%4*1.4;
    box(x,0,6,14,b,h,paint,2,1.7);
    box(x,0,6+h,12,b,3.7,glass,1.8,.6);
    box(x,0,9.5+h,12.4,b+1,1.6,team,1.7,.5,paint);
    box(x,0,11.1+h,9,3,.42,team);
    if (kit>=4) {
        round(x-2,0,11+h,1,9,iron,.65);
        box(x-2,0,20+h,2,10+kit*.6,1.9,team,.5);
    } else aerial(x-3,2,11+h,7+kit*2);
    if (base>=3) for(int sign:{-1,1}) stack(-l*.62,sign*3,6,2,8+kit*.6);
    turret(l*.47,0,6,.65+base*.043,kit,load);
}

void Mesh::soldier() {
    const double gait=std::sin(phase*pi*.5),h=11+base*.52+std::abs(gait);
    const double w=8+base*.54;
    for(int sign:{-1,1}) {
        double y=w*.28*sign,x=sign*(1.65+gait*3),lift=std::max(0.,sign*gait*1.7);
        const V foot{x,y,2+lift}, knee{x*.42+1.7,y,h*.51+lift};
        box(x+.8,y,lift,6,3.75,3,tire,1,.52);
        tube(foot,knee,1.53,iron,2.1);
        tube(knee,{0,y*.8,h},2.2,paint,2.4);
        box(knee.x+1.3,y,knee.z-1,2,3.3,3,steel,.5);
    }
    box(0,0,h-1.4,6.6,w,4,iron,1);
    box(0,0,h+1.6,7.5,w+1,8,team,1.9,.8,paint);
    box(3.5,0,h+3,1.1,w-2,5,paint,.5);
    box(4.1,0,h+5,.38,3,1.54,team);
    box(-4.4,0,h+2,4.2,w-1,6.2+kit*.76,iron,.94,.67,paint);
    if(kit&1) aerial(-5,2,h+7,10);
    if(kit&2) stack(-5,-3,h+4,1.4,8);
    if(kit&4) box(-5,0,h+10,4.8,8,3.1,team,1);
    const double r=3.7+.3*(base%3);
    round(1,0,h+9,r,4,carbon,r*.95);
    box(3.5,0,h+10,3.4,r*1.56,2.6,glass,1.2,0,blue_light);
    box(5,0,h+11,1,4.4,1.1,blue_light);
    round(1,0,h+13,r+1,3+kit*.33,paint,r*.7,team);
    box(1,0,h+15.94+kit*.33,4,1.6,.6,cream);
    for(int sign:{-1,1}) {
        V shoulder{0,sign*(w*.5+.4),h+8},elbow{2,sign*(w*.5+1.8),h+3},hand{sign>0 ? 5:9,sign>0 ? 3:1,h+5};
        tube(shoulder,elbow,2.45,iron,1.85);
        tube(elbow,hand,1.7,paint,1.48);
        round(0,shoulder.y,h+6,2.85,4,team,2,paint,8);
        box(hand.x,hand.y,h+4,3.5,3.3,2.8,carbon,.9);
    }
    box(6,2,h+5,9,3.8,3.4,iron,.45,0,steel);
    const double barrel=12+load*1.25;
    tube({9,2,h+6.8},{barrel,2,h+6.8},load&1 ? 1.54:.94,steel,-1,8,carbon);
    if (load&2) tube({5,2,h+9},{10,2,h+9},1.12,carbon,-1,8,red_light);
    if (load&4) box(4,-6,h-2,2,7,14,team,.75,.15,steel);
}

void Mesh::structure() {
    const double a=base==4 ? 13+kit*.4 : 22+kit%3*2;
    const double b=base==4 ? 12+kit*.5 : 19+(kit/2)*1.5;
    box(0,0,0,a*2,b*2,3.5,iron,4,.8,steel);
    box(0,0,3.5,a*2-3,b*2-3,2.5,paint,3,.5,iron);
    for(int s:{-1,1}) for(int k:{-1,1}) {
        box(s*(a-4),k*(b-4),2,5,5,4.8,iron,1,.6,team);
        box(s*(a-4),k*(b-4),6.8,2,2,.55,amber);
    }
    if (base==4) {
        const double h=7+kit*1.9;
        round(0,0,6,a-1,h,paint,a*.61,steel,8);
        round(0,0,6+h*.43,a*.93,h*.18,team,a*.88,team,8);
        round(0,0,6+h,a*.71,2.8,iron,-1,team);
        turret(0,0,8.8+h,1.57,kit,load);
        return;
    }
    auto observation=[&](double x,double y,double z,double w,double d) {
        box(x,y,z,w,d,3,iron,2);
        box(x,y,z+3,w-.5,d-.5,5.2,glass,2);
        for(int side:{-1,1}) {
            for(int i=-1;i<=1;++i) {
                box(x+i*w*.25,y+side*d*.49,z+3,1.1,1.2,5.2,steel);
                box(x+side*w*.49,y+i*d*.25,z+3,1.2,1.1,5.2,steel);
            }
            box(x+w*.5,y+side*d*.11,z+6,.62,d*.17,.65,blue_light);
        }
        box(x,y,z+8.2,w+2,d+2,3,team,2,.76,paint);
        box(x,y,z+11.2,w*.79,3,.55,team);
        box(x,y,z+11.2,3,d*.69,.61,team);
    };
    auto drum=[&](double x,double y,double r,double h) {
        round(x,y,6,r+1,3,iron);
        round(x,y,9,r,h-6,paint);
        round(x,y,h*.55+5,r+.4,3.3,team);
        round(x,y,h+3,r+.85,2,iron,-1,steel);
        round(x,y,h+5,r,2.4,paint,r*.67,cream);
        round(x,y,h+7.4,r*.39,.9,iron,-1,team,8);
    };
    auto portal=[&](double x,double y,double width,double h) {
        box(x,y,6,2,width,h,carbon,1);
        for(int i=1;i<h/2;++i) box(x+1,y,6+i*2,1,width-3,1.43,i%3==0 ? iron:steel);
        for(int s:{-1,1}) {
            box(x,s*width*.5+y,6,4,3,h,iron,.72);
            for(int j=0;j<3;++j) box(x+2,y+s*width*.5,7+j*3,.6,3,1.5,amber);
            box(x+2,y+s*width*.5,h+4,.5,2,2,white_light);
        }
        box(x+1,y,h+6,4,width+4,2.4,team,.65);
        box(x+4,y,1,9,width+1,5,iron,0,0,steel);
        for(int s:{-1,1}) box(x+4,y+s*width*.38,6,7,1,.35,amber);
    };
    const double roof=22+kit*1.32;
    if(base==0) {
        box(-3,0,6,a*1.5,b*1.7,roof-6,paint,4,2.2);
        box(-3,0,roof-3,a*1.52,b*1.68,2.65,team,4);
        box(-3,0,roof-.35,a*1.48,b*1.67,1.53,steel,3,.5,paint);
        portal(a*.72-3,4,11,11);
        for(int side:{-1,1}) {
            box(-3,side*(b*.81),7,a*1.15,3,9,iron,1,.55,team);
            for(int i=-2;i<=2;++i) box(-3+i*4.4,side*(b*.87),8,2,2,9,paint);
        }
        observation(-4,3,roof+1.1,21,19);
        grille(-5,-11,roof+1.2,17,5,8);
        aerial(-13,8,roof+12,22);
        aerial(-10,9,roof+12,14);
        round(2,0,roof+12,3,2,iron,-1,team);
    } else if (base==1) {
        for (int s:{-1,1}) {
            const double x=s*9,h=roof+8+s*3;
            round(x,-5,6,9.4,7,iron,8.6);
            round(x,-5,13,9.2,h*.51,paint,5.2);
            round(x,-5,13+h*.51,5.2,h*.31,paint,7.3);
            round(x,-5,13+h*.57,5.9,2.6,team,6.53);
            round(x,-5,13+h*.82,7.9,2.1,iron,-1,silver);
            round(x,-5,15.2+h*.82,6.6,.2,carbon);
            round(x,-5,15.4+h*.82,4.3,.35,team,-1,blue_light);
            tube({x,-5,10},{x,12,10},2.2,steel);
        }
        box(-2,11,6,26,10,11,team,2,1.5,paint);
        grille(-3,11,17,17,6,8);
        for(int i=0;i<5;++i) box(-11+i*4.5,16,9,2.45,1.5,5,iron,0,0,amber);
    } else if(base==2) {
        drum(-11,-10,7,roof+9);
        drum(-11,7,7,roof+1);
        box(8,-5,6,17,24,14,paint,2);
        box(8,-5,20,18,25,3,team,2);
        box(8,-5,23,15,21,2,iron,1,0,carbon);
        for(int i=0;i<4;++i) for(int j=0;j<3;++j)
            round(3.5+j*4.5,2-i*4.5,25,2.2,3+(i*j)%4,amber,.53,cream,5);
        portal(16,-4,12,11);
        for(int j=0;j<3;++j) {
            auto end=V{5+j*4,10,13};
            tube({-11,7,17+j*3},end,1.34,steel);
            tube(end,end-V{0,0,7},1.35,steel);
        }
    } else if(base==3 || base==5) {
        const double width=base==3 ? b*1.18:b*.93;
        const double y=-b*.22,h=base==3 ? roof:roof*.79;
        box(-2,y,6,a*1.63,width,h-6,paint,2);
        box(-2,y,h-2,a*1.67,width+1,3,team,2,1,paint);
        if (base==3) for (int i=-2;i<=2;++i) {
            const double x=-2+i*a*.29;
            box(x,y,h+1,4.8,width-3,3.2,iron,.5,.6,glass);
            box(x,y,h+4.2,1.44,width-4,.47,steel);
        } else {
            tube({-a*.8,y,h},{a*.68,y,h},width*.45,paint,-1,12,team);
            for(int i=-1;i<=1;++i) tube({i*a*.51,y,h},{i*a*.51+2,y,h},width*.47,team,-1,12);
        }
        portal(a*.81-2,y,width*.72,h-9);
        box(-5,b*.57,6,23,11,10,steel,1.5);
        observation(-5,b*.57,16,21,10);
        stack(-18,b*.46,6,1.65,h+10);
    } else if(base==6) {
        drum(-4,0,11,roof-4);
        const auto mast=V{-4,0,roof+3};
        const auto tip=mast+V{8,3,17};
        tube(mast,tip,2.8,iron);
        tube(mast+V{0,0,6},tip,3.45,steel,15.5,16,paint);
        tube(tip,tip+V{.65,.24,1.35},15.95,team,15.35,16,cream);
        for(int s:{-1,1}) tube(tip+V{0,s*14,2},tip+V{4,1,9},.47,iron);
        tube(tip,tip+V{4,1,10},1.15,iron,1.55,8,red_light);
        aerial(-16,-14,6,42+kit);
        aerial(-12,-15,6,35);
    } else {
        round(0,0,6,16,9,iron,15,team);
        round(0,0,15,12.6,.55,carbon);
        round(0,0,15,5.35,roof,cream);
        round(0,0,15+roof*.45,5.52,3.6,team);
        round(0,0,15+roof,5.35,11,rust,.26);
        for(int s:{-1,1}) {
            box(-7,s*7,6,4,4,roof+16,steel,1.1);
            for(int i=0;i<4;++i) box(-7,s*7,15+i*6,4.2,4.2,2,team);
            box(-4,s*6,roof+17,8,3,3,amber);
        }
    }
    // Standardized peripheral services. Influences the footprint and the
    // roof silhouette independently of the main building's equipment.
    if(load&1) {
        box(a-7,b-7,6,9,9,10,iron,1.5,1,team);
        aerial(a-7,b-7,16,13+kit);
    }
    if(load&2) for(int s:{-1,1}) stack(a-6,-b+7+s*2.3,6,2.1,roof+s*3);
    if(load&4) {
        box(-5,b-3,6,26,4,8.5,team,1);
        for(int i=0;i<6;++i) box(-15+i*4,b-1,6,2,2,9,steel,0,0,cream);
        grille(-6,b-3,14.5,21,3,9);
    }
}

void Mesh::prop() {
    const double h=15+kit*2.8;
    const double r=6+load*.87;
    if(base==0) {
        for(int i=0;i<1+load%3;++i) {
            const double y=(i-load%3*.5)*10,z=load>=3 && i==0 ? 5+kit:0;
            if(z) box(0,y,0,25,10,z,iron,1);
            box(0,y,z,24,9.8,h*.48,paint,.52);
            for(int j=-4;j<=4;++j) box(j*2.5,y,z,1,10,h*.48+.54,team);
            for(int s:{-1,1}) box(12,y+s*3.4,z,1,1.1,h*.48,steel);
        }
        if (load>=6) stack(-9,6,0,2.3,h);
    } else if(base==1) {
        round(0,0,0,r+2,3,iron);
        round(0,0,3,r,h,paint);
        round(0,0,h*.48,r+.35,3.3,team);
        round(0,0,h+3,r+.52,1.5,iron,-1,silver);
        round(0,0,h+4.5,r,3,paint,r*.67);
        round(0,0,h+7.5,2.2,.86,iron,-1,team);
        for(int i=0;i<h/2;++i) box(r,.5,i*2+2,2,4,.68,steel);
    } else if(base==2 || base==5) {
        box(0,0,0,r*1.4,r*1.4,4,steel,2,1);
        for(int s:{-1,1}) tube({0,s*r*.52,4},{0,0,h+14},1.34,iron,.67);
        for(int i=0;i<5;++i) box(0,0,5+i*(h+8)*.2,2,r*(1.-i*.16),1.6,team);
        if(base==2) {
            aerial(0,0,h+12,9+load);
            tube({0,0,h+8},{4,1,h+11},1.65,iron,r*.55,10,paint);
        } else {
            box(0,0,h+12,4,r*2,6,iron,1);
            for(int i=0;i<load+2;++i) box(2.,r*1.8*((i+.5)/(load+2.)-.5),h+13,1,2*r/(load+2.)-.55,4,white_light);
        }
    } else if(base==3) {
        for(int i=0;i<4+load;++i) {
            const auto a=i*2.39+kit*.43;
            const V root{std::cos(a)*std::sqrt(i)*3,std::sin(a)*std::sqrt(i)*3,0};
            const V shaft=root*1.62+V{0,0,h*(1-i*.065)};
            tube(root,shaft,3.9,i%2 ? amber:brass,3.1,5);
            tube(shaft,shaft+(shaft-root)*.3,3.1,amber,.1,5,cream);
        }
    } else if(base==4) {
        const double length=r*3.1;
        box(0,0,0,length,9,h*.39,paint,1.5,2);
        for(int i=0;i<4+load;++i) {
            auto x=length*((i+.5)/(load+4.)-.5);
            box(x,0,h*.28,1.7,6.7,h*.13,i%2 ? amber:iron);
        }
    } else if(base==6) {
        round(0,0,0,8,5,iron,7,team);
        for(int s:{-1,1}) tube({s*5,0,4},{0,0,h+9},2.25,amber,1.5);
        box(0,0,h+7,19+r,4,4,amber,.5);
        tube({-9-r*.5,0,h+11},{0,0,h+17},.67,steel);
        tube({9+r*.5,0,h+11},{0,0,h+17},.67,steel);
        tube({r+1,0,h+7},{r+1,0,8},.47,iron);
        box(r+1,0,5,5,4,4,team,.7);
        box(-r,0,h+2,6,8,6,iron,.5);
    } else {
        for(int i=0;i<1+load%4;++i) stack((i-(load%4)*.5)*7,0,0,2.77,h+i*4);
        if (load>=4) {
            box(0,4,0,r*2,8,8,paint,1);
            grille(0,4,8,r*1.8,6,9);
        }
    }
}

constexpr Ink oak=0x89522e,beam=0x573728,brick=0xa25b42,sandstone=0xbca882,riverstone=0x928b7a,leaves=0x57813c;
constexpr Ink roofs[]{0xb84e32,0xdf9943,0x518294,0x638162,0x9a6045,0x867894,0x476176,0xc37638};

// Beacon Isles. The shoulders, satchel and lamp follow the four-step gait.
void Mesh::navigator(bool elder) {
    constexpr Ink skin=0xffb373,linen=0xffefd4,hide=0x724331,sea=0x138c8c,navy=0x293a50;
    const Ink coat=elder ? 0xb84c28:sea,hem=elder ? 0x7d3427:0x114c59;
    const double gait=std::sin(phase*pi*.5),z=12+std::abs(gait)*.8,w=elder ? 6.2:5.44;
    for(int s:{-1,1}) {
        const double x=s*(1.5+gait*2.7),y=s*2.5,lift=std::max(0.,gait*s*1.65);
        box(x+1,y,lift,6,3.95,2.8,beam,1,.55);
        tube({x,y,2+lift},{x*.6,y,7+lift},1.79,hide,2.16);
        tube({x*.6,y,7+lift},{0,y,z},1.91,navy,2.2);
    }
    round(0,0,z-3,w+1,2,hem,w+.7,0,10);
    round(0,0,z-1,w+.68,10,coat,w-.65,coat,10);
    round(0,0,z+2,w+.5,1.58,hide,w+.35,0,10);
    box(w,0,z+2,1.4,2.64,1.85,brass,.38,0,amber);
    for(int i=0;i<3;++i) round(w-.28*i,0,z+4.8+i*1.64,.65,.76,amber);
    round(.3,0,z+9,4.92,2.1,elder ? navy:0xe07b2a,4.42);
    for(int s:{-1,1}) {
        const V arm{0,s*w,z+8},elbow{.45-s*gait,s*(w+.82),z+3.52};
        const V hand{elder && s>0 ? 6.46:3.5-gait*s, s*w,z+(elder && s>0 ? 3.5:.45)};
        tube(arm,elbow,2.37,coat,1.9);
        round(0,s*w,z+7,2.4,2.48,coat,1.24);
        tube(elbow,hand,1.94,coat,1.75);
        tube(hand-(hand-elbow)*.28,hand,1.91,hem);
        round(hand.x,hand.y,hand.z-1.3,1.52,2.65,hide,1.28);
        if(elder && s>0) {
            for(int d:{-1,1}) tube(hand,hand+V{0,d*1.65,-3},.38,iron);
            round(hand.x,hand.y,hand.z-8,2.41,1.14,navy);
            round(hand.x,hand.y,hand.z-7,1.95,3.62,lantern);
            round(hand.x,hand.y,hand.z-6.45,1.98,2.1,white_light);
            round(hand.x,hand.y,hand.z-3.4,2.39,1.33,brass,.84);
        }
    }
    const double head=z+10;
    round(.7,0,head,3.45,6.45,skin,4.27,0,10);
    round(-.95,0,head+1,3.87,5.53,elder ? silver:beam,4.1);
    for(int s:{-1,1}) {
        box(4.16,s*1.72,head+3.65,.86,1.04,1.18,carbon);
        round(.5,s*3.82,head+1.67,.92,2.05,skin);
    }
    box(4.65,0,head+2.36,1.85,1.86,1.84,skin,.56,.29);
    if(elder) {
        // Salt-white whiskers below a flat captain's cap.
        tube({3.1,0,head+1.64},{5.23,0,head-3.15},3.72,linen,1.28,8);
        for(int s:{-1,1}) {
            tube({2.16,s*3.37,head+3.3},{4.24,s*1.74,head-.95},1.1,silver,1.54);
            tube({5.3,0,head+2},{4.86,s*2.62,head+.85},1.12,linen,.76);
        }
        round(2.48,0,head+5.59,4.8,.74,carbon);
        round(.42,0,head+5.78,4.78,1.25,brass);
        round(.42,0,head+6.9,5.45,2.1,navy,5.12);
        box(5.64,0,head+6.48,.77,1.86,1.83,amber,.34);
    } else {
        // Wide sun hat, canvas pack, bedroll and two rolled survey charts.
        round(.4,0,head+5.95,6.46,.76,oak,6.45,sandstone);
        round(0,0,head+6.66,4.52,3.28,0xdbab61,3.39,cream);
        round(0,0,head+7.1,4.47,1.15,sea,4.23);
        box(-5.18,0,z+.66,4.72,9.34,8.78,hide,1,.23,brass);
        tube({-5.66,-5.36,z+9.92},{-5.66,5.36,z+9.92},1.85,cream,-1,10,sandstone);
        for(int s:{-1,1}) {
            tube({-5.66,s*3,z+9.92},{-5.66,s*3.9,z+9.92},1.99,hide);
            tube({-2,s*3.85,z+10},{4.72,s*2.3,z+5.55},.63,hide);
        }
        tube({-6.31,4.86,z-.2},{-5.48,5.79,z+11.99},1.13,linen,-1,8,sandstone);
        tube({-6.1,5,z+1.4},{-5.81,5.47,z+6.88},1.45,brass);
        tube({-7.12,-4.24,z+.68},{-7.72,-4.98,z+11.72},1.2,cream);
    }
}

void Mesh::beacon() {
    constexpr Ink chalk=0xf4e8ce,scarlet=0xc23623,slate=0x344154;
    round(0,0,0,13,2.83,riverstone,12.1,sandstone);
    round(0,0,2.8,11.5,3.6,slate,10.55);
    for(int i=0;i<5;++i) {
        const double r=10.26-i*.86;
        round(0,0,6.2+i*7.9,r,7.96,i%2 ? scarlet:chalk,r-.86,0,16);
    }
    // A timber door and staggered iron-framed windows follow the tapered wall.
    box(9.76,0,4,2.4,5.5,9.28,slate,.54);
    box(10.91,0,4,1.3,3.85,7.95,oak,.45);
    for(int i=0;i<3;++i) box(13-i,0,i*.94,5.15,6,1.25,riverstone,.4,0,sandstone);
    for(int i=0;i<4;++i) {
        const double r=9-i*.82,z=16.23+i*7.69;
        V normal=i%2 ? V{1,0,0}:V{0,1,0};
        V c=normal*r+V{0,0,z};
        tube(c-normal,c+normal*.53,1.97,slate,-1,10);
        tube(c+normal*.51,c+normal*.74,1.19,brass,-1,10,glass);
    }
    round(0,0,45.5,6.41,2.19,chalk,8.8);
    round(0,0,47.64,9.83,1.95,slate,-1,steel);
    for(int i=0;i<14;++i) {
        const auto at=[](int n,double z) { return V{9.12*std::cos(n*pi/7.),9.12*std::sin(n*pi/7.),z}; };
        tube(at(i,49.5),at(i,53.6),.39,slate,-1,6);
        tube(at(i,53.6),at(i+1,53.6),.46,slate,-1,6);
    }
    round(0,0,49.59,6.38,3.05,scarlet,6.07);
    round(0,0,52.64,6.42,1.18,slate);
    round(0,0,53.82,5.56,8.43,lantern,-1,0,10);
    round(0,0,55.36,5.61,5.28,white_light,-1,0,10);
    for(int i=0;i<10;++i) {
        double a=i*pi/5.;
        round(5.58*std::cos(a),5.58*std::sin(a),53.64,.54,9.3,slate,-1,0,6);
    }
    round(0,0,62.2,7.38,1.4,slate);
    round(0,0,63.6,7.52,3.4,scarlet,5.46);
    round(0,0,67,5.46,2.47,scarlet,1.13);
    round(0,0,69.47,.69,3.18,brass,.38);
    round(0,0,72.6,1,1.2,amber,.46);
}

void Mesh::village() {
    const double a=base==4 || base==3 ? 10 : 15+kit%3*2;
    const double b=base==4 || base==3 ? 10 : 11+kit/3*2;
    const double h=(base==1 || base==4 ? 30:base==3 ? 33:base==7 ? 21:16)+kit;
    const auto roof=roofs[kit];
    auto gable=[&](double x,double y,double z,double l,double w,double rise) {
        for(int s:{-1,1}) {
            // Ridge and two shingled pitches with a dark bargeboard.
            for(int i=0;i<5;++i) {
                double v0=w*i*.2,v1=w*(i+1)*.2,t=z+rise*(1-i*.2),u=t-rise*.2;
                plate({{x-l,y+s*v0,t},{x+l,y+s*v0,t},{x+l,y+s*v1,u},{x-l,y+s*v1,u}},
                      1.4,grade(roof,1-.048*(i%2)),beam);
                tube({x-l,y+s*v1,u+1.27},{x+l,y+s*v1,u+1.27},.53,grade(roof,.69),-1,5);
            }
            for(int d:{-1,1}) tube({x+d*l,y,z+rise+1.48},{x+d*l,y+s*w,z+1},.87,oak,-1,6);
        }
        tube({x-l-1,y,z+rise+1.56},{x+l+1,y,z+rise+1.56},1.12,grade(roof,1.31),-1,8);
    };
    auto tower=[&](double x,double y,double z,double r,double height) {
        round(x,y,z,r,height,riverstone,r*.83,sandstone,8);
        round(x,y,z+height-4,r,4,beam,-1,oak,8);
        round(x,y,z+height,r*1.28,r*1.7,roof,.62,brass,8);
        round(x,y,z+height+r*1.7,1,4,amber,.4);
        for(int i=0;i<6;++i) {
            double u=i*pi/3;
            round(x+std::cos(u)*r*.86,y+std::sin(u)*r*.86,z+height-11,1.2,5,beam);
        }
    };
    box(0,0,0,2*a+4,2*b+4,3.7,riverstone,1,.6,sandstone);
    if (base==3) {
        round(0,0,3,12,h-3,cream,7.5,sandstone,12);
        round(0,0,h*.6,10.43,2.5,beam);
        round(0,0,h,9,12,roof,.9,oak);
        tube({0,0,h-3},{16,0,h-3},2,oak,-1,8,brass);
        for(int i=0;i<4;++i) {
            const double u=i*pi*.5+.32+load*.085;
            auto tip=[&](double t,double w){return V{15.8,t*std::cos(u)-w*std::sin(u),h-3+t*std::sin(u)+w*std::cos(u)};};
            tube(tip(0,0),tip(20,0),.95,beam);
            for(int j=0;j<5;++j) {
                const double k=5+j*3;
                auto A=tip(k,0),B=tip(k+2.8,0),C=tip(k+2.8,4.6),D=tip(k,4.6);
                quad(A,B,C,D,j==4 ? roof:cream);
                quad(A,D,C,B,j==4 ? roof:cream);
                tube(D,C,.53,oak);
            }
        }
    } else if(base==4) {
        tower(0,0,3,a,h+5);
        round(0,0,h-9,10.5,2.1,oak);
        for(int i=0;i<8;++i) {
            const double t=i*pi/4;
            tube({7*std::cos(t),7*std::sin(t),h-16},{10*std::cos(t),10*std::sin(t),h-7},1.1,beam);
        }
    } else {
        const auto wall=base==7 ? oak : base==2 || base==6 ? sandstone:cream;
        const auto rise=base==6 ? 17 : 10+kit*.74;
        box(0,0,3,2*a,2*b,h-3,wall);
        for(int s:{-1,1}) {
            const auto A=V{s*a,-b,h-1},B=V{s*a,b,h-1},C=V{s*a,0,h+rise};
            tri(A,B,C,wall);tri(B,A,C,wall);
            box(s*a,0,h-1.8,2,b*2,2,beam);
            box(0,s*b,h-1.8,a*2,2,2,beam);
            tube({s*a,0,h},{s*a,0,h+rise},1.05,beam);
            for (int i=-2;i<=2;++i) box(i*a*.49,s*b,3,1.6,1.6,h-3,beam);
            for(int k:{-1,1}) {
                tube({s*a,k*(b-1),h-1},{s*a,0,h+rise-1},1.12,oak);
                tube({s*a*.94,k*b,4},{s*a*.49,k*b,h-1},.92,oak);
                box(s*a*.25,k*b,7,5.4,2.15,6.4,beam);
                box(s*a*.25,k*(b+1),7.9,3.7,.58,4.6,amber);
                box(s*a*.25,k*(b+1.31),7.9,.68,.61,4.6,beam);
                if (base==1) {
                    box(0,s*b,15,2*a+1,2,2,oak);
                    box(s*a,0,15,2,2*b+1,2,oak);
                    box(k*a*.63,s*b,20,6,2,7,beam);
                    box(k*a*.63,s*(b+1),21,4.6,.76,5,amber);
                    box(s*a,k*5,20,1.5,5,7,beam);
                    box(s*(a+.79),k*5,21,.55,3.6,5,amber);
                }
            }
        }
        gable(0,0,h-1,a+2.4,b+2.3,rise+1);
        if(base==6) tower(-a+4,b-2,2,7,h+18);
        if(base==2 || base==0) {
            box(-9,-4,h-1,5.4,5.4,rise+7,brick);
            box(-9,-4,h+rise+6,6.4,6.4,2.2,riverstone,0,0,carbon);
        }
        if(base==5 || base==2) {
            for(int j=0;j<7;++j) {
                const double x=(j-3)*4;
                plate({{x-2,b,h-1},{x+2,b,h-1},{x+2,b+9,h-6},{x-2,b+9,h-6}},
                      1.6,j%2 ? cream:roof,j%2 ? sandstone:roof);
            }
            for(int s:{-1,1}) round(s*13,b+9,0,.82,h-5,oak);
            box(0,b+8,0,24,4.3,6,oak,0,0,cream);
            for(int i=-2;i<=2;++i) round(i*4,b+8,6,1.8,2.1,base==2 ? iron:i%2 ? rust:leaves,1.3);
        }
    }
    const double door=base==7 ? 14:7;
    box(a,0,2,2.5,door+2,12,beam);
    box(a+1.3,0,2,.75,door,10,oak);
    for (int j=0;j<2;++j) box(a+1.7,0,4+j*6,.7,door,1.4,iron);
    box(a+2.2,0,0,4,door+2,2.15,sandstone);
    if(load&1) for (int i=0;i<2;++i) {
        round(a-3-i*5,b+3,.1,2.7,6.4,oak,-1,sandstone);
        round(a-3-i*5,b+3,4,2.8,.95,iron);
    }
    if(load&2) {
        box(-a+5,b+2,0,8,5,7.3,oak);
        box(-a+5,b+2,7.3,9,6,1.4,roof);
        for(int i=0;i<3;++i) round(-a+2+i*3,b+3,8.7,2.1,1.8,leaves,.91);
    }
    if(load&4) {
        round(a+3,-b,0,.89,h+3,beam);
        box(a+3,-b-4,h-5,.78,8,7,team);
        round(a+3,-b,h+3,1.16,2,amber,.35);
    }
}

void Mesh::adventure() {
    const double h=17+kit*2.45,r=6+load*.92;
    constexpr Ink canopy[]{0x608737,0xb66231,0x3a775c,0x828b31,0xc39131,0x697c67,0x41654c,0x9eaa4b};
    const auto leaf=canopy[kit];
    if(base<=2) {
        const V crown{(load%3-1)*3,kit%3-1,h};
        tube({0,0,0},crown,base==0 ? 3.84:2.35,oak,1.7,7);
        for(int i=0;i<5;++i) {
            const auto a=i*2*pi/5;
            tube(crown*.27,{std::cos(a)*6,std::sin(a)*6,0},1.65,beam,.5,6);
        }
        if(base==0) {
            for(int i=0;i<10+load;++i) {
                const double a=i*2.4+load*.14;
                const V p=crown+V{std::cos(a)*std::sqrt(i)*3.2,std::sin(a)*std::sqrt(i)*3.2,13-i*.96+(i%3)*2};
                tube(crown*.51,p,1.67,oak,.7,6);
                const double radius=6+((i+kit)%4)*1.2;
                auto c=grade(leaf,.73+(i%5)*.11);
                tube(p-V{0,0,radius*.59},p,2.5,c,radius,7);
                tube(p,p+V{0,0,radius*.85},radius,c,radius*.36,7);
            }
        } else if(base==1) {
            for(int j=0;j<5;++j) {
                const double z=h*(.32+j*.249);
                const auto p=crown*(z/h);
                const double radius=(r+3.4)*(1-j*.13);
                tube(p,p+V{0,0,h*.54+4},radius,grade(leaf,.71+j*.095),.23,9);
                if(kit==5) tube(p+V{0,0,3},p+V{0,0,h*.54+4.8},radius*.94,silver,.36,9);
            }
        } else {
            for(int i=0;i<7+load;++i) {
                double a=i*2.4+kit*.37;
                V along{std::cos(a),std::sin(a),0},across{-std::sin(a),std::cos(a),0};
                auto mid=crown+along*9+V{0,0,6+i%4};
                auto tip=crown+along*(14+load*.6)+V{0,0,-(i%3)*3};
                auto c=grade(leaf,.72+(i%4)*.16);
                plate({crown,mid-across*2.5,tip,mid+across*2.5},.94,c,leaves);
                tube(crown,mid,.65,leaves,.3,5);
            }
        }
    } else if(base==3) {
        for(int i=0;i<5;++i) {
            double x=(i-2)*6;
            for(int j=0;j<2+(i*kit+i+load)%5;++j)
                box(x+(j%2)*.5,-3,j*4,6.5,7,4.4,j%2 ? riverstone:sandstone,.73,.5);
        }
        for(int s:{-1,1}) {
            round(s*r,6,0,5,3,riverstone,4);
            round(s*r,6,3,3.6,h+s*5,sandstone,3,riverstone,8);
            box(s*r,6,h+s*5+3,8,8,3,riverstone,1);
        }
    } else if(base==4) {
        const double w=7+load*.77,z=6+kit*.58;
        box(0,0,.1,2*w,12,z,oak,.83);
        tube({-w,0,z},{w,0,z},6.1,roofs[kit],-1,12,oak);
        for(int s:{-1,1}) {
            tube({s*w*.74-1,0,z},{s*w*.74+1,0,z},6.57,brass,-1,12);
            box(s*w*.74,0,0,2,12.9,z,brass);
        }
        box(0,6,z-2.6,4.1,2,5,amber,.45);
        box(0,7,z-1.3,1,.55,2.7,beam);
    } else if(base==5) {
        for(int i=0;i<3;++i) box(0,0,i*2,2*r-i*2,2*r-i*2,2,sandstone,.5);
        box(0,0,6,r,r,h,riverstone,.42,1);
        box(0,0,6+h,r-2,r-2,8,brass,.25,r);
        for(int i=0;i<kit+2;++i) box(r*.5-i*.11,0,9+i*3,.68,r*.53,1.13,amber);
    } else if(base==6) {
        const double z=h*.72;
        for(int s:{-1,1}) {
            plate({{-14,0,z},{8,0,z},{8,s*r,0},{-14,s*r,0}},.92,roofs[kit],oak);
            tube({8,0,z+.94},{10,s*r,0},.83,oak);
        }
        for(int i=0;i<5;++i) {
            const auto a=i*2.4;
            tube({18+std::cos(a)*5,1+std::sin(a)*5,0},{18,1,2.6},1.32,beam);
            round(18+std::cos(a)*2,1+std::sin(a)*2,2.4,2.22,3+i,amber,.21,white_light,6);
        }
    } else {
        round(0,0,0,r,8,riverstone);
        round(0,0,8,r+.5,1.8,sandstone);
        round(0,0,9.8,r-1.51,.1,glass);
        for(int s:{-1,1}) {
            box(s*(r-1),0,8,2,3,h-8,oak);
            plate({{-r-2,0,h+5},{r+2,0,h+5},{r+2,s*r,h},{-r-2,s*r,h}},1.8,roofs[kit],beam);
        }
        tube({-r-2,0,h-3},{r+2,0,h-3},1.18,oak);
        round(0,0,10,.5,h-13,brass);
    }
}

// Both projections use height for depth. Along a camera ray, each unit
// above the ground moves (x,y,z) by (1,1,1); along a sun ray by (-.48,.72,1).
// In the projected image the latter therefore offsets a sample by (1.2,.88)z.
constexpr float empty=-10000.f;
struct Sample { float z{empty}; Ink color{}; };
struct Sprite {
    HBITMAP bitmap{};
    int dx{},dy{},width{},height{};
    std::uint64_t touched{};
    ~Sprite() { if (bitmap) DeleteObject(bitmap); }
    std::size_t size() const { return std::size_t(width)*height*4; }
};
struct Renderer {
    int w{},h{},ss{};
    double scale{},ox{},oy{};
    std::vector<Sample> buffer;
    std::vector<float> shade;
    V project(V p,bool shadow) const {
        const double x=p.x-p.y, y=(p.x+p.y)*.5-p.z;
        return {ox+scale*(x+(shadow ? p.z*1.2:0.)),oy+scale*(y+(shadow ? p.z*.88:0.)),scale*p.z};
    }
    static Ink lit(Ink color,V n) {
        if (luminous(color)) return color;
        constexpr double ex=-.363,ey=.544,ez=.758;
        const auto sun=std::max(0.,n.dot({ex,ey,ez}));
        const double sky=std::clamp(.81+.26*n.z,.42,1.);
        const double metal=(color==iron || color==silver || color==steel ? 1.:color==glass ? 1.8:.48);
        const double gloss=std::max(0.,n.dot({.122,.636,.761}));
        const auto glint=std::pow(gloss,24)*metal*92;
        const auto rim=std::max(0.,n.dot({.75,-.65,.1}))*metal*19;
        return rgb(red(color)*(.44*sky+.88*sun)+glint+rim*.55,
                   green(color)*(.52*sky+.75*sun)+glint+rim*.84,
                   blue(color)*(.65*sky+.55*sun)+glint+rim);
    }
    template<bool sun> void raster(const Triangle& t,Ink color) {
        const auto a=project(t.a,sun),b=project(t.b,sun),c=project(t.c,sun);
        const auto u=b-a,v=c-a;
        const auto det=u.x*v.y-u.y*v.x;
        if (det<=1e-7) return;
        const int x0=std::max(0,int(std::ceil(std::min({a.x,b.x,c.x})))),
                  x1=std::min(w-1,int(std::floor(std::max({a.x,b.x,c.x}))));
        const int y0=std::max(0,int(std::ceil(std::min({a.y,b.y,c.y})))),
                  y1=std::min(h-1,int(std::floor(std::max({a.y,b.y,c.y}))));
        if (x0>x1 || y0>y1) return;
        auto uz=u.z/det, vz=v.z/det;
        for (int y=y0;y<=y1;++y) {
            const auto dv=y-a.y;
            auto p=(x0-a.x)*v.y-dv*v.x, q=u.x*dv-u.y*(x0-a.x);
            int index=y*w+x0;
            for (int x=x0;x<=x1;++x,++index,p+=v.y,q-=u.y) {
                if (p<-1e-6 || q<-1e-6 || p+q>det+1e-6) continue;
                const auto z=float(a.z+p*uz+q*vz);
                if constexpr (sun) shade[index]=std::max(shade[index],z);
                else if (z>buffer[index].z) buffer[index]={z,color};
            }
        }
    }
    int cross_coverage(int i,float z) const {
        return 2*(shade[i]>z)+(shade[i-1]>z)+(shade[i+1]>z)+(shade[i-w]>z)+(shade[i+w]>z);
    }
    Ink sample(int x,int y) const {
        const int i=y*w+x;
        const auto [z,material]=buffer[i];
        if (z==empty) {
            int border=0;
            for (const int d:{-1,1,-w,w}) border+=(buffer[i+d].z!=empty);
            const int amount=cross_coverage(i,.1f);
            if (!amount && !border) return 0;
            // Premultiplied cool ground shadow and a broken dark keyline.
            int a=border ? (amount ? 184:130) : amount*18;
            return (Ink(a)<<24)|rgb(.048*a,.075*a,.108*a);
        }
        if (luminous(material)) return 0xff000000|material;
        int sx=int(x+1.2*z+.5), sy=int(y+.88*z+.5);
        auto occlusion=0;
        if (sx>0 && sx<w-1 && sy>0 && sy<h-1)
            occlusion=cross_coverage(sy*w+sx,z+float(std::max(1.55,scale*.77)));
        double factor=1.-.068*occlusion;
        // A shallow occlusion band below a plate and a fine, bright edge on
        // its upper lip keep the modeling readable at actual gameplay scale.
        int raised=0,drop=0;
        for (int d : {-1,1,-w,w}) {
            auto neighbor=buffer[i+d].z;
            raised+=neighbor>z+1.55f;
            drop+=neighbor<z-1.5f;
        }
        factor*=1.-.12*std::min(3,raised);
        if (z<scale*1.7) factor*=.77;
        const double edge=drop ? (drop==1 ? 11.:20.)*factor:0;
        return 0xff000000|rgb(red(material)*factor+edge,green(material)*factor+edge,blue(material)*factor+edge);
    }
    std::unique_ptr<Sprite> bake(Mesh& mesh,int heading,int half) {
        mesh.build();
        ss=half<21 ? 3 : half<=72 ? 2:1;
        scale=double(ss*half)/32;
        const double angle=(heading&7)*pi/4.,co=std::cos(angle),si=std::sin(angle);
        double minx=0,miny=0,maxx=0,maxy=0;
        auto transform=[&](V& p) {
            p={co*p.x-si*p.y,si*p.x+co*p.y,p.z};
            for (bool sun:{false,true}) {
                auto t=project(p,sun);
                minx=std::min(minx,t.x); miny=std::min(miny,t.y);
                maxx=std::max(maxx,t.x); maxy=std::max(maxy,t.y);
            }
        };
        for (auto& t:mesh.faces) { transform(t.a); transform(t.b); transform(t.c); }
        auto out=std::make_unique<Sprite>();
        out->dx=int(std::floor(minx/ss))-4;
        out->dy=int(std::floor(miny/ss))-4;
        out->width=int(std::ceil(maxx/ss))+4-out->dx;
        out->height=int(std::ceil(maxy/ss))+4-out->dy;
        w=out->width*ss;h=out->height*ss;
        ox=-out->dx*ss-.5;oy=-out->dy*ss-.5;
        buffer.resize(std::size_t(w)*h);
        shade.assign(buffer.size(),empty);
        for (const auto& t:mesh.faces) {
            const V normal=(t.b-t.a).cross(t.c-t.a);
            if (normal.dot({1,1,1})>0) raster<false>(t,lit(t.paint,normal.unit()));
            if (normal.dot({-.48,.72,1})>0) raster<true>(t,0);
        }
        BITMAPINFO info{};
        auto& header=info.bmiHeader;
        header.biSize=sizeof header;
        header.biWidth=out->width;
        header.biHeight=-out->height;
        header.biPlanes=1;
        header.biBitCount=32;
        header.biCompression=BI_RGB;
        void* bytes{};
        out->bitmap=CreateDIBSection(nullptr,&info,DIB_RGB_COLORS,&bytes,nullptr,0);
        if (!out->bitmap) return {};
        auto pixel=static_cast<Ink*>(bytes);
        const Ink n=ss*ss;
        for (int y=0;y<h;y+=ss) for (int x=0;x<w;x+=ss) {
            Ink a=0,r=0,g=0,b=0;
            if (x>0 && y>0 && x+ss<w && y+ss<h) {
                for (int j=0;j<ss;++j) for (int k=0;k<ss;++k) {
                    const auto c=sample(x+k,y+j);
                    a+=c>>24; r+=(c>>16)&255;g+=(c>>8)&255;b+=c&255;
                }
            }
            *pixel++=((a/n)<<24)|((r/n)<<16)|((g/n)<<8)|(b/n);
        }
        return out;
    }
};

struct SpriteCache {
    HDC dc{CreateCompatibleDC(nullptr)};
    std::unordered_map<std::uint64_t,std::unique_ptr<Sprite>> entries;
    std::uint64_t time{};
    std::size_t bytes{};
    ~SpriteCache() { if (dc) DeleteDC(dc); }
    Sprite* lookup(int id,int team,int heading,int half,int phase) {
        auto key=std::uint64_t(id) | (std::uint64_t(team)<<13) | (std::uint64_t(heading)<<14) |
                 (std::uint64_t(half)<<17) | (std::uint64_t(phase)<<26);
        if (auto it=entries.find(key);it!=entries.end()) {
            it->second->touched=++time;
            return it->second.get();
        }
        Mesh model(id,team,phase);
        auto sprite=Renderer{}.bake(model,heading,half);
        if (!sprite) return nullptr;
        while (!entries.empty() && (entries.size()>=384 || bytes+sprite->size()>48u*1024*1024)) {
            auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b) {
                return a.second->touched<b.second->touched;
            });
            bytes-=oldest->second->size();
            entries.erase(oldest);
        }
        bytes+=sprite->size();
        sprite->touched=++time;
        auto result=sprite.get();
        entries.emplace(key,std::move(sprite));
        return result;
    }
};
} // namespace

std::string model_family(int id) { return valid(id) ? families[Variant(id).family] : "Automatic"; }
std::string model_name(int id) {
    if (!valid(id)) return "Automatic";
    if(id==lighthouse) return "Beacon lighthouse";
    if(id==cartographer) return "Cartographer";
    if(id==keeper) return "Lighthouse keeper";
    Variant v(id);
    return std::string(bases[v.family][v.base])+" "+kits[v.kit]+"-"+std::to_string(v.load+1);
}
int default_model(const rts::Type& type) {
    using enum rts::Role;
    switch (type.role) {
    case headquarters: return code(6,0,5,1);
    case generator: return code(6,1,1,2);
    case refinery: return code(6,2,6,2);
    case factory: return code(6,3,2,1);
    case turret: return code(6,4,0,1);
    case harvester: return code(1,1,0,0);
    case fighter:
        if(rts::is_air(type.behavior)) return code(3,3,2,1);
        if(rts::is_naval(type.behavior)) return code(4,0,4,0);
        if(rts::is_amphibious(type.behavior)) return code(0,4,3,2);
        return type.speed>=26 ? code(0,1,2,1):code(2,2,5,0);
    }
    return 1;
}
PreviewPlacement fit_model(int id,int heading,RECT bounds,int maximum_half) {
    if(!valid(id) || bounds.right<=bounds.left || bounds.bottom<=bounds.top || maximum_half<1) return {};
    struct Extent { double left{},right{},top{},bottom{}; };
    thread_local std::vector<Extent> extents(8*model_count);
    auto& b=extents[(id-1)*8+(heading&7)];
    if(b.left==b.right) {
        const double a=(heading&7)*pi/4.,co=std::cos(a),si=std::sin(a);
        const int family=Variant(id).family;
        const int phases=family==2 || family==3 || family==5 ? 4:1;
        for(int phase=0;phase<phases;++phase) {
            Mesh model(id,0,phase);
            model.build();
            for(auto& face:model.faces) for(V p:{face.a,face.b,face.c}) {
                const auto x=co*p.x-si*p.y,y=si*p.x+co*p.y;
                const auto u=x-y,v=(x+y)*.5-p.z;
                b.left=std::min(b.left,u); b.right=std::max(b.right,u);
                b.top=std::min(b.top,v); b.bottom=std::max(b.bottom,v);
            }
        }
    }
    const double scale=std::min((bounds.right-bounds.left)/(b.right-b.left),(bounds.bottom-bounds.top)/(b.bottom-b.top));
    const int half=std::clamp(int(scale*32),1,std::min(160,maximum_half));
    return {int(std::round((bounds.left+bounds.right)*.5-(b.left+b.right)*half/64)),
            int(std::round((bounds.top+bounds.bottom)*.5-(b.top+b.bottom)*half/64)),half};
}
void draw_model(HDC dc,int id,int team,int heading,int x,int y,int half,int frame) {
    if (!dc || half<1 || id<0 || id>model_count) return;
    if (!id) id=1;
    half=std::min(half,160);
    const Variant v(id);
    const int time=std::max(0,frame);
    int phase=0;
    if (v.family==2 || v.family==5) phase=(time/5)&3;
    else if (v.family==3) phase=(time/2)&3;
    thread_local SpriteCache cache;
    const auto* image=cache.lookup(id,team==1 ? 1:0,heading&7,half,phase);
    if (!image || !cache.dc) return;
    const auto old=SelectObject(cache.dc,image->bitmap);
    AlphaBlend(dc,x+image->dx,y+image->dy,image->width,image->height,
               cache.dc,0,0,image->width,image->height,{AC_SRC_OVER,0,255,AC_SRC_ALPHA});
    SelectObject(cache.dc,old);
}
} // namespace sy::art
