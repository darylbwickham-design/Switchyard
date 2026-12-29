#include "campaign.hpp"
#include "publish_win.hpp"

#include "content.hpp"
#include "look.hpp"
#include "menu.hpp"
#include "rule_workbench.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <locale>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__linux__)
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#endif

namespace sy {
namespace {
namespace fs = std::filesystem;
constexpr unsigned max_missions = 64, max_plugins = 16;
constexpr std::uint32_t max_player = 2'000'000'000;
constexpr std::streamoff max_document = 2 * 1024 * 1024;

template<class Operation>
bool attempt(std::string& error, Operation action) {
    error.clear();
    try {
        action();
        return true;
    } catch (const std::exception& problem) {
        error = problem.what();
        return false;
    }
}

void require(bool ok, const std::string& message) {
    if (!ok) throw std::invalid_argument(message);
}

std::string utf8(const fs::path& path) {
    const auto bytes = path.generic_u8string();
    return {bytes.begin(), bytes.end()};
}

std::string lower_ascii(std::string value) {
    for (auto& c : value) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
    return value;
}

// Windows treats these names as devices even when a suffix such as
// ".syprogress" is added. It also accepts superscripts for port numbers.
bool device_name(std::string_view name) {
    auto base = lower_ascii(std::string(name.substr(0, name.find('.'))));
    while (!base.empty() && base.back() == ' ') base.pop_back();
    if (base == "con" || base == "nul" || base == "aux" || base == "prn" ||
        base == "conin$" || base == "conout$") return true;
    if (!base.starts_with("com") && !base.starts_with("lpt")) return false;
    const auto suffix = std::string_view(base).substr(3);
    return (suffix.size() == 1 && suffix[0] >= '0' && suffix[0] <= '9') ||
           suffix == "\xc2\xb9" || suffix == "\xc2\xb2" || suffix == "\xc2\xb3";
}

bool identifier(std::string_view id) {
    return !id.empty() && id.size() <= 64 && id != "." && id != ".." &&
        std::all_of(id.begin(), id.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                   (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
        });
}

// Reject malformed UTF-8 before converting text to native paths. Briefings
// may contain line breaks. Names and paths must be a single line.
bool valid_text(std::string_view s, std::size_t limit, bool multiline = false) {
    if (s.size() > limit || (!multiline && s.find_first_not_of(' ') == s.npos)) return false;
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = s[i++];
        if (multiline && (c == '\n' || c == '\t' || c == '\r')) continue;
        if (c < 32 || c == 127) return false;
        if (c < 128) continue;
        if (c < 0xc2 || c > 0xf4) return false;
        const auto count = c < 0xe0 ? 1u : c < 0xf0 ? 2u : 3u;
        if (i + count > s.size()) return false;
        const unsigned char next = s[i];
        if ((c == 0xc2 && next < 0xa0) || (c == 0xe0 && next < 0xa0) ||
            (c == 0xed && next >= 0xa0) || (c == 0xf0 && next < 0x90) ||
            (c == 0xf4 && next > 0x8f)) return false;
        for (unsigned n = 0; n < count; ++n) if ((s[i++] & 0xc0) != 0x80) return false;
    }
    return true;
}

void check_path(const fs::path& path, std::string_view extension) {
    require(valid_text(utf8(path), 2048) && lower_ascii(utf8(path.extension())) == extension,
            "Expected a " + std::string(extension) + " file path up to 2048 UTF-8 bytes.");
}

void check_structure(const Campaign& c) {
    require(identifier(c.id), "Campaign ID needs 1 to 64 letters, digits, dots, underscores or hyphens.");
    require(!device_name(c.id), "The campaign ID is a reserved Windows device name. Choose another checkpoint name.");
    require(valid_text(c.title, 128), "Give the campaign a title of 1 to 128 UTF-8 bytes.");
    require(!c.missions.empty() && c.missions.size() <= max_missions, "Expected 1 to 64 missions.");
    require(c.plugins.size() <= max_plugins, "At most 16 native rule plugins are supported.");
    std::set<std::string> plugin_names;
    for (const auto& plugin : c.plugins) {
        check_path(plugin, ".dll");
        require(plugin_names.insert(lower_ascii(utf8(plugin.lexically_normal()))).second,
                "The same native rule plugin is listed more than once.");
    }
    if (!c.menu.empty()) check_path(c.menu, ".symenu");
    std::set<std::string> ids;
    for (const auto& m : c.missions) {
        require(identifier(m.id), "Mission IDs need 1 to 64 letters, digits, dots, underscores or hyphens.");
        require(ids.insert(m.id).second, "Duplicate mission ID " + m.id + ".");
        require(valid_text(m.title, 128), m.id + " needs a title of 1 to 128 UTF-8 bytes.");
        require(valid_text(m.briefing, 4096, true), m.id + " needs a valid briefing up to 4096 UTF-8 bytes.");
        require(m.winning_player > 0 && m.winning_player <= max_player,
                m.id + " needs a positive winning player ID.");
        check_path(m.project, ".syd");
        if (!m.rules.empty()) check_path(m.rules, ".syrules");
        if (!m.bindings.empty()) {
            require(!m.rules.empty(), m.id + " has bindings without a rule program.");
            check_path(m.bindings, ".sybind");
        }
    }
    require(ids.contains(c.entry), "Choose an existing mission as the campaign entry.");
    for (const auto& m : c.missions) {
        require(m.on_win.empty() || ids.contains(m.on_win), m.id + " has a missing victory destination.");
        require(m.on_loss.empty() || ids.contains(m.on_loss), m.id + " has a missing defeat destination.");
    }
}

class Reader {
    std::istringstream in_;
    void expect(const char* label) {
        std::string token;
        require((in_ >> token) && token == label, std::string("Expected campaign field ") + label + ".");
    }
    std::string field(const char* label) {
        expect(label);
        std::string text;
        in_ >> std::ws;
        require(in_.peek() == '"' && (in_ >> std::quoted(text)), std::string("Expected quoted ") + label + ".");
        return text;
    }
    fs::path path(const char* label) {
        const auto value = field(label);
        if (value.empty()) return {};
        require(valid_text(value, 2048), "Invalid UTF-8 campaign path.");
        return fs::path(std::u8string(value.begin(), value.end()));
    }
    unsigned number(const char* label, unsigned limit) {
        expect(label);
        std::string text;
        in_ >> text;
        unsigned value{};
        const auto end = text.data() + text.size();
        const auto parsed = std::from_chars(text.data(), end, value);
        require(parsed.ec == std::errc{} && parsed.ptr == end && value <= limit,
                std::string("Invalid campaign field ") + label + ".");
        return value;
    }
public:
    explicit Reader(std::string input) : in_(std::move(input)) { in_.imbue(std::locale::classic()); }
    Campaign read() {
        expect("SWITCHYARD-CAMPAIGN");
        expect("1");
        Campaign c;
        c.id = field("id");
        c.title = field("title");
        c.entry = field("entry");
        c.menu = path("menu");
        const auto plugins = number("plugins", max_plugins);
        for (unsigned i = 0; i < plugins; ++i) c.plugins.push_back(path("plugin"));
        const auto missions = number("missions", max_missions);
        for (unsigned i = 0; i < missions; ++i) {
            auto& m = c.missions.emplace_back();
            m.id = field("mission");
            m.title = field("title");
            m.briefing = field("briefing");
            m.project = path("project");
            m.rules = path("rules");
            m.bindings = path("bindings");
            m.winning_player = number("winning_player", max_player);
            m.on_win = field("on_win");
            m.on_loss = field("on_loss");
        }
        expect("end");
        require((in_ >> std::ws).eof(), "Unexpected data after the campaign end marker.");
        check_structure(c);
        return c;
    }
};

Campaign read_document(const fs::path& file) {
    std::ifstream in(file, std::ios::binary | std::ios::ate);
    require(in.good(), "Cannot open campaign manifest.");
    const std::streamoff length = in.tellg();
    require(length > 0 && length <= max_document, "Expected a campaign manifest up to 2 MiB.");
    std::string bytes(static_cast<std::size_t>(length), '\0');
    in.seekg(0);
    require(in.read(bytes.data(), length).good(), "Incomplete campaign manifest.");
    require(bytes.find('\0') == bytes.npos, "Unexpected binary campaign data.");
    if (bytes.starts_with("\xef\xbb\xbf")) bytes.erase(0, 3);
    return Reader(std::move(bytes)).read();
}

void write_document(const Campaign& c, const fs::path& file) {
    std::ofstream out(file, std::ios::binary);
    out.imbue(std::locale::classic());
    out << "SWITCHYARD-CAMPAIGN 1\nid " << std::quoted(c.id)
        << "\ntitle " << std::quoted(c.title) << "\nentry " << std::quoted(c.entry)
        << "\nmenu " << std::quoted(utf8(c.menu)) << "\nplugins " << c.plugins.size() << '\n';
    for (const auto& plugin : c.plugins) out << "plugin " << std::quoted(utf8(plugin)) << '\n';
    out << "missions " << c.missions.size() << '\n';
    for (const auto& m : c.missions) {
        out << "mission " << std::quoted(m.id) << "\ntitle " << std::quoted(m.title)
            << "\nbriefing " << std::quoted(m.briefing) << "\nproject " << std::quoted(utf8(m.project))
            << "\nrules " << std::quoted(utf8(m.rules)) << "\nbindings " << std::quoted(utf8(m.bindings))
            << "\nwinning_player " << m.winning_player << "\non_win " << std::quoted(m.on_win)
            << "\non_loss " << std::quoted(m.on_loss) << '\n';
    }
    out << "end\n";
    out.close();
    require(out.good(), "Could not write the campaign manifest.");
    require(read_document(file) == c, "The saved campaign did not match its source.");
}

void check_binary(const fs::path& file) {
    require(fs::is_regular_file(file) && fs::file_size(file) <= 256u * 1024 * 1024,
            "Expected an executable file up to 256 MiB. " + utf8(file));
    // A basic file-type check, never a trust or ABI decision. Do not run
    // code from a campaign merely to open, validate, or copy its manifest.
    std::ifstream input(file, std::ios::binary);
    require(input.get() == 'M' && input.get() == 'Z', "Expected a Windows executable. " + utf8(file));
}

bool link_or_reparse(const fs::path& file) {
#ifdef _WIN32
    const auto attributes = GetFileAttributesW(file.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    return fs::is_symlink(fs::symlink_status(file));
#endif
}

void check_relative(const fs::path& path) {
    require(!path.empty() && !path.has_root_path(), "A packaged path must be relative.");
    for (const auto& part : path) {
        const auto name = utf8(part);
        require(!name.empty() && name.back() != '.' && name.back() != ' ' &&
                name.find_first_of("\\/:*?\"<>|") == name.npos, "Invalid packaged path segment.");
        require(!device_name(name), "A packaged path cannot name a reserved device.");
    }
}

fs::path resolve(const fs::path& root, const fs::path& path, bool packaged, bool optional = false) {
    if (packaged) {
        check_relative(path);
        fs::path checked = root;
        for (const auto& part : path) {
            checked /= part;
            require(!link_or_reparse(checked), "Links are not supported in a campaign package.");
        }
    }
    const auto file = root / path;
    if (optional && !fs::exists(file)) return {};
    require(fs::is_regular_file(file), "Missing campaign file " + utf8(path) + ".");
    if (packaged) {
        const auto relative = fs::canonical(file).lexically_relative(fs::canonical(root));
        require(!relative.empty() && *relative.begin() != "..", "Campaign asset escapes the package.");
    }
    return file;
}

struct Plan {
    Campaign campaign;
    std::vector<std::pair<fs::path, fs::path>> copies; // source and package-relative destination
};

Plan collect(const Campaign& c, const fs::path& source_root, bool packaged) {
    check_structure(c);
    const auto root = source_root.empty() ? fs::current_path() : fs::absolute(source_root);
    Plan plan{c, {}};
    std::string error;
    if (!c.menu.empty()) {
        const auto file = resolve(root, c.menu, packaged);
        MenuDocument menu;
        if (!load_menu(file, menu, error)) throw std::invalid_argument("Campaign menu. " + error);
        require(can_start_game(menu), "Connect the campaign entry screen to a Single player button.");
        plan.campaign.menu = "campaign.symenu";
        plan.copies.emplace_back(file, plan.campaign.menu);
    }
    std::set<fs::path> modules;
    for (std::size_t i = 0; i < c.plugins.size(); ++i) {
        const auto file = resolve(root, c.plugins[i], packaged);
        require(modules.insert(fs::canonical(file)).second, "Duplicate native rule plugin file.");
        check_binary(file);
        auto& target = plan.campaign.plugins[i];
        target = fs::path("plugins") / (std::to_string(i + 1) + ".dll");
        plan.copies.emplace_back(file, target);
    }
    for (std::size_t i = 0; i < c.missions.size(); ++i) {
        const auto& source = c.missions[i];
        auto& dest = plan.campaign.missions[i];
        const auto target = [i](const char* extension) {
            return fs::path("missions") / (std::to_string(i + 1) + extension);
        };
        const auto asset = [&](const fs::path& path, const char* extension, bool optional = false) {
            const auto file = resolve(root, path, packaged, optional);
            if (!file.empty()) plan.copies.emplace_back(file, target(extension));
            return file;
        };
        const auto companion = [&](const char* extension) {
            auto path = source.project;
            return asset(path.replace_extension(extension), extension, true);
        };
        try {
            Project project;
            if (!load_project(asset(source.project, ".syd"), project, error))
                throw std::invalid_argument(error);
            dest.project = target(".syd");
            if (const auto file = companion(".symenu"); !file.empty()) {
                MenuDocument menu;
                if (!load_menu(file, menu, error)) throw std::invalid_argument("Menu. " + error);
                if (c.menu.empty() && source.id == c.entry)
                    require(can_start_game(menu), "The opening mission menu needs a reachable Single player button.");
            }
            if (const auto file = companion(".sysprites"); !file.empty()) {
                SpriteBank sprites;
                if (!load_sprites(file, sprites, error)) throw std::invalid_argument("Sprites. " + error);
            }
            if (const auto file = companion(".sylook"); !file.empty()) {
                SceneLook look;
                if (!load_look(file, look, error)) throw std::invalid_argument("Look. " + error);
            }
            if (source.rules.empty()) continue;
            require(!project.skirmish && !project.scene, "Skirmishes use headquarters victory. Remove the external rule program.");
            require(!project.mission, "Choose visual mission triggers or campaign rules for this map.");
            rules::Program program;
            if (!rules::load_program_file(asset(source.rules, ".syrules"), program, error))
                throw std::invalid_argument("Rules. " + error);
            dest.rules = target(".syrules");
            require(program.players.contains({source.winning_player}),
                    "The winning player must be declared in the authored rules.");
            rules::WorldBindings links;
            if (!source.bindings.empty()) {
                if (!rules::load_bindings_file(asset(source.bindings, ".sybind"), program, project, links, error))
                    throw std::invalid_argument("Bindings. " + error);
                dest.bindings = target(".sybind");
            }
            bool terminal = false;
            for (const auto& milestone : program.milestones) {
                for (const auto& action : milestone.actions)
                    if (std::holds_alternative<rules::Finish>(action)) terminal = true;
                for (const auto& condition : milestone.all) {
                    if (std::holds_alternative<rules::External>(condition))
                        require(!c.plugins.empty(), "External predicates require an explicitly listed rule DLL.");
                    if (const auto* test = std::get_if<rules::Destroyed>(&condition))
                        require(links.entities.contains(test->entity), "Bind the entity in the destruction condition.");
                    if (const auto* test = std::get_if<rules::Occupancy>(&condition))
                        require(links.regions.contains(test->region), "Bind cells in the occupancy region.");
                }
            }
            require(terminal, "Campaign rules need a finish action.");
        } catch (const std::exception& e) {
            throw std::invalid_argument("Mission " + source.id + ". " + e.what());
        }
    }
    return plan;
}

// A fresh sibling directory keeps the final move on the same volume.
// Only known outputs reserved by this operation are eligible for cleanup.
struct Stage {
    fs::path dir;
    std::vector<fs::path> files;
    explicit Stage(const fs::path& target) {
        require(!target.filename().empty() && target.filename() != "." && target.filename() != "..",
                "Choose a file or folder name.");
        const auto parent = target.parent_path();
        if (!parent.empty()) fs::create_directories(parent);
        for (int i = 0; i < 128; ++i) {
            auto path = parent / (".sy-camp-" + std::to_string(i));
            if (path == target) continue;
            std::error_code ec;
            if (fs::create_directory(path, ec)) {
                dir = std::move(path);
                return;
            }
            if (ec && ec != std::errc::file_exists) break;
        }
        throw std::runtime_error("Cannot allocate a campaign staging folder.");
    }
    fs::path reserve(const fs::path& relative) {
        auto output = dir / relative;
        files.push_back(output);
        return output;
    }
    void copy(const fs::path& from, const fs::path& relative) {
        require(fs::copy_file(from, reserve(relative)), "Failed to stage " + utf8(relative));
    }
    void publish(const fs::path& dest) {
#ifdef _WIN32
        if (auto ec=detail::publish_new(dir,dest))
            throw std::system_error(ec,
                                    "Could not publish campaign");
#elif defined(__linux__) && defined(RENAME_NOREPLACE)
        if (renameat2(AT_FDCWD, dir.c_str(), AT_FDCWD, dest.c_str(), RENAME_NOREPLACE))
            throw std::system_error(errno, std::generic_category(), "Could not publish campaign");
#else
        require(!fs::exists(dest), "The release destination is no longer free.");
        fs::rename(dir, dest);
#endif
        dir.clear();
    }
    ~Stage() {
        if (dir.empty()) return;
        std::error_code ec;
        for (auto it = files.rbegin(); it != files.rend(); ++it) fs::remove(*it, ec);
        fs::remove(dir, ec);
    }
};

} // namespace

bool validate_campaign(const Campaign& campaign, std::string& error) {
    return attempt(error, [&] { check_structure(campaign); });
}

bool validate_campaign_files(const Campaign& c, const fs::path& root, std::string& error, bool packaged) {
    return attempt(error, [&] { collect(c, root, packaged); });
}

bool load_campaign(const fs::path& file, Campaign& campaign, std::string& error, bool packaged) {
    return attempt(error, [&] {
        if (packaged) require(!link_or_reparse(file), "The campaign manifest cannot be a link.");
        auto checked = read_document(file);
        if (packaged) collect(checked, file.parent_path(), true);
        campaign = std::move(checked);
    });
}

bool save_campaign(const Campaign& campaign, const fs::path& file, std::string& error) {
    return attempt(error, [&] {
        check_structure(campaign);
        Stage stage(file);
        const auto temp = stage.reserve("campaign.sycampaign");
        write_document(campaign, temp);
        fs::rename(temp, file);
    });
}

bool export_campaign(const Campaign& campaign, const fs::path& source_root,
                     const fs::path& player, const fs::path& destination, std::string& error) {
    return attempt(error, [&] {
        require(!fs::exists(destination), "Choose a new campaign output folder.");
        check_binary(player);
        const auto plan = collect(campaign, source_root, false);
        Stage stage(destination);
        stage.copy(player, "Game.exe");
        check_binary(stage.dir / "Game.exe");
        fs::create_directory(stage.reserve("missions"));
        if (!plan.campaign.plugins.empty()) fs::create_directory(stage.reserve("plugins"));
        for (const auto& [source, relative] : plan.copies) stage.copy(source, relative);
        write_document(plan.campaign, stage.reserve("campaign.sycampaign"));
        collect(plan.campaign, stage.dir, true);
        std::ofstream out(stage.reserve("Play.txt"), std::ios::binary);
        out << campaign.title << "\r\n\r\n"
            << "Keep the whole folder together and open Game.exe on Windows x64.\r\n"
            << "The campaign starts from campaign.sycampaign. Each mission has its own briefing.\r\n";
        if (!campaign.plugins.empty())
            out << "\r\nThis package includes native rule plugins. They run with the game's privileges.\r\n"
                << "Only run a campaign and its plugins if you trust the publisher.\r\n";
        out.close();
        require(out.good(), "Could not write campaign play instructions.");
        stage.publish(destination);
    });
}

} // namespace sy
