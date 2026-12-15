#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <Core/PrimitiveMeshData.hpp>

class TriangularPrism : public Named<TriangularPrism, BaseCube> {
public:
    static constexpr const char* ClassName = "TriangularPrism";

    static std::vector<float> s_HighlightEdgeVerts;

    TriangularPrism(Vector3 Pos, Vector3 Sz);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::ConvexMesh; }
    std::vector<Vector3> getConvexVertices() const override;

    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

    static PrimitiveMeshData buildGeometry();

};
