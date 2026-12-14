#pragma once

#include <include/imgui/imgui.h>

#include <string>
#include <string_view>

class ImagePreviewProvider;

bool isPreviewImagePath(std::string_view path);
void drawImagePreviewTooltip(ImagePreviewProvider* provider, const std::string& storedPath);
