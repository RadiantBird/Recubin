#pragma once

#include <include/Math/Matrix4.hpp>
#include <include/Instances/BaseCube.hpp>
#include <include/Instances/Decal.hpp>
#include <include/Instances/Named.hpp>
#include <include/Instances/Texture.hpp>
#include <vector>

// 頂点構造体
struct Vertex {
    Vector3 Position;  
    Vector3 Normal;    
    float U, V;        

    Vertex() : Position(0, 0, 0), Normal(0, 0, 0), U(0), V(0) {}
};

// 頂点生成関数の宣言
std::vector<Vertex> createCubeVertices(float size);

class Cube : public Named<Cube, BaseCube> {
    public:
        static constexpr const char* ClassName = "Cube";

        static std::vector<float> s_HighlightEdgeVerts;

        // コンストラクタ
        Cube(Vector3 Pos, Vector3 Sz);

        // メソッドの宣言
        std::shared_ptr<Instance> clone() const override;

        const std::vector<float>& getHighlightEdgeVerts() const override { return s_HighlightEdgeVerts; }
};
