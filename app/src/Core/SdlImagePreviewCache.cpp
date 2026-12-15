#include <Core/SdlImagePreviewCache.hpp>

#include <Core/RgbaImage.hpp>
#include <Core/SdlBasicRenderer.hpp>
#include <Util/AssetPath.hpp>
#include <Util/Sha256.hpp>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <iterator>

namespace {

bool readContentSignature(const std::filesystem::path& file,
                          std::string& signature, std::string& error) {
    std::ifstream input(file, std::ios::binary);
    if (!input) {
        error = "Could not read image " + file.string();
        return false;
    }
    const std::string bytes((std::istreambuf_iterator<char>(input)),
                            std::istreambuf_iterator<char>());
    if (input.bad()) {
        error = "Could not read image " + file.string();
        return false;
    }
    signature = Sha256::hex(bytes.data(), bytes.size());
    return true;
}

}

SdlImagePreviewCache::SdlImagePreviewCache(SDL_GPUDevice& device) : m_device(&device) {}

SdlImagePreviewCache::~SdlImagePreviewCache() {
    if (m_device) {
        SDL_WaitForGPUIdle(m_device);
    }
    releaseAll();
}

void SdlImagePreviewCache::beginFrame() {
    ++m_frame;
}

void SdlImagePreviewCache::releaseTexture(SDL_GPUTexture* texture) {
    if (texture && m_device) {
        SDL_ReleaseGPUTexture(m_device, texture);
    }
}

void SdlImagePreviewCache::endFrame() {
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->second.lastUsedFrame != m_frame) {
            releaseTexture(it->second.texture);
            it = m_entries.erase(it);
        } else {
            ++it;
        }
    }
    for (SDL_GPUTexture* texture : m_retired) releaseTexture(texture);
    m_retired.clear();
}

void SdlImagePreviewCache::releaseAll() {
    for (auto& [path, entry] : m_entries) releaseTexture(entry.texture);
    for (SDL_GPUTexture* texture : m_retired) releaseTexture(texture);
    m_entries.clear();
    m_retired.clear();
}

bool SdlImagePreviewCache::imagePreview(const std::string& storedPath, ImTextureRef& texture,
                                        int& width, int& height, std::string& error) {
    texture = ImTextureRef{};
    width = 0;
    height = 0;
    error.clear();
    if (!m_device || storedPath.empty()) return false;

    const std::string key = AssetPath::toStored(
        AssetPath::resolveAgainst(storedPath,
                                  AssetPath::sceneAssetBaseDirectory())
            .lexically_normal());
    Entry& entry = m_entries[key];
    entry.lastUsedFrame = m_frame;
    const auto now = std::chrono::steady_clock::now();
    if (entry.hasSignature && now - entry.lastPoll < std::chrono::milliseconds(250)) {
        error = entry.error;
        if (!entry.texture) return false;
        texture = ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(entry.texture)));
        width = entry.width;
        height = entry.height;
        return true;
    }
    entry.lastPoll = now;

    const std::filesystem::path file = AssetPath::fromStored(key);
    std::error_code ec;
    const bool exists = std::filesystem::is_regular_file(file, ec);
    if (ec) {
        entry.error = "Could not inspect image " + key + ": " + ec.message();
        entry.hasSignature = false;
        if (entry.texture) m_retired.push_back(entry.texture);
        entry.texture = nullptr;
        error = entry.error;
        return false;
    }
    entry.hasSignature = true;
    if (!exists) {
        entry.error = "Image file is missing: " + key;
        entry.contentSignature.clear();
        if (entry.texture) m_retired.push_back(entry.texture);
        entry.texture = nullptr;
        entry.retryUpload = false;
        error = entry.error;
        return false;
    }

    std::string contentSignature;
    std::string signatureError;
    if (!readContentSignature(file, contentSignature, signatureError)) {
        entry.error = signatureError;
        if (entry.texture) m_retired.push_back(entry.texture);
        entry.texture = nullptr;
        entry.contentSignature.clear();
        error = entry.error;
        return false;
    }
    if (entry.texture && !entry.retryUpload && entry.contentSignature == contentSignature) {
        entry.error.clear();
        texture = ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(entry.texture)));
        width = entry.width;
        height = entry.height;
        return true;
    }
    entry.contentSignature = std::move(contentSignature);

    RgbaImage image;
    std::string decodeError;
    if (!decodeRgbaImage(file, image, decodeError)) {
        entry.error = "Could not decode image " + key + ": " + decodeError;
        if (entry.texture) m_retired.push_back(entry.texture);
        entry.texture = nullptr;
        entry.retryUpload = false;
        error = entry.error;
        return false;
    }
    std::string uploadError;
    SDL_GPUTexture* replacement = uploadSdlRgbaTexture(*m_device, image.width, image.height,
                                                        image.pixels, uploadError);
    if (!replacement) {
        entry.error = "Could not upload image " + key + ": " + uploadError;
        if (entry.texture) m_retired.push_back(entry.texture);
        entry.texture = nullptr;
        entry.retryUpload = true;
        error = entry.error;
        return false;
    }
    if (entry.texture) m_retired.push_back(entry.texture);
    entry.texture = replacement;
    entry.width = static_cast<int>(image.width);
    entry.height = static_cast<int>(image.height);
    entry.error.clear();
    entry.retryUpload = false;
    texture = ImTextureRef(static_cast<ImTextureID>(reinterpret_cast<std::uintptr_t>(replacement)));
    width = entry.width;
    height = entry.height;
    return true;
}
