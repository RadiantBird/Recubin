#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
namespace GuiAutomation {
struct RenderRequest {
    std::optional<std::string> capturePath;
    std::optional<std::string> captureWindowTitle;
    bool quit = false;
};
// Syntax-only parser hook used by regression tests; does not affect the live queue.
void configureFromArgs(int argc, char** argv);
void start();
void beforeNewFrame();
void afterNewFrame();
void registerLastItem(std::string_view id);
void registerTextValue(std::string_view id, std::string_view value);
RenderRequest finishRender();
void completeCapture(std::string_view path, bool success, std::string_view error);
bool enabled();
// --ui-automation-hidden が指定されたとき真(ウィンドウを表示せずに起動する)。--ui-automation なしでは常に偽。
bool hiddenWindow();
void registerSaveAsHandler(std::function<bool(const std::string&, bool)> handler);
}
