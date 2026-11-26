#include <Instances/Cube.hpp>
#include <Instances/SurfaceGui.hpp>
#include <Instances/Canvas.hpp>
#include <Instances/MaterialInstance.hpp>
#include <Core/MainShaderState.hpp>
#include <GL/glew.h>
#include <GLFW/glfw3.h>
#include <include/Core/PropertyRegistry.hpp>

static const bool s_cubeRegistered = [] {
    PropertyRegistry::registerClass("Cube", "BaseCube", {});
    return true;
}();

TextureHandle Cube::defaultTextureID;
unsigned int Cube::s_VAO = 0;
unsigned int Cube::s_EBO = 0;
std::vector<float> Cube::s_HighlightEdgeVerts = {
    -.5f,-.5f,-.5f, .5f,-.5f,-.5f, .5f,-.5f,-.5f, .5f,.5f,-.5f,
    .5f,.5f,-.5f, -.5f,.5f,-.5f, -.5f,.5f,-.5f, -.5f,-.5f,-.5f,
    -.5f,-.5f,.5f, .5f,-.5f,.5f, .5f,-.5f,.5f, .5f,.5f,.5f,
    .5f,.5f,.5f, -.5f,.5f,.5f, -.5f,.5f,.5f, -.5f,-.5f,.5f,
    -.5f,-.5f,-.5f, -.5f,-.5f,.5f, .5f,-.5f,-.5f, .5f,-.5f,.5f,
    .5f,.5f,-.5f, .5f,.5f,.5f, -.5f,.5f,-.5f, -.5f,.5f,.5f};

// 頂点生成関数の実装
std::vector<Vertex> createCubeVertices(float size) {
    float h = size / 2.0f;
    std::vector<Vertex> v;

    struct Face { float nx, ny, nz; };
    Face faces[6] = {
        { 0, 0,-1}, { 0, 0, 1}, // Front, Back
        { 0, 1, 0}, { 0,-1, 0}, // Top, Bottom
        { 1, 0, 0}, {-1, 0, 0}  // Right, Left
    };

    for (int i = 0; i < 6; i++) {
        float nx = faces[i].nx, ny = faces[i].ny, nz = faces[i].nz;
        
        // 【修正】各面におけるテクスチャの「右方向(u)」と「上方向(v)」を厳密に定義
        Vector3 u, vv;
        if (ny > 0) { // Top
            // 垂直4面と同じ手法(cross(u,vv)=法線)に合わせて右方向を定義
            u = Vector3(-1, 0, 0); vv = Vector3(0, 0, 1);
        } else if (ny < 0) { // Bottom
            u = Vector3(-1, 0, 0); vv = Vector3(0, 0, -1);
        } else { // 垂直な4面 (Front, Back, Right, Left)
            // 法線に対する右方向を計算（面を正面から見たカメラの右方向と一致させる）
            u = Vector3(nz, 0, -nx);
            // 上方向は常に Y+
            vv = Vector3(0, 1, 0);
        }

        float p[4][2] = {{1.0f,1.0f}, {1.0f,-1.0f}, {-1.0f,-1.0f}, {-1.0f,1.0f}};
        
        // Renderer.cpp (stbi_set_flip_vertically_on_load(true)) に合わせたUV
        float uv[4][2] = {
            {1.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}, {0.0f, 1.0f}
        };

        for (int j = 0; j < 4; j++) {
            Vertex vert;
            // 明示的に定義した u, vv ベクトルを使用して位置を計算
            vert.Position.x = (nx + p[j][0] * u.x + p[j][1] * vv.x) * h;
            vert.Position.y = (ny + p[j][0] * u.y + p[j][1] * vv.y) * h;
            vert.Position.z = (nz + p[j][0] * u.z + p[j][1] * vv.z) * h;

            vert.Normal.x = nx; vert.Normal.y = ny; vert.Normal.z = nz;
            vert.U = uv[j][0]; vert.V = uv[j][1];
            v.push_back(vert);
        }
    }
    return v;
}

