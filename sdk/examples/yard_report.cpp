#include <switchyard/plugin.h>

#include <cstdio>

namespace {
const SY_HostV1* host_api{};

SY_Result SY_CALL report(void*, const SY_InvocationV1* call) {
    if (!call || call->struct_size < sizeof(SY_InvocationV1)) return SY_BAD_ARGUMENT;
    char report[256]{};
    std::snprintf(report, sizeof(report), "%s: %u x %u cells, %u placed objects",
                  call->project_title, static_cast<unsigned>(call->width),
                  static_cast<unsigned>(call->height), static_cast<unsigned>(call->placement_count));
    host_api->log(host_api->context, report);
    return SY_OK;
}

SY_Result SY_CALL terrace(void*, const SY_InvocationV1* call) {
    if (!call || call->struct_size < sizeof(SY_InvocationV1)) return SY_BAD_ARGUMENT;
    SY_CellV1 center{sizeof(SY_CellV1), call->width / 2, call->height / 2, 0, 0, 0};
    const auto read = host_api->read_cell(host_api->context, &center);
    if (read != SY_OK) return read;
    center.elevation = center.elevation < 7 ? center.elevation + 1 : 0;
    const auto apply = host_api->apply_cells(host_api->context, &center, 1);
    if (apply == SY_OK) host_api->log(host_api->context, "Changed the height of the center cell.");
    return apply;
}

SY_Result SY_CALL start(const SY_HostV1* host) {
    if (!host || host->struct_size < sizeof(SY_HostV1) || host->abi_version != SY_PLUGIN_ABI_V1)
        return SY_UNSUPPORTED_ABI;
    const SY_CommandV1 inspect{sizeof(SY_CommandV1), "sample.yard_report.inspect", "Report yard size", report, nullptr};
    const SY_CommandV1 change{sizeof(SY_CommandV1), "sample.yard_report.raise", "Raise center cell", terrace, nullptr};
    const auto first = host->register_command(host->context, &inspect);
    if (first != SY_OK) return first;
    const auto second = host->register_command(host->context, &change);
    if (second == SY_OK) host_api = host;
    return second;
}

void SY_CALL stop() { host_api = nullptr; }
}

extern "C" SY_EXPORT SY_Result SY_CALL sy_plugin_query(uint32_t abi, SY_PluginV1* out) {
    if (!out || abi != SY_PLUGIN_ABI_V1 || out->struct_size < sizeof(SY_PluginV1))
        return SY_UNSUPPORTED_ABI;
    *out = {sizeof(SY_PluginV1), SY_PLUGIN_ABI_V1, SY_ROLE_EDITOR,
            "sample.yard_report", "Yard report", "1.0.0", start, stop};
    return SY_OK;
}
