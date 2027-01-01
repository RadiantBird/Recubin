#pragma once

#include <include/imgui/imgui.h>
#include <span>
#include <Math/Vector3.hpp>
#include <vector>

class ViewportPanel;
class Instance;
class BaseCube;
class User;
class Workspace;
class Camera;
struct GameGuiRenderContext;
struct Color4;
struct Vector3;

struct ViewportRenderDesc {
    int width = 0;
    int height = 0;
    Vector3 cameraPosition{};
    Vector3 cameraForward{};
    Vector3 cameraUp{};
    Workspace* workspace = nullptr;
    Instance* primarySelection = nullptr;
    const std::vector<Instance*>* selectionTargets = nullptr;
    bool renderHighlights = false;
    bool renderPhysicsDebug = false;
    bool renderRenderingDebug = false;
    bool isFocused = false;
    Camera* viewCamera = nullptr;
};

// Host-owned viewport renderer.  No SDL/GPU types cross this editor boundary.
class ViewportSceneRenderer {
public:
    virtual ~ViewportSceneRenderer() = default;
    virtual ImTextureRef renderViewport(const ViewportPanel& pane,
                                        const ViewportRenderDesc& request) = 0;
    virtual void renderGameGui(Workspace& workspace, User* user,
                               const GameGuiRenderContext& context, bool inputEnabled) = 0;
    virtual void renderOutline(const ViewportPanel& pane,
                               std::span<BaseCube* const> targets,
                               const Color4& color, float thickness) = 0;
    virtual void renderTerrainGuide(const ViewportPanel& pane,
                                    const Vector3& center, const Vector3& normal,
                                    float radius) = 0;
    virtual void removeViewport(const ViewportPanel& pane) = 0;
};
