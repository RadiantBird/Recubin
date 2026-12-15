#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <Core/PrimitiveMeshData.hpp>

class Cylinder : public Named<Cylinder, BaseCube> {
public:
    static constexpr const char* ClassName = "Cylinder";

    static std::vector<float> s_HighlightEdgeVerts;

    Cylinder(Vector3 Pos, Vector3 Sz);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::ConvexMesh; }
    std::vector<Vector3> getConvexVertices() const override;

    static PrimitiveMeshData buildGeometry();

    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

};
