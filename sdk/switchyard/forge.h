#ifndef SWITCHYARD_FORGE_V1_H
#define SWITCHYARD_FORGE_V1_H

#include <stdint.h>
#include <stddef.h>

#ifdef _WIN32
#define SY_FORGE_CALL __cdecl
#ifdef SY_BUILD_PLUGIN
#define SY_FORGE_EXPORT __declspec(dllexport)
#endif
#else
#define SY_FORGE_CALL
#endif
#ifndef SY_FORGE_EXPORT
#define SY_FORGE_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SY_FORGE_ABI_V1 1u
#define SY_FORGE_ENTRY "sy_forge_query"

enum SY_ForgeMode { SYF_RTS, SYF_ADVENTURE, SYF_SETTLEMENT, SYF_TACTICS, SYF_CUSTOM };
enum SY_ForgeRole { SYF_HQ, SYF_GENERATOR, SYF_REFINERY, SYF_FACTORY, SYF_HARVESTER, SYF_FIGHTER, SYF_TURRET };
enum SY_ForgeGoal { SYF_BASES, SYF_HOLD, SYF_GATHER, SYF_EXTRACT, SYF_SURVIVE, SYF_DESTROY };
enum SY_ForgeObject {
    SYF_LEADER, SYF_COMPANION, SYF_FOE, SYF_RELIC, SYF_RESIDENT, SYF_EXIT, SYF_OBSTACLE,
    SYF_HALL, SYF_HOME, SYF_ORCHARD, SYF_MILL, SYF_GARDEN, SYF_MARKET, SYF_SPRING
};
enum SY_ForgeTrigger {
    SYF_ON_START, SYF_ON_USE, SYF_ON_ENTER, SYF_ON_BUILD, SYF_ON_TURN,
    SYF_ON_DEFEAT, SYF_ON_COLLECT, SYF_ON_CLEAR
};
enum SY_ForgeCompare { SYF_ALWAYS, SYF_EQUAL, SYF_NOT_EQUAL, SYF_LESS, SYF_AT_LEAST };
enum SY_ForgeEffect {
    SYF_SAY, SYF_SET_VAR, SYF_ADD_VAR, SYF_WIN, SYF_LOSE,
    SYF_REMOVE_AT, SYF_SET_OBJECTIVE, SYF_ADD_BUDGET
};

typedef struct SY_ForgeRuleV1 {
    uint32_t struct_size;
    int32_t event, x, y, kind; /* -1,-1 matches any cell, kind -1 matches any object */
    int32_t variable, compare, value;
    int32_t action, argument, target_x, target_y, once;
    const char* text;
} SY_ForgeRuleV1;

typedef struct SY_ForgeTypeV1 {
    uint32_t struct_size, id;
    const char* name;
    int32_t role, cost, ticks, hp, speed, range, damage, cooldown, power, faction;
    uint32_t producer, prerequisite, model, behavior;
} SY_ForgeTypeV1;

typedef struct SY_ForgeKindV1 {
    uint32_t struct_size;
    const char* name;
    int32_t role, model, hp, strength, cost, range;
    const char* dialogue;
} SY_ForgeKindV1;

/* All functions return 1 for success, 0 for failure. The first failure
   invalidates the entire bake. Host pointers last only for the build call. */
typedef int32_t SY_ForgeResult;
typedef struct SY_ForgeHostV1 {
    uint32_t struct_size, abi_version;
    void* context;
    SY_ForgeResult (SY_FORGE_CALL *level)(void*, int32_t mode, const char* title, const char* briefing,
                                          int32_t width, int32_t height);
    SY_ForgeResult (SY_FORGE_CALL *paint)(void*, int32_t x, int32_t y, int32_t width, int32_t height,
                                          int32_t surface, int32_t elevation);
    SY_ForgeResult (SY_FORGE_CALL *faction)(void*, int32_t side, const char* name, int32_t credits);
    SY_ForgeResult (SY_FORGE_CALL *strategy)(void*, int32_t fog, int32_t build_radius, int32_t attack_group);
    SY_ForgeResult (SY_FORGE_CALL *add_type)(void*, const SY_ForgeTypeV1*);
    SY_ForgeResult (SY_FORGE_CALL *deploy)(void*, int32_t side, uint32_t type, int32_t x, int32_t y);
    SY_ForgeResult (SY_FORGE_CALL *ore)(void*, int32_t x, int32_t y, int32_t amount);
    SY_ForgeResult (SY_FORGE_CALL *goal)(void*, int32_t kind, int32_t x, int32_t y, int32_t radius,
                                         int32_t amount, int32_t deadline, uint32_t type);
    SY_ForgeResult (SY_FORGE_CALL *scene)(void*, int32_t target, int32_t budget, int32_t limit);
    SY_ForgeResult (SY_FORGE_CALL *add_kind)(void*, const SY_ForgeKindV1*);
    SY_ForgeResult (SY_FORGE_CALL *place)(void*, int32_t kind_index, int32_t x, int32_t y, int32_t heading);
    /* Optional v1 extension. Check SY_FORGE_HAS_STORY(host) before use. */
    SY_ForgeResult (SY_FORGE_CALL *story_goal)(void*, const char* objective);
    SY_ForgeResult (SY_FORGE_CALL *story_rule)(void*, const SY_ForgeRuleV1*);
} SY_ForgeHostV1;

static inline int SY_FORGE_HAS_STORY(const SY_ForgeHostV1* h) {
    return h && h->abi_version==SY_FORGE_ABI_V1 &&
           h->struct_size>=offsetof(SY_ForgeHostV1,story_rule)+sizeof(h->story_rule) &&
           h->story_goal && h->story_rule;
}

typedef struct SY_ForgeTemplateV1 {
    uint32_t struct_size;
    const char* id;
    const char* title;
    SY_ForgeResult (SY_FORGE_CALL *build)(const SY_ForgeHostV1* host);
} SY_ForgeTemplateV1;

typedef struct SY_ForgeCatalogV1 {
    uint32_t struct_size, abi_version, count;
    const SY_ForgeTemplateV1* templates;
} SY_ForgeCatalogV1;

typedef SY_ForgeResult (SY_FORGE_CALL *SY_ForgeQueryV1)(uint32_t host_abi, SY_ForgeCatalogV1* catalog);
SY_FORGE_EXPORT SY_ForgeResult SY_FORGE_CALL sy_forge_query(uint32_t host_abi, SY_ForgeCatalogV1* catalog);

#ifdef __cplusplus
}
#endif
#endif
