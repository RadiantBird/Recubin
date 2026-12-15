#include <Instances/TriangularPrism.hpp>
#include <Util/MeshEdges.hpp>
#include <Core/PropertyRegistry.hpp>
#include <utility>

static const bool s_triangularPrismRegistered = [] {
    PropertyRegistry::registerClass("TriangularPrism", "BaseCube", {});
    return true;
}();

TextureHandle TriangularPrism::defaultTextureID;
unsigned int TriangularPrism::s_VAO = 0;
int TriangularPrism::s_IndexCount = 0;
std::vector<float> TriangularPrism::s_HighlightEdgeVerts;

// 正三角形を半径0.5の円に内接 (角度: 90°, 210°, 330°)
// A=(0.5, y, 0), B=(-0.25, y, 0.4330), C=(-0.25, y, -0.4330)
static const float TP_AX =  0.5f,   TP_AZ =  0.0f;
static const float TP_BX = -0.25f,  TP_BZ =  0.4330f;
static const float TP_CX = -0.25f,  TP_CZ = -0.4330f;

// インデックスバッファのリージョン境界 (buildGeometry の生成順)
// [0..3)   : Top   (Face::Top)
// [3..6)   : Bottom(Face::Bottom)
// [6..12)  : 面AB  (Face::Front)
// [12..18) : 面BC  (Face::Back)
// [18..24) : 面CA  (Face::Right)
static const int TP_TOP_OFF  = 0,  TP_TOP_COUNT  = 3;
static const int TP_BOT_OFF  = 3,  TP_BOT_COUNT  = 3;
static const int TP_AB_OFF   = 6,  TP_AB_COUNT   = 6;
static const int TP_BC_OFF   = 12, TP_BC_COUNT   = 6;
static const int TP_CA_OFF   = 18, TP_CA_COUNT   = 6;

