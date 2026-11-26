#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <include/Core/GfxTexture.hpp>
#include <Core/PrimitiveMeshData.hpp>

class MainShaderState;

class Cylinder : public Named<Cylinder, BaseCube> {
public:
    static constexpr const char* ClassName = "Cylinder";

    static TextureHandle defaultTextureID;
    static unsigned int s_VAO;
    static unsigned int s_VBO;
    static unsigned int s_EBO;
    static int s_IndexCount;
    static std::vector<float> s_HighlightEdgeVerts;

    Cylinder(Vector3 Pos, Vector3 Sz);

    void draw(MainShaderState& shader);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::ConvexMesh; }
    std::vector<Vector3> getConvexVertices() const override;

    static PrimitiveMeshData buildGeometry();

    unsigned int getHighlightVAO() const override { return s_VAO; }
    unsigned int getHighlightIndexCount() const override { return (unsigned int)s_IndexCount; }
    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

private:
    static void initGeometry();
};
