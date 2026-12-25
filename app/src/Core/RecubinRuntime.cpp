#include "../../../archive/sdk-static/include/recubin.h"

#include <Core/AudioService.hpp>
#include <Core/LuauEngine.hpp>
#include <Core/NullInputBackend.hpp>
#include <Core/Physics.hpp>
#include <Core/SceneRuntime.hpp>
#include <Core/RuntimeFrame.hpp>
#include <Core/User.hpp>
#include <Core/CameraRotationCursor.hpp>
#include <Instances/PathfindingService.hpp>
#include <Instances/ChatService.hpp>
#include <Core/SystemState.hpp>
#include <Instances/System.hpp>
#include <Network/NetworkManager.hpp>
#include <Util/Logger.hpp>
#include <Core/SdlGpuWindow.hpp>
#include <Core/SdlScenePreview.hpp>
#include <Core/SDLInputBackend.hpp>
#include <Core/SdlImGuiBackend.hpp>
#include <Core/SdlGameGuiResources.hpp>
#include <Core/SdlSurfaceGuiRenderer.hpp>
#include <Core/GameGuiDrawing.hpp>
#include <Core/RuntimeChatOverlay.hpp>
#include <Core/ScreenGuiLayout.hpp>
#include <include/imgui/imgui.h>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>
#include <chrono>

