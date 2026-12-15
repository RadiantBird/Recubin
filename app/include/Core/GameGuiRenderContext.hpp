#pragma once

#include <Math/Matrix4.hpp>
#include <Math/Vector3.hpp>

struct GameGuiRenderContext {
    float viewportX = 0.0f;
    float viewportY = 0.0f;
    float viewportWidth = 0.0f;
    float viewportHeight = 0.0f;
    float projectionAspect = 1.0f;
    Matrix4 view;
    Matrix4 projection;
    Vector3 cameraPosition;
    Vector3 cameraForward;
    Vector3 cameraRight;
    Vector3 cameraUp;
    bool recordUserViewport = true;
    bool uniformPixelScale = false;
};
