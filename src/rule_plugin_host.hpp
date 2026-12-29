#pragma once

#include "rules.hpp"

#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sy {

// Explicitly loaded, trusted native code. ABI negotiation checks compatibility
// after Windows has loaded the module. It cannot sandbox a DLL or enforce purity.
// Keep this object alive through the last engine callback. Call serially.
class RulePluginHost {
public:
    RulePluginHost();
    ~RulePluginHost();
    RulePluginHost(const RulePluginHost&) = delete;
    RulePluginHost& operator=(const RulePluginHost&) = delete;

    bool load(const std::filesystem::path& file, std::string& error);
    std::vector<std::string> predicates() const;
    // Throws std::invalid_argument on missing predicates, invalid calls and
    // failed evaluations. False is reserved for a valid, unmet condition.
    bool evaluate(std::string_view id, std::span<const int> args, const rules::State& state) const;
    void clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace sy
