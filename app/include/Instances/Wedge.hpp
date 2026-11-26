#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <vector>
#include <include/Core/GfxTexture.hpp>
#include <Core/PrimitiveMeshData.hpp>

class MainShaderState;

// 直角三角形の角柱（斜面つきブロック）。
// ローカル座標: YZ断面が直角三角形で X 方向に押し出す。
// 底面(-Y)と背面(+Z)が正方形、斜面は前方(-Z)の下端から背面(+Z)の上端へ上る。
class Wedge : public Named<Wedge, BaseCube> {
public:
    static constexpr const char* ClassName = "Wedge";

    static TextureHandle defaultTextureID;
    static unsigned int s_VAO;
    static unsigned int s_VBO;
    static unsigned int s_EBO;
    static int s_IndexCount;
    static std::vector<float> s_HighlightEdgeVerts;

    Wedge(Vector3 Pos, Vector3 Sz);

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
