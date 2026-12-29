#include <switchyard/forge.h>

namespace {
using Host = SY_ForgeHostV1;
using Type = SY_ForgeTypeV1;
using Kind = SY_ForgeKindV1;

// This code runs at authoring time only. Mirror a starting base and paint
// a river with a single central crossing. Both teams use the same roster.
SY_ForgeResult SY_FORGE_CALL delta(const Host* h) {
    auto* c=h->context;
    if (!h->level(c,SYF_RTS,"Salt Delta","Deliver 300 ore credits before the rival secures the bridge.",40,24) ||
        !h->paint(c,0,0,40,24,65,0) || !h->paint(c,18,0,4,24,2883,0) ||
        !h->paint(c,0,9,40,2,1537,0) || !h->paint(c,18,9,4,2,1665,0) ||
        !h->faction(c,0,"Beacon Cooperative",800) || !h->faction(c,1,"The Quarries",500) ||
        !h->strategy(c,1,7,3) || !h->goal(c,SYF_GATHER,0,0,3,300,3500,0)) return 0;
    constexpr Type roster[]{
        // size, ID, name, role, cost, time, hp, speed, range, damage, period,
        // power, faction, producer, prerequisite, model, behavior
        {sizeof(Type),1,"Foundry",SYF_HQ,0,1,1200,0,0,0,0,45,-1,0,0,3185,48},
        {sizeof(Type),2,"Salt mill",SYF_REFINERY,180,90,410,0,0,0,0,-10,-1,0,0,3099,96},
        {sizeof(Type),3,"Dry dock",SYF_FACTORY,330,110,550,0,0,0,0,-15,-1,0,0,3220,0},
        {sizeof(Type),4,"Collector",SYF_HARVESTER,120,75,175,25,0,0,0,0,-1,3,0,39,12},
        {sizeof(Type),5,"Skipjack",SYF_FIGHTER,185,92,230,34,5,17,17,0,-1,3,2,345,18147},
        {sizeof(Type),6,"Spotter",SYF_FIGHTER,250,115,155,42,5,12,19,0,-1,3,0,1636,6098}
    };
    for (const auto& t : roster) if (!h->add_type(c,&t)) return 0;
    for (int side=0; side<2; ++side) {
        const auto x=[side](int column) { return side ? 39-column : column; };
        if (!h->deploy(c,side,1,x(5),10) || !h->deploy(c,side,2,x(7),12) ||
            !h->deploy(c,side,3,x(7),7) || !h->deploy(c,side,4,x(8),12) ||
            !h->deploy(c,side,5,x(11),10) || !h->deploy(c,side,6,x(11),8) ||
            !h->ore(c,x(9),12,2600) || !h->ore(c,x(10),13,1700)) return 0;
    }
    return 1;
}

SY_ForgeResult SY_FORGE_CALL crossing(const Host* h) {
    auto* c=h->context;
    constexpr Kind party[]{
        {sizeof(Kind),"Nessa",SYF_LEADER,2682,130,45,0,4,""},
        {sizeof(Kind),"Amber lens",SYF_RELIC,3588,1,1,25,1,"It catches the afternoon light."},
        {sizeof(Kind),"Ferry",SYF_EXIT,4678,70,1,0,1,"The ferryman waves you aboard."}
    };
    if (!h->level(c,SYF_ADVENTURE,"Ferry Road","Collect the lens by the path, then board the ferry.",25,17) ||
        !h->paint(c,0,0,25,17,577,0) || !h->paint(c,1,8,21,1,1602,0) ||
        !h->scene(c,1,0,20)) return 0;
    for (const auto& k : party) if (!h->add_kind(c,&k)) return 0;
    if (!h->place(c,0,3,8,0) || !h->place(c,1,8,8,0) || !h->place(c,2,16,8,4)) return 0;

    constexpr Kind town[]{
        {sizeof(Kind),"Ferry house",SYF_HALL,4135,480,24,0,1,"The tolls fund new buildings."},
        {sizeof(Kind),"Lodging",SYF_HOME,4153,160,8,45,1,"Eight beds."},
        {sizeof(Kind),"Citrus farm",SYF_ORCHARD,4152,180,12,50,1,"Feeds twelve residents."}
    };
    if (!h->level(c,SYF_SETTLEMENT,"Waterfront","Build homes and a farm for eight residents.",24,18) ||
        !h->paint(c,0,0,24,18,835,0) || !h->scene(c,8,150,9)) return 0;
    for (const auto& k : town) if (!h->add_kind(c,&k)) return 0;
    if (!h->place(c,0,10,9,2)) return 0;

    constexpr Kind patrol[]{
        party[0], {sizeof(Kind),"Gate sentry",SYF_FOE,2718,84,12,10,2,""}
    };
    if (!h->level(c,SYF_TACTICS,"Gate Watch","Defeat the sentry before it calls for help.",24,18) ||
        !h->paint(c,0,0,24,18,1153,0) || !h->scene(c,1,0,4)) return 0;
    for (const auto& k : patrol) if (!h->add_kind(c,&k)) return 0;
    if (!h->place(c,0,8,8,0) || !h->place(c,1,12,8,4)) return 0;
    return delta(h);
}

constexpr SY_ForgeTemplateV1 templates[]{
    {sizeof(SY_ForgeTemplateV1),"salt-delta","Salt Delta",delta},
    {sizeof(SY_ForgeTemplateV1),"amber-crossing","Amber Crossing",crossing}
};
}

extern "C" SY_FORGE_EXPORT SY_ForgeResult SY_FORGE_CALL sy_forge_query(
        uint32_t abi, SY_ForgeCatalogV1* out) {
    if (abi!=SY_FORGE_ABI_V1 || !out || out->struct_size<sizeof(*out)) return 0;
    *out={sizeof(*out),SY_FORGE_ABI_V1,sizeof(templates)/sizeof(templates[0]),templates};
    return 1;
}
