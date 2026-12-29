#pragma once

#include "model.hpp"

#include <atomic>
#include <thread>

namespace sy {

// Called from the desktop thread. The worker owns COM, the audio device,
// all source voices and their immutable sample buffers.
class GameAudio {
public:
    GameAudio() noexcept;
    ~GameAudio();
    GameAudio(const GameAudio&) = delete;
    GameAudio& operator=(const GameAudio&) = delete;

    void play(EventKind kind) noexcept;
    void set_enabled(bool on) noexcept;
    bool enabled() const noexcept { return enabled_; }

private:
    bool enabled_{true};
    std::atomic<unsigned> requests_{};
    std::thread worker_;
};

} // namespace sy
