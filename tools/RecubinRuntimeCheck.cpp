#include "../archive/sdk-static/include/recubin.h"

#include <iostream>
#include <string>

namespace {

constexpr const char* SCENE_PATH = "assets/scenes/test_scene.yaml";

bool check(bool condition, const std::string& message) {
    std::cout << "[RecubinRuntimeCheck] " << (condition ? "PASS: " : "FAIL: ")
              << message << '\n';
    return condition;
}

} // namespace

int main() {
    int failures = 0;
    recubin::EngineConfig config;
    config.scenePath = SCENE_PATH;
    config.windowTitle = "Recubin Runtime Check";
    config.windowWidth = 320;
    config.windowHeight = 240;
    config.visible = false;

    recubin::Engine engine;
    if (!check(engine.initialize(config), "initialize with an invisible window")) {
        std::cerr << "[RecubinRuntimeCheck] error: " << engine.lastError() << '\n';
        return 1;
    }
    if (!check(engine.isInitialized() && engine.workspace() != nullptr,
               "initialized engine exposes a workspace")) {
        ++failures;
    }
    if (!check(engine.step(1.0f / 60.0f), "step succeeds after initialization")) {
        ++failures;
    }
    if (!check(engine.loadScene(SCENE_PATH), "loadScene succeeds after initialization")) {
        ++failures;
    }
    if (!check(engine.step(1.0f / 60.0f), "step succeeds after scene reload")) {
        ++failures;
    }

    engine.shutdown();
    if (!check(!engine.isInitialized(), "shutdown clears initialized state")) {
        ++failures;
    }

    config.visible = true;
    if (!check(engine.initialize(config), "reinitialize with a visible window")) {
        std::cerr << "[RecubinRuntimeCheck] error: " << engine.lastError() << '\n';
        return 1;
    }
    if (!check(engine.step(1.0f / 60.0f), "step succeeds after reinitialize")) {
        ++failures;
    }
    engine.shutdown();
    if (!check(!engine.isInitialized(), "final shutdown clears initialized state")) {
        ++failures;
    }

    std::cout << "[RecubinRuntimeCheck] failures=" << failures << '\n';
    return failures == 0 ? 0 : 1;
}
