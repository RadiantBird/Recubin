#pragma once
#include <Instances/WorldGuiObject.hpp>
#include <Instances/Named.hpp>
#include <Instances/Decal.hpp>
#include <cstdint>

class SurfaceGui : public Named<SurfaceGui, WorldGuiObject> {
public:
    static constexpr const char* ClassName = "SurfaceGui";

    Face face = Face::Front;

    // SurfaceGui が実際に描画する直接子かを共通判定する。
    static bool isRenderableDirectChild(Instance* child);
    bool hasRenderableDirectChild();
    // Cube面の通常描画を、ベイク済みSurfaceGuiで実際に上書きするか。
    // Rendererのインスタンシング判定とCube::draw()で同じ条件を使う。
    bool contributesBakedVisualOverride();
    // 自身の背景と直接子が生成するピクセルだけから署名を作る。
    std::uint64_t computeRenderContentSignature(float defaultFontSize);

    SurfaceGui();
    ~SurfaceGui();
    bool IsA(std::string name) override;
    void setProperty(const std::string& name, const YAML::Node& val) override;
    std::shared_ptr<Instance> clone() const override;
};
