#include <optional>
#include <Core/FeatureGates.hpp>
#include <Core/SceneLoader.hpp>
#include <Core/FileLoader.hpp>
#include <Core/BaseCubeFactory.hpp>
#include <Instances/System.hpp>
#include <Instances/TextFile.hpp>
#include <Instances/Workspace.hpp>
#include <Instances/Camera.hpp>
#include <Instances/Spatial.hpp>
#include <Instances/MeshCube.hpp>
#include <Instances/LiquidCube.hpp>
#include <Instances/SpawnLocation.hpp>
#include <Instances/Script.hpp>
#include <Instances/Model.hpp>
#include <Instances/Decal.hpp>
#include <Instances/SurfaceMark.hpp>
#include <Instances/Texture.hpp>
#include <Instances/Canvas.hpp>
#include <Instances/Highlight.hpp>
#include <Instances/Sound.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/PointLight.hpp>
#include <Instances/SpotLight.hpp>
#include <Instances/PostEffect.hpp>
#include <Instances/AppImage.hpp>
#include <Core/PhysicalFileInstanceRegistry.hpp>
#include <functional>
#include <algorithm>
#include <Instances/SignalEvent.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/PathfindingService.hpp>
#include <Instances/MaterialService.hpp>
#include <Instances/MaterialInstance.hpp>
#include <Core/PropertyRegistry.hpp>
#include <Core/AssetDependencies.hpp>
#include <Instances/Animation.hpp>
#include <Instances/StarterCharacter.hpp>
#include <Instances/Skybox.hpp>
#include <Instances/Sun.hpp>
#include <Instances/Moon.hpp>
#include <include/Core/Terrain.hpp>
#include <Instances/Rope.hpp>
#include <Instances/Spring.hpp>
#include <Instances/PrismaticConstraint.hpp>
#include <Instances/Rod.hpp>
#include <Instances/Weld.hpp>
#include <Instances/Motor.hpp>
#include <Instances/Motor6D.hpp>
#include <Instances/Gyro.hpp>
#include <Instances/BallSocket.hpp>
#include <Instances/NoCollision.hpp>
#include <Instances/ValueBase.hpp>
#include <Instances/IntValue.hpp>
#include <Instances/BoolValue.hpp>
#include <Instances/StringValue.hpp>
#include <Instances/NumberValue.hpp>
#include <Instances/Vector3Value.hpp>
#include <Instances/Color4Value.hpp>
#include <Instances/CFrameValue.hpp>
#include <Instances/QuaternionValue.hpp>
#include <Instances/ObjectValue.hpp>
#include <Instances/Attachment.hpp>
#include <Instances/Force.hpp>
#include <Instances/TextLabel.hpp>
#include <Instances/TextButton.hpp>
#include <Instances/ImageLabel.hpp>
#include <Instances/ImageButton.hpp>
#include <Instances/SurfaceGui.hpp>
#include <Instances/BillboardGui.hpp>
#include <Instances/ProximityPrompt.hpp>
#include <Instances/Folder.hpp>
#include <Instances/Tool.hpp>
#include <Instances/Users.hpp>
#include <Instances/LocalScript.hpp>
#include <Instances/ModuleScript.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/Weather.hpp>
#include <Core/User.hpp>
#include <Core/AudioService.hpp>
#include <Util/Logger.hpp>
#include <Util/AtomicFile.hpp>
#include <Util/AssetPath.hpp>
#include <Util/InstanceOrdering.hpp>
#include <iostream>
#include <fstream>
#include <memory>
#include <filesystem>
#include <vector>
#include <cctype>
#include <stdexcept>

#ifdef _WIN32
#include <windows26.h>
#endif

void SceneLoader::LoadContext::registerMergeInstance(
    const std::string& className,
    std::shared_ptr<Instance> instance) {
    if (instance) mergeInstances[className] = std::move(instance);
}

std::shared_ptr<Instance> SceneLoader::LoadContext::findMergeInstance(
    const std::string& className) const {
    const auto it = mergeInstances.find(className);
    return it != mergeInstances.end() ? it->second : nullptr;
}

// YAML -> Vector3 変換
namespace YAML {
    template<>
    struct convert<Vector3> {
        static bool decode(const Node& node, Vector3& rhs) {
            if (!node.IsSequence() || node.size() != 3) return false;
            rhs.x = node[0].as<float>();
            rhs.y = node[1].as<float>();
            rhs.z = node[2].as<float>();
            return true;
        }
    };

    template<>
    struct convert<Color4> {
        static bool decode(const Node& node, Color4& rhs) {
            if (!node.IsSequence() || node.size() != 4) return false;
            rhs.r = node[0].as<float>();
            rhs.g = node[1].as<float>();
            rhs.b = node[2].as<float>();
            rhs.a = node[3].as<float>();
            return true;
        }
    };
}

