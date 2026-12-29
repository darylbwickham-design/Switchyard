#pragma once

#include "sprite.hpp"
#include <memory>

namespace sy {

enum class GpuBackend { automatic, hardware, warp };
struct GpuRect {
    int x{}, y{}, width{}, height{};
};

// Owns the uploaded pixels independently of the source atlas. Copies share
// the immutable resource. A texture belongs to the device that uploaded it.
class GpuSprite {
public:
    bool valid() const noexcept { return resource_ != nullptr; }
private:
    struct Resource;
    std::shared_ptr<Resource> resource_;
    friend class SpriteGpu;
};

struct GpuDraw {
    GpuSprite texture;
    GpuRect destination; // relative to the viewport's top left, measured in pixels
};

// Immediate-context renderer. Call from one render thread. No HWND, swap
// chain or display device is required. All public colours are straight ARGB.
class SpriteGpu {
public:
    SpriteGpu();
    ~SpriteGpu();
    SpriteGpu(SpriteGpu&&) noexcept;
    SpriteGpu& operator=(SpriteGpu&&) noexcept;
    SpriteGpu(const SpriteGpu&) = delete;
    SpriteGpu& operator=(const SpriteGpu&) = delete;

    // Automatic prefers hardware, falling back to the system software rasterizer.
    // Successful reinitialization replaces the device and invalidates old bindings.
    bool initialize(int width, int height, GpuBackend backend, std::string& error);
    bool is_warp() const noexcept;
    bool upload(const SpriteFrame&, GpuSprite&, std::string& error);

    // Clear the entire surface. Then composite the ordered commands back to
    // front, clipped to the viewport. Invalid input leaves the last frame intact.
    bool compose(GpuRect viewport, std::uint32_t clear_argb, std::span<const GpuDraw>, std::string& error);

    // Blocking transfer for captures and tests. Returns tightly packed rows.
    bool readback(std::vector<std::uint32_t>& result, std::string& error);
private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace sy
