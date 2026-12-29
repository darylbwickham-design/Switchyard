#ifndef SWITCHYARD_PLUGIN_H
#define SWITCHYARD_PLUGIN_H

#include <stdint.h>

#if defined(_WIN32)
#define SY_CALL __cdecl
#if defined(SY_BUILD_PLUGIN)
#define SY_EXPORT __declspec(dllexport)
#else
#define SY_EXPORT
#endif
#else
#define SY_CALL
#define SY_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SY_PLUGIN_ABI_V1 1u
#define SY_PLUGIN_ENTRY "sy_plugin_query"
#define SY_ROLE_EDITOR 1u

typedef enum SY_Result {
    SY_OK = 0,
    SY_BAD_ARGUMENT = 1,
    SY_DUPLICATE_ID = 2,
    SY_INVALID_PHASE = 3,
    SY_LIMIT_REACHED = 4,
    SY_UNSUPPORTED_ABI = 5,
    SY_FAILED = 6
} SY_Result;

typedef struct SY_InvocationV1 {
    uint32_t struct_size;
    const char* project_title;
    uint32_t width;
    uint32_t height;
    uint32_t placement_count;
} SY_InvocationV1;

typedef SY_Result (SY_CALL *SY_RunCommandV1)(void* userdata, const SY_InvocationV1* invocation);

typedef struct SY_CommandV1 {
    uint32_t struct_size;
    const char* id;
    const char* label;
    SY_RunCommandV1 run;
    void* userdata;
} SY_CommandV1;

typedef enum SY_Tile {
    SY_TILE_DIRT = 0, SY_TILE_ROAD = 1, SY_TILE_RAIL = 2,
    SY_TILE_WATER = 3, SY_TILE_CONCRETE = 4, SY_TILE_GRASS = 5
} SY_Tile;

typedef struct SY_CellV1 {
    uint32_t struct_size;
    uint32_t x;
    uint32_t y;
    uint32_t tile;
    uint32_t elevation;
    uint32_t flooding_region;
} SY_CellV1;

typedef struct SY_HostV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    void* context;
    SY_Result (SY_CALL *register_command)(void* context, const SY_CommandV1* command);
    void (SY_CALL *log)(void* context, const char* message);
    SY_Result (SY_CALL *read_cell)(void* context, SY_CellV1* cell);
    SY_Result (SY_CALL *apply_cells)(void* context, const SY_CellV1* cells, uint32_t count);
} SY_HostV1;

typedef struct SY_PluginV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    uint32_t role;
    const char* id;
    const char* name;
    const char* version;
    SY_Result (SY_CALL *start)(const SY_HostV1* host);
    void (SY_CALL *stop)(void);
} SY_PluginV1;

typedef SY_Result (SY_CALL *SY_QueryV1)(uint32_t host_abi, SY_PluginV1* output);

SY_EXPORT SY_Result SY_CALL sy_plugin_query(uint32_t host_abi, SY_PluginV1* output);

#ifdef __cplusplus
}
#endif

#endif
