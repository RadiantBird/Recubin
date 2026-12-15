#pragma once
#include <include/Instances/Decal.hpp>
#include <Util/Color4.hpp>
#include <string>

class Texture : public Instance {
public:
    Face         face          = Face::Front;
    std::string  texturePath;
    Color4       Color;
    float        StudsPerTileU = 1.0f;
    float        StudsPerTileV = 1.0f;

    Texture(std::string texturePath = {}, Face targetFace = Face::Front);
    virtual ~Texture();

    virtual std::string getClassName() override;
    virtual bool IsA(std::string className) override;
    virtual void setProperty(const std::string& name, const YAML::Node& value) override;
    virtual std::shared_ptr<Instance> clone() const override;

    void setFace(Face f);
    // パスからテクスチャを読み込み texturePath を更新する（FileRef.Source 経由でも使用）
    void setTexturePath(const std::string& path);
};
