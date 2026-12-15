#pragma once

#include <filesystem>
#include <functional>

#include <include/imgui/imgui.h>
#include <include/Math/Vector3.hpp>
#include <Core/GameGuiRenderContext.hpp>

class Workspace;
class User;
class GuiButton;
class ScreenGuiObject;
class GuiObject;

namespace GameGuiDrawing {

// Resources supplied by the renderer hosting the game GUI.
struct Resources {
    std::function<ImFont*(GuiObject*)> font;
    std::function<ImTextureRef(ScreenGuiObject*)> image;
    bool flipImageY = false;
};

std::filesystem::path customFontPath(GuiObject& object);
ImFont* addCustomFont(const std::filesystem::path& path);

GameGuiRenderContext makeContext(
    float viewportX, float viewportY, float viewportWidth, float viewportHeight,
    const Vector3& cameraPosition, const Vector3& cameraForward,
    const Vector3& cameraRight, const Vector3& cameraUp,
    float projectionAspect, bool recordUserViewport = true);

void draw(Workspace& workspace, User* user, const GameGuiRenderContext& context,
          const Resources& resources,
          const std::function<void(GuiButton*)>& onButtonActivated,
          bool inputEnabled = true);

void drawNoSignal(const GameGuiRenderContext& context);

void drawContent(ImDrawList* drawList, ScreenGuiObject* element,
                 float x, float y, float width, float height,
                 const Resources& resources = {});

// Restrict ImGui's coordinate space to the logical game viewport while keeping
// draw-list vertices in window coordinates. The SDL GPU backend uses these
// fields for both its transform and clipping calculations.
void setDrawDataViewport(ImDrawData& drawData, float x, float y,
                         float width, float height);

} // namespace GameGuiDrawing