namespace recubin {

namespace {
std::atomic<Engine*> g_activeEngine = nullptr;

bool clearSdlTarget(SDL_GPUCommandBuffer& command, SDL_GPUTexture& target,
                    std::string& error) {
    SDL_GPUColorTargetInfo color{};
    color.texture = &target;
    color.load_op = SDL_GPU_LOADOP_CLEAR;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.clear_color = SDL_FColor{0, 0, 0, 1};
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(&command, &color, 1, nullptr);
    if (!pass) {
        error = std::string("SDL target clear failed: ") + SDL_GetError();
        return false;
    }
    SDL_EndGPURenderPass(pass);
    return true;
}

void blitSdlTarget(SDL_GPUCommandBuffer& command, SDL_GPUTexture& source,
                   SDL_GPUTexture& destination, unsigned sourceWidth,
                   unsigned sourceHeight, unsigned x, unsigned y,
                   unsigned width, unsigned height) {
    SDL_GPUBlitInfo blit{};
    blit.source.texture = &source;
    blit.source.mip_level = 0;
    blit.source.layer_or_depth_plane = 0;
    blit.source.x = 0;
    blit.source.y = 0;
    blit.source.w = sourceWidth;
    blit.source.h = sourceHeight;
    blit.destination.texture = &destination;
    blit.destination.mip_level = 0;
    blit.destination.layer_or_depth_plane = 0;
    blit.destination.x = x;
    blit.destination.y = y;
    blit.destination.w = width;
    blit.destination.h = height;
    blit.load_op = SDL_GPU_LOADOP_LOAD;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(&command, &blit);
}
}

struct Engine::Impl {
    EngineConfig config;
    std::unique_ptr<AudioService> audio;
    std::shared_ptr<System> system;
    std::shared_ptr<User> user;
    std::unique_ptr<LuauEngine> luau;
    std::shared_ptr<Workspace> workspace;
    std::shared_ptr<ChatService> chatService;
    RuntimeChatOverlay chatOverlay;
    std::string error;
    bool initialized = false;
    std::atomic_bool stopRequested = false;
    float effectTime = 0.0f;
    std::unique_ptr<SdlGpuWindow> sdlWindow;
    std::unique_ptr<SdlLiveScene> sdlScene;
    std::unique_ptr<SdlImGuiBackend> sdlImGui;
    std::unique_ptr<SdlGameGuiResources> sdlGuiResources;
    std::unique_ptr<SdlSurfaceGuiRenderer> sdlSurfaceGui;
    ImGuiContext* sdlImGuiContext = nullptr;
    ImGuiContext* previousImGuiContext = nullptr;
    unsigned sdlWidth = 0;
    unsigned sdlHeight = 0;
};

Engine::Engine() : m_impl(std::make_unique<Impl>()) {}

Engine::~Engine() { shutdown(); }

bool Engine::initialize(const EngineConfig& config) {
    if (!m_impl) m_impl = std::make_unique<Impl>();
    shutdown();
    Engine* expected = nullptr;
    if (!g_activeEngine.compare_exchange_strong(expected, this)) {
        m_impl->error = "Only one Recubin engine instance may be active";
        return false;
    }
    m_impl->config = config;
    m_impl->error.clear();
    m_impl->stopRequested = false;

    m_impl->sdlWindow = std::make_unique<SdlGpuWindow>();
    SdlGpuWindowConfig sdlConfig;
    sdlConfig.title = config.windowTitle.c_str();
    sdlConfig.width = config.windowWidth;
    sdlConfig.height = config.windowHeight;
    sdlConfig.visible = config.visible;
    sdlConfig.present = config.visible;
    sdlConfig.createWindowOffscreen = !config.visible;
    sdlConfig.driver = SdlGpuDriver::Auto;
    m_impl->sdlWidth = static_cast<unsigned>((std::max)(1, config.windowWidth));
    m_impl->sdlHeight = static_cast<unsigned>((std::max)(1, config.windowHeight));
    std::string sdlError;
    if (!m_impl->sdlWindow->initialize(sdlConfig, &sdlError)) {
        m_impl->error = "SDL GPU initialization failed: " + sdlError;
        shutdown();
        return false;
    }
    m_impl->sdlScene = std::make_unique<SdlLiveScene>();
    if (!m_impl->sdlScene->initialize(*m_impl->sdlWindow->device(), sdlError)) {
        m_impl->error = "SDL GPU scene initialization failed: " + sdlError;
        shutdown();
        return false;
    }
    auto sdlInput = std::make_unique<SDLInputBackend>(m_impl->sdlWindow->window());
    m_impl->user = std::make_shared<User>(std::move(sdlInput));
    m_impl->previousImGuiContext = ImGui::GetCurrentContext();
    m_impl->sdlImGuiContext = ImGui::CreateContext();
    if (!m_impl->sdlImGuiContext) {
        m_impl->error = "SDL ImGui context creation failed";
        ImGui::SetCurrentContext(m_impl->previousImGuiContext);
        m_impl->previousImGuiContext = nullptr;
        shutdown();
        return false;
    }
    ImGui::SetCurrentContext(m_impl->sdlImGuiContext);
    ImGui::GetIO().IniFilename = nullptr;
    ImGui::GetIO().LogFilename = nullptr;
    m_impl->sdlImGui = std::make_unique<SdlImGuiBackend>();
    if (!m_impl->sdlImGui->initialize(*m_impl->sdlImGuiContext,
                                      *m_impl->sdlWindow->window(),
                                      *m_impl->sdlWindow->device(),
                                      SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                      sdlError)) {
        m_impl->error = "SDL ImGui initialization failed: " + sdlError;
        shutdown();
        return false;
    }
    m_impl->sdlGuiResources = std::make_unique<SdlGameGuiResources>(
        *m_impl->sdlWindow->device());
    m_impl->sdlGuiResources->initializeFonts();
    m_impl->sdlSurfaceGui = std::make_unique<SdlSurfaceGuiRenderer>(
        *m_impl->sdlWindow->device());

    m_impl->audio = std::make_unique<AudioService>();
    m_impl->system = std::make_shared<System>();
    m_impl->luau = std::make_unique<LuauEngine>();
    if (!m_impl->audio->initialize()) {
        m_impl->error = "AudioService initialization failed";
        shutdown();
        return false;
    }

    m_impl->initialized = true;
    if (!loadScene(config.scenePath)) {
        shutdown();
        return false;
    }
    SceneRuntime::applyAppIcon(m_impl->sdlWindow->window(), m_impl->system.get());
    SystemState::get().isPlaying = true;
    SystemState::get().viewportFocused = true;
    SystemState::get().inputState = InputState::Gameplay;
    return true;
}

bool Engine::loadScene(const std::string& scenePath) {
    if (!m_impl) return false;
    if (!m_impl->initialized || !m_impl->system || !m_impl->user || !m_impl->luau) {
        m_impl->error = "Engine must be initialized before loading a scene";
        return false;
    }
    auto staged = SceneRuntime::stageSceneLoad(scenePath, m_impl->system, m_impl->user);
    if (!staged) {
        m_impl->error = staged.message.empty() ? "Scene loading failed" : staged.message;
        return false;
    }
    const auto oldWorkspaces = SceneRuntime::collectWorkspaces(m_impl->system);
    m_impl->luau->cancelAllTasks();
    SceneRuntime::releaseTerrainStreamers(oldWorkspaces);
    for (const auto& oldWorkspace : oldWorkspaces) {
        if (oldWorkspace && oldWorkspace->getPhysicsEngine()) {
            oldWorkspace->getPhysicsEngine()->clearCubes();
            oldWorkspace->setPhysicsEngine(nullptr);
        }
    }
    auto bound = SceneRuntime::commitAndBind(std::move(staged), m_impl->system,
                                             m_impl->user, *m_impl->luau);
    if (bound.loadStatus != SceneLoader::LoadStatus::Success || !bound.workspace) {
        m_impl->error = bound.loadMessage.empty() ? "Scene loading failed" : bound.loadMessage;
        return false;
    }
    m_impl->workspace = bound.workspace;
    if (m_impl->chatService) m_impl->chatService->onSendRequested = nullptr;
    m_impl->chatService.reset();
    m_impl->chatOverlay = RuntimeChatOverlay{};
    if (const auto it = m_impl->system->children.find("ChatService");
        it != m_impl->system->children.end()) {
        m_impl->chatService = std::dynamic_pointer_cast<ChatService>(it->second);
    }
    if (m_impl->chatService && m_impl->system->UseNetwork) {
        m_impl->chatService->onSendRequested = [](const std::string& text) {
            NetworkManager::get().sendChatMessage(text);
        };
    }
    m_impl->error.clear();
    for (const auto& workspace : bound.workspaces) {
        if (workspace && !workspace->getPhysicsEngine()) workspace->initPhysics();
    }
    SceneRuntime::applyDefaultCameraMode(*m_impl->system, *m_impl->user);
    return true;
}

bool Engine::step(float deltaSeconds) {
    if (!m_impl) return false;
    if (!m_impl->initialized || !m_impl->workspace) {
        m_impl->error = "Engine is not initialized";
        return false;
    }
    if (deltaSeconds < 0.0f || !std::isfinite(deltaSeconds)) {
        m_impl->error = "Invalid frame delta";
        return false;
    }
    SDL_Event event;
    ImGui::SetCurrentContext(m_impl->sdlImGuiContext);
    while (SDL_PollEvent(&event)) {
        SDLInputBackend::processEvent(event);
        if (m_impl->sdlImGui) {
            if (m_impl->user && m_impl->user->isRotatingCamera()) {
                double anchorX = 0.0;
                double anchorY = 0.0;
                m_impl->user->getRotationAnchor(anchorX, anchorY);
                m_impl->sdlImGui->setUiMouseAnchorLock(true, static_cast<float>(anchorX),
                                                       static_cast<float>(anchorY));
            } else {
                m_impl->sdlImGui->setUiMouseAnchorLock(false, 0.0f, 0.0f);
            }
            m_impl->sdlImGui->processEvent(event);
        }
        if (event.type == SDL_EVENT_QUIT ||
            event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
            m_impl->stopRequested = true;
        }
    }
    const auto windowFlags = SDL_GetWindowFlags(m_impl->sdlWindow->window());
    SystemState::get().viewportFocused =
        (windowFlags & SDL_WINDOW_INPUT_FOCUS) != 0;
    SystemState::get().deltaTime = deltaSeconds;
    m_impl->effectTime += deltaSeconds;
    if (!m_impl->user || !m_impl->luau || !m_impl->system) {
        m_impl->error = "Engine runtime objects are unset";
        return false;
    }
    RuntimeFrame::syncCharacterWorkspace(*m_impl->user, m_impl->workspace, *m_impl->luau);
    if (!m_impl->workspace) {
        m_impl->error = "Engine is not initialized";
        return false;
    }
    m_impl->luau->pollPathfindingRequests();
    bool navMeshBusy = PathfindingService::IsBuildActive();
    const bool simulationOk = navMeshBusy || RuntimeFrame::simulateScripts(
        *m_impl->luau, *m_impl->workspace, deltaSeconds,
        m_impl->workspace->getPhysicsEngine());
    RuntimeFrame::syncCharacterWorkspace(*m_impl->user, m_impl->workspace, *m_impl->luau);
    if (!m_impl->workspace) {
        m_impl->error = "Engine is not initialized";
        return false;
    }
    if (!simulationOk) {
        m_impl->error = "Luau safety halt requested";
        m_impl->stopRequested = true;
    }
    if (navMeshBusy && m_impl->luau->consumeSafetyHaltRequest()) {
        m_impl->error = "Luau safety halt requested";
        m_impl->stopRequested = true;
    }
    navMeshBusy = PathfindingService::IsBuildActive();
    const bool uiInput = m_impl->chatOverlay.isCapturingKeyboard();
    const bool sdlUiInput = m_impl->sdlImGuiContext &&
                            ImGui::GetIO().WantTextInput;
    const bool inputOk = RuntimeFrame::processInput(
        *m_impl->user, *m_impl->workspace, *m_impl->system, deltaSeconds,
        !uiInput && !sdlUiInput, !uiInput && !sdlUiInput,
        !uiInput && !sdlUiInput, uiInput || sdlUiInput);
    if (!inputOk) m_impl->stopRequested = true;
    navMeshBusy = navMeshBusy || PathfindingService::IsBuildActive();
    if (!navMeshBusy) {
        RuntimeFrame::simulateAfterInput(*m_impl->user, *m_impl->workspace,
                                         deltaSeconds,
                                         m_impl->workspace->getPhysicsEngine());
    }
    std::string renderError;
    Workspace* renderWorkspace = m_impl->sdlScene->resolveCameraWorkspace(*m_impl->user);
    if (renderWorkspace && renderWorkspace != m_impl->workspace.get()) {
        RuntimeFrame::updateTerrainForUser(*m_impl->user, *renderWorkspace);
    }
    if (renderWorkspace && !m_impl->sdlScene->sync(*renderWorkspace, renderError)) {
        m_impl->error = "SDL scene update failed: " + renderError;
        m_impl->stopRequested = true;
    } else {
        auto frame = m_impl->sdlWindow->beginFrame(&renderError);
        if (!frame) {
            m_impl->error = "SDL frame acquisition failed: " + renderError;
            m_impl->stopRequested = true;
        } else if (!frame.swapchain && m_impl->config.visible) {
            if (!m_impl->sdlWindow->cancel(frame, &renderError)) {
                m_impl->error = "SDL minimized frame cancellation failed: " + renderError;
                m_impl->stopRequested = true;
            }
        } else {
            const unsigned frameWidth = frame.width != 0 ? frame.width : m_impl->sdlWidth;
            const unsigned frameHeight = frame.height != 0 ? frame.height : m_impl->sdlHeight;
            ScreenGuiLayout::Rect viewport{
                0.0f, 0.0f, static_cast<float>(frameWidth),
                static_cast<float>(frameHeight)};
            ScreenGuiLayout::Rect lockedArea = viewport;
            ScreenGuiLayout::lockedAspectArea(*m_impl->workspace, viewport, lockedArea);
            const unsigned drawWidth = static_cast<unsigned>((std::max)(1.0f, lockedArea.w));
            const unsigned drawHeight = static_cast<unsigned>((std::max)(1.0f, lockedArea.h));
            const Matrix4 projection = sdlSceneViewProjection(
                *m_impl->user, static_cast<float>(drawWidth) / drawHeight);
            bool imguiFrameActive = false;
            if (!m_impl->sdlImGui->beginFrame(renderError)) {
                m_impl->error = "SDL ImGui frame failed: " + renderError;
                m_impl->stopRequested = true;
            } else {
                if (renderWorkspace) m_impl->sdlGuiResources->prepareFonts(*renderWorkspace);
                pinImGuiMouseToRotationAnchor(*m_impl->user);
                ImGui::NewFrame();
                applyFrameCursor(*m_impl->user, true);
                imguiFrameActive = true;
                if (renderWorkspace && !m_impl->sdlSurfaceGui->bake(
                        *renderWorkspace, *frame.command, *m_impl->sdlImGui,
                        m_impl->sdlGuiResources->drawing(), renderError)) {
                    m_impl->error = "SDL SurfaceGui bake failed: " + renderError;
                    m_impl->stopRequested = true;
                }
            }
            if (!m_impl->stopRequested &&
                !(renderWorkspace ? m_impl->sdlScene->draw(*renderWorkspace, projection,
                                        m_impl->user->getCameraCFrame().Position,
                                        m_impl->user->getCameraCFrame().Rotation.getForward(),
                                        m_impl->user->getCameraCFrame().Rotation.getUp(),
                                        SDL_SCENE_FOV_Y_DEGREES, m_impl->effectTime, *frame.command,
                                        drawWidth, drawHeight, renderError, {},
                                        &m_impl->sdlSurfaceGui->layers())
                                  : m_impl->sdlScene->prepareNoSignal(drawWidth, drawHeight, renderError))) {
                m_impl->error = "SDL scene draw failed: " + renderError;
                m_impl->stopRequested = true;
            }
            SDL_GPUTexture* colorTarget = nullptr;
            if (!m_impl->stopRequested) {
                colorTarget = m_impl->sdlScene->colorTarget();
                if (!colorTarget) {
                    m_impl->error = "SDL scene draw produced no color target";
                    m_impl->stopRequested = true;
                }
            }
            if (m_impl->stopRequested) {
                if (imguiFrameActive) ImGui::EndFrame();
            } else {
                int logicalWidth = static_cast<int>(frameWidth);
                int logicalHeight = static_cast<int>(frameHeight);
                SDL_GetWindowSize(m_impl->sdlWindow->window(), &logicalWidth,
                                  &logicalHeight);
                const float pixelScaleX = static_cast<float>(frameWidth) /
                    static_cast<float>((std::max)(1, logicalWidth));
                const float pixelScaleY = static_cast<float>(frameHeight) /
                    static_cast<float>((std::max)(1, logicalHeight));
                const CFrame guiCamera = m_impl->user->getCameraCFrame();
                const GameGuiRenderContext context = GameGuiDrawing::makeContext(
                    lockedArea.x / pixelScaleX, lockedArea.y / pixelScaleY,
                    lockedArea.w / pixelScaleX, lockedArea.h / pixelScaleY,
                    guiCamera.Position, guiCamera.Rotation.getForward(),
                    guiCamera.Rotation.getRight(), guiCamera.Rotation.getUp(),
                    static_cast<float>(drawWidth) / drawHeight, true);
                bool activated = false;
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
                ImGui::SetNextWindowSize(
                    ImVec2(static_cast<float>((std::max)(1, logicalWidth)),
                           static_cast<float>((std::max)(1, logicalHeight))),
                    ImGuiCond_Always);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
                ImGui::Begin("##RecubinRuntimeGui", nullptr,
                    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
                if (!renderWorkspace) {
                    GameGuiDrawing::drawNoSignal(context);
                } else {
                    GameGuiDrawing::draw(*renderWorkspace, m_impl->user.get(), context,
                        m_impl->sdlGuiResources->drawing(),
                        [this, &activated](GuiButton* button) {
                            if (button) {
                                activated = true;
                            }
                            if (button && m_impl->luau) {
                                m_impl->luau->onGuiButtonActivated(button);
                            }
                        }, SystemState::get().viewportFocused);
                    if (SystemState::get().viewportFocused && !activated) {
                        if (auto* button = m_impl->sdlSurfaceGui->clickedButton(
                                *renderWorkspace, context)) {
                            activated = true;
                            if (m_impl->luau) m_impl->luau->onGuiButtonActivated(button);
                        }
                    }
                }
                if (m_impl->chatService && m_impl->system->UseNetwork) {
                    m_impl->chatOverlay.render(*m_impl->chatService,
                        lockedArea.x / pixelScaleX, lockedArea.y / pixelScaleY,
                        lockedArea.w / pixelScaleX, lockedArea.h / pixelScaleY);
                }
                ImGui::End();
                ImGui::PopStyleVar();
                applyFrameCursor(*m_impl->user, true);
                ImGui::Render();
                ImDrawData& drawData = *ImGui::GetDrawData();
                GameGuiDrawing::setDrawDataViewport(
                    drawData, context.viewportX, context.viewportY,
                    context.viewportWidth, context.viewportHeight);
                if (!m_impl->sdlImGui->render(drawData, *frame.command,
                                             *colorTarget, renderError, renderWorkspace != nullptr)) {
                    m_impl->error = "SDL ImGui render failed: " + renderError;
                    m_impl->stopRequested = true;
                } else if (frame.swapchain) {
                    if (!clearSdlTarget(*frame.command, *frame.swapchain, renderError)) {
                        m_impl->error = renderError;
                        m_impl->stopRequested = true;
                    } else {
                        blitSdlTarget(*frame.command, *colorTarget, *frame.swapchain,
                            drawWidth, drawHeight,
                            static_cast<unsigned>(lockedArea.x), static_cast<unsigned>(lockedArea.y),
                            drawWidth, drawHeight);
                    }
                }
            }
            if (!m_impl->sdlWindow->submit(frame, nullptr, &renderError)) {
                if (m_impl->error.empty()) m_impl->error = "SDL frame submission failed: " + renderError;
                m_impl->stopRequested = true;
            }
        }
    }
    const CFrame audioCamera = m_impl->user->getCameraCFrame();
    m_impl->audio->updateSounds(audioCamera.Position, audioCamera.Rotation.getRight());
    return !m_impl->stopRequested;
}

int Engine::run() {
    if (!m_impl) return -1;
    if (!m_impl->initialized) {
        m_impl->error = "Engine is not initialized";
        return -1;
    }
    auto previousTime = std::chrono::steady_clock::now();
    while (!m_impl->stopRequested) {
        const auto currentTime = std::chrono::steady_clock::now();
        const float deltaSeconds = std::clamp(
            std::chrono::duration<float>(currentTime - previousTime).count(), 0.0f, 0.25f);
        previousTime = currentTime;

        if (!step(deltaSeconds)) break;
    }
    return m_impl->error.empty() ? 0 : -1;
}

void Engine::requestStop() {
    if (m_impl) m_impl->stopRequested = true;
}

void Engine::shutdown() {
    if (!m_impl) return;
    if (m_impl->luau) {
        m_impl->luau->cancelAllTasks();
        m_impl->luau->resetSystemScripts();
    }
    if (m_impl->audio) m_impl->audio->uninit();
    const auto workspaces = m_impl->system
        ? SceneRuntime::collectWorkspaces(m_impl->system)
        : std::vector<std::shared_ptr<Workspace>>{};
    SceneRuntime::releaseTerrainStreamers(workspaces);
    for (const auto& workspace : workspaces) {
        if (workspace && workspace->getPhysicsEngine()) {
            workspace->getPhysicsEngine()->clearCubes();
            workspace->setPhysicsEngine(nullptr);
        }
    }
    m_impl->workspace.reset();
    if (m_impl->chatService) m_impl->chatService->onSendRequested = nullptr;
    m_impl->chatService.reset();
    m_impl->chatOverlay = RuntimeChatOverlay{};
    m_impl->system.reset();
    m_impl->user.reset();
    m_impl->luau.reset();
    m_impl->sdlSurfaceGui.reset();
    m_impl->sdlGuiResources.reset();
    m_impl->sdlScene.reset();
    if (m_impl->sdlImGuiContext) {
        ImGui::SetCurrentContext(m_impl->sdlImGuiContext);
        if (m_impl->sdlImGui) m_impl->sdlImGui->shutdown();
        m_impl->sdlImGui.reset();
        ImGui::DestroyContext(m_impl->sdlImGuiContext);
        m_impl->sdlImGuiContext = nullptr;
        ImGui::SetCurrentContext(m_impl->previousImGuiContext);
        m_impl->previousImGuiContext = nullptr;
    }
    if (m_impl->sdlWindow) m_impl->sdlWindow->shutdown();
    m_impl->sdlWindow.reset();
    m_impl->audio.reset();
    m_impl->initialized = false;
    Engine* expected = this;
    g_activeEngine.compare_exchange_strong(expected, nullptr);
}

bool Engine::isInitialized() const noexcept { return m_impl && m_impl->initialized; }

const std::string& Engine::lastError() const noexcept {
    static const std::string empty;
    return m_impl ? m_impl->error : empty;
}

std::shared_ptr<Workspace> Engine::workspace() const noexcept {
    return m_impl ? m_impl->workspace : nullptr;
}

} // namespace recubin
