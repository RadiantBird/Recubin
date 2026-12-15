#include <Instances/GuiObject.hpp>
#include <include/Core/PropertyRegistry.hpp>

static const bool s_guiObjectRegistered = []{
    using namespace PropertyRegistry;
    auto font = enumProp<&GuiObject::Font>("Font", {{"Default", 0}, {"DotGothic16", 1}, {"MPlus", 2}}, true);
    font.noEditor().yamlReadWith([](Instance* instance, const YAML::Node& value) {
        if (!value.IsScalar()) return false;
        const std::string name = value.as<std::string>();
        if (name == "Default" || name == "DotGothic16" || name == "MPlus") return false;
        auto* gui = static_cast<GuiObject*>(instance);
        gui->FontFile = name;
        gui->UseFontFile = true;
        gui->Font = SystemFont::Default;
        return true;
    });
    registerClass("GuiObject", {
        field   <&GuiObject::Size>   ("Size", 0, 10000, 1),
        enumProp<&GuiObject::NormType>("Norm", {{"Pixel",0},{"Scale",1}}, /*yamlAsString*/true),
        field   <&GuiObject::Active> ("Active"),
        field   <&GuiObject::Visible>("Visible"),
        field   <&GuiObject::BackgroundColor>("BackgroundColor"),
        field   <&GuiObject::ZIndex> ("ZIndex"),
        field   <&GuiObject::FontSize>("FontSize", 0, 200, 1),
        field   <&GuiObject::UseFontFile>("UseFontFile"),
        std::move(font),
        instanceRefField<&GuiObject::FontFile>("FontFile", "FontFile").omitEmpty().noEditor(),
        method_prop<&GuiObject::getTransparency, &GuiObject::setTransparency>("Transparency")
            .noYaml().noClone().noEditor(),
    });
    return true;
}();

GuiObject::GuiObject(std::string className) : Instance(className) {}

bool GuiObject::IsA(std::string name) {
    if (name == "GuiObject") return true;
    return Instance::IsA(name);
}

bool GuiObject::hasRenderableOwnContent() {
    constexpr float GUI_ALPHA_EPSILON = 0.001f;
    if (!Visible) return false;
    if (BackgroundColor.a > GUI_ALPHA_EPSILON) return true;

    if (auto* text = textContent(); text && !text->Text.empty() &&
        text->TextColor.a > GUI_ALPHA_EPSILON) {
        return true;
    }
    if (auto* image = imageContent(); image && !image->path.empty()) {
        return true;
    }
    return false;
}

bool GuiObject::hasRenderableContent() {
    if (!Visible) return false;
    if (hasRenderableOwnContent()) return true;

    for (auto const& [name, child] : getChildren()) {
        (void)name;
        if (!child->IsA("GuiObject")) continue;
        if (static_cast<GuiObject*>(child.get())->hasRenderableContent()) {
            return true;
        }
    }
    return false;
}

void GuiObject::setProperty(const std::string& name, const YAML::Node& val) {
    if (name == "FontFile" && val.IsScalar() && !val.as<std::string>("").empty())
        UseFontFile = true;
    if (PropertyRegistry::loadProperty(this, "GuiObject", name, val)) return;
    Instance::setProperty(name, val);
}
