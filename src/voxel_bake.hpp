#pragma once

#include "sprite.hpp"

namespace sy {

enum class VoxelFinish { solid, team, light };
struct VoxelPaint {
    std::uint32_t rgb{};
    VoxelFinish finish{VoxelFinish::solid};
    bool defined{};
};
struct VoxelModel {
    std::string name;
    int width{}, depth{}, height{}; // +X east, +Y south, +Z up
    int pixels_per_voxel{4}, tile_width{64};
    std::array<VoxelPaint, 64> palette{}; // slot 0 always means empty
    std::vector<std::uint8_t> cells; // X varies fastest, then Y, then Z
};
struct VoxelMasks {
    // Same packed frame order as SpriteAtlas. Team pixels carry coverage.
    // Depth is 0 for air and ranges from 1 (far) to 255 (near).
    std::vector<std::uint8_t> team, depth;
};

std::string sample_voxel_source();
bool parse_voxel(std::string_view source, VoxelModel&, std::string& error);
bool load_voxel(const std::filesystem::path&, VoxelModel&, std::string& error);
bool validate_voxel(const VoxelModel&, std::string& error);
bool bake_voxel(const VoxelModel&, int directions, SpriteAtlas&, std::string& error,
                VoxelMasks* masks = nullptr);

} // namespace sy
