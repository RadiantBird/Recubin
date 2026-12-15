#pragma once
#include <Instances/GuiObject.hpp>
#include <Math/Vector2.hpp>
#include <Core/RCBNScriptSignal.hpp>

class ScreenGuiObject : public GuiObject {
public:
    Vector2 Position;
    bool    Locked           = false; // エディター用: ビューポートでのクリック選択・ドラッグ移動を受け付けない

    // マウスカーソルが要素内に入った瞬間に発火する（Roblox の MouseEnter 相当）
    std::shared_ptr<RCBNScriptSignal> Hovered;
    bool    m_wasHovered    = false; // エッジ判定用（Luau 非公開）

    explicit ScreenGuiObject(std::string className);
    virtual bool IsA(std::string name) override;
    virtual void setProperty(const std::string& name, const YAML::Node& val) override;
};