PrimitiveMeshData TriangularPrism::buildGeometry() {
    PrimitiveMeshData geometry;
    std::vector<float>& vbo = geometry.vertices;
    std::vector<std::uint32_t>& ebo = geometry.indices;

    auto pushVert = [&](float px, float py, float pz,
                        float nx, float ny, float nz,
                        float u,  float v) {
        vbo.push_back(px); vbo.push_back(py); vbo.push_back(pz);
        vbo.push_back(nx); vbo.push_back(ny); vbo.push_back(nz);
        vbo.push_back(u);  vbo.push_back(v);
    };

    // トップ三角 (法線 +Y)
    {
        unsigned int base = (unsigned int)vbo.size() / 8;
        pushVert(TP_AX, 0.5f, TP_AZ,  0.f, 1.f, 0.f,  0.f, 0.f);
        pushVert(TP_BX, 0.5f, TP_BZ,  0.f, 1.f, 0.f,  1.f, 0.f);
        pushVert(TP_CX, 0.5f, TP_CZ,  0.f, 1.f, 0.f,  0.5f, 1.f);
        ebo.push_back(base); ebo.push_back(base+1); ebo.push_back(base+2);
    }

    // ボトム三角 (法線 -Y, 逆巻き)
    {
        unsigned int base = (unsigned int)vbo.size() / 8;
        pushVert(TP_AX, -0.5f, TP_AZ,  0.f, -1.f, 0.f,  0.f, 0.f);
        pushVert(TP_CX, -0.5f, TP_CZ,  0.f, -1.f, 0.f,  1.f, 0.f);
        pushVert(TP_BX, -0.5f, TP_BZ,  0.f, -1.f, 0.f,  0.5f, 1.f);
        ebo.push_back(base); ebo.push_back(base+1); ebo.push_back(base+2);
    }

    // 矩形面の追加ヘルパー (4頂点 + 2三角)
    auto addQuad = [&](float p0x, float p0y, float p0z,
                       float p1x, float p1y, float p1z,
                       float p2x, float p2y, float p2z,
                       float p3x, float p3y, float p3z,
                       float nx, float ny, float nz) {
        unsigned int base = (unsigned int)vbo.size() / 8;
        pushVert(p0x, p0y, p0z, nx, ny, nz, 0.f, 1.f);
        pushVert(p1x, p1y, p1z, nx, ny, nz, 0.f, 0.f);
        pushVert(p2x, p2y, p2z, nx, ny, nz, 1.f, 0.f);
        pushVert(p3x, p3y, p3z, nx, ny, nz, 1.f, 1.f);
        ebo.push_back(base); ebo.push_back(base+1); ebo.push_back(base+2);
        ebo.push_back(base); ebo.push_back(base+2); ebo.push_back(base+3);
    };

    // A-B 面の法線 (AB辺に垂直な外向きベクトル)
    {
        float ex = TP_BX - TP_AX, ez = TP_BZ - TP_AZ;
        float len = std::sqrt(ex*ex + ez*ez);
        float nx = ez / len, nz = -ex / len; // 外向きに回転
        addQuad(TP_AX, 0.5f, TP_AZ,  TP_AX, -0.5f, TP_AZ,
                TP_BX, -0.5f, TP_BZ, TP_BX,  0.5f, TP_BZ,
                nx, 0.f, nz);
    }

    // B-C 面
    {
        float ex = TP_CX - TP_BX, ez = TP_CZ - TP_BZ;
        float len = std::sqrt(ex*ex + ez*ez);
        float nx = ez / len, nz = -ex / len;
        addQuad(TP_BX, 0.5f, TP_BZ,  TP_BX, -0.5f, TP_BZ,
                TP_CX, -0.5f, TP_CZ, TP_CX,  0.5f, TP_CZ,
                nx, 0.f, nz);
    }

    // C-A 面
    {
        float ex = TP_AX - TP_CX, ez = TP_AZ - TP_CZ;
        float len = std::sqrt(ex*ex + ez*ez);
        float nx = ez / len, nz = -ex / len;
        addQuad(TP_CX, 0.5f, TP_CZ,  TP_CX, -0.5f, TP_CZ,
                TP_AX, -0.5f, TP_AZ, TP_AX,  0.5f, TP_AZ,
                nx, 0.f, nz);
    }

    geometry.faces[0] = {TP_AB_OFF, TP_AB_COUNT};
    geometry.faces[1] = {TP_BC_OFF, TP_BC_COUNT};
    geometry.faces[2] = {TP_TOP_OFF, TP_TOP_COUNT};
    geometry.faces[3] = {TP_BOT_OFF, TP_BOT_COUNT};
    geometry.faces[4] = {TP_CA_OFF, TP_CA_COUNT};
    geometry.faces[5] = {0, 0};
    geometry.highlightEdgeVerts = MeshEdges::extractHardEdges(vbo.data(), vbo.size() / 8, 8, 0,
                                                               ebo.data(), ebo.size(), 20.0f);

    return geometry;
}

TriangularPrism::TriangularPrism(Vector3 Pos, Vector3 Sz)
    : Named<TriangularPrism, BaseCube>(Pos, Sz)
{}

void TriangularPrism::draw(MainShaderState&) {}

std::shared_ptr<Instance> TriangularPrism::clone() const {
    auto copy = std::make_shared<TriangularPrism>(this->getPosition(), this->Size);
    PropertyRegistry::cloneFields(this, copy.get(), "TriangularPrism");
    cloneBaseCubeStateAndChildrenTo(copy);
    return copy;
}

std::vector<Vector3> TriangularPrism::getConvexVertices() const {
    return {
        { TP_AX,  0.5f, TP_AZ },
        { TP_BX,  0.5f, TP_BZ },
        { TP_CX,  0.5f, TP_CZ },
        { TP_AX, -0.5f, TP_AZ },
        { TP_BX, -0.5f, TP_BZ },
        { TP_CX, -0.5f, TP_CZ },
    };
}
