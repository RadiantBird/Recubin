#pragma once

#include <Editor/ImagePreviewProvider.hpp>
#include <SDL3/SDL_gpu.h>

#include <chrono>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

class SdlImagePreviewCache final : public ImagePreviewProvider {
public:
    explicit SdlImagePreviewCache(SDL_GPUDevice& device);
    ~SdlImagePreviewCache() override;

    SdlImagePreviewCache(const SdlImagePreviewCache&) = delete;
    SdlImagePreviewCache& operator=(const SdlImagePreviewCache&) = delete;

    bool imagePreview(const std::string& storedPath, ImTextureRef& texture,
                      int& width, int& height, std::string& error) override;
    void beginFrame();
    void endFrame();

private:
    struct Entry {
        SDL_GPUTexture* texture = nullptr;
        int width = 0;
        int height = 0;
        std::filesystem::file_time_type timestamp{};
        std::uintmax_t size = 0;
        bool exists = false;
        bool hasSignature = false;
        bool retryUpload = false;
        std::uint64_t lastUsedFrame = 0;
        std::chrono::steady_clock::time_point lastPoll{};
        std::string error;
    };

    SDL_GPUDevice* m_device = nullptr;
    std::uint64_t m_frame = 0;
    std::unordered_map<std::string, Entry> m_entries;
    std::vector<SDL_GPUTexture*> m_retired;

    void releaseTexture(SDL_GPUTexture* texture);
    void releaseAll();
};
