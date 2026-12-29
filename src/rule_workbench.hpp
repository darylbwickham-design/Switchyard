#pragma once

#include "model.hpp"
#include "rules.hpp"

#include <filesystem>
#include <iosfwd>

namespace sy::rules {

bool load_program_file(const std::filesystem::path& file, Program& program, std::string& error);
bool save_program_file(const std::filesystem::path& file, const Program& program, std::string& error);
// Writes two editable .syrules programs with .sytrace and .sybind fixtures.
bool write_examples(const std::filesystem::path& folder, std::string& error);
// By default, "yard.syrules" replays the adjacent "yard.sytrace".
bool trace_program(const std::filesystem::path& file, std::ostream& out, std::string& error);
bool trace_program(const std::filesystem::path& file, const std::filesystem::path& trace,
                   std::ostream& out, std::string& error);

// Headless editor. Keep incomplete text in the host's text buffer until apply.
// Valid edits are undoable. An active preview keeps its original project.
class Workbench {
public:
    explicit Workbench(std::string_view source);
    const std::string& source() const noexcept { return source_; }
    const Program& program() const noexcept { return program_; }
    bool dirty() const noexcept { return source_ != saved_; }
    bool open(const std::filesystem::path& file, std::string& error);
    bool save(const std::filesystem::path& file, std::string& error);
    bool apply(std::string_view text, std::string& error);
    bool undo();
    bool redo();
    Engine& play();
    Engine* preview() noexcept { return preview_ ? &*preview_ : nullptr; }
    void stop() noexcept { preview_.reset(); }
private:
    std::string source_, saved_;
    Program program_;
    std::vector<std::string> undo_, redo_;
    std::optional<Engine> preview_;
};

// The scenario supplies these links. The adapter has no built-in unit types,
// sides or objectives. Multiple units may belong to the same player.
struct WorldBindings {
    std::map<SignalId, std::uint8_t> feed_masks;
    std::map<EntityId, std::uint32_t> entities;      // entity to runtime unit ID
    std::map<std::uint32_t, PlayerId> players;       // runtime unit ID to owner
    std::map<RegionId, std::vector<Cell>> regions;   // census areas
    std::map<RegionId, std::uint32_t> owner_units;   // optional control points
};
// Accept both placed units and future arrivals. Legacy arrivals are numbered
// by spawn time, explicit IDs survive reordering and gaps from deleted actors.
bool load_bindings_file(const std::filesystem::path& file, const Program& program,
                        const Project& world, WorldBindings& links, std::string& error);
bool trace_world(const std::filesystem::path& rules_file, const Project& project,
                 const std::filesystem::path& replay_file, std::ostream& out, std::string& error);

Inputs sample_world(const Snapshot& snapshot, const WorldBindings& links,
                    std::optional<std::uint8_t> interval_feeds = {});
// After Session::step, pass the feed bits sampled before that interval.
// Reject duplicate or skipped ticks. Never mutate the game simulation.
std::vector<Effect> step_world(Engine& objectives, const Snapshot& completed,
                               const WorldBindings& links, std::uint8_t interval_feeds);

} // namespace sy::rules
