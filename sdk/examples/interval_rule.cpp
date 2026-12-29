#include <switchyard/rule_plugin.h>

namespace {

// sample.interval.every 20 3 matches ticks 3, 23, 43, ...
SY_RuleResult SY_RULE_CALL every(const SY_RuleViewV1* view, const int32_t* args,
                                 uint32_t count, int32_t* matched) {
    if (!view || view->struct_size < sizeof(*view) || !args || count != 2 || !matched ||
        args[0] <= 0 || args[1] < 0 || args[1] >= args[0]) return SY_RULE_BAD_ARGUMENT;
    *matched = view->completed_tick % args[0] == args[1] ? 1 : 0;
    return SY_RULE_OK;
}

// sample.interval.gated 2 7 50 checks signal 2 and a threshold on counter 7.
SY_RuleResult SY_RULE_CALL gated(const SY_RuleViewV1* view, const int32_t* args,
                                 uint32_t count, int32_t* matched) {
    if (!view || view->struct_size < sizeof(*view) || !args || count != 3 || !matched ||
        !view->read_signal || !view->read_counter || args[0] <= 0 || args[1] <= 0)
        return SY_RULE_BAD_ARGUMENT;
    int32_t enabled{}, value{};
    const auto signal = view->read_signal(view->context, static_cast<uint32_t>(args[0]), &enabled);
    if (signal != SY_RULE_OK) return signal;
    const auto counter = view->read_counter(view->context, static_cast<uint32_t>(args[1]), &value);
    if (counter != SY_RULE_OK) return counter;
    *matched = enabled && value >= args[2] ? 1 : 0;
    return SY_RULE_OK;
}

constexpr SY_RulePredicateV1 definitions[] {
    {sizeof(SY_RulePredicateV1), "sample.interval.every", 2, every},
    {sizeof(SY_RulePredicateV1), "sample.interval.gated", 3, gated}
};
} // namespace

extern "C" SY_RULE_EXPORT SY_RuleResult SY_RULE_CALL sy_rule_plugin_query(
    uint32_t abi, SY_RulePluginV1* out) {
    if (abi != SY_RULE_ABI_V1 || !out || out->struct_size < sizeof(*out))
        return SY_RULE_UNSUPPORTED_ABI;
    *out = {sizeof(*out), SY_RULE_ABI_V1, "sample.interval", "Interval and threshold", "1.0.0",
            sizeof(definitions) / sizeof(*definitions), definitions};
    return SY_RULE_OK;
}
