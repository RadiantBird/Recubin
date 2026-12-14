#include <Editor/ImagePreviewUi.hpp>

#include <Editor/ImagePreviewProvider.hpp>
#include <Util/AssetPath.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>

bool isPreviewImagePath(std::string_view path) {
    std::string extension = AssetPath::toStored(AssetPath::fromStored(path).extension());
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
           extension == ".bmp" || extension == ".tga" || extension == ".svg";
}

void drawImagePreviewTooltip(ImagePreviewProvider* provider, const std::string& storedPath) {
    const std::string displayedPath = AssetPath::toStored(AssetPath::fromStored(storedPath));
    if (!provider || !isPreviewImagePath(displayedPath)) {
        ImGui::SetTooltip("%s", displayedPath.c_str());
        return;
    }
    ImTextureRef texture;
    int width = 0;
    int height = 0;
    std::string error;
    if (!provider->imagePreview(displayedPath, texture, width, height, error)) {
        ImGui::SetTooltip("%s", error.empty() ? displayedPath.c_str() : error.c_str());
        return;
    }
    if (width <= 0 || height <= 0) {
        ImGui::SetTooltip("%s", displayedPath.c_str());
        return;
    }
    constexpr float MAX_SIZE = 256.0f;
    const float scale = std::min(1.0f, std::min(MAX_SIZE / static_cast<float>(width),
                                                MAX_SIZE / static_cast<float>(height)));
    ImGui::BeginTooltip();
    ImGui::TextUnformatted(displayedPath.c_str());
    ImGui::Image(texture, ImVec2(width * scale, height * scale));
    ImGui::EndTooltip();
}
