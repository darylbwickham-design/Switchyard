#pragma once

#include <windows.h>
#include <filesystem>

namespace sy {
void show_rule_workbench(HWND owner);
bool edit_rule_program(HWND owner, std::filesystem::path& file);
}
