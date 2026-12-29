#include "app_win.hpp"

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
#ifdef SWITCHYARD_PLAYER
    return sy::run_desktop(instance, show, true);
#else
    return sy::run_desktop(instance, show, false);
#endif
}
