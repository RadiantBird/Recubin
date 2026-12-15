#pragma once

#include <Util/Color4.hpp>
#include <Math/Vector3.hpp>

#include <vector>

class Workspace;

struct SdlConstraintDraw {
    std::vector<float> points;
    Color4 color{1, 1, 1, 1};
    float width = 0.05f;
    bool independentSegments = false;
};

// Collect world-space polyline points for the enabled constraint overlays.
void collectSdlConstraintDraws(Workspace& workspace,
                               std::vector<SdlConstraintDraw>& output);

// Collect the optional physics-debug endpoint overlays.
void collectSdlPhysicsDebugDraws(Workspace& workspace,
                                 std::vector<SdlConstraintDraw>& output);
