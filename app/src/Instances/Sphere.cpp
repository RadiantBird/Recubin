#include <Instances/Sphere.hpp>
#include <cmath>
#include <include/Core/PropertyRegistry.hpp>

static const bool s_sphereRegistered = [] {
    PropertyRegistry::registerClass("Sphere", "BaseCube", {});
    return true;
}();

TextureHandle Sphere::defaultTextureID;
unsigned int Sphere::s_VAO = 0;
int Sphere::s_IndexCount = 0;
int Sphere::s_FaceIndexCount = 0;
std::vector<float> Sphere::s_HighlightEdgeVerts;

static const int SPH_RES = 16;

PrimitiveMeshData Sphere::buildGeometry() {
    PrimitiveMeshData geometry;
    std::vector<float>& vbo = geometry.vertices;
    std::vector<std::uint32_t>& ebo = geometry.indices;

    auto pushFace = [&](std::size_t faceIndex, Vector3 normal, Vector3 right, Vector3 up) {
        unsigned int offset = (unsigned int)vbo.size() / 8;
        const std::uint32_t firstIndex = static_cast<std::uint32_t>(ebo.size());
        for (int y = 0; y <= SPH_RES; ++y) {
            for (int x = 0; x <= SPH_RES; ++x) {
                float fx = (float)x / SPH_RES;
                float fy = (float)y / SPH_RES;
                
                // キューブの面上の点
                Vector3 p = normal * 0.5f + right * (fx - 0.5f) + up * (fy - 0.5f);
                
                // 正規化して球体にする
                Vector3 n = p.normalize();
                Vector3 pos = n * 0.5f;

                vbo.push_back(pos.x); vbo.push_back(pos.y); vbo.push_back(pos.z);
                vbo.push_back(n.x);   vbo.push_back(n.y);   vbo.push_back(n.z);
                vbo.push_back(fx);    vbo.push_back(fy);
            }
        }

        for (int y = 0; y < SPH_RES; ++y) {
            for (int x = 0; x < SPH_RES; ++x) {
                unsigned int i0 = offset + y * (SPH_RES + 1) + x;
                unsigned int i1 = i0 + 1;
                unsigned int i2 = i0 + (SPH_RES + 1);
                unsigned int i3 = i2 + 1;
                // CCW (外向き)
                ebo.push_back(i0); ebo.push_back(i2); ebo.push_back(i1);
                ebo.push_back(i1); ebo.push_back(i2); ebo.push_back(i3);
            }
        }

        geometry.faces[faceIndex] = {
            firstIndex,
            static_cast<std::uint32_t>(SPH_RES * SPH_RES * 6)
        };
    };

    // Face enum の順序に合わせる: Front, Back, Top, Bottom, Right, Left
    // Front (-Z)
    pushFace(0, Vector3(0, 0, -1), Vector3(1, 0, 0), Vector3(0, 1, 0));
    // Back (+Z)
    pushFace(1, Vector3(0, 0, 1), Vector3(-1, 0, 0), Vector3(0, 1, 0));
    // Top (+Y)
    pushFace(2, Vector3(0, 1, 0), Vector3(1, 0, 0), Vector3(0, 0, 1));
    // Bottom (-Y)
    pushFace(3, Vector3(0, -1, 0), Vector3(1, 0, 0), Vector3(0, 0, -1));
    // Right (+X)
    pushFace(4, Vector3(1, 0, 0), Vector3(0, 0, 1), Vector3(0, 1, 0));
    // Left (-X)
    pushFace(5, Vector3(-1, 0, 0), Vector3(0, 0, -1), Vector3(0, 1, 0));

    constexpr int EDGE_SEGMENTS = 48;
    constexpr float TWO_PI = 6.28318530718f;
    auto addCircle = [&geometry](auto point) {
        for (int i = 0; i < EDGE_SEGMENTS; ++i) {
            const float a0 = TWO_PI * i / EDGE_SEGMENTS;
            const float a1 = TWO_PI * (i + 1) / EDGE_SEGMENTS;
            const Vector3 p0 = point(a0);
            const Vector3 p1 = point(a1);
            geometry.highlightEdgeVerts.insert(geometry.highlightEdgeVerts.end(),
                {p0.x, p0.y, p0.z, p1.x, p1.y, p1.z});
        }
    };
    addCircle([](float a) { return Vector3(std::cos(a) * 0.5f, 0.0f, std::sin(a) * 0.5f); });
    addCircle([](float a) { return Vector3(std::cos(a) * 0.5f, std::sin(a) * 0.5f, 0.0f); });
    addCircle([](float a) { return Vector3(0.0f, std::cos(a) * 0.5f, std::sin(a) * 0.5f); });

    return geometry;
}

Sphere::Sphere(Vector3 Pos, Vector3 Sz)
    : Named<Sphere, BaseCube>(Pos, Sz)
{}

void Sphere::draw(MainShaderState&) {}

std::shared_ptr<Instance> Sphere::clone() const {
    auto copy = std::make_shared<Sphere>(this->getPosition(), this->Size);
    PropertyRegistry::cloneFields(this, copy.get(), "Sphere");
    cloneBaseCubeStateAndChildrenTo(copy);
    return copy;
}
