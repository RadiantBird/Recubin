#include <Core/CameraRotationCursor.hpp>
#include <Core/User.hpp>
#include <Util/Logger.hpp>
#include <include/imgui/imgui.h>

#include <algorithm>
#include <cmath>

void applyFrameCursor(User& user, bool gameplayHovered) {
    float contentScale = 1.0f;
    const ImGuiIO& io = ImGui::GetIO();
    const float candidate = std::max(io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
    if (std::isfinite(candidate) && candidate > 0.0f) {
        contentScale = candidate;
    } else {
        RCBN_WARN("applyFrameCursor: ImGui framebuffer scale is invalid: " << candidate);
    }
    user.applyCursor(gameplayHovered, contentScale);
    if (user.isRotatingCamera()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_None);
    }
    drawCameraRotationCursor(user);
}

void pinImGuiMouseToRotationAnchor(const User& user) {
    if (!user.isRotatingCamera()) return;

    double ax = 0.0;
    double ay = 0.0;
    user.getRotationAnchor(ax, ay);

    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        if (!mainViewport) {
            RCBN_ERROR("pinImGuiMouseToRotationAnchor: ImGui main viewport is null");
            return;
        }
        ax += mainViewport->Pos.x;
        ay += mainViewport->Pos.y;
    }
    io.AddMousePosEvent(static_cast<float>(ax), static_cast<float>(ay));
}

void drawCameraRotationCursor(const User& user) {
    if (!user.isRotatingCamera()) return;

    double ax = 0.0;
    double ay = 0.0;
    user.getRotationAnchor(ax, ay);

    // getRotationAnchor is window client coordinates. With multi-viewports,
    // ImGui screen coordinates are desktop-absolute, so add the main viewport origin.
    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        if (!mainViewport) {
            RCBN_ERROR("drawCameraRotationCursor: ImGui main viewport is null");
            return;
        }
        ax += mainViewport->Pos.x;
        ay += mainViewport->Pos.y;
    }

    // cursor.svg paths converted so the arrow tip is the hotspot at (0, 0).
    const ImVec2 body[3] = {
        ImVec2(static_cast<float>(ax) + 0.0f, static_cast<float>(ay) + 0.0f),
        ImVec2(static_cast<float>(ax) + 0.0f, static_cast<float>(ay) + 17.108f),
        ImVec2(static_cast<float>(ax) + 11.762f, static_cast<float>(ay) + 12.000f),
    };
    const ImVec2 tail[4] = {
        ImVec2(static_cast<float>(ax) + 4.039f, static_cast<float>(ay) + 14.257f),
        ImVec2(static_cast<float>(ax) + 7.247f, static_cast<float>(ay) + 13.188f),
        ImVec2(static_cast<float>(ax) + 10.455f, static_cast<float>(ay) + 19.603f),
        ImVec2(static_cast<float>(ax) + 7.247f, static_cast<float>(ay) + 21.029f),
    };

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    if (!dl) {
        RCBN_ERROR("drawCameraRotationCursor: ImGui foreground draw list is null");
        return;
    }
    const ImU32 fillColor = IM_COL32(255, 255, 255, 255);
    const ImU32 strokeColor = IM_COL32(0, 0, 0, 255);

    dl->AddConvexPolyFilled(body, 3, fillColor);
    dl->AddConvexPolyFilled(tail, 4, fillColor);
    dl->AddPolyline(body, 3, strokeColor, ImDrawFlags_Closed, 2.0f);
    dl->AddPolyline(tail, 4, strokeColor, ImDrawFlags_Closed, 2.0f);
}
