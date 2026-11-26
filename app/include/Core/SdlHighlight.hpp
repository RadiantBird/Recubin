#pragma once

#include <Math/Matrix4.hpp>
#include <Util/Color4.hpp>

#include <vector>

class BaseCube;
class Workspace;

struct SdlHighlightDraw {
    BaseCube* target = nullptr;
    Matrix4 model{};
    Color4 fillColor{};
    Color4 outlineColor{};
    float outlineThickness = 0.0f;
};

// Collect enabled game Highlights in Workspace registration order. Each
// descriptor retains the target's world model; the renderer resolves the
// shape geometry and performs the wall-through highlight passes.
void collectSdlHighlightDraws(Workspace& workspace, std::vector<SdlHighlightDraw>& out);
