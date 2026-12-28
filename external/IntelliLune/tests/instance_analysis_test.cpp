#include "intellilune/LanguageService.hpp"
#include <nlohmann/json.hpp>
#include <yaml-cpp/yaml.h>
#include <stdexcept>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <sstream>
#include <string>

using intellilune::LuauLanguageService;
using intellilune::SceneNode;
using json = nlohmann::json;

namespace {
std::string readText(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::in);
    if (!input) {
        throw std::runtime_error("Cannot read " + path.string());
    }
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}

std::string newScriptSource(const std::filesystem::path& path) {
    const YAML::Node document = YAML::LoadFile(path.string());
    std::function<std::string(const YAML::Node&)> findScript = [&](const YAML::Node& node) {
        if (node.IsMap() && node["Name"].as<std::string>("") == "NewScript" &&
            node["EmbeddedSource"].IsDefined()) {
            return node["EmbeddedSource"].as<std::string>();
        }
        if (node.IsMap()) {
            for (const auto& entry : node) {
                const std::string result = findScript(entry.second);
                if (!result.empty()) {
                    return result;
                }
            }
        } else if (node.IsSequence()) {
            for (const auto& entry : node) {
                const std::string result = findScript(entry);
                if (!result.empty()) {
                    return result;
                }
            }
        }
        return std::string{};
    };
    return findScript(document);
}

bool require(bool condition, std::string_view message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
    }
    return condition;
}

json rpc(const LuauLanguageService& service, const char* method, const std::string& source,
         std::size_t line, std::size_t character) {
    const json request = {{"jsonrpc", "2.0"}, {"id", 1}, {"method", method},
                          {"params", {{"textDocument", {{"text", source}}},
                                       {"position", {{"line", line}, {"character", character}}}}}};
    const json response = json::parse(service.handleJsonRpc(request.dump()));
    return response.at("result");
}

std::size_t column(const std::string& source, std::size_t line, const char* word) {
    std::istringstream input(source);
    std::string current;
    for (std::size_t i = 0; std::getline(input, current); ++i) {
        if (i == line) {
            const auto result = current.find(word);
            if (result == std::string::npos) {
                throw std::runtime_error(std::string("Missing token: ") + word);
            }
            return result;
        }
    }
    throw std::runtime_error("Missing line " + std::to_string(line));
}

SceneNode scene() {
    return SceneNode{"workspace", "Workspace", {
        SceneNode{"SpecialCube", "Cube", {
            SceneNode{"NewScript", "Script", {}}}}}};
}
}

int main() {
    const std::string api = readText("RCBN.luah");
    const std::string source = newScriptSource("assets/scenes/test_scene.yaml");
    bool passed = true;
    passed &= require(source.find("local cube = script.Parent") != std::string::npos,
                      "NewScript source was not loaded");

    LuauLanguageService service;
    auto sceneApi = api;
    const std::string workspace = "declare workspace: Workspace";
    sceneApi.erase(sceneApi.find(workspace), workspace.size());
    service.setDefinition("@recubin/api", sceneApi);
    service.setSceneTree(scene());
    service.setCurrentScriptPath("SpecialCube\\NewScript");

    const auto parent = rpc(service, "textDocument/hover", source, 1, column(source, 1, "Parent"));
    const auto world = rpc(service, "textDocument/hover", source, 3, column(source, 3, "WorldPosition"));
    const auto color = rpc(service, "textDocument/hover", source, 8, column(source, 8, "Color"));
    passed &= require(parent["contents"]["value"].get<std::string>() == "Cube @ SpecialCube",
                      "script.Parent did not resolve to Cube");
    passed &= require(world["contents"]["value"].get<std::string>() == "Vector3",
                      "WorldPosition hover did not resolve to Vector3");
    passed &= require(color["contents"]["value"].get<std::string>() == "Color4",
                      "Color hover did not resolve to Color4");

    const auto completion = rpc(service, "textDocument/completion", "local cube = script.Parent\ncube.", 1, 5);
    passed &= require(completion["items"].is_array(), "completion response has no items");
    bool worldFound = false;
    bool colorFound = false;
    for (const auto& item : completion["items"]) {
        worldFound |= item.value("label", "") == "WorldPosition";
        colorFound |= item.value("label", "") == "Color";
    }
    passed &= require(worldFound, "WorldPosition is absent from completion");
    passed &= require(colorFound, "Color is absent from completion");

    const std::string invalidSource =
        "--!strict\nlocal cube = script.Parent\ncube.Color = 1\n";
    const auto diagnostics = rpc(service, "textDocument/diagnostic", invalidSource, 0, 0);
    passed &= require(diagnostics.at("items").dump().find("Color4") != std::string::npos &&
                      diagnostics.at("items").dump().find("number") != std::string::npos,
                      "invalid Color assignment produced no diagnostic");

    LuauLanguageService plain;
    const std::string plainSource = "local value = { Position = { x = 1, y = 2, z = 3 } }\nlocal position = value.Position\n";
    const auto plainHover = rpc(plain, "textDocument/hover", plainSource, 1, column(plainSource, 1, "Position"));
    passed &= require(plainHover["contents"]["value"].get<std::string>().find("x") != std::string::npos,
                      "plain Luau table inference failed");
    const std::string assignment = "--!strict\nlocal obj = { Position = 1 }\nobj.Position = 2";
    const auto left = rpc(plain, "textDocument/hover", assignment, 2, 4);
    passed &= require(left.at("contents").at("value") == "number", "missing assignment type");

    plain.setDefinition("@recubin/api", api);
    const std::string typed = "--!strict\nlocal function update(c: Cube)\n"
                              "c.WorldPosition = c.WorldPosition\nc.Color = c.Color\nend";
    const auto position = rpc(plain, "textDocument/hover", typed, 2, 2);
    const auto tint = rpc(plain, "textDocument/hover", typed, 3, 2);
    passed &= require(position.at("contents").at("value") == "Vector3", "typed position write");
    passed &= require(tint.at("contents").at("value") == "Color4", "typed color write");
    if (!passed) {
        return 1;
    }
    std::cout << "instance_analysis_test passed\n";
    return 0;
}
