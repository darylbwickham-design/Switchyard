#pragma once
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <chrono>
#include <filesystem>
#include <system_error>
#include <thread>

namespace sy::detail {
// A newly copied executable can still be held by the OS scanner. Never
// overwrite another export if a competing publisher claims this name first.
inline std::error_code publish_new(const std::filesystem::path& from, const std::filesystem::path& to) {
    using namespace std::chrono_literals;
    for (auto delay = 10ms;; delay *= 2) {
        if (MoveFileW(from.c_str(), to.c_str())) return {};
        const auto reason = GetLastError();
        if (delay > 320ms || (reason != ERROR_ACCESS_DENIED && reason != ERROR_SHARING_VIOLATION &&
                             reason != ERROR_LOCK_VIOLATION))
            return {static_cast<int>(reason), std::system_category()};
        std::this_thread::sleep_for(delay);
    }
}
} // namespace sy::detail
#endif
