#pragma once

#include <include/imgui/imgui.h>

#include <string>

// Editor-facing, renderer-independent image preview service. The returned
// texture is borrowed until the next frame boundary.
class ImagePreviewProvider {
public:
    virtual ~ImagePreviewProvider() = default;
    virtual bool imagePreview(const std::string& storedPath, ImTextureRef& texture,
                              int& width, int& height, std::string& error) = 0;
};
