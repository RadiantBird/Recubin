#include <Instances/Cube.hpp>
#include <include/Core/PropertyRegistry.hpp>

static const bool s_cubeRegistered = [] {
    PropertyRegistry::registerClass("Cube", "BaseCube", {});
    return true;
}();

TextureHandle Cube::defaultTextureID;
unsigned int Cube::s_VAO = 0;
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

void Cube::draw(MainShaderState&) {
    // Legacy renderer hook; SDL GPU owns primitive drawing.
}

std::shared_ptr<Instance> Cube::clone() const {
    auto copy = std::make_shared<Cube>(this->getPosition(), this->Size, Cube::defaultTextureID);
    PropertyRegistry::cloneFields(this, copy.get(), "Cube");
    cloneBaseCubeStateAndChildrenTo(copy);
    return copy;
}