// Cubeコンストラクタの実装
Cube::Cube(Vector3 Pos, Vector3 Sz, TextureHandle defaultTex)
    : Named<Cube, BaseCube>(Pos, Sz)
{
    // faceTextures は廃止
}

namespace {

// 6面ぶんの描画スロット。直下の子とMaterialの子の収集結果をまとめる。
struct FaceSlots {
    TextureHandle textures[6];
    Decal*       decals[6];
    Texture*     texInsts[6];
    bool         surfaceGui[6];
    bool         claimed[6];  // 直下の子が面を占有済み(Materialの子で上書きしない)
    bool         any = false;
};

// Decal/Textureを面スロットへ割り当てる。fillOnlyUnclaimedが真のときは、直下の子が
// 占有済みの面を上書きしない(Materialの子の補完用)。偽のときは占有済みとして記録する。
void assignDecalOrTexture(Instance& child, FaceSlots& slots, bool fillOnlyUnclaimed) {
    if (child.IsA("Decal")) {
        auto& decal = static_cast<Decal&>(child);
        const int idx = static_cast<int>(decal.face);
        if (idx < 0 || idx >= 6 || (fillOnlyUnclaimed && slots.claimed[idx])) return;
        slots.textures[idx] = decal.TextureID;
        slots.decals[idx]   = &decal;
        slots.any = true;
        if (!fillOnlyUnclaimed) slots.claimed[idx] = true;
    } else if (child.IsA("Texture")) {
        auto& tex = static_cast<Texture&>(child);
        const int idx = static_cast<int>(tex.face);
        if (idx < 0 || idx >= 6 || (fillOnlyUnclaimed && slots.claimed[idx])) return;
        slots.texInsts[idx] = &tex;
        if (!slots.decals[idx]) slots.textures[idx] = tex.TextureID;
        slots.any = true;
        if (!fillOnlyUnclaimed) slots.claimed[idx] = true;
    }
}

} // namespace

