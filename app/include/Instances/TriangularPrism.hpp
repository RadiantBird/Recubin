#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <include/Core/GfxTexture.hpp>
#include <Core/PrimitiveMeshData.hpp>

class MainShaderState;

class TriangularPrism : public Named<TriangularPrism, BaseCube> {
public:
    static constexpr const char* ClassName = "TriangularPrism";

    static TextureHandle defaultTextureID;
    static unsigned int s_VAO;
    static unsigned int s_VBO;
    static unsigned int s_EBO;
    static int s_IndexCount;
    static std::vector<float> s_HighlightEdgeVerts;

    TriangularPrism(Vector3 Pos, Vector3 Sz);

    void draw(MainShaderState& shader);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::ConvexMesh; }
    std::vector<Vector3> getConvexVertices() const override;

    unsigned int getHighlightVAO() const override { return s_VAO; }
    unsigned int getHighlightIndexCount() const override { return (unsigned int)s_IndexCount; }
    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

    static PrimitiveMeshData buildGeometry();

private:
    static void initGeometry();
};
