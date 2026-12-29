#include "audio_win.hpp"

#include <windows.h>
#include <xaudio2.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace sy {
namespace {
constexpr unsigned rate = 24'000;
constexpr unsigned count = static_cast<unsigned>(EventKind::outcome) + 1;
constexpr unsigned silence = 1u << 30;
constexpr unsigned quit = 1u << 31;
static_assert(count == 8, "Update the cue durations when adding a new event.");
constexpr unsigned duration_ms[count]{100, 165, 680, 580, 450, 175, 620, 820};
using Clip = std::vector<std::int16_t>;

// Render the effects once. The noise filter and resonances are cosmetic
// and have no connection to the simulation's clock or random state.
Clip render(unsigned index) {
    Clip pcm(rate * duration_ms[index] / 1000u);
    std::uint32_t seed = 5897u + index;
    double air = 0, body = 0;
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        const double sec = static_cast<double>(i) / rate;
        const double t = static_cast<double>(i) / static_cast<double>(pcm.size());
        const auto resonance = [sec](double hz) { return std::sin(2 * std::numbers::pi * hz * sec); };
        seed = seed * 1664525u + 1013904223u;
        const double noise = double(seed >> 8) / 8388608.0 - 1;
        air += .35 * (noise - air);
        body += .055 * (air - body);
        double s = 0;
        switch (static_cast<EventKind>(index)) {
        case EventKind::transfer_started:
        case EventKind::transfer_ended: {
            // Contactor snap, then the return spring hitting the stop.
            const double strike = std::exp(-140 * sec) +
                                  (sec > .041 ? .6 * std::exp(-150 * (sec - .041)) : 0);
            s = (.82 * noise + .45 * resonance(index == 0 ? 1270 : 715)) * strike;
            break;
        }
        case EventKind::flooded:
            s = (1.5 * body + .31 * air) * std::min(1.0, 12 * t) * (1 - t);
            break;
        case EventKind::drained:
            s = (1.1 * body + .15 * resonance(163 - 45 * t)) * (1 - t) * (.6 + .4 * resonance(13));
            break;
        case EventKind::wave:
            s = (.22 * resonance(56 + 27 * t) + 1.4 * body) * std::sin(t * std::numbers::pi);
            break;
        case EventKind::shot:
            s = .64 * noise * std::exp(-145 * sec) +
                (.48 * resonance(118 - 54 * t) + .9 * air) * std::exp(-28 * sec);
            break;
        case EventKind::destroyed:
            s = .65 * noise * std::exp(-44 * sec) + (2.7 * body + .4 * resonance(75 - 30 * t))
                * std::exp(-6 * sec);
            break;
        case EventKind::outcome:
            // A single raspy steam horn at the bridge deadline.
            s = (.31 * resonance(117) + .21 * resonance(233) + .17 * air) *
                std::min(1.0, 20 * t) * std::min(1.0, 3 * (1 - t));
            break;
        case EventKind::mission_trigger:
        case EventKind::mission_objective:
        case EventKind::mission_message:
        case EventKind::mission_route_finished:
            break;
        }
        const double edge = std::min({1.0, sec * 1400, (1 - t) * 16});
        pcm[i] = static_cast<std::int16_t>(std::clamp(s * edge, -1.0, 1.0) * 28000);
    }
    return pcm;
}

struct Device {
    IXAudio2* engine{};
    IXAudio2MasteringVoice* master{};
    std::array<IXAudio2SourceVoice*, count> voices{};
    std::array<Clip, count> clips;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    bool open() {
        if (FAILED(com) || FAILED(XAudio2Create(&engine)) ||
            FAILED(engine->CreateMasteringVoice(&master))) return false;
        if (FAILED(master->SetVolume(.30f))) return false;
        const WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, rate, 2 * rate, 2, 16, 0};
        for (unsigned i = 0; i < count; ++i) {
            clips[i] = render(i);
            if (FAILED(engine->CreateSourceVoice(&voices[i], &format))) return false;
        }
        return true;
    }

    void process(unsigned requests) const {
        for (unsigned i = 0; i < count; ++i) {
            auto* voice = voices[i];
            if (requests & silence) {
                voice->Stop();
                voice->FlushSourceBuffers();
            }
            if (!(requests & (1u << i))) continue;
            XAUDIO2_VOICE_STATE state{};
            voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
            if (state.BuffersQueued) continue; // Do not stack gunshots at high game speeds.
            XAUDIO2_BUFFER buffer{};
            buffer.Flags = XAUDIO2_END_OF_STREAM;
            buffer.AudioBytes = static_cast<UINT32>(clips[i].size() * sizeof(std::int16_t));
            buffer.pAudioData = reinterpret_cast<const BYTE*>(clips[i].data());
            if (SUCCEEDED(voice->SubmitSourceBuffer(&buffer))) voice->Start();
        }
    }

    ~Device() {
        for (auto* voice : voices) if (voice) voice->DestroyVoice();
        if (master) master->DestroyVoice();
        if (engine) engine->Release();
        if (SUCCEEDED(com)) CoUninitialize();
    }
};
} // namespace

GameAudio::GameAudio() noexcept {
    try {
        worker_ = std::thread([this] {
            try {
                Device device;
                if (!device.open()) return;
                for (;;) {
                    requests_.wait(0);
                    const unsigned requests = requests_.exchange(0);
                    if (requests & quit) return;
                    device.process(requests);
                }
            } catch (...) {
                // Missing audio resources must never prevent a session.
            }
        });
    } catch (...) {
        enabled_ = false;
    }
}

GameAudio::~GameAudio() {
    requests_.store(quit);
    requests_.notify_one();
    if (worker_.joinable()) worker_.join();
}

void GameAudio::play(EventKind kind) noexcept {
    const auto i = static_cast<unsigned>(kind);
    if (!enabled_ || i >= count) return;
    requests_.fetch_or(1u << i);
    requests_.notify_one();
}

void GameAudio::set_enabled(bool on) noexcept {
    enabled_ = on;
    if (!on) {
        requests_.store(silence);
        requests_.notify_one();
    }
}

} // namespace sy
