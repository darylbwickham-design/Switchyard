#ifndef SWITCHYARD_RULE_PLUGIN_H
#define SWITCHYARD_RULE_PLUGIN_H

#include <stdint.h>

#if defined(_WIN32)
#define SY_RULE_CALL __cdecl
#if defined(SY_BUILD_PLUGIN)
#define SY_RULE_EXPORT __declspec(dllexport)
#else
#define SY_RULE_EXPORT
#endif
#else
#define SY_RULE_CALL
#define SY_RULE_EXPORT
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SY_RULE_ABI_V1 1u
#define SY_RULE_ENTRY "sy_rule_plugin_query"
#define SY_RULE_MAX_ARGS 8u
#define SY_RULE_MAX_PREDICATES 24u

typedef int32_t SY_RuleResult;
#define SY_RULE_OK 0
#define SY_RULE_BAD_ARGUMENT 1
#define SY_RULE_MISSING_INPUT 2
#define SY_RULE_UNSUPPORTED_ABI 3
#define SY_RULE_FAILED 4

/* A synchronous, read-only view for a single predicate invocation.
   The context, callbacks and argument storage expire on return.
   Read a declared signal as 0 or 1. Missing IDs return SY_RULE_MISSING_INPUT. */
typedef SY_RuleResult (SY_RULE_CALL *SY_RuleReadV1)(
    const void* context, uint32_t id, int32_t* value);
typedef struct SY_RuleViewV1 {
    uint32_t struct_size;
    int32_t completed_tick;
    const void* context;
    SY_RuleReadV1 read_counter;
    SY_RuleReadV1 read_signal;
} SY_RuleViewV1;

/* Write exactly 0 or 1 to matched on success. Return an error for invalid
   inputs. Use only the supplied arguments and view to determine the result.
   No clocks, randomness, I/O, hidden state or exceptions across the ABI. */
typedef SY_RuleResult (SY_RULE_CALL *SY_RuleEvaluateV1)(
    const SY_RuleViewV1* view, const int32_t* args, uint32_t arg_count, int32_t* matched);
typedef struct SY_RulePredicateV1 {
    uint32_t struct_size;
    const char* id;       /* module namespace followed by a dot and predicate name */
    uint32_t arg_count;   /* exact arity, 0 to SY_RULE_MAX_ARGS */
    SY_RuleEvaluateV1 evaluate;
} SY_RulePredicateV1;

/* The DLL owns the table, functions and UTF-8 strings until unload.
   Use exact V1 record sizes. The host sets output->struct_size before query.
   This ABI runs trusted code inside the host process with its full privileges. */
typedef struct SY_RulePluginV1 {
    uint32_t struct_size;
    uint32_t abi_version;
    const char* id;
    const char* name;
    const char* version;
    uint32_t predicate_count;
    const SY_RulePredicateV1* predicates;
} SY_RulePluginV1;

typedef SY_RuleResult (SY_RULE_CALL *SY_RuleQueryV1)(uint32_t host_abi, SY_RulePluginV1* output);
SY_RULE_EXPORT SY_RuleResult SY_RULE_CALL sy_rule_plugin_query(
    uint32_t host_abi, SY_RulePluginV1* output);

#ifdef __cplusplus
}
#endif
#endif
