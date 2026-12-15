#include "include/Core/SurfaceGuiDrawing.hpp"

#include "include/Instances/BaseCube.hpp"
#include "include/Instances/SurfaceGui.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

bool computeSurfaceGuiLayout(const SurfaceGui& surface, SurfaceGuiLayout& result) {
    result.cW = surface.Size.x;
    result.cH = surface.Size.y;
    if (!(result.cW > 0.0f) || !(result.cH > 0.0f) || !std::isfinite(result.cH)) {
        return false;
    }

    float faceWidth = result.cW;
    float faceHeight = result.cH;
    const auto parent = surface.Parent.lock();
    if (const auto* cube = dynamic_cast<const BaseCube*>(parent.get())) {
        switch (surface.face) {
        case Face::Front:
        case Face::Back:
            faceWidth = cube->Size.x;
            faceHeight = cube->Size.y;
            break;
        case Face::Top:
        case Face::Bottom:
            faceWidth = cube->Size.x;
            faceHeight = cube->Size.z;
            break;
        case Face::Right:
        case Face::Left:
            faceWidth = cube->Size.z;
            faceHeight = cube->Size.y;
            break;
        }
    }

    if (faceWidth <= 0.0f) faceWidth = result.cW;
    if (faceHeight <= 0.0f) faceHeight = result.cH;
    const double height = static_cast<double>(result.cW) * faceHeight / faceWidth;
    constexpr auto pixelLimit = std::numeric_limits<int>::max();
    if (!(height >= 1.0 && height <= pixelLimit) ||
        !(result.cW >= 1.0f && static_cast<double>(result.cW) <= pixelLimit)) {
        return false;
    }

    result.w = static_cast<int>(result.cW);
    result.h = static_cast<int>(height);
    result.scale = (std::min)(static_cast<float>(result.w) / result.cW,
                              static_cast<float>(result.h) / result.cH);
    result.offX = (result.w - result.cW * result.scale) * 0.5f;
    result.offY = (result.h - result.cH * result.scale) * 0.5f;
    return true;
}

void collectImGuiAtlasTextures(ImVector<ImTextureData*>& textures) {
    textures = ImGui::GetPlatformIO().Textures;
    for (ImTextureData* texture : ImGui::GetIO().Fonts->TexList) {
        if (std::find(textures.begin(), textures.end(), texture) == textures.end()) {
            textures.push_back(texture);
        }
    }
}
