#pragma once

#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Named.hpp>
#include <include/Math/Vector3.hpp>
#include <include/Math/Vector2.hpp>
#include <Util/Color4.hpp>
#include <vector>
#include <span>
#include <string>
#include <cstdint>

class MainShaderState;

// MeshCube::raycastLocal() の結果。ヒットした三角形のUVをバリセントリック補間した値を持つ
struct MeshHitResult {
    bool    hit = false;
    float   t   = 0.0f;
    Vector2 uv;
};

// GLBメッシュの頂点。単位空間(最大軸が1.0になるよう正規化・中心化済み)で保持する。
struct MeshVertex {
    Vector3 Position;
    Vector3 Normal;
    float U, V;
    float MatAlpha = 1.0f; // マテリアルのbaseColorFactor.a (透過素材対応)
};

// CPU-side material ranges used by the SDL GPU renderer.  firstIndex and
// indexCount refer to the MeshCube index array.  textureIndex is one-based;
// zero means that the material has no embedded base-color image.
enum class MeshAlphaMode {
    Opaque,
    Mask,
    Blend,
};

struct MeshMaterialSection {
    std::uint32_t firstIndex = 0;
    std::uint32_t indexCount = 0;
    Color4 baseColor;
    std::uint32_t textureIndex = 0;
    MeshAlphaMode alphaMode = MeshAlphaMode::Opaque;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};

struct MeshEmbeddedTexture {
    std::vector<unsigned char> bytes;
};

class MeshCube : public Named<MeshCube, BaseCube> {
public:
    static constexpr const char* ClassName = "MeshCube";

    MeshCube(Vector3 Pos, Vector3 Sz);
    virtual ~MeshCube();

    std::string MeshFile; // GLBファイルパス(空文字なら未ロード)

    // Legacy renderer compatibility hook. SDL GPU consumes the CPU data below.
    void draw(MainShaderState& shader);

    virtual void setProperty(const std::string& name, const YAML::Node& value) override;
    std::shared_ptr<Instance> clone() const override;

    PhysicsShape getPhysicsShape() const override { return PhysicsShape::ConvexMesh; }
    std::vector<Vector3> getConvexVertices() const override;

    unsigned int getHighlightVAO() const override;
    unsigned int getHighlightIndexCount() const override;
    const std::vector<float>& getHighlightEdgeVerts() const override;

    // GLBファイルをロードしてCPUメッシュ・マテリアル・埋め込み画像を再構築する。
    // 失敗時は要求パスをMeshFileへ保持し、単位ボックスのフォールバックへ切り替える。
    bool loadFromGLB(const std::string& path);

    bool hasGeometry() const { return m_fallbackActive || (!m_cpuVertices.empty() && !m_cpuIndices.empty()); }
    bool isUsingFallback() const { return m_fallbackActive; }
    std::span<const MeshVertex> cpuVertices() const { return m_cpuVertices; }
    std::span<const unsigned int> cpuIndices() const { return m_cpuIndices; }
    std::span<const MeshMaterialSection> cpuMaterialSections() const { return m_materialSections; }
    std::span<const MeshEmbeddedTexture> cpuEmbeddedTextures() const { return m_embeddedTextures; }
    std::uint64_t cpuGeometryRevision() const { return m_cpuGeometryRevision; }
    // Legacy OpenGL getters remain until the old Renderer is removed. They do
    // not create or access GL objects.
    unsigned int getVAO() const { return 0; }
    unsigned int getIndexCount() const { return 0; }

    // 全MeshVertexのU/Vそれぞれのmin/maxを走査し、範囲(max-min)が閾値未満なら
    // 縮退(UV未設定/重複)と判定してfalseを返す。
    bool hasValidUV() const;

    // xatlasでUVを再生成する。成功時はm_cpuVertices/m_cpuIndicesを新しい配列に
    // 差し替えてtrueを返す。失敗時は既存ジオメトリを一切変更せずfalseを返す。
    // CPU側のジオメトリ差し替え後にAABBとハイライト辺を再計算する。
    bool regenerateUV();

    // Legacy name retained for callers; this no longer uploads to OpenGL.
    void uploadToGPU();

    // MeshCubeのローカル空間(loadFromGLB時に最大軸1.0で正規化・中心化済み)でのレイ原点・方向を
    // 受け取り、m_cpuVertices/m_cpuIndicesの三角形をMöller–Trumbore法で走査してレイに最も近い
    // (tが最小の)交点のUVを返す。ローカル→ワールド変換は呼び出し側の責務。PhysXには触れない。
    MeshHitResult raycastLocal(const Vector3& localOri, const Vector3& localDir) const;

private:
    bool m_fallbackActive = false;

    std::vector<MeshVertex>   m_cpuVertices;
    std::vector<unsigned int> m_cpuIndices;
    std::vector<MeshMaterialSection> m_materialSections;
    std::vector<MeshEmbeddedTexture> m_embeddedTextures;
    std::uint64_t m_cpuGeometryRevision = 0;
    std::vector<float>        m_highlightEdgeVerts;

    // ローカル空間AABB(uploadToGPUで算出)。Face貼りDecalの射影範囲に使用する
    Vector3 m_localBoundsMin;
    Vector3 m_localBoundsMax;

    void activateFallback(const std::string& requestedPath);
};
