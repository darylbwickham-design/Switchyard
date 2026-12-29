#include "rts.hpp"
#include "model.hpp"
#include <algorithm>

namespace sy::rts {
std::uint32_t scenario_hash(const Definition& def) {
    const auto& g = def.goal;
    if (!def.duel && g==Goal{}) return 0;
    unsigned value=17;
    for (int v : {g.kind,g.center.x,g.center.y,g.radius,g.amount,g.deadline,int(g.type),int(def.duel)})
        value=value*16777619u ^ unsigned(v);
    return value;
}
void update_goal(const Project&,const Definition& def,State& s) {
    auto& g=def.goal;
    int allies=0, enemies=0, target=0;
    for (const auto& unit : s.entities) {
        if (unit.hp<=0 || unit.construction) continue;
        if (unit.side==computer && unit.type==g.type) ++target;
        if (g.kind!=1 && g.kind!=3) continue;
        int dx=unit.cell.x-g.center.x,dy=unit.cell.y-g.center.y;
        if (dx*dx+dy*dy>g.radius*g.radius || !mobile(find_type(def,unit.type)->role)) continue;
        if (unit.side==computer) ++enemies;
        else if (g.kind==1 || unit.type==g.type) ++allies;
    }
    switch (g.kind) {
    case 1: s.progress=(allies && !enemies) ? s.progress+1 : 0; break;
    case 2: s.progress=s.sides[human].harvested; break;
    case 3: s.progress=allies; break;
    case 4: s.progress=s.tick; break;
    case 5: s.progress=target ? 0 : g.amount; break;
    default: return;
    }
    if (s.progress>=g.amount) s.result=Result::victory;
    else if (g.deadline && s.tick>=g.deadline) s.result=Result::defeat;
}
} // namespace sy::rts
