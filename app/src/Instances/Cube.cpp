#include <Instances/Cube.hpp>

#include <Core/PropertyRegistry.hpp>

static const bool s_cubeRegistered = [] {
    PropertyRegistry::registerClass("Cube", "BaseCube", {});
    return true;
}();

std::vector<float> Cube::s_HighlightEdgeVerts = {
    -.5f,-.5f,-.5f, .5f,-.5f,-.5f, .5f,-.5f,-.5f, .5f,.5f,-.5f,
    .5f,.5f,-.5f, -.5f,.5f,-.5f, -.5f,.5f,-.5f, -.5f,-.5f,-.5f,
    -.5f,-.5f,.5f, .5f,-.5f,.5f, .5f,-.5f,.5f, .5f,.5f,.5f,
    .5f,.5f,.5f, -.5f,.5f,.5f, -.5f,.5f,.5f, -.5f,-.5f,.5f,
    -.5f,-.5f,-.5f, -.5f,-.5f,.5f, .5f,-.5f,-.5f, .5f,-.5f,.5f,
    .5f,.5f,-.5f, .5f,.5f,.5f, -.5f,.5f,-.5f, -.5f,.5f,.5f};

std::vector<Vertex> createCubeVertices(float size) {
    const float h = size / 2.0f;
    std::vector<Vertex> vertices;
    struct Face { float nx, ny, nz; };
    constexpr Face faces[6] = {
        {0, 0, -1}, {0, 0, 1}, {0, 1, 0}, {0, -1, 0}, {1, 0, 0}, {-1, 0, 0}};
    for (const Face& face : faces) {
        Vector3 u;
        Vector3 v;
        if (face.ny > 0) { u = Vector3(-1, 0, 0); v = Vector3(0, 0, 1); }
        else if (face.ny < 0) { u = Vector3(-1, 0, 0); v = Vector3(0, 0, -1); }
        else { u = Vector3(face.nz, 0, -face.nx); v = Vector3(0, 1, 0); }
        constexpr float corners[4][2] = {{1, 1}, {1, -1}, {-1, -1}, {-1, 1}};
        constexpr float uv[4][2] = {{1, 1}, {1, 0}, {0, 0}, {0, 1}};
        for (int index = 0; index < 4; ++index) {
            Vertex vertex;
            vertex.Position = Vector3(
                (face.nx + corners[index][0] * u.x + corners[index][1] * v.x) * h,
                (face.ny + corners[index][0] * u.y + corners[index][1] * v.y) * h,
                (face.nz + corners[index][0] * u.z + corners[index][1] * v.z) * h);
            vertex.Normal = Vector3(face.nx, face.ny, face.nz);
            vertex.U = uv[index][0];
            vertex.V = uv[index][1];
            vertices.push_back(vertex);
        }
    }
    return vertices;
}

Cube::Cube(Vector3 Pos, Vector3 Sz)
    : Named<Cube, BaseCube>(Pos, Sz) {}

std::shared_ptr<Instance> Cube::clone() const {
    auto copy = std::make_shared<Cube>(getPosition(), Size);
    PropertyRegistry::cloneFields(this, copy.get(), "Cube");
    cloneBaseCubeStateAndChildrenTo(copy);
    return copy;
}
