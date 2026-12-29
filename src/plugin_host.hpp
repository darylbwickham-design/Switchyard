#pragma once

#include "model.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace sy {

struct ExtensionCommand {
    std::string id;
    std::string label;
};

class PluginHost {
public:
    PluginHost();
    ~PluginHost();
    PluginHost(const PluginHost&) = delete;
    PluginHost& operator=(const PluginHost&) = delete;

    bool load(const std::filesystem::path& file, std::string& error);
    bool invoke(const std::string& command, Project& project, std::string& error);
    [[nodiscard]] std::vector<ExtensionCommand> commands() const;
    [[nodiscard]] std::string latest_message() const;
    void clear();

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace sy
