#pragma once

#include "strategy.hpp"
#include <windows.h>

namespace sy::strategy {

void show_strategy_lab(HWND owner);
int run_strategy_window(const Definition& definition);

} // namespace sy::strategy
