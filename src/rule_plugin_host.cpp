#include "rule_plugin_host.hpp"

#include <switchyard/rule_plugin.h>
#include <windows.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>
#include <utility>

namespace sy {
namespace {
constexpr std::size_t max_modules = 16;
constexpr std::size_t max_id = 88;
static_assert(sizeof(int) == sizeof(std::int32_t));

bool fail(std::string& error, std::string reason) {
    error = std::move(reason);
    return false;
}

std::string text(const char* p, std::size_t limit) {
    if (!p) return {};
    auto size = strnlen_s(p, limit + 1);
    if (!size || size > limit ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, p, static_cast<int>(size), nullptr, 0))
        return {};
    return std::string(p, size);
}

bool valid_namespace(std::string_view id) {
    return !id.empty() && id.front() != '.' && id.back() != '.' &&
           id.find("..") == id.npos && std::all_of(id.begin(), id.end(), [](char c) {
               return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
           });
}

struct ReadContext { const rules::State& state; };

SY_RuleResult SY_RULE_CALL read_counter(const void* opaque, uint32_t id, int32_t* value) noexcept {
    if (!opaque || !value) return SY_RULE_BAD_ARGUMENT;
    const auto& counters = static_cast<const ReadContext*>(opaque)->state.counters;
    const auto it = counters.find(rules::CounterId{id});
    if (it == counters.end()) return SY_RULE_MISSING_INPUT;
    *value = it->second;
    return SY_RULE_OK;
}

SY_RuleResult SY_RULE_CALL read_signal(const void* opaque, uint32_t id, int32_t* value) noexcept {
    if (!opaque || !value) return SY_RULE_BAD_ARGUMENT;
    const auto& signals = static_cast<const ReadContext*>(opaque)->state.signals;
    const auto it = signals.find(rules::SignalId{id});
    if (it == signals.end()) return SY_RULE_MISSING_INPUT;
    *value = it->second ? 1 : 0;
    return SY_RULE_OK;
}

struct Predicate {
    std::string id;
    uint32_t arity{};
    SY_RuleEvaluateV1 evaluate{};
};

struct Module {
    HMODULE library{};
    std::string id;
    std::vector<Predicate> predicates;

    ~Module() { if (library) FreeLibrary(library); }
    const Predicate* find(std::string_view name) const {
        for (const auto& p : predicates) if (name == p.id) return &p;
        return nullptr;
    }
};
} // namespace

struct RulePluginHost::Impl {
    std::vector<std::unique_ptr<Module>> modules;
    const Predicate* find(std::string_view id) const {
        for (const auto& module : modules) {
            if (const auto* p = module->find(id)) return p;
        }
        return nullptr;
    }
};

RulePluginHost::RulePluginHost() : impl_(std::make_unique<Impl>()) {}
RulePluginHost::~RulePluginHost() = default;

bool RulePluginHost::load(const std::filesystem::path& file, std::string& error) {
    error.clear();
    if (impl_->modules.size() >= max_modules) return fail(error, "Rule DLL limit reached.");
    std::error_code ec;
    const auto path = std::filesystem::absolute(file, ec);
    if (ec || !std::filesystem::is_regular_file(path, ec) || _wcsicmp(path.extension().c_str(), L".dll"))
        return fail(error, "Select a trusted rule DLL file.");
    auto candidate = std::make_unique<Module>();
    candidate->library = LoadLibraryExW(path.c_str(), nullptr,
                                        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!candidate->library)
        return fail(error, "Cannot load the rule DLL. Windows error " + std::to_string(GetLastError()));
    const auto symbol = GetProcAddress(candidate->library, SY_RULE_ENTRY);
    if (!symbol) return fail(error, "The DLL does not export sy_rule_plugin_query.");
    SY_RuleQueryV1 query{};
    static_assert(sizeof(symbol) == sizeof(query));
    std::memcpy(&query, &symbol, sizeof(query));
    SY_RulePluginV1 info{};
    info.struct_size = sizeof(info);
    try {
        if (query(SY_RULE_ABI_V1, &info) != SY_RULE_OK ||
            info.struct_size != sizeof(info) || info.abi_version != SY_RULE_ABI_V1)
            return fail(error, "The DLL does not support Switchyard rule ABI v1.");
    } catch (...) {
        return fail(error, "The rule query threw an exception.");
    }
    candidate->id = text(info.id, max_id);
    if (!valid_namespace(candidate->id) || text(info.name, 255).empty() || text(info.version, 40).empty())
        return fail(error, "Invalid rule plugin metadata.");
    for (const auto& active : impl_->modules)
        if (active->id == candidate->id) return fail(error, "Rule module already loaded. " + candidate->id);
    if (!info.predicates || info.predicate_count < 1 || info.predicate_count > SY_RULE_MAX_PREDICATES)
        return fail(error, "Expected 1 to 24 rule predicates.");
    const auto prefix = candidate->id + ".";
    for (uint32_t i = 0; i < info.predicate_count; ++i) {
        const auto& entry = info.predicates[i];
        if (entry.struct_size != sizeof(entry) || entry.arg_count > SY_RULE_MAX_ARGS || !entry.evaluate)
            return fail(error, "Invalid rule predicate descriptor.");
        auto id = text(entry.id, max_id);
        if (!valid_namespace(id) || !id.starts_with(prefix))
            return fail(error, "Expected a predicate ID in namespace " + prefix);
        if (candidate->find(id) || impl_->find(id)) return fail(error, "Duplicate predicate " + id);
        candidate->predicates.push_back({std::move(id), entry.arg_count, entry.evaluate});
    }
    // Commit the complete descriptor set only after all its records passed.
    impl_->modules.push_back(std::move(candidate));
    return true;
}

std::vector<std::string> RulePluginHost::predicates() const {
    std::vector<std::string> result;
    for (const auto& module : impl_->modules)
        for (const auto& predicate : module->predicates) result.push_back(predicate.id);
    return result;
}

bool RulePluginHost::evaluate(std::string_view id, std::span<const int> args,
                              const rules::State& state) const {
    const auto* predicate = impl_->find(id);
    if (!predicate) throw std::invalid_argument("Unknown rule predicate " + std::string(id));
    if (args.size() != predicate->arity || args.size() > SY_RULE_MAX_ARGS)
        throw std::invalid_argument(predicate->id + " expects " + std::to_string(predicate->arity) +
                                    " signed integer arguments.");
    std::array<int32_t, SY_RULE_MAX_ARGS> operands{};
    std::copy(args.begin(), args.end(), operands.begin());
    const ReadContext context{state};
    const SY_RuleViewV1 view{sizeof(SY_RuleViewV1), state.tick, &context, read_counter, read_signal};
    int32_t matched = -1; // A successful return with an unwritten result must also fail.
    SY_RuleResult status;
    try {
        status = predicate->evaluate(&view, operands.data(), predicate->arity, &matched);
    } catch (...) {
        throw std::invalid_argument(predicate->id + " threw an exception across the native ABI.");
    }
    if (status == SY_RULE_BAD_ARGUMENT)
        throw std::invalid_argument(predicate->id + " rejected its arguments.");
    if (status == SY_RULE_MISSING_INPUT)
        throw std::invalid_argument(predicate->id + " referenced a missing counter or signal.");
    if (status != SY_RULE_OK)
        throw std::invalid_argument(predicate->id + " returned error " + std::to_string(status) + ".");
    if (matched != 0 && matched != 1)
        throw std::invalid_argument(predicate->id + " did not return a boolean result.");
    return matched == 1;
}

void RulePluginHost::clear() { impl_->modules.clear(); }

} // namespace sy
