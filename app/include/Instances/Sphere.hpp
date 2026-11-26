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
    static unsigned int s_VBO;
    static unsigned int s_EBO;
    static int s_IndexCount;
    static int s_FaceIndexCount;
    static std::vector<float> s_HighlightEdgeVerts;

    Sphere(Vector3 Pos, Vector3 Sz);

    void draw(MainShaderState& shader);

    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::Sphere; }

    unsigned int getHighlightVAO() const override { return s_VAO; }
    unsigned int getHighlightIndexCount() const override { return (unsigned int)s_IndexCount; }
    const std::vector<float>& getHighlightEdgeVerts() const override {
        if (s_HighlightEdgeVerts.empty()) {
            s_HighlightEdgeVerts = buildGeometry().highlightEdgeVerts;
        }
        return s_HighlightEdgeVerts;
    }

    // 共有ジオメトリ(s_VAO)を未生成なら作る。Sphereインスタンスが無くても太陽と月の
    // 円盤を描けるよう、Rendererからも呼べる。要GLコンテキスト。
    static void initGeometry();
    static PrimitiveMeshData buildGeometry();
};
