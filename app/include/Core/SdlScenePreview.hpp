#pragma once

#include <Core/SdlGpuWindow.hpp>
#include <Core/SdlSurfaceGuiLayers.hpp>

#include <Math/Matrix4.hpp>

#include <optional>
#include <filesystem>
#include <memory>
#include <string>
#include <span>

class User;
class Workspace;
class SdlBasicRenderer;
class BaseCube;
class Camera;
struct Color4;

inline constexpr float SDL_SCENE_FOV_Y_DEGREES = 45.0f;

class SdlLiveScene final {
public:
    SdlLiveScene();
    ~SdlLiveScene();

    SdlLiveScene(const SdlLiveScene&) = delete;
    SdlLiveScene& operator=(const SdlLiveScene&) = delete;

    bool initialize(SDL_GPUDevice& device, std::string& error);
    bool sync(Workspace& workspace, std::string& error);
    Workspace* resolveCameraWorkspace(User& user);
    bool prepareNoSignal(unsigned width, unsigned height, std::string& error);
    // Remove surfaces hidden by a face decal from the frame's picking data.
    bool draw(Workspace& workspace, const Matrix4& viewProjection,
              const Vector3& cameraPosition, const Vector3& cameraForward, const Vector3& cameraUp,
              float fovYDegrees,
              float effectTime,
              SDL_GPUCommandBuffer& commandBuffer, unsigned width, unsigned height,
              std::string& error, std::span<BaseCube* const> selected = {},
              SdlSurfaceGuiLayers* surfaceLayers = nullptr,
              bool renderRenderingDebug = false,
              bool renderPhysicsDebug = false,
              Camera* viewCamera = nullptr);
    bool drawOutline(SDL_GPUCommandBuffer& commandBuffer,
                     std::span<BaseCube* const> targets,
                     const Color4& color, float thickness, std::string& error);
    bool drawTerrainGuide(SDL_GPUCommandBuffer& commandBuffer, const Vector3& center,
                          const Vector3& normal, float radius, std::string& error);
    SDL_GPUTexture* colorTarget() const;

private:
    bool recordOutline(SDL_GPUCommandBuffer& commandBuffer, SDL_GPUTexture& destination,
                       std::span<BaseCube* const> targets, const Color4& color,
                       float thickness, std::string& error);
    struct State;
    std::unique_ptr<State> m_state;
};

Matrix4 sdlSceneViewProjection(const User& user, float aspect);
void blitSdlSceneFrame(SDL_GPUCommandBuffer& command, SDL_GPUTexture& source,
                       SDL_GPUTexture& destination, unsigned width, unsigned height);
bool captureSdlSceneFrame(SdlGpuWindow& window, SdlGpuWindow::Frame& frame,
                         SDL_GPUTexture* source, unsigned width, unsigned height,
                         const std::string& outputDir, std::string& error);
bool captureSdlFrameToPng(SdlGpuWindow& window, SdlGpuWindow::Frame& frame,
                          SDL_GPUTexture* source, unsigned width, unsigned height,
                          const std::filesystem::path& outputPath, std::string& error,
                          bool writeRaw = false);
// Submits the given command buffer and saves its color target after the fence signals.
bool captureSdlTargetToPng(SDL_GPUDevice& device, SDL_GPUCommandBuffer& command,
                           SDL_GPUTexture& source, unsigned width, unsigned height,
                           const std::filesystem::path& outputPath, std::string& error);
