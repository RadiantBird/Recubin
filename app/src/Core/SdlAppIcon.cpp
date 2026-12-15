#include <Core/SceneRuntime.hpp>
#include <Core/RgbaImage.hpp>
#include <Instances/AppImage.hpp>
#include <Instances/Instance.hpp>
#include <Util/AssetGuard.hpp>
#include <Util/AssetPath.hpp>
#include <Util/Logger.hpp>
#include <SDL3/SDL.h>

namespace SceneRuntime {

void applyAppIcon(SDL_Window* window, Instance* root) {
    if (!window || !root) return;
    std::string iconPath;
    for (auto& [name, child] : root->children) {
        (void)name;
        if (child->getClassName() == "AppImage") {
            iconPath = static_cast<AppImage*>(child.get())->iconPath;
            break;
        }
    }
    if (iconPath.empty()) {
        return;
    }
    const std::string normalizedPath = AssetPath::toStored(
        AssetPath::resolveAgainst(iconPath,
                                  AssetPath::sceneAssetBaseDirectory())
            .lexically_normal());
    if (!AssetGuard::allow(normalizedPath)) return;
    RgbaImage image;
    std::string error;
    if (!decodeRgbaImage(normalizedPath, image, error)) {
        RCBN_WARN("Failed to decode SDL application icon: " << normalizedPath << ": " << error);
        return;
    }
    SDL_Surface* icon = SDL_CreateSurfaceFrom(
        static_cast<int>(image.width), static_cast<int>(image.height),
        SDL_PIXELFORMAT_RGBA32, image.pixels.data(),
        static_cast<int>(image.width * 4));
    if (!icon) {
        RCBN_WARN("Failed to create SDL application icon surface: " << normalizedPath
                  << ": " << SDL_GetError());
        return;
    }
    if (!SDL_SetWindowIcon(window, icon)) {
        RCBN_WARN("Failed to apply SDL application icon: " << normalizedPath
                  << ": " << SDL_GetError());
    }
    SDL_DestroySurface(icon);
}

} // namespace SceneRuntime