namespace {

bool isCanonicalRuntimeCharacterName(const std::string& name) {
    constexpr std::string_view prefix = "PlayerCharacter_";
    if (name == "PlayerCharacter") return true;
    if (!name.starts_with(prefix) || name.size() == prefix.size()) return false;
    return std::all_of(name.begin() + static_cast<std::ptrdiff_t>(prefix.size()),
                       name.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

bool isRuntimeCharacterNode(const YAML::Node& node) {
    return node && node["ClassName"] &&
           node["ClassName"].as<std::string>() == "Model" && node["Name"] &&
           isCanonicalRuntimeCharacterName(node["Name"].as<std::string>());
}

bool isRuntimeCharacterInstance(const Instance* instance) {
    if (!instance) return false;
    return const_cast<Instance*>(instance)->getClassName() == "Model" &&
           isCanonicalRuntimeCharacterName(instance->Name);
}

std::vector<Instance*> serializedChildren(Instance& parent) {
    std::vector<Instance*> children;
    children.reserve(parent.children.size());
    for (const auto& entry : parent.children) {
        const auto& child = entry.second;
        if (child && !child->IsA("ChatService"))
            children.push_back(child.get());
    }
    InstanceOrdering::sortForSerialization(children);
    return children;
}

}

namespace {

void collectLocalCFrames(
    Instance& root,
    std::vector<std::pair<Spatial*, CFrame>>& localCFrames) {
    if (auto* spatial = dynamic_cast<Spatial*>(&root))
        localCFrames.emplace_back(spatial, spatial->getCFrame());
    for (const auto& [_, child] : root.children) {
        if (child) collectLocalCFrames(*child, localCFrames);
    }
}

void attachDeserializedChild(
    Instance& parent,
    const std::shared_ptr<Instance>& child) {
    if (!child) return;
    std::vector<std::pair<Spatial*, CFrame>> localCFrames;
    collectLocalCFrames(*child, localCFrames);
    parent.addChild(child);
    Spatial::applyLocalCFrameBatch(localCFrames);
}

} // namespace

SceneLoader::LoadResult SceneLoader::loadSceneResult(const std::string& filePath) {
    return loadSceneResult(filePath, LoadContext{});
}

SceneLoader::LoadResult SceneLoader::loadSceneResult(
    const std::string& filePath,
    const LoadContext& context) {
    LoadResult result;
    try {
        std::string yamlContent = FileLoader::readText(filePath);
        if (yamlContent.empty()) {
            result.status = std::filesystem::exists(filePath) ? LoadStatus::IoError : LoadStatus::NotFound;
            result.message = "Scene file is empty or could not be read";
            return result;
        }
        YAML::Node config = YAML::Load(yamlContent);
        if (config["recubin"]) {
            const auto header = config["recubin"];
            const std::string type = header["type"] ? header["type"].as<std::string>() : "";
            const int version = header["version"] ? header["version"].as<int>() : -1;
            if (type != "scene") {
                result.status = LoadStatus::InvalidType;
                result.message = "Unsupported Recubin document type: " + type;
                return result;
            }
            if (version < 0 || version > 0) {
                result.status = LoadStatus::UnsupportedVersion;
                result.message = "Scene format version is not supported: " + std::to_string(version);
                return result;
            }
            result.metadata.version = version;
            // assetRoot was added without changing the scene format version;
            // scenes that do not contain it retain the legacy cwd behavior.
            if (header["assetRoot"] && !header["assetRoot"].IsScalar()) {
                result.status = LoadStatus::InvalidType;
                result.message = "Scene assetRoot must be a scalar relative path";
                return result;
            }
            if (header["assetRoot"] && header["assetRoot"].IsScalar()) {
                result.metadata.assetRoot = header["assetRoot"].as<std::string>();
                const bool validAssetRoot =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
                    AssetPath::fromStored(result.metadata.assetRoot).is_absolute() ||
                    AssetPath::isPortableRelative(result.metadata.assetRoot);
#else
                    AssetPath::isPortableRelative(result.metadata.assetRoot);
#endif
                if (!result.metadata.assetRoot.empty() && !validAssetRoot) {
                    result.status = LoadStatus::InvalidType;
                    result.message = "Scene assetRoot must be an absolute or portable relative path: " +
                        result.metadata.assetRoot;
                    return result;
                }
            }
            const auto migrations = header["migrations"];
            const auto bindingMigration = migrations
                ? migrations["character_animation_bindings"] : YAML::Node();
            if (bindingMigration && bindingMigration["version"])
                result.metadata.characterAnimationBindingsVersion =
                    bindingMigration["version"].as<int>();
            const auto migration = migrations ? migrations["default_r6_animations"] : YAML::Node();
            if (migration && migration["version"] && migration["version"].as<int>() == 1 && migration["decision"])
                result.metadata.legacyDefaultR6AnimationDecision = migration["decision"].as<std::string>();
            const auto animations = header["animations"];
            const auto walk = animations ? animations["r6_walk"] : YAML::Node();
            if (walk && walk["ContentPath"])
                result.metadata.legacyWalkContentPath = walk["ContentPath"].as<std::string>();
        }
        AssetPath::ScopedSceneAssetBaseDirectory assetBaseScope(
            AssetPath::sceneAssetBaseDirectory(filePath, result.metadata.assetRoot));
        if (!config["Root"]) {
            std::cerr << "[SceneLoader] Error: No Root defined in " << filePath << std::endl;
            result.status = LoadStatus::MissingRoot;
            result.message = "No Root defined";
            return result;
        }
        YAML::Node root = config["Root"];

        // Context対象外のroot直下インスタンスを受け取るコンテナを決定する。
        // Systemマージ対象がある場合はそこへ直接追加し、ない場合はbagを返す。
        auto getOrphanParent = [&]() -> std::shared_ptr<Instance> {
            if (auto system = context.findMergeInstance("System")) return system;
            return std::make_shared<Instance>("__root__");
        };

        // Root が Sequence のとき（旧形式: Root: [{ ClassName: System, ... }]）
        if (root.IsSequence()) {
            auto bag = getOrphanParent();
            for (const auto& itemNode : root) {
                std::string cn = itemNode["ClassName"] ? itemNode["ClassName"].as<std::string>() : "";
                auto inst = parseInstance(itemNode, context);
                if (inst && !context.findMergeInstance(cn)) {
                    attachDeserializedChild(*bag, inst);
                }
            }
            resolveConstraintRefs(bag.get());
            for (const auto& [name, mergeInstance] : context.mergeInstances) {
                (void)name;
                if (mergeInstance != bag) resolveConstraintRefs(mergeInstance.get());
            }
            result.root = bag;
            return result;
        }

        // ClassName のない Root は子リストを直接処理する（フラット形式）
        if (!root["ClassName"] && (root["Children"] || root["Properties"])) {
            auto bag = getOrphanParent();
            if (root["Properties"]) {
                YAML::Node props = root["Properties"];
                for (auto it = props.begin(); it != props.end(); ++it) {
                    bag->setProperty(it->first.as<std::string>(), it->second);
                }
            }
            for (const auto& childNode : root["Children"]) {
                std::string cn = childNode["ClassName"] ? childNode["ClassName"].as<std::string>() : "";
                auto inst = parseInstance(childNode, context);
                // Context対象は呼び出し側が所有・配置するため、ここではreparentしない。
                if (inst && !context.findMergeInstance(cn)) {
                    attachDeserializedChild(*bag, inst);
                }
            }
            resolveConstraintRefs(bag.get());
            for (const auto& [name, mergeInstance] : context.mergeInstances) {
                (void)name;
                if (mergeInstance != bag) resolveConstraintRefs(mergeInstance.get());
            }
            result.root = bag;
            return result;
        }

        auto loadedRoot = parseInstance(root, context);
        resolveConstraintRefs(loadedRoot.get());
        for (const auto& [name, mergeInstance] : context.mergeInstances) {
            (void)name;
            if (mergeInstance != loadedRoot) resolveConstraintRefs(mergeInstance.get());
        }
        result.root = loadedRoot;
        return result;
    } catch (const std::exception& e) {
        std::cerr << "[SceneLoader] Exception: " << e.what() << std::endl;
        result.status = LoadStatus::YamlError;
        result.message = e.what();
        return result;
    }
}

std::shared_ptr<Instance> SceneLoader::loadScene(const std::string& filePath) {
    return loadSceneResult(filePath).root;
}

std::shared_ptr<Instance> SceneLoader::loadScene(
    const std::string& filePath,
    const LoadContext& context) {
    return loadSceneResult(filePath, context).root;
}

std::shared_ptr<Instance> SceneLoader::parseInstance(
    const YAML::Node& node,
    const LoadContext& context) {
    if (!node["ClassName"]) {
        RCBN_WARN("[SceneLoader] Instance node is missing ClassName — skipped");
        return nullptr;
    }

    // PlayerCharacter は実行時に Workspace へ生成される予約 Model 名。
    // 旧形式の Scene に残った avatar を読み込むと grounded 後の HipHeight
    // や hover force まで設計データへ戻してしまうため、canonical 名を除外する。
    if (isRuntimeCharacterNode(node)) {
        RCBN_LOG("[SceneLoader] runtime character '" +
                 node["Name"].as<std::string>() + "' skipped while loading");
        return nullptr;
    }

    std::string className = node["ClassName"].as<std::string>();

    // 呼び出し単位Contextに登録済みなら既存インスタンスへマージする。
    std::shared_ptr<Instance> instance = context.findMergeInstance(className);
    const bool isMergeInstance = instance != nullptr;
    if (!instance) {
        instance = createInstance(className);
        if (!instance) {
            if (className == "Sound" && !AudioService::instance) {
                RCBN_WARN("[SceneLoader] Sound skipped: AudioService not initialized");
            } else if (className == "Process" && !RCBN_ENABLE_PROCESS) {
                RCBN_WARN("[SceneLoader] Process is disabled in this build — instance skipped");
                std::cerr << "[SceneLoader] WARN: Process is disabled in this build\n";
            } else {
                RCBN_WARN("[SceneLoader] Unknown ClassName '" + className + "' — instance skipped");
                std::cerr << "[SceneLoader] WARN: Unknown ClassName '" << className << "'\n";
            }
            return nullptr;
        }
    }
    instance->setAssetRepairRequired(
        node["AssetRepairRequired"] ? node["AssetRepairRequired"].as<bool>() : false);
    instance->setAssetRepairWarnings({});
    if (node["AssetRepairWarnings"] && node["AssetRepairWarnings"].IsSequence()) {
        for (const auto& warningNode : node["AssetRepairWarnings"]) {
            if (warningNode.IsScalar()) {
                instance->addAssetRepairWarning(warningNode.as<std::string>());
            }
        }
    }
    instance->setHasMissingAssetReference(false);
    instance->setMissingAssetReferences({});

    // プロパティの設定
    if (node["Properties"]) {
        YAML::Node props = node["Properties"];
        // Tool used to expose Position/Rotation as its grip offset.  Tool is
        // now a Model, so those names also match Model's transform schema and
        // would otherwise be consumed by PropertyRegistry before Tool can
        // migrate them.  A document containing either Grip frame is the new
        // format; in that representation Position/Rotation are ordinary
        // Model transforms, not legacy grip data.
        const bool isLegacyTool = className == "Tool" &&
            !props["GripC0"] && !props["GripC1"];
        Vector3 legacyGripPosition;
        Quaternion legacyGripRotation;
        bool hasLegacyGripPosition = false;
        bool hasLegacyGripRotation = false;
        for (auto it = props.begin(); it != props.end(); ++it) {
            const std::string propertyName = it->first.as<std::string>();
            if (className == "Tool" &&
                (propertyName == "Position" || propertyName == "Rotation")) {
                if (isLegacyTool) {
                    if (propertyName == "Position" && it->second.IsSequence() &&
                        it->second.size() == 3) {
                        legacyGripPosition = Vector3(
                            it->second[0].as<float>(), it->second[1].as<float>(),
                            it->second[2].as<float>());
                        hasLegacyGripPosition = true;
                    } else if (propertyName == "Rotation" && it->second.IsSequence() &&
                               it->second.size() == 4) {
                        if (Quaternion::tryFromComponents(
                                it->second[3].as<float>(), it->second[0].as<float>(),
                                it->second[1].as<float>(), it->second[2].as<float>(),
                                legacyGripRotation)) {
                            hasLegacyGripRotation = true;
                        } else {
                            RCBN_WARN("[SceneLoader] Tool '" + instance->getFullPath() +
                                      "' has an invalid legacy Rotation; using identity GripC1 rotation");
                        }
                    } else {
                        RCBN_WARN("[SceneLoader] Tool '" + instance->getFullPath() +
                                  "' has an invalid legacy " + propertyName + " property");
                    }
                    continue;
                }
                // In the new format these are ordinary Model transforms.
                // Let the inherited schema consume them normally.
            }
            if (!PropertyRegistry::loadApplicableProperty(instance.get(), propertyName, it->second))
                instance->setProperty(propertyName, it->second);
        }
        if (isLegacyTool && (hasLegacyGripPosition || hasLegacyGripRotation)) {
            auto tool = std::static_pointer_cast<Tool>(instance);
            tool->setLegacyGripOffset(CFrame(legacyGripPosition, legacyGripRotation));
        }
    }
    if (instance->IsA("Script") && node["Embedded"]) {
        const bool embedded = node["Embedded"].as<bool>();
        instance->setProperty("Embedded", YAML::Node(embedded));
        if (embedded) {
            if (!node["EmbeddedSource"] || !node["EmbeddedSource"].IsScalar()) {
                throw std::runtime_error(
                    "Embedded Script '" + className + "' is missing scalar EmbeddedSource");
            }
            instance->setProperty("EmbeddedSource", node["EmbeddedSource"]);
        }
    }
    if (className == "Terrain" &&
        (!node["Properties"] || !node["Properties"]["DataPath"])) {
        // DataPath導入前の旧形式だけは従来のterrainディレクトリを
        // 明示的に引き継ぐ。新規Terrainの空DataPathとは区別する。
        YAML::Node legacyPath;
        legacyPath = "terrain";
        instance->setProperty("DataPath", legacyPath);
        RCBN_WARN("Legacy Terrain without DataPath uses compatibility path 'terrain'");
    }

    // 名前はContextのマージ対象以外のみ、かつ「プロパティ適用の後」に上書きする。
    // Decal/Texture の setFace() 等は setProperty 内で Name を書き換える（既定名へ）ため、
    // ここで保存名を最終的に当て直さないとユーザー指定名が潰れ、名前参照が壊れる。
    if (!isMergeInstance && node["Name"]) {
        instance->Name = node["Name"].as<std::string>();
    }

    YAML::Node instanceAssetNode(YAML::NodeType::Map);
    for (auto it = node.begin(); it != node.end(); ++it) {
        const std::string key = it->first.as<std::string>();
        if (key != "Children") {
            instanceAssetNode[key] = it->second;
        }
    }
    std::vector<AssetDependencies::Dependency> assetDependencies;
    AssetDependencies::collect(
        instanceAssetNode, assetDependencies, AssetPath::sceneAssetBaseDirectory());
    bool hasMissingAssetReference = false;
    for (const AssetDependencies::Dependency& dependency : assetDependencies) {
        if (dependency.exists) continue;

        hasMissingAssetReference = true;
        const char* expectedKind = dependency.directory ? "directory" : "file";
        instance->addMissingAssetReference(
            std::string("Missing ") + expectedKind + " dependency: " + dependency.source);
        RCBN_WARN("[SceneLoader] " << instance->getClassName() << " \""
                  << instance->Name << "\" has missing " << expectedKind
                  << " asset dependency \"" << dependency.source << "\"");
    }
    instance->setHasMissingAssetReference(hasMissingAssetReference);

    // 子要素の解析
    if (node["Children"]) {
        for (const auto& childNode : node["Children"]) {
            std::shared_ptr<Instance> child = parseInstance(childNode, context);
            if (child) {
                attachDeserializedChild(*instance, child);
            }
        }
    }

    return instance;
}

std::shared_ptr<Instance> SceneLoader::createInstance(const std::string& className) {
    if (auto cube = createBaseCubeInstance(className)) return cube;
    if (auto physicalFile = PhysicalFileInstanceRegistry::create(className))
        return physicalFile;
    if (className == "System")    return std::make_shared<System>();
    if (className == "Workspace") return std::make_shared<Workspace>();
    if (className == "Camera") return std::make_shared<Camera>();
    if (className == "PathfindingService") return std::make_shared<PathfindingService>();
    if (className == "MaterialService") return std::make_shared<MaterialService>();
    if (className == "Material")  return std::make_shared<MaterialInstance>();
    if (className == "Script")    return std::make_shared<Script>("");
    if (className == "Model")     return std::make_shared<Model>();
    if (className == "Decal")     return std::make_shared<Decal>();
    if (className == "SurfaceMark") return std::make_shared<SurfaceMark>();
    if (className == "Texture")   return std::make_shared<Texture>();
    if (className == "Canvas")    return std::make_shared<Canvas>();
    if (className == "Highlight") return std::make_shared<Highlight>();
    if (className == "SignalEvent") return std::make_shared<SignalEvent>();
    if (className == "Sound") {
        if (AudioService::instance) {
            return std::make_shared<Sound>(*AudioService::instance);
        }
        return nullptr;
    }
    if (className == "Lighting")  return std::make_shared<Lighting>();
    if (className == "Sun")       return std::make_shared<Sun>();
    if (className == "Moon")      return std::make_shared<Moon>();
    if (className == "PointLight") return std::make_shared<PointLight>();
    if (className == "SpotLight")  return std::make_shared<SpotLight>();
    if (className == "PostEffect") return std::make_shared<PostEffect>();
    if (className == "AppImage")         return std::make_shared<AppImage>();
    if (className == "Humanoid")          return std::make_shared<Humanoid>();
    if (className == "Animation")         return std::make_shared<Animation>();
    if (className == "StarterCharacter")  return std::make_shared<StarterCharacter>();
    if (className == "Terrain") return std::make_shared<Terrain>();
    if (className == "Instance") return std::make_shared<Instance>("Instance");
    if (className == "Rope")  return std::make_shared<Rope>();
    if (className == "Rod")   return std::make_shared<Rod>();
    if (className == "Spring") return std::make_shared<Spring>();
    if (className == "PrismaticConstraint") return std::make_shared<PrismaticConstraint>();
    if (className == "BallSocket") return std::make_shared<BallSocket>();
    if (className == "NoCollision") return std::make_shared<NoCollision>();
    if (className == "IntValue")        return std::make_shared<IntValue>();
    if (className == "BoolValue")       return std::make_shared<BoolValue>();
    if (className == "StringValue")     return std::make_shared<StringValue>();
    if (className == "NumberValue")     return std::make_shared<NumberValue>();
    if (className == "Vector3Value")    return std::make_shared<Vector3Value>();
    if (className == "Color4Value")     return std::make_shared<Color4Value>();
    if (className == "CFrameValue")     return std::make_shared<CFrameValue>();
    if (className == "QuaternionValue") return std::make_shared<QuaternionValue>();
    if (className == "ObjectValue")     return std::make_shared<ObjectValue>();
    if (className == "Weld")  return std::make_shared<Weld>();
    if (className == "Motor")        return std::make_shared<Motor>();
    if (className == "Motor6D")      return std::make_shared<Motor6D>();
    if (className == "Gyro")         return std::make_shared<Gyro>();
    if (className == "Attachment")   return std::make_shared<Attachment>();
    if (className == "Force")        return std::make_shared<Force>();
    if (className == "TextLabel")    return std::make_shared<TextLabel>();
    if (className == "TextButton")   return std::make_shared<TextButton>();
    if (className == "ImageLabel")   return std::make_shared<ImageLabel>();
    if (className == "ImageButton")  return std::make_shared<ImageButton>();
    if (className == "SurfaceGui")   return std::make_shared<SurfaceGui>();
    if (className == "BillboardGui") return std::make_shared<BillboardGui>();
    if (className == "ProximityPrompt") return std::make_shared<ProximityPrompt>();
    if (className == "Folder")   return std::make_shared<Folder>();
    if (className == "Users")    return std::make_shared<Users>();
    if (className == "LocalScript") return std::make_shared<LocalScript>("");
    if (className == "ModuleScript") return std::make_shared<ModuleScript>("");
    if (className == "Tool")     return std::make_shared<Tool>("Tool");
    if (className == "ParticleEmitter") return std::make_shared<ParticleEmitter>();
    if (className == "Weather") return std::make_shared<Weather>();

    return nullptr;
}

void SceneLoader::resolveConstraintRefs(Instance* node) {
    if (!node) return;
    Instance* sceneRoot = node;  // ルート相対パス（"StarterCharacter\\Head" 等）の解決基点

    // 制約のキューブ名を解決する。まずその制約の最寄り Workspace を基点に（Workspace 相対
    // パス用）、見つからなければ制約自身の最上位祖先を基点に解決する。
    // getWorkspaceRelativePath() も Workspace 外では最上位祖先相対で保存するため、
    // resolveConstraintRefs(User) のように走査起点が途中のノードでも同じ規約になる。
    auto resolveFor = [&](Instance* constraint, const std::string& cubeName) -> std::shared_ptr<BaseCube> {
        Instance* found = nullptr;
        if (Instance* ws = constraint->findFirstAncestorWorkspace())
            found = ws->getChildByPath(cubeName);
        if (!(found && found->IsA("BaseCube"))) {
            Instance* top = constraint;
            for (auto p = constraint->Parent.lock(); p; p = p->Parent.lock())
                top = p.get();
            found = top->getChildByPath(cubeName);
        }
        // 親接続前の部分ツリーや旧形式の相対パス向けフォールバック。
        if (!(found && found->IsA("BaseCube")) && sceneRoot != constraint)
            found = sceneRoot->getChildByPath(cubeName);
        if (found && found->IsA("BaseCube"))
            return std::static_pointer_cast<BaseCube>(found->shared_from_this());
        return nullptr;
    };

    // 名前が空の参照は「未設定」（エディターで挿入直後など）の正当な状態なので解決も警告もしない。
    // 名前が設定されているのに解決できなかった場合のみ、どの参照が失敗したかをフルパス付きで警告する。
    auto warnUnresolved = [](Instance* constraint, const char* cls,
                             bool miss0, const std::string& n0,
                             bool miss1, const std::string& n1) {
        std::cerr << "[SceneLoader] " << cls << " \"" << constraint->getFullPath()
                  << "\": cube not found (";
        if (miss0)          std::cerr << "Cube0=\"" << n0 << "\"";
        if (miss0 && miss1) std::cerr << ", ";
        if (miss1)          std::cerr << "Cube1=\"" << n1 << "\"";
        std::cerr << ")\n";
    };

    // 各制約クラス共通の解決処理（cube0Name/cube1Name → resolveFor → setCubes/警告）
    auto resolvePair = [&](Instance* c, const char* cls,
                           const std::string& n0, const std::string& n1,
                           auto&& applyCubes) {
        bool cfg0 = !n0.empty(), cfg1 = !n1.empty();
        auto c0 = cfg0 ? resolveFor(c, n0) : nullptr;
        auto c1 = cfg1 ? resolveFor(c, n1) : nullptr;
        if (c0 && c1) applyCubes(c0, c1);
        bool miss0 = cfg0 && !c0, miss1 = cfg1 && !c1;
        if (miss0 || miss1) warnUnresolved(c, cls, miss0, n0, miss1, n1);
    };

    auto walk = [&](auto& self, Instance* inst) -> void {
        for (auto& [name, child] : inst->children) {
            Instance* c = child.get();
            // BaseCubeのMaterial参照は、全ツリーが揃ったこの段階で解決する。
            // Propertiesは子ツリー・兄弟より先に適用されるため。
            if (child->IsA("BaseCube")) {
                auto cube = std::static_pointer_cast<BaseCube>(child);
                if (!cube->resolveMaterialRef(sceneRoot)) {
                    std::cerr << "[SceneLoader] BaseCube \"" << cube->getFullPath()
                              << "\": Material not found (Material=\"" << cube->getMaterialPath()
                              << "\")\n";
                }
            }
            if (child->IsA("SurfaceMark")) {
                static_cast<SurfaceMark*>(child.get())->resolveFilterInstances(sceneRoot);
            } else if (child->IsA("Rope")) {
                auto rope = std::static_pointer_cast<Rope>(child);
                resolvePair(c, "Rope", rope->m_cube0Name, rope->m_cube1Name,
                            [&](auto c0, auto c1) { rope->setCubes(c0, c1); rope->resolveReferencesAndRegister(); });
            } else if (child->IsA("Spring")) {
                auto spring = std::static_pointer_cast<Spring>(child);
                resolvePair(c, "Spring", spring->m_cube0Name, spring->m_cube1Name,
                            [&](auto c0, auto c1) { spring->setCubes(c0, c1); spring->resolveReferencesAndRegister(); });
            } else if (child->IsA("PrismaticConstraint")) {
                auto prismatic = std::static_pointer_cast<PrismaticConstraint>(child);
                resolvePair(c, "PrismaticConstraint", prismatic->m_cube0Name, prismatic->m_cube1Name,
                            [&](auto c0, auto c1) { prismatic->setCubes(c0, c1); prismatic->resolveReferencesAndRegister(); });
            } else if (child->IsA("Rod")) {
                auto rod = std::static_pointer_cast<Rod>(child);
                resolvePair(c, "Rod", rod->m_cube0Name, rod->m_cube1Name,
                            [&](auto c0, auto c1) { rod->setCubes(c0, c1); rod->resolveReferencesAndRegister(); });
            } else if (child->IsA("BallSocket")) {
                auto bs = std::static_pointer_cast<BallSocket>(child);
                resolvePair(c, "BallSocket", bs->m_cube0Name, bs->m_cube1Name,
                            [&](auto c0, auto c1) { bs->setCubes(c0, c1); bs->resolveReferencesAndRegister(); });
            } else if (child->IsA("NoCollision")) {
                auto nc = std::static_pointer_cast<NoCollision>(child);
                resolvePair(c, "NoCollision", nc->m_cube0Name, nc->m_cube1Name,
                            [&](auto c0, auto c1) { nc->setCubes(c0, c1); });
            } else if (child->IsA("Weld")) {
                auto weld = std::static_pointer_cast<Weld>(child);
                resolvePair(c, "Weld", weld->m_cube0Name, weld->m_cube1Name,
                            [&](auto c0, auto c1) { weld->setCubes(c0, c1); });
            } else if (child->IsA("Motor")) {
                auto motor = std::static_pointer_cast<Motor>(child);
                resolvePair(c, "Motor", motor->m_cube0Name, motor->m_cube1Name,
                            [&](auto c0, auto c1) { motor->setCubes(c0, c1); motor->resolveReferencesAndRegister(); });
            } else if (child->IsA("Motor6D")) {
                auto motor = std::static_pointer_cast<Motor6D>(child);
                resolvePair(c, "Motor6D", motor->m_cube0Name, motor->m_cube1Name,
                            [&](auto part0, auto part1) { motor->setPart0(part0); motor->setPart1(part1); motor->resolveReferencesAndRegister(); });
            } else if (child->IsA("Gyro")) {
                auto gyro = std::static_pointer_cast<Gyro>(child);
                if (!gyro->m_cube0Name.empty()) {
                    auto part = resolveFor(c, gyro->m_cube0Name);
                    if (part) gyro->setPart(part);
                }
            } else if (child->IsA("ObjectValue")) {
                auto ov = std::static_pointer_cast<ObjectValue>(child);
                if (!ov->m_targetPathName.empty()) {
                    Instance* top = ov.get();
                    for (auto p = ov->Parent.lock(); p; p = p->Parent.lock())
                        top = p.get();
                    Instance* found = top->getChildByPath(ov->m_targetPathName);
                    if (!found && top != sceneRoot)
                        found = sceneRoot->getChildByPath(ov->m_targetPathName);
                    if (found)
                        ov->resolveTarget(found->shared_from_this());
                    else
                        std::cerr << "[SceneLoader] ObjectValue \"" << ov->getFullPath()
                                  << "\": target not found (Value=\"" << ov->m_targetPathName << "\")\n";
                }
            } else if (child->IsA("Humanoid")) {
                // Propertiesは子ツリーより先に読まれるため、Animation参照は
                // ツリー全体を構築した後に解決する。
                static_cast<Humanoid*>(child.get())->resolveAnimationReferences(child->Parent.lock().get());
            }
            self(self, c);
        }
    };
    walk(walk, node);
}

void SceneLoader::saveNode(YAML::Emitter& out, Instance* inst) {
    if (isRuntimeCharacterInstance(inst)) return;

    out << YAML::BeginMap;
    out << YAML::Key << "ClassName" << YAML::Value << inst->getClassName();
    out << YAML::Key << "Name"      << YAML::Value << inst->Name;
    if (inst->isAssetRepairRequired()) {
        out << YAML::Key << "AssetRepairRequired" << YAML::Value << true;
    }
    if (!inst->assetRepairWarnings().empty()) {
        out << YAML::Key << "AssetRepairWarnings" << YAML::Value << YAML::BeginSeq;
        for (const auto& warning : inst->assetRepairWarnings()) {
            out << warning;
        }
        out << YAML::EndSeq;
    }

    // プロパティ
    const bool hasSchemaProperties = !PropertyRegistry::collectApplicableSchema(inst).empty();
    const bool hasSpecialProperties = inst->getClassName() == "User" ||
                                      inst->getClassName() == "Skybox";
    const bool hasProps = hasSchemaProperties || hasSpecialProperties;

    if (hasProps) {
        out << YAML::Key << "Properties" << YAML::Value << YAML::BeginMap;

        // Constraint paths depend on the current hierarchy, so update them
        // before the schema serializes Part0/Part1/Cube0/Cube1.
        if (inst->IsA("PhysicsConstraint")) {
            static_cast<PhysicsConstraint*>(inst)->refreshRefNames();
        }
        PropertyRegistry::saveApplicableProperties(out, inst);
        if (inst->getClassName() == "SurfaceMark") {
            auto* mark = static_cast<SurfaceMark*>(inst);
            mark->refreshFilterPaths();
            out << YAML::Key << "FilterInstances" << YAML::Value << YAML::Flow << YAML::BeginSeq;
            for (const auto& path : mark->getFilterPaths()) out << path;
            out << YAML::EndSeq;
        }
        if (inst->getClassName() == "Animation") {
            const Animation* anim = static_cast<const Animation*>(inst);
            if (anim->ContentPath.empty()) {
                if (const auto* clip = anim->getClip()) {
                    // 旧Scene埋め込みAnimationの互換保存。データの実体は
                    // AnimationClip::tracksのみで、別vectorは持たない。
                    out << YAML::Key << "Rig" << YAML::Value << clip->rig;
                    out << YAML::Key << "Space" << YAML::Value << clip->space;
                    out << YAML::Key << "Tracks" << YAML::Value << YAML::BeginSeq;
                    for (const auto& tr : clip->tracks) {
                        out << YAML::BeginMap << YAML::Key << "PartName" << YAML::Value << tr.targetName;
                        out << YAML::Key << "Keyframes" << YAML::Value << YAML::BeginSeq;
                        for (const auto& kf : tr.keyframes) {
                            out << YAML::BeginMap << YAML::Key << "Time" << YAML::Value << kf.time
                                << YAML::Key << "Position" << YAML::Value << YAML::Flow << YAML::BeginSeq
                                << kf.delta.Position.x << kf.delta.Position.y << kf.delta.Position.z << YAML::EndSeq
                                << YAML::Key << "Rotation" << YAML::Value << YAML::Flow << YAML::BeginSeq
                                << kf.delta.Rotation.x << kf.delta.Rotation.y << kf.delta.Rotation.z << kf.delta.Rotation.w << YAML::EndSeq
                                << YAML::Key << "Easing" << YAML::Value << static_cast<int>(kf.easing) << YAML::EndMap;
                        }
                        out << YAML::EndSeq << YAML::EndMap;
                    }
                    out << YAML::EndSeq;
                }
            }
            if (anim->getSource() == AnimationSource::BuiltIn)
                out << YAML::Key << "Source" << YAML::Value << "BuiltIn";
        }
        if (inst->getClassName() == "Skybox") {
            const Skybox* sb = static_cast<const Skybox*>(inst);
            out << YAML::Key << "SkyboxPaths" << YAML::Value
                << YAML::Flow << YAML::BeginSeq
                << sb->skyboxPaths[0] << sb->skyboxPaths[1] << sb->skyboxPaths[2]
                << sb->skyboxPaths[3] << sb->skyboxPaths[4] << sb->skyboxPaths[5]
                << YAML::EndSeq;
        }
        if (inst->getClassName() == "User") {
            const User* usr = static_cast<const User*>(inst);
            const auto cursorTypeName = [](User::CursorType type) {
                static const char* names[] = {"Default", "Type1", "Type2", "Type3", "Type4", "Type5", "Type6", "Type7", "Type8", "Type9", "Type10"};
                const int i = static_cast<int>(type);
                return names[(i >= 0 && i <= 10) ? i : 0];
            };
            out << YAML::Key << "CursorType" << YAML::Value << cursorTypeName(usr->getCursorType());
            out << YAML::Key << "CursorImages" << YAML::Value << YAML::BeginSeq;
            for (std::size_t i = 0; i < User::CURSOR_IMAGE_SLOT_COUNT; ++i) {
                const auto& slot = usr->getCursorImageSlot(i);
                out << YAML::BeginMap << YAML::Key << "Type" << YAML::Value << ("Type" + std::to_string(i + 1));
                out << YAML::Key << "ContentPath" << YAML::Value << slot.contentPath;
                out << YAML::Key << "Hotspot" << YAML::Value << YAML::Flow << YAML::BeginSeq << slot.hotspotX << slot.hotspotY << YAML::EndSeq;
                out << YAML::Key << "Size" << YAML::Value << slot.size;
                out << YAML::EndMap;
            }
            out << YAML::EndSeq;
        }

        out << YAML::EndMap;
    }

    if (inst->IsA("Script")) {
        const auto* script = static_cast<const Script*>(inst);
        if (script->IsEmbedded) {
            out << YAML::Key << "Embedded" << YAML::Value << true;
            out << YAML::Key << "EmbeddedSource" << YAML::Value << script->Source;
        }
    }

    // 子要素。Weatherの自動生成子（WeatherSkyAnchor等）も通常通り保存する。
    // ensureChildren() が既存の子を名前で採用（adopt）するため、再読込時に重複しない。
    if (!inst->children.empty()) {
        out << YAML::Key << "Children" << YAML::Value << YAML::BeginSeq;
        for (Instance* child : serializedChildren(*inst))
            saveNode(out, child);
        out << YAML::EndSeq;
    }

    out << YAML::EndMap;
}

void SceneLoader::emitNode(YAML::Emitter& out, Instance* inst) {
    saveNode(out, inst);
}

std::shared_ptr<Instance> SceneLoader::parseNode(const YAML::Node& node) {
    return parseInstance(node, LoadContext{});
}

void SceneLoader::attachParsedChild(Instance& parent, const std::shared_ptr<Instance>& child) {
    attachDeserializedChild(parent, child);
}

void SceneLoader::saveScene(Instance* root, const std::string& filePath) {
    saveSceneResult(root, filePath);
}

bool SceneLoader::saveSceneResult(Instance* root, const std::string& filePath) {
    return saveSceneResult(root, filePath, SceneDocumentMetadata{});
}

bool SceneLoader::saveSceneResult(Instance* root, const std::string& filePath,
                                  const SceneDocumentMetadata& metadata) {
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
    std::optional<AssetPath::ScopedSceneAssetBaseDirectory> saveBase;
    if (!metadata.assetRoot.empty() && AssetPath::sceneAssetBaseDirectory().empty()) {
        saveBase.emplace(AssetPath::sceneAssetBaseDirectory(filePath, metadata.assetRoot));
    }
#endif
    const auto serialized = serializeSceneResult(root, metadata);
    if (!serialized) {
        RCBN_ERROR("Scene serialization failed for '" << filePath << "': " << serialized.message);
        return false;
    }
    std::string writeError;
    if (!AtomicFile::writeReplacing(AssetPath::fromStored(filePath), serialized.yaml, writeError)) {
        RCBN_ERROR("Failed to write scene: " << filePath << " (" << writeError << ")");
        return false;
    }
    return true;
}

SceneLoader::SerializeResult SceneLoader::serializeSceneResult(Instance* root) {
    return serializeSceneResult(root, SceneDocumentMetadata{});
}

SceneLoader::SerializeResult SceneLoader::serializeSceneResult(
    Instance* root, const SceneDocumentMetadata& metadata) {
    SerializeResult result;
    if (!root) {
        result.message = "scene root is null";
        return result;
    }
    const bool validAssetRoot =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        AssetPath::fromStored(metadata.assetRoot).is_absolute() ||
        AssetPath::isPortableRelative(metadata.assetRoot);
#else
        AssetPath::isPortableRelative(metadata.assetRoot);
#endif
    if (!metadata.assetRoot.empty() && !validAssetRoot) {
        result.message = "scene assetRoot must be an absolute or portable relative path";
        return result;
    }
    try {
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        std::filesystem::path serializationBase = AssetPath::sceneAssetBaseDirectory();
        if (serializationBase.empty()) {
            std::error_code currentPathError;
            serializationBase = std::filesystem::current_path(currentPathError);
            if (currentPathError) {
                result.message = "Failed to get current directory for absolute asset paths: " +
                    currentPathError.message();
                return result;
            }
            if (!metadata.assetRoot.empty()) {
                serializationBase = AssetPath::resolveAgainst(
                    metadata.assetRoot, serializationBase);
            }
        }
        std::error_code absoluteBaseError;
        serializationBase = std::filesystem::absolute(
            serializationBase, absoluteBaseError).lexically_normal();
        if (absoluteBaseError) {
            result.message = "Failed to make asset base directory absolute: " +
                absoluteBaseError.message();
            return result;
        }
#endif
        YAML::Emitter out;
        out << YAML::BeginMap;
    out << YAML::Key << "recubin" << YAML::Value << YAML::BeginMap;
    out << YAML::Key << "type" << YAML::Value << "scene";
    out << YAML::Key << "version" << YAML::Value << 0;
    if (!metadata.assetRoot.empty()) {
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        out << YAML::Key << "assetRoot" << YAML::Value
            << AssetPath::toStored(serializationBase);
#else
        out << YAML::Key << "assetRoot" << YAML::Value << metadata.assetRoot;
#endif
    }
    if (metadata.characterAnimationBindingsVersion > 0) {
        out << YAML::Key << "migrations" << YAML::Value << YAML::BeginMap
            << YAML::Key << "character_animation_bindings" << YAML::Value << YAML::BeginMap
            << YAML::Key << "version" << YAML::Value
                << metadata.characterAnimationBindingsVersion
            << YAML::EndMap << YAML::EndMap;
    }
    out << YAML::EndMap;
    out << YAML::Key << "Root" << YAML::Value << YAML::BeginMap;

    // Root(System)自身はChildrenの一部として保存されない仮想的な親のため、
    // そのプロパティはここで別途保存する
    if (root->getClassName() == "System") {
        out << YAML::Key << "Properties" << YAML::Value << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(out, root);
        out << YAML::EndMap;
    }

    // Root は仮想的な親。その全ての子を Children として保存
    if (!root->children.empty()) {
        out << YAML::Key << "Children" << YAML::Value << YAML::BeginSeq;
        for (Instance* child : serializedChildren(*root))
            saveNode(out, child);
        out << YAML::EndSeq;
    }
    
        out << YAML::EndMap;
        out << YAML::EndMap;
        if (!out.good()) {
            result.message = "YAML emitter reported an error";
            return result;
        }
        result.yaml = out.c_str();
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        YAML::Node serialized = YAML::Load(result.yaml);
        std::vector<AssetDependencies::Dependency> dependencies;
        AssetDependencies::collect(serialized, dependencies, serializationBase);
        std::unordered_map<std::string, std::string> absolutePaths;
        for (const auto& dependency : dependencies) {
            const std::filesystem::path resolved = AssetPath::resolveAgainst(
                dependency.source, serializationBase);
            std::error_code absolutePathError;
            const std::filesystem::path absolute = std::filesystem::absolute(
                resolved, absolutePathError);
            if (absolutePathError) {
                result.message = "Failed to make asset path absolute ('" +
                    dependency.source + "'): " + absolutePathError.message();
                result.yaml.clear();
                return result;
            }
            absolutePaths[dependency.source] = AssetPath::toStored(absolute.lexically_normal());
        }
        AssetDependencies::rewrite(serialized, absolutePaths);
        YAML::Emitter absoluteEmitter;
        absoluteEmitter << serialized;
        if (!absoluteEmitter.good()) {
            result.message = "Failed to serialize scene with absolute asset paths";
            result.yaml.clear();
            return result;
        }
        result.yaml = absoluteEmitter.c_str();
#endif
        result.success = true;
        return result;
    } catch (const std::exception& e) {
        result.message = e.what();
    } catch (...) {
        result.message = "unknown serialization exception";
    }
    return result;
}
