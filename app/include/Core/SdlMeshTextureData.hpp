#pragma once

#include <array>
#include <cstdint>

inline constexpr std::uint32_t SDL_MESH_TEXTURE_FACE_COUNT = 6;

struct SdlMeshTextureFace {
    std::uint32_t texture = 0;
    std::array<float, 4> tint{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<float, 2> uvScale{1.0f, 1.0f};
};

struct SdlMeshTextureData {
    std::uint32_t mask = 0;
    std::array<SdlMeshTextureFace, SDL_MESH_TEXTURE_FACE_COUNT> faces{};
};
