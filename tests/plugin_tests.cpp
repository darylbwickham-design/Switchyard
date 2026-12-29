#include "plugin_host.hpp"
#include "sample.hpp"

#include <filesystem>
#include <iostream>
#include <string>

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    sy::PluginHost plugins;
    std::string error;
    if (!plugins.load(std::filesystem::path(argv[1]), error)) {
        std::cerr << error << '\n';
        return 1;
    }
    const auto commands = plugins.commands();
    if (commands.size() != 2 || commands[0].id != "sample.yard_report.inspect" ||
        commands[1].id != "sample.yard_report.raise") return 1;
    if (plugins.load(std::filesystem::path(argv[1]), error)) return 1;
    auto project = sy::make_brinehook();
    if (!plugins.invoke(commands[0].id, project, error)) return 1;
    const auto message = plugins.latest_message();
    if (message.find("Brinehook: 32 x 24 cells") != 0) return 1;
    const auto index = project.index({project.width / 2, project.height / 2});
    const auto before = project.terrain[index].elevation;
    if (!plugins.invoke(commands[1].id, project, error) || project.terrain[index].elevation != before + 1) return 1;
    plugins.clear();
    if (!plugins.commands().empty() || plugins.invoke(commands[0].id, project, error)) return 1;
    std::cout << message << "\nPlugin load, ABI negotiation, registration, invocation and unload passed.\n";
}