// 描画の実装
void Cube::draw(MainShaderState& shader) {
    glBindVertexArray(s_VAO);

    // フェイスごとのデカール・テクスチャ収集
    FaceSlots slots;
    for (int i = 0; i < 6; i++) {
        slots.textures[i]   = defaultTextureID;
        slots.decals[i]     = nullptr;
        slots.texInsts[i]   = nullptr;
        slots.surfaceGui[i] = false;
        slots.claimed[i]    = false;
    }
    TextureHandle (&activeTextures)[6] = slots.textures;
    Decal*       (&activeDecals)[6]   = slots.decals;
    Texture*     (&activeTexInst)[6]  = slots.texInsts;
    bool         (&activeSurfaceGui)[6] = slots.surfaceGui;

    // 直下の子が優先。SurfaceGui/Canvasも面を占有するので、Materialの子は上書きしない。
    for (auto const& [name, child] : getChildren()) {
        if (child->IsA("Decal") || child->IsA("Texture")) {
            assignDecalOrTexture(*child, slots, false);
        } else if (child->getClassName() == "SurfaceGui") {
            auto* sg = static_cast<SurfaceGui*>(child.get());
            int idx = static_cast<int>(sg->face);
            if (idx >= 0 && idx < 6 && sg->contributesBakedVisualOverride() &&
                !activeDecals[idx]) {
                activeTextures[idx]   = sg->m_texID;
                activeSurfaceGui[idx] = true;
                slots.claimed[idx]    = true;
                slots.any = true;
            }
        } else if (child->getClassName() == "Canvas") {
            auto* cv = static_cast<Canvas*>(child.get());
            cv->ensureGPU();
            int idx = static_cast<int>(cv->face);
            if (idx >= 0 && idx < 6 && cv->m_texID && !activeDecals[idx]) {
                activeTextures[idx]   = cv->m_texID;
                activeSurfaceGui[idx] = true;  // 同じ isSurfaceGui=1 ブレンド経路を再利用
                slots.claimed[idx]    = true;
                slots.any = true;
            }
        }
    }

    // 参照中のMaterialの子Decal/Textureで、直下の子が占有していない面を補う。
    if (auto materialInstance = getMaterialInstance()) {
        for (auto const& [name, child] : materialInstance->getChildren()) {
            if (child->IsA("Decal") || child->IsA("Texture"))
                assignDecalOrTexture(*child, slots, true);
        }
    }
    const bool anyFaceOverride = slots.any;

    if (!anyFaceOverride) {
        // 面子要素が1つもない場合: 6面すべて素材同一のため1ドローで短絡
        shader.setColor(Color4(Color.r, Color.g, Color.b, Color.a));
        shader.setUvScale(1.0f, 1.0f);
        shader.setSurfaceGui(0.0f);
        shader.setTextureTintColor(Color4(1.0f, 1.0f, 1.0f, 1.0f));
        shader.setUseTextureTint(0.0f);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, defaultTextureID.glName());
        shader.flush();
        glDrawElements(GL_TRIANGLES, 36, GL_UNSIGNED_INT, 0);
        return;
    }

    // フェイスごとのサイズ (u軸, v軸) — StudsPerTile の計算に使用
    // 0 Front(Z-), 1 Back(Z+): X幅, Y高さ
    // 2 Top(Y+), 3 Bottom(Y-): X幅, Z高さ
    // 4 Right(X+), 5 Left(X-): Z幅, Y高さ
    float faceSizeU[6] = { Size.x, Size.x, Size.x, Size.x, Size.z, Size.z };
    float faceSizeV[6] = { Size.y, Size.y, Size.z, Size.z, Size.y, Size.y };

    for (int i = 0; i < 6; i++) {
        if (activeDecals[i]) {
            const Color4& dc = activeDecals[i]->Color;
            shader.setColor(Color4(Color.r, Color.g, Color.b, Color.a));
            shader.setUvScale(1.0f, 1.0f);
            shader.setSurfaceGui(0.0f);
            shader.setTextureTintColor(Color4(dc.r, dc.g, dc.b, dc.a));
            shader.setUseTextureTint(1.0f);
        } else if (activeTexInst[i]) {
            const Color4& tc = activeTexInst[i]->Color;
            float su = activeTexInst[i]->StudsPerTileU;
            float sv = activeTexInst[i]->StudsPerTileV;
            float scaleU = (su > 0.0f) ? faceSizeU[i] / su : 1.0f;
            float scaleV = (sv > 0.0f) ? faceSizeV[i] / sv : 1.0f;
            shader.setColor(Color4(Color.r, Color.g, Color.b, Color.a));
            shader.setUvScale(scaleU, scaleV);
            shader.setSurfaceGui(0.0f);
            shader.setTextureTintColor(Color4(tc.r, tc.g, tc.b, tc.a));
            shader.setUseTextureTint(1.0f);
        } else if (activeSurfaceGui[i]) {
            shader.setColor(Color4(Color.r, Color.g, Color.b, Color.a));
            shader.setUvScale(1.0f, 1.0f);
            shader.setSurfaceGui(1.0f);
            shader.setTextureTintColor(Color4(1.0f, 1.0f, 1.0f, 1.0f));
            shader.setUseTextureTint(0.0f);
        } else {
            shader.setColor(Color4(Color.r, Color.g, Color.b, Color.a));
            shader.setUvScale(1.0f, 1.0f);
            shader.setSurfaceGui(0.0f);
            shader.setTextureTintColor(Color4(1.0f, 1.0f, 1.0f, 1.0f));
            shader.setUseTextureTint(0.0f);
        }

        glActiveTexture(GL_TEXTURE0);
        TextureHandle tex = activeTextures[i];
        if (!tex) tex = defaultTextureID;
        glBindTexture(GL_TEXTURE_2D, tex.glName());
        shader.flush();
        glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, (void*)(uintptr_t)(i * 6 * sizeof(unsigned int)));
    }
}

std::shared_ptr<Instance> Cube::clone() const {
    auto copy = std::make_shared<Cube>(this->getPosition(), this->Size, Cube::defaultTextureID);
    PropertyRegistry::cloneFields(this, copy.get(), "Cube");
    cloneBaseCubeStateAndChildrenTo(copy);
    return copy;
}
