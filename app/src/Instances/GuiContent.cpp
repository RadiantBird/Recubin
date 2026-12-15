#include <Instances/GuiContent.hpp>

void ImageContent::setImage(const std::string& p) {
    path = p;
    textureID = TextureHandle{};
}
