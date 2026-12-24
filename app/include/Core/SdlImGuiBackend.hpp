#pragma once

#include <SDL3/SDL.h>
#include <SDL3/SDL_gpu.h>

#include <string>
#include <string_view>
#include <filesystem>

struct ImDrawData;
struct ImGuiContext;

class SdlImGuiBackend final
{
public:
    SdlImGuiBackend() = default;
    ~SdlImGuiBackend();

    SdlImGuiBackend(const SdlImGuiBackend&) = delete;
    SdlImGuiBackend& operator=(const SdlImGuiBackend&) = delete;

    // The context, window, and device are borrowed and must outlive this backend.
    bool initialize(ImGuiContext& context,
                    SDL_Window& window,
                    SDL_GPUDevice& device,
                    SDL_GPUTextureFormat colorTargetFormat,
                    std::string& error);
    void processEvent(const SDL_Event& event);
    // While the camera is rotating, feed ImGui the rotation anchor instead of
    // the swung or warped OS cursor position.
    void setUiMouseAnchorLock(bool locked, float clientX, float clientY);
    bool beginFrame(std::string& error);
    bool render(ImDrawData& drawData,
                SDL_GPUCommandBuffer& commandBuffer,
                SDL_GPUTexture& destination,
                std::string& error,
                bool loadDestination = false,
                SDL_FColor clearColor = {0.0f, 0.0f, 0.0f, 1.0f});
    bool renderPlatformWindows(std::string& error, std::string_view captureTitle = {},
                               const std::filesystem::path* capturePath = nullptr);
    // Opt-in UI automation probe for a detached platform window. This changes
    // only the requested window and restores its observable state before it
    // returns.
    bool checkDetachedWindowLifecycle(std::string_view title, std::string& error);
    bool ownsWindow(SDL_Window* window) const;
    void shutdown();

    bool isInitialized() const { return m_initialized; }

private:
    SDL_Window* m_window = nullptr;
    SDL_GPUDevice* m_device = nullptr;
    ImGuiContext* m_context = nullptr;
    SDL_GPUTextureFormat m_colorTargetFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
    std::string m_platformError;
    bool m_platformInitialized = false;
    bool m_rendererInitialized = false;
    bool m_initialized = false;
    bool m_uiMouseAnchorLocked = false;
    float m_uiMouseAnchorX = 0.0f;
    float m_uiMouseAnchorY = 0.0f;

    static void createPlatformWindow(struct ImGuiViewport* viewport);
    static void destroyPlatformWindow(struct ImGuiViewport* viewport);
    static void renderPlatformWindow(struct ImGuiViewport* viewport, void* renderArg);
};
