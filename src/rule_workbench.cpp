#include "rule_workbench.hpp"
#include "sim.hpp"

#include <algorithm>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>

namespace sy::rules {
namespace {

namespace fs = std::filesystem;
constexpr std::size_t max_bytes = 1024 * 1024;
constexpr std::size_t history_depth = 32;

void check(bool ok, std::string_view message) {
    if (!ok) throw std::invalid_argument(std::string(message));
}

template<class Operation> bool attempt(std::string& error, Operation work) {
    error.clear();
    try {
        work();
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

std::string read_text(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    check(in.good(), "Could not open the source file.");
    const std::streamoff length = in.tellg();
    check(length > 0 && length <= static_cast<std::streamoff>(max_bytes),
          "Expected a nonempty source file of at most 1 MiB.");
    std::string text(static_cast<std::size_t>(length), '\0');
    in.seekg(0);
    check(in.read(text.data(), length).good(), "Could not read the entire source file.");
    check(text.find('\0') == text.npos, "Expected UTF-8 text. Found embedded binary data.");
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    return text;
}

// Syntax errors already carry a line. Resolve validation errors such as
// "Rule 4 ... unknown condition" to the corresponding rule declaration.
Program compile_text(std::string_view source) {
    try {
        return parse(source);
    } catch (const std::invalid_argument& problem) {
        std::istringstream description(problem.what());
        std::string word;
        int id{};
        if (!(description >> word >> id) || word != "Rule") throw;
        std::istringstream lines{std::string(source)};
        std::string line;
        int number = 0, match = 0;
        while (std::getline(lines, line)) {
            ++number;
            std::istringstream fields(line);
            int candidate{};
            if ((fields >> word >> candidate) && word == "rule" && candidate == id)
                match = number;
        }
        if (!match) throw;
        throw std::invalid_argument("Line " + std::to_string(match) + " " + problem.what());
    }
}

// Use a fresh sibling directory. Only remove files made by this operation.
struct Stage {
    fs::path dir;
    std::vector<fs::path> files;
    explicit Stage(const fs::path& destination) {
        check(!destination.filename().empty() && destination.filename() != "." &&
              destination.filename() != "..", "Choose a file or folder name.");
        const auto parent = destination.parent_path();
        if (!parent.empty()) fs::create_directories(parent);
        for (int i = 0; i < 128; ++i) {
            auto candidate = parent / (".sy-rules-stage-" + std::to_string(i));
            if (candidate != destination && fs::create_directory(candidate)) {
                dir = std::move(candidate);
                return;
            }
        }
        throw std::runtime_error("No staging directory available.");
    }
    void put(const char* name, std::string_view text) {
        const auto file = dir / name;
        files.push_back(file);
        std::ofstream out(file, std::ios::binary);
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        check(out.good() && read_text(file) == text, "Could not verify the staged file.");
    }
    ~Stage() {
        if (dir.empty()) return;
        std::error_code ignored;
        for (const auto& file : files) fs::remove(file, ignored);
        fs::remove(dir, ignored);
    }
};

void store_source(const fs::path& file, std::string_view source) {
    Stage stage(file);
    stage.put("source.tmp", source);
    fs::rename(stage.dir / "source.tmp", file);
}

void remember(std::vector<std::string>& stack, std::string text) {
    if (stack.size() == history_depth) stack.erase(stack.begin());
    stack.push_back(std::move(text));
}

struct Tape {
    int ticks{};
    std::map<int, Inputs> changes;
};

// Trace file timestamps are elapsed tick boundaries. The command stamped 0
// is present throughout interval [0,1) and can fire a rule at tick 1.
Tape read_trace(std::string text, const Program& p) {
    std::istringstream lines(std::move(text));
    std::string row;
    Tape tape;
    int number = 0, records = 0;
    try {
        while (std::getline(lines, row)) {
            ++number;
            auto first = row.find_first_not_of(" \t\r");
            if (first == row.npos || row[first] == '#') continue;
            check(row.size() <= 256 && records < 16386, "Trace has too many or oversized records.");
            std::istringstream in(row);
            in.imbue(std::locale::classic());
            std::string key;
            if (records == 0) {
                int version{};
                check((in >> key >> version) && key == "SWITCHYARD-TRACE" && version == 1,
                      "Expected SWITCHYARD-TRACE 1.");
            } else if (records == 1) {
                check((in >> key >> tape.ticks) && key == "ticks" &&
                      tape.ticks >= 1 && tape.ticks <= 120000, "Expected ticks between 1 and 120000.");
            } else {
                int at{}, raw{};
                check((in >> at >> key >> raw) && at >= 0 && at < tape.ticks && raw > 0,
                      "Expected an elapsed tick, input type and positive ID.");
                const auto id = static_cast<std::uint32_t>(raw);
                auto& change = tape.changes[at];
                if (key == "signal") {
                    int value{};
                    check((in >> value) && (value == 0 || value == 1) && p.signals.contains({id}),
                          "Use a declared signal and a value of 0 or 1.");
                    check(change.signals.emplace(SignalId{id}, value != 0).second, "Duplicate signal update.");
                } else if (key == "destroy") {
                    check(p.entities.contains({id}) && change.destroyed.insert({id}).second,
                          "Unknown or duplicate destroyed entity.");
                } else if (key == "occupancy" || key == "owner") {
                    int who{};
                    check(p.regions.contains({id}) && (in >> who) && who >= 0,
                          "Expected a declared region and player.");
                    const PlayerId player{static_cast<std::uint32_t>(who)};
                    check((key == "owner" && !who) || p.players.contains(player), "Unknown player.");
                    if (key == "occupancy") {
                        int count{};
                        check((in >> count) && count >= 0 && count <= 1'000'000'000 &&
                              change.occupancy.emplace(std::pair{RegionId{id}, player}, count).second,
                              "Expected a nonnegative, nonduplicate occupancy count.");
                    } else {
                        check(change.owners.emplace(RegionId{id}, player).second, "Duplicate owner update.");
                    }
                } else {
                    throw std::invalid_argument("Expected signal, destroy, owner or occupancy.");
                }
            }
            ++records;
            check(!(in >> key), "Unexpected data after trace entry.");
        }
        check(records >= 2, "Incomplete trace header.");
    } catch (const std::invalid_argument& issue) {
        throw std::invalid_argument("Trace line " + std::to_string(number) + " " + issue.what());
    }
    return tape;
}

struct TraceReport {
    std::ostringstream log;
    std::size_t reports{};

    void emit(const std::vector<Effect>& effects) {
        auto& out = log;
        // Summarize recurring counter updates. Keep state changes readable.
        for (const auto& e : effects) {
            if (std::holds_alternative<AddCounter>(e.action)) continue;
            if (++reports > 512) continue;
            out << "Tick " << e.tick << "  Rule " << e.source.value << "  ";
            if (auto a = std::get_if<SetBlocked>(&e.action))
                out << "Region " << a->region.value << (a->value ? " blocked" : " reopened");
            if (auto a = std::get_if<Claim>(&e.action))
                out << "Region " << a->region.value << " owner " << a->player.value;
            if (auto a = std::get_if<SetSignal>(&e.action))
                out << "Signal " << a->id.value << " = " << a->value;
            if (auto a = std::get_if<SetCounter>(&e.action))
                out << "Counter " << a->id.value << " = " << a->value;
            if (auto a = std::get_if<Finish>(&e.action))
                out << "Finish " << a->winner.value;
            out << '\n';
        }
    }

    void finish(const Engine& engine, std::ostream& out) const {
        const auto& s = engine.state();
        out << log.str();
        if (reports > 512) out << "Omitted " << reports - 512 << " additional events\n";
        for (const auto& m : engine.program().milestones)
            out << "Rule " << m.id.value << "  " << m.label << "  fired " << s.progress.at(m.id).firings << '\n';
        for (auto [id, value] : s.counters) out << "Counter " << id.value << " = " << value << '\n';
        out << "Final tick " << s.tick;
        if (!s.completion) out << "  Still playing";
        else if (!s.completion->winner.value) out << "  Draw";
        else out << "  Winner " << s.completion->winner.value;
        out << '\n';
        check(out.good(), "Could not write the trace report.");
    }
};

void run_trace(Engine& engine, const Tape& tape, std::ostream& out) {
    Inputs input;
    TraceReport report;
    const auto& s = engine.state();
    while (!s.completion && s.tick < tape.ticks) {
        if (const auto at = tape.changes.find(s.tick); at != tape.changes.end()) {
            const auto& delta = at->second;
            input.signals = delta.signals;
            input.destroyed = delta.destroyed;
            input.owners = delta.owners;
            for (auto [key, count] : delta.occupancy) {
                if (count) input.occupancy[key] = count;
                else input.occupancy.erase(key);
            }
        }
        report.emit(engine.step(input));
        input.signals.clear();
        input.destroyed.clear();
        input.owners.clear();
    }
    report.finish(engine, out);
}

} // namespace

bool load_program_file(const fs::path& file, Program& program, std::string& error) {
    return attempt(error, [&] { program = compile_text(read_text(file)); });
}

bool save_program_file(const fs::path& file, const Program& program, std::string& error) {
    return attempt(error, [&] { store_source(file, serialize(program)); });
}

bool write_examples(const fs::path& folder, std::string& error) {
    return attempt(error, [&] {
        check(!fs::exists(folder), "Choose a new output folder. Existing examples were left intact.");
        Stage stage(folder);
        stage.put("extraction.syrules", examples::extraction());
        stage.put("extraction.sybind", R"(SWITCHYARD-BINDINGS 1
# Signal ID to feed mask. Objective entity to unit ID.
feed 1 1
feed 2 2
entity 1 1
)");
        stage.put("extraction.sytrace", R"(SWITCHYARD-TRACE 1
ticks 10800
# At 60 s disconnect the pump. Power is restored at 95 s.
1200 signal 2 0
1900 signal 2 1
)");
        stage.put("territory.syrules", examples::territory());
        stage.put("territory.sybind", R"(SWITCHYARD-BINDINGS 1
# Unit IDs to player IDs. Occupancy of the relay cells decides control.
unit 6 2
unit 8 1
cell 1 20 12
cell 1 24 9
)");
        stage.put("territory.sytrace", R"(SWITCHYARD-TRACE 1
ticks 1800
# Amber captures. Blue contests after two points, then seizes the region.
0 occupancy 1 1 4
80 occupancy 1 2 1
140 occupancy 1 1 0
)");
        fs::rename(stage.dir, folder);
        stage.dir.clear();
    });
}

bool trace_program(const fs::path& file, std::ostream& out, std::string& error) {
    auto trace = file;
    trace.replace_extension(".sytrace");
    return trace_program(file, trace, out, error);
}

bool trace_program(const fs::path& file, const fs::path& trace, std::ostream& out, std::string& error) {
    return attempt(error, [&] {
        Engine engine(compile_text(read_text(file)));
        check(fs::exists(trace), "Missing .sytrace input file. Supply a trace alongside the rules.");
        const auto tape = read_trace(read_text(trace), engine.program());
        run_trace(engine, tape, out);
    });
}

Workbench::Workbench(std::string_view source)
    : source_(source), saved_(source), program_(compile_text(source)) {}

bool Workbench::open(const fs::path& file, std::string& error) {
    return attempt(error, [&] { *this = Workbench(read_text(file)); });
}

bool Workbench::save(const fs::path& file, std::string& error) {
    return attempt(error, [&] {
        store_source(file, source_);
        saved_ = source_;
    });
}

bool Workbench::apply(std::string_view text, std::string& error) {
    return attempt(error, [&] {
        if (text == source_) return;
        auto next = compile_text(text);
        std::string copy(text);
        remember(undo_, std::move(source_));
        source_ = std::move(copy);
        program_ = std::move(next);
        redo_.clear();
    });
}

bool Workbench::undo() {
    if (undo_.empty()) return false;
    auto next = compile_text(undo_.back());
    remember(redo_, std::move(source_));
    source_ = std::move(undo_.back());
    undo_.pop_back();
    program_ = std::move(next);
    return true;
}

bool Workbench::redo() {
    if (redo_.empty()) return false;
    auto next = compile_text(redo_.back());
    remember(undo_, std::move(source_));
    source_ = std::move(redo_.back());
    redo_.pop_back();
    program_ = std::move(next);
    return true;
}

Engine& Workbench::play() { return preview_.emplace(program_); }

bool load_bindings_file(const fs::path& file, const Program& program,
                        const Project& world, WorldBindings& links, std::string& error) {
    int n = 0;
    const bool loaded = attempt(error, [&] {
        check(fs::exists(file), "Missing .sybind file alongside the rules.");
        std::istringstream lines(read_text(file));
        std::string row;
        WorldBindings next;
        std::set<std::uint32_t> units;
        for (const auto& p : world.placements)
            check(p.id && units.insert(p.id).second, "Missing or duplicate placement ID.");
        for (std::size_t i = 0; i < world.waves.size(); ++i) {
            const auto id = wave_id(world, i);
            check(id && units.insert(id).second, "Missing or duplicate reinforcement ID.");
        }
        bool header = false;
        std::size_t records = 0;
        while (std::getline(lines, row)) {
            ++n;
            const auto first = row.find_first_not_of(" \t\r");
            if (first == row.npos || row[first] == '#') continue;
            check(row.size() <= 256 && ++records <= 16385, "Too many or oversized bindings.");
            std::istringstream in(row);
            in.imbue(std::locale::classic());
            std::string key;
            int raw{};
            check(bool(in >> key >> raw) && raw > 0, "Expected binding type and positive ID.");
            const auto id = static_cast<std::uint32_t>(raw);
            if (!header) {
                check(key == "SWITCHYARD-BINDINGS" && id == 1, "Expected SWITCHYARD-BINDINGS 1.");
                header = true;
            } else if (key == "cell") {
                Cell cell;
                check(program.regions.contains({id}) && (in >> cell.x >> cell.y) && world.contains(cell),
                      "Expected cell <region> <x> <y> inside the map.");
                auto& cells = next.regions[{id}];
                check(std::find(cells.begin(), cells.end(), cell) == cells.end(), "Duplicate region cell.");
                cells.push_back(cell);
            } else {
                int second{};
                check(bool(in >> second) && second > 0, "Expected a positive binding value.");
                const auto value = static_cast<std::uint32_t>(second);
                if (key == "feed") {
                    check(program.signals.contains({id}) && value <= 7 &&
                          next.feed_masks.emplace(SignalId{id}, static_cast<std::uint8_t>(value)).second,
                          "Expected feed <signal> <mask 1-7> once per signal.");
                } else if (key == "entity") {
                    check(units.contains(value), "Unknown or deleted actor " + std::to_string(value) + ".");
                    check(program.entities.contains({id}) &&
                          next.entities.emplace(EntityId{id}, value).second,
                          "Expected entity <objective entity> <unit ID> once per declared entity.");
                } else if (key == "unit") {
                    check(units.contains(id), "Unknown or deleted actor " + std::to_string(id) + ".");
                    check(program.players.contains({value}) &&
                          next.players.emplace(id, PlayerId{value}).second,
                          "Expected unit <unit ID> <player> once per unit.");
                } else if (key == "owner") {
                    check(units.contains(value), "Unknown or deleted actor " + std::to_string(value) + ".");
                    check(program.regions.contains({id}) &&
                          next.owner_units.emplace(RegionId{id}, value).second,
                          "Expected owner <region> <unit ID> once per region.");
                } else {
                    throw std::invalid_argument("Expected feed, entity, unit, cell or owner.");
                }
            }
            check(!(in >> key), "Unexpected trailing binding data.");
        }
        check(header, "Missing bindings header.");
        for (const auto& [region, unit] : next.owner_units)
            check(next.players.contains(unit), "Bind the player for each owner unit.");
        links = std::move(next);
    });
    if (!loaded && n) error = "Binding line " + std::to_string(n) + " " + error;
    return loaded;
}

Inputs sample_world(const Snapshot& snapshot, const WorldBindings& links,
                    std::optional<std::uint8_t> interval_feeds) {
    Inputs input;
    const auto feeds = interval_feeds.value_or(snapshot.feeds);
    for (auto [id, mask] : links.feed_masks) {
        check(mask != 0, "A signal cannot use an empty power mask.");
        input.signals[id] = (feeds & mask) == mask;
    }
    std::map<std::uint32_t, const Unit*> units;
    for (const auto& unit : snapshot.units) {
        units.emplace(unit.id, &unit);
        const auto owner = links.players.find(unit.id);
        if (unit.hp <= 0 || owner == links.players.end()) continue;
        for (const auto& [id, cells] : links.regions)
            if (std::find(cells.begin(), cells.end(), unit.cell) != cells.end())
                ++input.occupancy[{id, owner->second}];
    }
    for (auto [id, unit] : links.entities) {
        const auto found = units.find(unit);
        if (found != units.end() && found->second->hp <= 0) input.destroyed.insert(id);
    }
    for (auto [id, unit] : links.owner_units) {
        const auto found = units.find(unit);
        const auto player = links.players.find(unit);
        input.owners[id] = found != units.end() && found->second->hp > 0 && player != links.players.end()
            ? player->second : PlayerId{};
    }
    return input;
}

std::vector<Effect> step_world(Engine& objectives, const Snapshot& completed,
                               const WorldBindings& links, std::uint8_t interval_feeds) {
    if (objectives.state().completion) return {};
    check(completed.tick == objectives.state().tick + 1, "Skipped or repeated world tick.");
    return objectives.step(sample_world(completed, links, interval_feeds));
}

bool trace_world(const fs::path& rules_file, const Project& project,
                 const fs::path& replay_file, std::ostream& out, std::string& error) {
    return attempt(error, [&] {
        Engine objectives(compile_text(read_text(rules_file)));
        auto binding_file = rules_file;
        binding_file.replace_extension(".sybind");
        WorldBindings links;
        std::string problem;
        if (!load_bindings_file(binding_file, objectives.program(), project, links, problem))
            throw std::invalid_argument(problem);
        Session world(project);
        Replay tape;
        if (!world.read_replay(replay_file, tape, problem)) throw std::invalid_argument(problem);
        TraceReport report;
        std::size_t next = 0;
        const auto& frame = world.snapshot();
        for (;;) {
            while (next < tape.inputs.size() && tape.inputs[next].tick == frame.tick)
                check(world.apply(tape.inputs[next++]), "A recorded world order was rejected.");
            if (frame.tick == tape.end_tick) break;
            check(frame.outcome == Outcome::playing, "World ended before the expected replay tick.");
            const auto feeds = frame.feeds;
            world.step();
            report.emit(step_world(objectives, frame, links, feeds));
        }
        check(world.state_checksum() == tape.expected_checksum, "Recorded world checksum mismatch.");
        out << "Verified world replay at tick " << frame.tick << '\n';
        report.finish(objectives, out);
    });
}

} // namespace sy::rules
