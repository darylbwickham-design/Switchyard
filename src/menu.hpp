#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sy {

// All layout coordinates refer to the same design canvas, including mouse hits.
inline constexpr int menu_width = 960, menu_height = 540;
inline constexpr int max_menu_screens = 32, max_menu_items = 128;
enum class MenuAction { none, single_player, host, join, resume, settings, credits, quit, navigate, return_main };
enum class MenuType { title, text, button };
enum class MenuRole { generic, entry, pause, debrief };

struct MenuItem {
    MenuType type{MenuType::button};
    std::string text;
    int x{60}, y{80}, width{240}, height{48}, font_size{20};
    std::uint32_t ink{0xe8f2ef}, fill{0x234658}; // RRGGBB
    MenuAction action{MenuAction::none};
    int target{}; // zero-based destination for Navigate
    friend bool operator==(const MenuItem&, const MenuItem&) = default;
};
struct MenuScreen {
    std::string name;
    std::uint32_t background{0x0c1923};
    std::vector<MenuItem> items; // back to front, also keyboard focus order
    MenuRole role{MenuRole::generic};
    friend bool operator==(const MenuScreen&, const MenuScreen&) = default;
};
struct MenuText {
    std::string_view game_title;
    std::string_view mission_status;
    std::string_view mission_clock;
};
struct MenuDocument {
    std::vector<MenuScreen> screens; // first screen is the entry point
    friend bool operator==(const MenuDocument&, const MenuDocument&) = default;
};

MenuDocument default_menu(std::string title);
bool validate_menu(const MenuDocument&, std::string& error);
bool can_start_game(const MenuDocument&);
bool load_menu(const std::filesystem::path&, MenuDocument&, std::string& error);
bool save_menu(const std::filesystem::path&, const MenuDocument&, std::string& error);
MenuAction activate_menu(const MenuDocument&, int& screen, int item, bool can_continue);
int menu_hit(const MenuScreen&, int x, int y, bool buttons_only);
int menu_screen_for(const MenuDocument&, MenuRole);
MenuDocument bind_menu(const MenuDocument&, const MenuText&);

} // namespace sy
