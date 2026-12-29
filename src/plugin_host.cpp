#include "plugin_host.hpp"
#include "content.hpp"

#include <switchyard/plugin.h>
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <limits>
#include <utility>

namespace sy {
namespace {
constexpr std::size_t max_modules = 16;
constexpr std::size_t max_commands = 24;
constexpr std::size_t max_text = 255;

std::string copy_text(const char* text, std::size_t limit = max_text) {
    if (!text) return {};
    const auto size = strnlen_s(text, limit + 1);
    if (size > limit) return {};
    if (size && !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, static_cast<int>(size), nullptr, 0))
        return {};
    return std::string(text, size);
}

bool valid_id(const std::string& id) {
    return !id.empty() && id.size() <= 88 && std::all_of(id.begin(), id.end(), [](unsigned char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    });
}

bool fail(std::string& error, std::string message) {
    error = std::move(message);
    return false;
}
} // namespace

struct PluginHost::State {
    struct Command {
        ExtensionCommand meta;
        SY_RunCommandV1 run{};
        void* userdata{};
    };
    struct Module {
        HMODULE library{};
        State* owner{};
        std::string id;
        SY_PluginV1 plugin{};
        SY_HostV1 host{};
        bool registering{};
        bool started{};
        Project* draft{};
        std::vector<Command> commands;

        ~Module() {
            if (started && plugin.stop) plugin.stop();
            if (library) FreeLibrary(library);
        }
    };
    std::vector<std::unique_ptr<Module>> modules;
    std::string log;

    static SY_Result SY_CALL add_command(void* context, const SY_CommandV1* input) noexcept {
        auto& module = *static_cast<Module*>(context);
        if (!module.registering) return SY_INVALID_PHASE;
        if (!input || input->struct_size < sizeof(SY_CommandV1) || !input->run) return SY_BAD_ARGUMENT;
        try {
            if (module.commands.size() >= max_commands) return SY_LIMIT_REACHED;
            auto id = copy_text(input->id, 88);
            auto label = copy_text(input->label, 86);
            if (!valid_id(id) || label.empty() || !id.starts_with(module.id + ".")) return SY_BAD_ARGUMENT;
            const auto found = [&](const auto& commands) {
                return std::any_of(commands.begin(), commands.end(), [&](const auto& command) { return command.meta.id == id; });
            };
            if (found(module.commands) || std::any_of(module.owner->modules.begin(), module.owner->modules.end(),
                    [&](const auto& existing) { return found(existing->commands); })) return SY_DUPLICATE_ID;
            module.commands.push_back({{std::move(id), std::move(label)}, input->run, input->userdata});
            return SY_OK;
        } catch (...) {
            return SY_FAILED;
        }
    }

    static void SY_CALL write_log(void* context, const char* message) noexcept {
        const auto& module = *static_cast<Module*>(context);
        try {
            module.owner->log = copy_text(message);
        } catch (...) {
            // Logging is best effort across the ABI.
        }
    }

    static Cell cell_at(const SY_CellV1& cell) noexcept {
        if (cell.x >= max_map_size || cell.y >= max_map_size) return {-1, -1};
        return {static_cast<int>(cell.x), static_cast<int>(cell.y)};
    }

    static SY_Result SY_CALL read_cell(void* context, SY_CellV1* input) noexcept {
        const auto& module = *static_cast<Module*>(context);
        if (!module.draft) return SY_INVALID_PHASE;
        if (!input || input->struct_size < sizeof(SY_CellV1)) return SY_BAD_ARGUMENT;
        const auto cell = cell_at(*input);
        if (!module.draft->contains(cell)) return SY_BAD_ARGUMENT;
        const auto terrain = module.draft->terrain[module.draft->index(cell)];
        input->tile = static_cast<std::uint32_t>(terrain.tile);
        input->elevation = terrain.elevation;
        input->flooding_region = terrain.low_road ? 1u : 0u;
        return SY_OK;
    }

    static SY_Result SY_CALL apply_cells(void* context, const SY_CellV1* input, std::uint32_t count) noexcept {
        auto& module = *static_cast<Module*>(context);
        if (!module.draft) return SY_INVALID_PHASE;
        if (count == 0 || count > 4096 || !input) return SY_BAD_ARGUMENT;
        try {
            Project candidate = *module.draft;
            std::vector<bool> edited(candidate.terrain.size());
            for (std::uint32_t i = 0; i < count; ++i) {
                const auto& edit = input[i];
                const auto cell = cell_at(edit);
                if (edit.struct_size != sizeof(SY_CellV1) || !candidate.contains(cell) || edit.tile > SY_TILE_GRASS ||
                    edit.elevation > 7 || edit.flooding_region > 1 || (edit.tile == SY_TILE_WATER && edit.flooding_region))
                    return SY_BAD_ARGUMENT;
                const auto index = candidate.index(cell);
                if (edited[index]) return SY_DUPLICATE_ID;
                edited[index] = true;
                candidate.terrain[index] = {static_cast<Tile>(edit.tile), static_cast<std::uint8_t>(edit.elevation),
                                            edit.flooding_region != 0};
            }
            std::string error;
            if (!validate(candidate, error)) {
                module.owner->log = std::move(error);
                return SY_FAILED;
            }
            *module.draft = std::move(candidate);
            return SY_OK;
        } catch (...) {
            return SY_FAILED;
        }
    }
};

