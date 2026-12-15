#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <include/Core/GfxTexture.hpp>
#include <Core/PrimitiveMeshData.hpp>

class MainShaderState;

class Sphere : public Named<Sphere, BaseCube> {
public:
    static constexpr const char* ClassName = "Sphere";

    static TextureHandle defaultTextureID;
    static unsigned int s_VAO;
    static int s_IndexCount;
    static int s_FaceIndexCount;
    static std::vector<float> s_HighlightEdgeVerts;

    Sphere(Vector3 Pos, Vector3 Sz);

    void draw(MainShaderState& shader);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::Sphere; }

    unsigned int getHighlightVAO() const override { return 0; }
    unsigned int getHighlightIndexCount() const override { return (unsigned int)s_IndexCount; }
    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

    static PrimitiveMeshData buildGeometry();
};