PluginHost::PluginHost() : state_(std::make_unique<State>()) {}
PluginHost::~PluginHost() { clear(); }

bool PluginHost::load(const std::filesystem::path& file, std::string& error) {
    error.clear();
    if (state_->modules.size() >= max_modules) return fail(error, "The Studio reached its loaded module limit.");
    std::error_code ec;
    const auto path = std::filesystem::absolute(file, ec);
    if (ec || !std::filesystem::is_regular_file(path, ec))
        return fail(error, "Select a compiled Windows plugin DLL.");
    auto candidate = std::make_unique<State::Module>();
    candidate->owner = state_.get();
    candidate->library = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!candidate->library)
        return fail(error, "Windows could not load the plugin (" + std::to_string(GetLastError()) + ").");
    const auto procedure = GetProcAddress(candidate->library, SY_PLUGIN_ENTRY);
    if (!procedure) return fail(error, "The library has no sy_plugin_query export.");
    static_assert(sizeof(procedure) == sizeof(SY_QueryV1));
    SY_QueryV1 query{};
    std::memcpy(&query, &procedure, sizeof(query));
    auto& info = candidate->plugin;
    info.struct_size = sizeof(SY_PluginV1);
    if (query(SY_PLUGIN_ABI_V1, &info) != SY_OK || info.struct_size < sizeof(SY_PluginV1) ||
        info.abi_version != SY_PLUGIN_ABI_V1 || info.role != SY_ROLE_EDITOR || !info.start)
        return fail(error, "The plugin does not support this editor ABI.");
    candidate->id = copy_text(info.id, 88);
    if (!valid_id(candidate->id) || copy_text(info.name).empty() || copy_text(info.version, 40).empty())
        return fail(error, "The plugin returned invalid metadata.");
    if (std::any_of(state_->modules.begin(), state_->modules.end(),
                    [&](const auto& module) { return module->id == candidate->id; }))
        return fail(error, "A plugin with that ID is already active.");
    candidate->host = {sizeof(SY_HostV1), SY_PLUGIN_ABI_V1, candidate.get(), &State::add_command, &State::write_log,
                       &State::read_cell, &State::apply_cells};
    candidate->registering = true;
    const auto result = info.start(&candidate->host);
    candidate->registering = false;
    if (result != SY_OK) return fail(error, "The plugin declined initialization.");
    candidate->started = true;
    state_->modules.push_back(std::move(candidate));
    return true;
}

bool PluginHost::invoke(const std::string& id, Project& project, std::string& error) {
    error.clear();
    for (const auto& module : state_->modules) {
        const auto where = std::find_if(module->commands.begin(), module->commands.end(),
                                        [&](const auto& command) { return command.meta.id == id; });
        if (where == module->commands.end()) continue;
        state_->log.clear();
        Project draft = project;
        const SY_InvocationV1 input{sizeof(SY_InvocationV1), project.title.c_str(),
            static_cast<std::uint32_t>(project.width), static_cast<std::uint32_t>(project.height),
            static_cast<std::uint32_t>(project.placements.size())};
        module->draft = &draft;
        SY_Result result = SY_FAILED;
        try {
            result = where->run(where->userdata, &input);
        } catch (...) {
            state_->log = "The plugin command threw an exception.";
        }
        module->draft = nullptr;
        if (result != SY_OK) return fail(error, state_->log.empty() ? "The plugin command returned an error." : state_->log);
        project = std::move(draft);
        return true;
    }
    return fail(error, "Unknown plugin command.");
}

std::vector<ExtensionCommand> PluginHost::commands() const {
    std::vector<ExtensionCommand> result;
    for (const auto& module : state_->modules)
        for (const auto& command : module->commands) result.push_back(command.meta);
    return result;
}

std::string PluginHost::latest_message() const { return state_->log; }

void PluginHost::clear() {
    while (!state_->modules.empty()) state_->modules.pop_back();
    state_->log.clear();
}

} // namespace sy
