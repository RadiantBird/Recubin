#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runSceneAssetCopyRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[SceneAssetCopy] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };
    const auto root = std::filesystem::temp_directory_path() /
        ("recubin_scene_asset_copy_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto oldBase = root / "old";
    const auto newBase = root / "new";
    std::error_code ec;
    std::filesystem::create_directories(oldBase / "assets", ec);
    std::filesystem::create_directories(root / "external", ec);
    const auto source = oldBase / "assets" / "texture.bin";
    const auto external = root / "external" / "mesh.bin";
    {
        std::ofstream(source, std::ios::binary) << "texture-data";
        std::ofstream(external, std::ios::binary) << "mesh-data";
    }
    const YAML::Node scene = YAML::Load(
        "Texture: assets/texture.bin\nMeshFile: ../external/mesh.bin\n");
    auto copied = SceneAssetCopy::copyDependencies(scene, oldBase, newBase);
    expect(copied.success, "copies in-base and external dependencies");
    expect(copied.rewrites["assets/texture.bin"] == "assets/texture.bin",
           "in-base reference keeps relative layout");
    expect(copied.rewrites["../external/mesh.bin"].starts_with("external/"),
           "external reference is moved under external");
    std::filesystem::remove(source, ec);
    std::filesystem::remove(external, ec);
    expect(std::filesystem::is_regular_file(newBase / "assets/texture.bin") &&
               std::filesystem::is_regular_file(newBase / copied.rewrites["../external/mesh.bin"]),
           "copied references resolve after original files move");

    const auto externalImage = root / "external" / "image.png";
    const auto externalImageDestination = newBase / "external" / "image.png";
    std::ofstream(externalImage, std::ios::binary) << "new-image";
    std::filesystem::create_directories(externalImageDestination.parent_path(), ec);
    std::ofstream(externalImageDestination, std::ios::binary) << "old-image";
    const YAML::Node externalCollisionScene = YAML::Load(
        "Image: ../external/image.png\n");
    auto externalCollisionResult = SceneAssetCopy::copyDependencies(
        externalCollisionScene, oldBase, newBase);
    expect(externalCollisionResult.success &&
               externalCollisionResult.rewrites["../external/image.png"] ==
                   "external/image_1.png" &&
               std::filesystem::is_regular_file(newBase / "external/image_1.png"),
           "external file collision keeps the extension after suffixing");

    const auto collision = newBase / "assets" / "collision.bin";
    std::filesystem::create_directories(collision.parent_path(), ec);
    std::ofstream(collision, std::ios::binary) << "different";
    const YAML::Node collisionScene = YAML::Load("Texture: assets/collision.bin\n");
    std::ofstream(oldBase / "assets" / "collision.bin", std::ios::binary) << "original";
    auto collisionResult = SceneAssetCopy::copyDependencies(collisionScene, oldBase, newBase);
    expect(!collisionResult.success, "different-content collision is rejected");
    const YAML::Node missingScene = YAML::Load("Texture: assets/missing.bin\n");
    auto missingResult = SceneAssetCopy::copyDependencies(missingScene, oldBase, newBase);
    expect(!missingResult.success, "missing dependency is reported");
    std::filesystem::remove_all(root, ec);
    return failures == 0 ? 0 : 1;
}

int runAssetPathRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[AssetPath] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    expect(AssetPath::normalize("assets\\image\\sample.png") ==
               "assets/image/sample.png",
           "Windows separators normalize to portable separators");
    expect(AssetPath::normalize("assets/image/sample.png") ==
               "assets/image/sample.png",
           "portable separators remain unchanged");
    expect(AssetPath::normalize("").empty(),
           "empty asset path remains unset");
    expect(AssetPath::toStored(std::filesystem::path("assets") / "scripts" / "sample.luauc") ==
               "assets/scripts/sample.luauc",
           "stored filesystem paths always use portable separators");
    const std::string unicodePath = "assets/日本語/フォント.ttf";
    expect(AssetPath::toStored(AssetPath::fromStored(unicodePath)) == unicodePath,
           "UTF-8 asset paths round-trip without using the Windows ANSI code page");

    const std::filesystem::path siblingExecutable =
        AssetPath::fromStored("日本語/RecubinEngine.exe");
    const auto siblingRoot = resolveRuntimeContentRoot(
        siblingExecutable, RuntimeContentPlatform::Windows, false, true);
    expect(siblingRoot && *siblingRoot == siblingExecutable.parent_path(),
           "Windows runtime content root resolves beside the executable");
    const std::filesystem::path bundleExecutable =
        AssetPath::fromStored("てすと.app/Contents/MacOS/RecubinEngine");
    const auto resourcesRoot = resolveRuntimeContentRoot(
        bundleExecutable, RuntimeContentPlatform::MacOS, false, true);
    expect(resourcesRoot && *resourcesRoot ==
               bundleExecutable.parent_path().parent_path() / "Resources",
           "macOS runtime content root resolves to Bundle Resources");
    expect(!resolveRuntimeContentRoot(siblingExecutable, RuntimeContentPlatform::Windows, false, false),
           "runtime content root is absent when startup.yaml is missing");
    expect(!resolveRuntimeContentRoot(siblingExecutable, RuntimeContentPlatform::Windows, true, true),
           "explicit scene keeps the caller working directory");

    const auto originalCwd = std::filesystem::current_path();
    const auto tempRoot = std::filesystem::temp_directory_path() /
        ("recubin_asset_path_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempRoot / "assets", ec);
    const auto portableRoot = tempRoot / "RecubinStudio";
    const auto developmentRoot = tempRoot / "development-cwd";
    std::filesystem::create_directories(portableRoot / ".autosave", ec);
    std::filesystem::create_directories(portableRoot / "shaders", ec);
    std::filesystem::create_directories(portableRoot / "assets" / "fonts", ec);
    std::filesystem::create_directories(developmentRoot, ec);
    {
        const auto sceneDirectory = tempRoot / "project" / "scenes";
        const auto assetDirectory = tempRoot / "project" / "assets";
        std::filesystem::create_directories(sceneDirectory, ec);
        std::filesystem::create_directories(assetDirectory, ec);
        const auto sceneFile = sceneDirectory / "portable_scene.rcbn";
        auto sceneRoot = std::make_shared<System>();
        SceneLoader::SceneDocumentMetadata metadata;
        metadata.assetRoot = "../assets";
        expect(SceneLoader::saveSceneResult(sceneRoot.get(), sceneFile.string(), metadata),
               "scene with an asset base directory saves");
        const auto loaded = SceneLoader::loadSceneResult(sceneFile.string());
        const std::string expectedAssetRoot =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
            AssetPath::toStored(assetDirectory.lexically_normal());
#else
            "../assets";
#endif
        expect(loaded && loaded.metadata.assetRoot == expectedAssetRoot,
               "scene asset base directory round-trips through YAML");

        std::error_code cwdError;
        std::filesystem::current_path(developmentRoot, cwdError);
        const auto resolvedBase = AssetPath::sceneAssetBaseDirectory(
            sceneFile.string(), loaded.metadata.assetRoot);
        expect(!cwdError && resolvedBase == assetDirectory.lexically_normal(),
               "scene asset base resolves independently of the process working directory");
        std::filesystem::current_path(originalCwd, cwdError);

        const auto previousBase = AssetPath::sceneAssetBaseDirectory();
        AssetPath::setSceneAssetBaseDirectory(previousBase);
        {
            AssetPath::ScopedSceneAssetBaseDirectory scoped(assetDirectory);
            expect(AssetPath::sceneAssetBaseDirectory() == assetDirectory,
                   "asset base scope applies while scene resources are loaded");
        }
        expect(AssetPath::sceneAssetBaseDirectory() == previousBase,
               "asset base scope restores its previous value");

        const auto absoluteSceneFile = sceneDirectory / "absolute_asset_root.rcbn";
        std::ofstream absoluteOut(absoluteSceneFile);
        absoluteOut << "recubin:\n  type: scene\n  version: 0\n"
                       "  assetRoot: 'C:/outside/assets'\n"
                       "Root:\n  ClassName: System\n  Name: System\n";
        absoluteOut.close();
        const auto absoluteResult = SceneLoader::loadSceneResult(absoluteSceneFile.string());
        expect(
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
            static_cast<bool>(absoluteResult),
#else
            !absoluteResult && absoluteResult.status == SceneLoader::LoadStatus::InvalidType,
#endif
               "absolute scene asset base follows the configured storage mode");

        const std::array<std::string, 3> invalidAssetRoots = {
            "C:relative/assets", "/rooted/assets", "\\\\rooted\\assets"
        };
        for (const std::string& invalidRoot : invalidAssetRoots) {
            const auto invalidRootScene = sceneDirectory /
                ("invalid_asset_root_" + std::to_string(invalidRoot.size()) + ".rcbn");
            std::ofstream invalidOut(invalidRootScene);
            invalidOut << "recubin:\n  type: scene\n  version: 0\n"
                          "  assetRoot: '" << invalidRoot << "'\n"
                          "Root:\n  ClassName: System\n  Name: System\n";
            invalidOut.close();
            const auto invalidResult = SceneLoader::loadSceneResult(invalidRootScene.string());
            expect(
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
                !std::filesystem::path(invalidRoot).is_absolute() ? (!invalidResult &&
                    invalidResult.status == SceneLoader::LoadStatus::InvalidType) :
                    static_cast<bool>(invalidResult),
#else
                !invalidResult && invalidResult.status == SceneLoader::LoadStatus::InvalidType,
#endif
                   "drive-relative and rooted scene asset bases follow the configured storage mode");
        }
        const auto nonScalarScene = sceneDirectory / "non_scalar_asset_root.rcbn";
        std::ofstream nonScalarOut(nonScalarScene);
        nonScalarOut << "recubin:\n  type: scene\n  version: 0\n"
                        "  assetRoot: [assets]\n"
                        "Root:\n  ClassName: System\n  Name: System\n";
        nonScalarOut.close();
        const auto nonScalarResult = SceneLoader::loadSceneResult(nonScalarScene.string());
        expect(!nonScalarResult && nonScalarResult.status == SceneLoader::LoadStatus::InvalidType,
               "non-scalar scene asset base is rejected");
    }
    std::ofstream(portableRoot / "RecubinEngine", std::ios::binary) << "runtime";
    const auto portableSelection = selectMacEditorRoot(
        portableRoot / "Recubin", developmentRoot);
    expect(portableSelection.portable && portableSelection.root == portableRoot,
           "macOS flat Studio marker and required resources select the executable directory");
    std::filesystem::remove(portableRoot / "RecubinEngine", ec);
    const auto developmentSelection = selectMacEditorRoot(
        portableRoot / "Recubin", developmentRoot);
    expect(!developmentSelection.portable && developmentSelection.root == developmentRoot,
           "macOS development launch without complete portable resources keeps launch CWD");
    if (ec) {
        expect(false, "temporary asset directory can be created");
        return 1;
    }

    std::filesystem::create_directories(tempRoot / "assets/fonts", ec);
    for (const char* fontName : { "DotGothic16-Regular.ttf", "MPLUS1p-Regular.ttf", "fa-solid-900.ttf" }) {
        std::filesystem::copy_file(
            originalCwd / "assets/fonts" / fontName,
            tempRoot / "assets/fonts" / fontName,
            std::filesystem::copy_options::overwrite_existing, ec);
        if (ec) break;
    }
    expect(!ec, "runtime test fonts can be staged for packaging");

    {
        std::ofstream textFile(tempRoot / "assets" / "sample.txt", std::ios::binary);
        textFile << "portable-text";
        const std::array<char, 4> binary{{'R', '\0', 'C', 'B'}};
        std::ofstream binaryFile(tempRoot / "assets" / "sample.bin", std::ios::binary);
        binaryFile.write(binary.data(), static_cast<std::streamsize>(binary.size()));
        std::ofstream cursorFile(tempRoot / "assets" / "cursor.png", std::ios::binary);
        cursorFile << "dummy-cursor";
        std::filesystem::create_directories(tempRoot / "assets/anims");
        std::ofstream animationFile(tempRoot / "assets/anims" / "r6_walk.rcanim", std::ios::binary);
        animationFile << "recubin:\n  type: animation\n  version: 1\n"
                         "animation:\n  name: R6Walk\n  rig: R6\n  space: joint_delta\n"
                         "  length: 1\n  speed: 1\n  looped: true\n  tracks:\n"
                         "    - joint: LeftShoulder\n      keyframes:\n"
                         "        - time: 0\n          position: [0, 0, 0]\n"
                         "          rotation: [0, 0, 0, 1]\n          easing: linear\n";
        std::ofstream luarScriptFile(tempRoot / "assets" / "hello.luar", std::ios::binary);
        luarScriptFile << "class Hello is\n    public is\n        static function run()\n"
                        "            print(7)\n        end\n    end\nend\nHello.run()\n";
        std::filesystem::create_directories(tempRoot / ".autosave");
        std::ofstream autosaveFile(tempRoot / ".autosave" / "hidden.bin", std::ios::binary);
        autosaveFile << "editor-only";
        std::filesystem::create_directories(tempRoot / "terrain_data" / ".autosave");
        std::ofstream terrainAutosaveFile(tempRoot / "terrain_data" / ".autosave" / "hidden.chunk", std::ios::binary);
        terrainAutosaveFile << "editor-only";
        std::ofstream terrainVisibleFile(tempRoot / "terrain_data" / "visible.chunk", std::ios::binary);
        terrainVisibleFile << "runtime";
        std::filesystem::create_directories(tempRoot / "assets/effects", ec);
        std::ofstream customFragmentFile(tempRoot / "assets/effects" / "wobble.frag", std::ios::binary);
        customFragmentFile << "#version 330 core\n"
                              "in vec2 TexCoord;\n"
                              "out vec4 FragColor;\n"
                              "uniform sampler2D screenTexture;\n"
                              "void main() { FragColor = texture(screenTexture, TexCoord); }\n";
        // ImageLabel.Image と Weather の環境音（以前は Packager が集めていなかったキー）
        std::filesystem::create_directories(tempRoot / "assets/gui", ec);
        std::ofstream guiImageFile(tempRoot / "assets/gui" / "label.png", std::ios::binary);
        guiImageFile << "label-image";
        std::filesystem::create_directories(tempRoot / "assets/ambient", ec);
        std::ofstream ambientFile(tempRoot / "assets/ambient" / "rain.ogg", std::ios::binary);
        ambientFile << "rain-ambient";
#ifndef __APPLE__
        std::ofstream editorFile(tempRoot / "Recubin.exe", std::ios::binary);
        editorFile << "editor";
        std::ofstream runtimeFile(tempRoot / "RecubinEngine.exe", std::ios::binary);
        runtimeFile << "runtime";
        std::ofstream launcherFile(tempRoot / "launcher.exe", std::ios::binary);
        launcherFile << "launcher";
        for (const char* runtimeDll : {
                 "SDL3.dll", "glslang.dll", "glslang-default-resource-limits.dll",
                 "dxcompiler.dll", "dxil.dll" }) {
            std::ofstream dllFile(tempRoot / runtimeDll, std::ios::binary);
            dllFile << runtimeDll;
        }
        std::filesystem::create_directories(tempRoot / "dlls", ec);
        std::ofstream luarCompilerFile(tempRoot / "dlls/luar_compiler.dll", std::ios::binary);
        luarCompilerFile << "luar compiler";
#endif
        std::ofstream sceneFile(tempRoot / "scene.yaml", std::ios::binary);
        sceneFile << "recubin:\n"
                  << "  type: scene\n"
                  << "  version: 0\n"
                  << "Root:\n"
                  << "  ClassName: System\n"
                  << "  Properties:\n"
                  << "    DefaultCameraMode: Free\n"
                  << "    ContentPath: .autosave/hidden.bin\n"
                  << "    DataPath: terrain_data\n"
                  << "  Children:\n"
                  << "    - ClassName: Animation\n"
                  << "      Name: R6Walk\n"
                  << "      Properties:\n"
                  << "        ContentPath: assets/anims/r6_walk.rcanim\n"
                  << "    - ClassName: Script\n"
                  << "      Name: LuarHello\n"
                  << "      Properties:\n"
                  << "        ContentPath: assets/hello.luar\n"
                  << "        ScriptExtension: Luar\n"
                  << "    - ClassName: PostEffect\n"
                  << "      Name: CustomEffect\n"
                  << "      Properties:\n"
                  << "        Type: 7\n"
                  << "        FragmentShaderFile: assets/effects/wobble.frag\n"
                  << "    - ClassName: ImageLabel\n"
                  << "      Name: PackagedImage\n"
                  << "      Properties:\n"
                  << "        Image: assets/gui/label.png\n"
                  << "    - ClassName: Weather\n"
                  << "      Name: PackagedWeather\n"
                  << "      Properties:\n"
                  << "        RainAmbientPath: assets/ambient/rain.ogg\n"
                  << "    - ClassName: User\n"
                  << "      Properties:\n"
                  << "        CursorType: Type1\n"
                  << "        CursorImages:\n"
                  << "          - ContentPath: assets\\cursor.png\n"
                  << "            Hotspot: [1, 2]\n"
                  << "            Size: 40\n"
                  << "Properties:\n"
                  << "  Texture: assets\\sample.bin\n"
                  << "  MeshFile: assets\\models\\missing.glb\n";
    }

    std::filesystem::current_path(tempRoot, ec);
    expect(!ec, "temporary asset directory can become the working directory");
    if (!ec) {
        AssetGuard::enableSandbox(tempRoot);
        expect(FileLoader::readText("assets/sample.txt") == "portable-text" &&
                   FileLoader::readText("assets\\sample.txt") == "portable-text",
               "text loader accepts both separator styles");
        const auto forwardBytes = FileLoader::readBinary("assets/sample.bin");
        const auto windowsBytes = FileLoader::readBinary("assets\\sample.bin");
        expect(forwardBytes == windowsBytes && forwardBytes.size() == 4 &&
                   forwardBytes[0] == 'R' && forwardBytes[1] == '\0' &&
                   forwardBytes[2] == 'C' && forwardBytes[3] == 'B',
               "binary loader accepts both separator styles");
        expect(AssetGuard::allow("assets\\sample.txt"),
               "guard accepts an in-root Windows-style path");
        expect(!AssetGuard::allow("..\\outside.txt"),
               "guard rejects Windows-style parent traversal");

        Packager::Config packageConfig;
        packageConfig.gameName = "PortablePackage";
        packageConfig.outputDir = "package-output";
        packageConfig.scenePath = "scene.yaml";
        packageConfig.engineExePath =
#ifdef __APPLE__
            (originalCwd / "build-mac/Recubin").string();
#else
            "Recubin.exe";
#endif
        expect(!AssetPath::isPortableRelative("C:relative/assets"),
               "drive-relative asset base validator rejects the packager fixture");
        std::vector<std::string> packageLogs;
        const bool packaged = Packager::package(packageConfig, [&packageLogs](const std::string& message) {
            packageLogs.push_back(message);
            std::cout << "[Packager] " << message << '\n';
        });
#ifdef __APPLE__
        const std::filesystem::path packageRoot = tempRoot / "package-output" / "PortablePackage.app";
#else
        const std::filesystem::path packageRoot = tempRoot / "package-output" / "PortablePackage";
#endif
#ifdef __APPLE__
        const std::filesystem::path packageContentRoot = packageRoot / "Contents/Resources";
#else
        const std::filesystem::path packageContentRoot = packageRoot;
#endif
        const std::string packagedScene = FileLoader::readText(
            std::filesystem::relative(packageContentRoot / "assets/scenes/PortablePackage.rcbn",
                                       tempRoot).generic_string());
        const std::string packagedStartup = FileLoader::readText(
            std::filesystem::relative(packageContentRoot / "startup.yaml",
                                       tempRoot).generic_string());
        const std::string packagedReadme = FileLoader::readText(
            std::filesystem::relative(packageContentRoot / "README.txt",
                                       tempRoot).generic_string());
#ifdef __APPLE__
        const bool packagedReadmeValid =
            packagedReadme.find("PortablePackage") != std::string::npos &&
            packagedReadme.find(".app") != std::string::npos;
#else
        const bool packagedReadmeValid =
            packagedReadme.find("PortablePackage") != std::string::npos &&
            packagedReadme.find("RecubinEngine.exe") != std::string::npos;
#endif
        expect(packaged && std::filesystem::exists(packageContentRoot / "assets/sample.bin") &&
                   std::filesystem::exists(packageContentRoot / "assets/cursor.png") &&
                   std::filesystem::exists(packageContentRoot / "assets/fonts/DotGothic16-Regular.ttf") &&
                   std::filesystem::exists(packageContentRoot / "assets/fonts/fa-solid-900.ttf") &&
                   packagedScene.find("assets/sample.bin") != std::string::npos &&
                   packagedScene.find("assets/models/missing.glb") != std::string::npos &&
                   std::filesystem::exists(packageContentRoot / "assets/anims/r6_walk.rcanim") &&
                   packagedScene.find("assets/anims/r6_walk.rcanim") != std::string::npos &&
                   std::filesystem::exists(packageContentRoot / "assets/effects/wobble.frag") &&
                   packagedScene.find("FragmentShaderFile: assets/effects/wobble.frag") != std::string::npos &&
                   packagedScene.find("ContentPath: assets/cursor.png") != std::string::npos &&
                   packagedScene.find("DefaultCameraMode: Free") != std::string::npos &&
                   packagedStartup.find("GameName: PortablePackage") != std::string::npos &&
                   packagedStartup.find("StartScene: assets/scenes/PortablePackage.rcbn") != std::string::npos &&
                   packagedReadmeValid &&
                   packagedScene.find("Hotspot: [1, 2]") != std::string::npos &&
                   packagedScene.find("Size: 40") != std::string::npos &&
                   packagedScene.find('\\') == std::string::npos,
               "packager copies referenced assets, runtime fonts, and portable YAML paths");
        expect(packaged && std::filesystem::exists(packageContentRoot / "assets/scripts/hello.luauc") &&
                   packagedScene.find("ContentPath: assets/scripts/hello.luauc") != std::string::npos,
               "packager transpiles a .luar script (Luar -> Luau) into assets/scripts/*.luauc");
#ifndef __APPLE__
        expect(packaged && std::filesystem::exists(packageContentRoot / "launcher.exe") &&
                   std::filesystem::exists(packageContentRoot / "SDL3.dll") &&
                   std::filesystem::exists(packageContentRoot / "glslang.dll") &&
                   std::filesystem::exists(packageContentRoot / "glslang-default-resource-limits.dll") &&
                   std::filesystem::exists(packageContentRoot / "dxcompiler.dll") &&
                   std::filesystem::exists(packageContentRoot / "dxil.dll") &&
                   std::filesystem::exists(packageContentRoot / "luar_compiler.dll"),
               "packager copies the Windows launcher and required runtime DLLs");
#endif
        expect(packaged && std::filesystem::exists(packageContentRoot / "assets/gui/label.png") &&
                   std::filesystem::exists(packageContentRoot / "assets/ambient/rain.ogg") &&
                   packagedScene.find("Image: assets/gui/label.png") != std::string::npos &&
                   packagedScene.find("RainAmbientPath: assets/ambient/rain.ogg") != std::string::npos,
               "packager copies ImageLabel.Image and Weather ambient sounds");
        expect(!std::filesystem::exists(packageContentRoot / ".autosave" / "hidden.bin") &&
                   !std::filesystem::exists(packageContentRoot / "terrain_data" / ".autosave" / "hidden.chunk") &&
                   std::filesystem::exists(packageContentRoot / "terrain_data" / "visible.chunk") &&
                   std::any_of(packageLogs.begin(), packageLogs.end(), [](const std::string& message) {
                       return message.find("autosave") != std::string::npos ||
                              message.find("Autosave") != std::string::npos;
                   }),
               "packager excludes explicit and nested autosave data while retaining terrain data");

        const auto verifyPackageOutputFailure = [&](const char* fileName,
                                                     const char* description) {
            std::error_code failureEc;
            std::filesystem::remove(packageContentRoot / fileName, failureEc);
            const bool removeSucceeded = !failureEc;
            expect(removeSucceeded, "packager failure fixture target can be cleared");
            if (!removeSucceeded) return;
            const bool fixtureCreated =
                std::filesystem::create_directory(packageContentRoot / fileName, failureEc);
            const bool fixtureReady = fixtureCreated && !failureEc &&
                                      std::filesystem::is_directory(packageContentRoot / fileName);
            expect(fixtureReady, "packager failure fixture was created");
            if (!fixtureReady) return;
            std::vector<std::string> failureLogs;
            const bool failedPackage = Packager::package(
                packageConfig, [&failureLogs](const std::string& message) {
                    failureLogs.push_back(message);
                });
            const bool hasError = std::any_of(
                failureLogs.begin(), failureLogs.end(), [fileName](const std::string& message) {
                    return message.find("[ERROR]") != std::string::npos &&
                           message.find(fileName) != std::string::npos;
                });
            const bool hasDone = std::any_of(
                failureLogs.begin(), failureLogs.end(), [](const std::string& message) {
                    return message.find("[DONE]") != std::string::npos;
                });
            expect(!failedPackage && hasError && !hasDone, description);
            std::filesystem::remove_all(packageContentRoot / fileName, failureEc);
        };
        verifyPackageOutputFailure("startup.yaml",
                                   "packager rejects startup.yaml output failure");
        verifyPackageOutputFailure("README.txt",
                                   "packager rejects README.txt output failure");

        // FragmentShaderFile determines the dependency type even when the source
        // is absolute or has an extension outside the editor's file filter.
        const auto shaderSourceDir = tempRoot / "external-shaders";
        std::filesystem::create_directories(shaderSourceDir, ec);
        Packager::Config shaderConfig = packageConfig;
        shaderConfig.gameName = "ShaderPackage";
        shaderConfig.scenePath = "shader-fixture.yaml";
#ifdef __APPLE__
        const auto shaderPackageRoot = tempRoot / "package-output/ShaderPackage.app/Contents/Resources";
#else
        const auto shaderPackageRoot = tempRoot / "package-output/ShaderPackage";
#endif
        const auto writeShaderScene = [&](const std::filesystem::path& source, bool sharePath = false) {
            YAML::Node scene = YAML::Load(
                "recubin: {type: scene, version: 0}\n"
                "Root:\n  ClassName: System\n  Children:\n"
                "    - ClassName: PostEffect\n      Properties: {Type: 7}\n");
            scene["Root"]["Children"][0]["Properties"]["FragmentShaderFile"] =
                AssetPath::toStored(source);
            if (sharePath) {
                scene["Root"]["Properties"]["Texture"] = AssetPath::toStored(source);
            }
            YAML::Emitter output;
            output << scene;
            std::ofstream(shaderConfig.scenePath, std::ios::binary) << output.c_str();
        };
        for (const char* extension : {".frag", ".fs", ".glsl", ".shader"}) {
            const auto source = shaderSourceDir / (std::string("absolute") + extension);
            std::ofstream(source, std::ios::binary) << "fragment source";
            writeShaderScene(source);
            const bool shaderPackaged = Packager::package(shaderConfig, [](const std::string&) {});
            const std::string expectedPath = std::string("assets/effects/absolute") + extension;
            const std::string shaderScene = FileLoader::readText(AssetPath::toStored(
                std::filesystem::relative(shaderPackageRoot / "assets/scenes/ShaderPackage.rcbn", tempRoot)));
            expect(shaderPackaged && std::filesystem::is_regular_file(shaderPackageRoot / expectedPath) &&
                       shaderScene.find("FragmentShaderFile: " + expectedPath) != std::string::npos,
                   "packager relocates absolute fragment shaders to assets/effects and rewrites the scene");
        }
        for (const char* extension : {".frag", ".fs", ".glsl"}) {
            const auto missing = shaderSourceDir / (std::string("missing") + extension);
            writeShaderScene(missing);
            std::vector<std::string> logs;
            const bool result = Packager::package(shaderConfig, [&logs](const std::string& message) {
                logs.push_back(message);
            });
            const bool reported = std::any_of(logs.begin(), logs.end(), [&](const std::string& message) {
                return message.find("[ERROR] Shader file not found:") != std::string::npos &&
                       message.find(AssetPath::toStored(missing)) != std::string::npos;
            });
            const bool done = std::any_of(logs.begin(), logs.end(), [](const std::string& message) {
                return message.find("[DONE]") != std::string::npos;
            });
            expect(!result && reported && !done, "packager rejects missing fragment shader dependencies");
        }
        {
            const auto source = shaderSourceDir / "absolute.frag";
            writeShaderScene(source, true);
            const bool result = Packager::package(shaderConfig, [](const std::string&) {});
            const std::string scene = FileLoader::readText(AssetPath::toStored(
                std::filesystem::relative(shaderPackageRoot / "assets/scenes/ShaderPackage.rcbn", tempRoot)));
            expect(result && scene.find("FragmentShaderFile: assets/effects/absolute.frag") != std::string::npos &&
                       scene.find("Texture: assets/image/absolute.frag") != std::string::npos &&
                       std::filesystem::is_regular_file(shaderPackageRoot / "assets/image/absolute.frag"),
                   "shared source paths are packaged and rewritten according to each reference type");
        }
        {
            const auto source = shaderSourceDir / "shared.luau";
            std::ofstream(source, std::ios::binary) << "return 1\n";
            writeShaderScene(source);
            YAML::Node scene = YAML::LoadFile(shaderConfig.scenePath);
            scene["Root"]["Properties"]["ContentPath"] = AssetPath::toStored(source);
            YAML::Emitter output;
            output << scene;
            std::ofstream(shaderConfig.scenePath, std::ios::binary) << output.c_str();
            const bool result = Packager::package(shaderConfig, [](const std::string&) {});
            const std::string packagedScene = FileLoader::readText(AssetPath::toStored(
                std::filesystem::relative(shaderPackageRoot / "assets/scenes/ShaderPackage.rcbn", tempRoot)));
            expect(result && packagedScene.find("FragmentShaderFile: assets/effects/shared.luau") != std::string::npos &&
                       packagedScene.find("ContentPath: assets/scripts/shared.luauc") != std::string::npos &&
                       std::filesystem::is_regular_file(shaderPackageRoot / "assets/scripts/shared.luauc") &&
                       std::filesystem::is_regular_file(shaderPackageRoot / "assets/effects/shared.luau"),
                   "shared shader and script references retain their distinct packaging behavior");
        }
        {
            const auto source = tempRoot / ".autosave/hidden.frag";
            std::ofstream(source, std::ios::binary) << "editor-only";
            writeShaderScene(source);
            std::vector<std::string> logs;
            const bool result = Packager::package(shaderConfig, [&logs](const std::string& message) {
                logs.push_back(message);
            });
            const bool reported = std::any_of(logs.begin(), logs.end(), [&](const std::string& message) {
                return message.find("[ERROR] Required asset refers to editor autosave data:") != std::string::npos &&
                       message.find(AssetPath::toStored(source)) != std::string::npos;
            });
            const bool done = std::any_of(logs.begin(), logs.end(), [](const std::string& message) {
                return message.find("[DONE]") != std::string::npos;
            });
            expect(!result && reported && !done, "packager rejects required fragment shaders in autosave data");
        }
        {
            const auto source = shaderSourceDir / "absolute.frag";
            const auto target = shaderPackageRoot / "assets/effects/absolute.frag";
            std::error_code failureEc;
            std::filesystem::remove(target, failureEc);
            const bool created = std::filesystem::create_directory(target, failureEc);
            expect(created && !failureEc, "fragment shader copy failure fixture can be created");
            writeShaderScene(source);
            std::vector<std::string> logs;
            const bool result = Packager::package(shaderConfig, [&logs](const std::string& message) {
                logs.push_back(message);
            });
            const bool reported = std::any_of(logs.begin(), logs.end(), [](const std::string& message) {
                return message.find("[ERROR] Failed to package required asset:") != std::string::npos &&
                       message.find("absolute.frag") != std::string::npos;
            });
            const bool done = std::any_of(logs.begin(), logs.end(), [](const std::string& message) {
                return message.find("[DONE]") != std::string::npos;
            });
            expect(created && !result && reported && !done, "packager rejects fragment shader copy failures");
        }

        Packager::Config unicodePackageConfig = packageConfig;
        unicodePackageConfig.outputDir = "日本語出力";
        unicodePackageConfig.gameName = "てすと";
        const bool unicodePackaged = Packager::package(unicodePackageConfig,
            [](const std::string& message) { std::cout << "[Packager] " << message << '\n'; });
#ifdef __APPLE__
        const std::filesystem::path unicodePackageRoot =
            AssetPath::fromStored(unicodePackageConfig.outputDir) /
            AssetPath::fromStored(unicodePackageConfig.gameName + ".app");
        const std::filesystem::path unicodeContentRoot = unicodePackageRoot / "Contents/Resources";
#else
        const std::filesystem::path unicodePackageRoot =
            AssetPath::fromStored(unicodePackageConfig.outputDir) /
            AssetPath::fromStored(unicodePackageConfig.gameName);
        const std::filesystem::path unicodeContentRoot = unicodePackageRoot;
#endif
        const std::filesystem::path unicodeScenePath =
            unicodeContentRoot / AssetPath::fromStored("assets/scenes/てすと.rcbn");
        const std::string unicodeScene = FileLoader::readText(
            AssetPath::toStored(std::filesystem::relative(unicodeScenePath, tempRoot)));
        const std::string unicodeStartup = FileLoader::readText(
            AssetPath::toStored(std::filesystem::relative(
                unicodeContentRoot / "startup.yaml", tempRoot)));
        expect(unicodePackaged && std::filesystem::is_directory(unicodePackageRoot) &&
                   std::filesystem::is_regular_file(unicodeScenePath) &&
                   unicodeStartup.find("GameName: てすと") != std::string::npos &&
                   unicodeStartup.find("StartScene: assets/scenes/てすと.rcbn") != std::string::npos,
               "packager preserves Japanese game and output paths");
#ifdef __APPLE__
        const std::string plist = FileLoader::readText(
            std::filesystem::relative(packageRoot / "Contents/Info.plist", tempRoot).generic_string());
        expect(std::filesystem::exists(packageRoot / "Contents/MacOS/RecubinEngine") &&
                   std::filesystem::exists(packageRoot / "Contents/Resources/startup.yaml") &&
                   plist.find("CFBundleExecutable") != std::string::npos &&
                   plist.find("RecubinEngine") != std::string::npos &&
                   plist.find("CFBundlePackageType") != std::string::npos &&
                   plist.find("APPL") != std::string::npos,
               "macOS packager writes an App Bundle with runtime and Info.plist");
        expect(std::system(("/usr/bin/codesign --verify --deep --strict " +
                            packageRoot.string()).c_str()) == 0,
               "macOS packager ad-hoc signs the finished App Bundle");

        auto readBinaryFile = [](const std::filesystem::path& path) {
            std::vector<unsigned char> bytes;
            std::ifstream file(path, std::ios::binary);
            if (!file) return bytes;
            file.seekg(0, std::ios::end);
            const auto length = file.tellg();
            if (length <= 0) return bytes;
            bytes.resize(static_cast<std::size_t>(length));
            file.seekg(0, std::ios::beg);
            file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            if (!file) bytes.clear();
            return bytes;
        };
        auto isValidIcns = [](const std::vector<unsigned char>& bytes) {
            if (bytes.size() < 8 || std::string(bytes.begin(), bytes.begin() + 4) != "icns") return false;
            const auto readBigEndian32 = [&bytes](std::size_t offset) -> std::uint32_t {
                return (static_cast<std::uint32_t>(bytes[offset]) << 24) |
                       (static_cast<std::uint32_t>(bytes[offset + 1]) << 16) |
                       (static_cast<std::uint32_t>(bytes[offset + 2]) << 8) |
                       static_cast<std::uint32_t>(bytes[offset + 3]);
            };
            if (readBigEndian32(4) != bytes.size()) return false;
            constexpr unsigned char pngSignature[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
            std::size_t offset = 8;
            int pngEntries = 0;
            while (offset + 8 <= bytes.size()) {
                const std::uint32_t entrySize = readBigEndian32(offset + 4);
                if (entrySize < 8 || offset + entrySize > bytes.size()) return false;
                for (std::size_t i = offset + 8; i + sizeof(pngSignature) <= offset + entrySize; ++i) {
                    if (std::equal(std::begin(pngSignature), std::end(pngSignature), bytes.begin() + i)) {
                        ++pngEntries;
                        break;
                    }
                }
                offset += entrySize;
            }
            return offset == bytes.size() && pngEntries > 0;
        };

        const auto packageIconScene = [&](const std::string& packageName,
                                          const std::filesystem::path& iconSource) {
            const auto scenePath = tempRoot / (packageName + "-scene.yaml");
            std::ofstream iconScene(scenePath, std::ios::binary);
            iconScene << "Root:\n"
                      << "  Children:\n"
                      << "    - ClassName: AppImage\n"
                      << "      Properties:\n"
                      << "        IconPath: " << iconSource.generic_string() << "\n";
            iconScene.close();

            Packager::Config iconConfig = packageConfig;
            iconConfig.gameName = packageName;
            iconConfig.scenePath = scenePath.filename().generic_string();
            std::vector<std::string> logs;
            const bool result = Packager::package(iconConfig, [&logs](const std::string& message) {
                logs.push_back(message);
            });
            const auto bundle = tempRoot / "package-output" / (packageName + ".app");
            const auto iconBytes = readBinaryFile(bundle / "Contents/Resources/AppIcon.icns");
            const std::string iconPlist = FileLoader::readText(
                std::filesystem::relative(bundle / "Contents/Info.plist", tempRoot).generic_string());
            return result && isValidIcns(iconBytes) &&
                   iconPlist.find("CFBundleIconFile") != std::string::npos &&
                   iconPlist.find("AppIcon.icns") != std::string::npos;
        };

        expect(packageIconScene("PortablePngIconPackage", originalCwd / "assets/image/the-cat.png"),
               "macOS packager creates a valid ICNS from PNG AppImage");
        expect(packageIconScene("PortableJpegIconPackage", originalCwd / "assets/image/salad-cat.jpg"),
               "macOS packager creates a valid ICNS from JPEG AppImage");

        const auto invalidScenePath = tempRoot / "invalid-icon-scene.yaml";
        std::ofstream invalidScene(invalidScenePath, std::ios::binary);
        invalidScene << "Root:\n"
                     << "  Children:\n"
                     << "    - ClassName: AppImage\n"
                     << "      Properties:\n"
                     << "        IconPath: " << (tempRoot / "missing-icon.png").generic_string() << "\n";
        invalidScene.close();
        Packager::Config invalidIconConfig = packageConfig;
        invalidIconConfig.gameName = "InvalidIconPackage";
        invalidIconConfig.scenePath = invalidScenePath.filename().generic_string();
        std::vector<std::string> invalidIconLogs;
        const bool invalidIconPackaged = Packager::package(
            invalidIconConfig, [&invalidIconLogs](const std::string& message) {
                invalidIconLogs.push_back(message);
            });
        const bool invalidIconLogged = std::any_of(
            invalidIconLogs.begin(), invalidIconLogs.end(), [](const std::string& message) {
                return message.find("[ERROR]") != std::string::npos;
            });
        expect(!invalidIconPackaged && invalidIconLogged,
               "macOS packager rejects a missing AppImage icon");

        const auto corruptIconPath = tempRoot / "corrupt-icon.png";
        std::ofstream corruptIcon(corruptIconPath, std::ios::binary);
        corruptIcon << "this is not an image";
        corruptIcon.close();
        const auto corruptScenePath = tempRoot / "corrupt-icon-scene.yaml";
        std::ofstream corruptScene(corruptScenePath, std::ios::binary);
        corruptScene << "Root:\n"
                     << "  Children:\n"
                     << "    - ClassName: AppImage\n"
                     << "      Properties:\n"
                     << "        IconPath: " << corruptIconPath.generic_string() << "\n";
        corruptScene.close();
        Packager::Config corruptIconConfig = packageConfig;
        corruptIconConfig.gameName = "CorruptIconPackage";
        corruptIconConfig.scenePath = corruptScenePath.filename().generic_string();
        std::vector<std::string> corruptIconLogs;
        const bool corruptIconPackaged = Packager::package(
            corruptIconConfig, [&corruptIconLogs](const std::string& message) {
                corruptIconLogs.push_back(message);
            });
        const bool corruptIconLogged = std::any_of(
            corruptIconLogs.begin(), corruptIconLogs.end(), [](const std::string& message) {
                return message.find("Cannot decode AppImage icon") != std::string::npos;
            });
        expect(!corruptIconPackaged && corruptIconLogged,
               "macOS packager rejects a corrupt AppImage icon");

#endif
    }

    std::filesystem::current_path(originalCwd, ec);
    expect(!ec, "original working directory is restored");
    std::filesystem::remove_all(tempRoot, ec);

    std::cout << "[AssetPath] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runSurfaceMarkRegression() {
    int failures = 0;
    const auto expect = [&](bool condition, const char* description) {
        if (!condition) { ++failures; std::cerr << "[FAIL] " << description << '\n'; }
        else std::cout << "[PASS] " << description << '\n';
    };
    SurfaceMark mark;
    expect(mark.IsA("SurfaceMark") && mark.IsA("Spatial") && !mark.IsA("BaseCube"),
           "SurfaceMark has the independent Spatial inheritance");
    expect(mark.getPosition() == Vector3(0, 0, 0) && mark.Size == Vector3(4, 4, 4) &&
           mark.getForward() == Vector3(0, 0, -1), "SurfaceMark defaults are stable");
    mark.setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 90.0f));
    expect(mark.getForward().x < -0.99f && std::fabs(mark.getForward().z) < 0.01f,
           "SurfaceMark forward follows rotation");
    auto parent = std::make_shared<Model>(Vector3(10, 0, 0), Vector3(1, 1, 1));
    auto child = std::make_shared<SurfaceMark>();
    parent->addChild(child);
    child->setPosition(Vector3(2, 0, 0));
    expect(std::fabs(child->getWorldPosition().x - 12.0f) < 0.001f,
           "SurfaceMark follows parent Spatial transform");
    expect(child->intersectsSphere(Vector3(12, 0, 0), 0.1f) &&
           child->intersectsSphere(Vector3(12, 0, -4), 0.1f) &&
           child->intersectsSphere(Vector3(12, 0, -2), 0.1f) &&
           !child->intersectsSphere(Vector3(12, 0, 0.1f), 0.01f) &&
           !child->intersectsSphere(Vector3(100, 0, 0), 0.1f),
           "SurfaceMark projection volume culls spheres");
    child->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 90.0f));
    expect(child->intersectsSphere(Vector3(8, 0, 2), 0.1f),
           "SurfaceMark projection volume follows rotation");
    auto filterWorkspace = std::make_shared<Workspace>();
    auto exactCube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1)); exactCube->Name = "Exact";
    auto modelFilter = std::make_shared<Model>(); modelFilter->Name = "ModelFilter";
    auto modelCube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1)); modelCube->Name = "ModelCube";
    auto folderFilter = std::make_shared<Folder>(); folderFilter->Name = "FolderFilter";
    auto folderCube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1)); folderCube->Name = "FolderCube";
    auto unrelatedCube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1)); unrelatedCube->Name = "Unrelated";
    auto filterMark = std::make_shared<SurfaceMark>(); filterMark->Name = "FilterMark";
    modelFilter->addChild(modelCube); filterWorkspace->addChild(exactCube);
    folderFilter->addChild(folderCube);
    filterWorkspace->addChild(modelFilter); filterWorkspace->addChild(unrelatedCube);
    filterWorkspace->addChild(folderFilter);
    filterWorkspace->addChild(filterMark);
    expect(filterMark->allowsSurfaceTarget(*exactCube) && filterMark->allowsSurfaceTarget(*unrelatedCube),
           "SurfaceMark Exclude empty filter allows all targets");
    filterMark->FilterMode = SurfaceMarkFilterMode::Include;
    expect(!filterMark->allowsSurfaceTarget(*exactCube), "SurfaceMark Include empty filter rejects all targets");
    filterMark->setFilterInstances({exactCube, exactCube, modelFilter});
    expect(filterMark->getFilterInstances().size() == 2 && filterMark->allowsSurfaceTarget(*exactCube) &&
           filterMark->allowsSurfaceTarget(*modelCube) && !filterMark->allowsSurfaceTarget(*unrelatedCube),
           "SurfaceMark filter matches exact and Model descendants with deduplication");
    filterMark->setFilterInstances({folderFilter});
    expect(filterMark->allowsSurfaceTarget(*folderCube) && !filterMark->allowsSurfaceTarget(*unrelatedCube),
           "SurfaceMark filter matches Folder descendants");
    filterMark->FilterMode = SurfaceMarkFilterMode::Exclude;
    filterMark->setFilterInstances({exactCube, modelFilter});
    expect(!filterMark->allowsSurfaceTarget(*exactCube) && !filterMark->allowsSurfaceTarget(*modelCube) &&
           filterMark->allowsSurfaceTarget(*unrelatedCube),
           "SurfaceMark Exclude filter rejects exact and descendant targets");
    {
        auto expiring = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
        filterMark->setFilterInstances({expiring});
        expiring.reset();
        expect(filterMark->allowsSurfaceTarget(*unrelatedCube), "Expired SurfaceMark filter references are ignored");
    }
    filterMark->FilterMode = SurfaceMarkFilterMode::Include;
    filterMark->setFilterState({modelFilter, nullptr}, {"ModelFilter", "Missing\\Target"});
    auto clones = Instance::cloneForest({modelFilter, filterMark});
    auto clonedModelFilter = clones.size() > 0 ? clones[0] : nullptr;
    auto clonedFilterMark = clones.size() > 1 ? std::dynamic_pointer_cast<SurfaceMark>(clones[1]) : nullptr;
    bool cloneTargetRemapped = clonedFilterMark && clonedModelFilter && clonedFilterMark->getFilterInstances().size() == 2 &&
        clonedFilterMark->getFilterInstances()[0].lock().get() == clonedModelFilter.get() &&
        clonedFilterMark->getFilterInstances()[1].expired() && clonedFilterMark->getFilterPaths().size() == 2;
    expect(cloneTargetRemapped, "SurfaceMark cloneForest remaps live filters and preserves unresolved paths");
    auto serializedFilterMark = std::make_shared<SurfaceMark>(); serializedFilterMark->Name = "SerializedMark";
    serializedFilterMark->FilterMode = SurfaceMarkFilterMode::Include;
    serializedFilterMark->setFilterInstances({modelFilter});
    filterWorkspace->addChild(serializedFilterMark);
    auto workspaceFilterMark = std::make_shared<SurfaceMark>(); workspaceFilterMark->Name = "WorkspaceFilterMark";
    workspaceFilterMark->FilterMode = SurfaceMarkFilterMode::Include;
    workspaceFilterMark->setFilterInstances({filterWorkspace});
    filterWorkspace->addChild(workspaceFilterMark);
    const auto filterYaml = std::filesystem::temp_directory_path() / "recubin_surface_mark_filter.yaml";
    auto filterRoot = std::make_shared<System>(); filterRoot->addChild(filterWorkspace);
    expect(SceneLoader::saveSceneResult(filterRoot.get(), filterYaml.string()), "SurfaceMark filter YAML save succeeds");
    auto filterLoadedRoot = SceneLoader::loadScene(filterYaml.string());
    std::error_code filterRemoveError;
    auto loadedFilterMark = filterLoadedRoot ? dynamic_cast<SurfaceMark*>(filterLoadedRoot->getChildByPath("Workspace\\SerializedMark")) : nullptr;
    expect(loadedFilterMark && loadedFilterMark->FilterMode == SurfaceMarkFilterMode::Include &&
           loadedFilterMark->getFilterPaths().size() == 1 && loadedFilterMark->getFilterInstances().size() == 1,
           "SurfaceMark filter YAML round-trip resolves paths");
    auto loadedWorkspaceFilterMark = filterLoadedRoot ? dynamic_cast<SurfaceMark*>(filterLoadedRoot->getChildByPath("Workspace\\WorkspaceFilterMark")) : nullptr;
    auto loadedExactCube = filterLoadedRoot ? filterLoadedRoot->getChildByPath("Workspace\\Exact") : nullptr;
    auto loadedExactBaseCube = loadedExactCube ? dynamic_cast<BaseCube*>(loadedExactCube) : nullptr;
    expect(loadedWorkspaceFilterMark && loadedWorkspaceFilterMark->getFilterPaths().size() == 1 &&
           loadedWorkspaceFilterMark->getFilterInstances().size() == 1 &&
           !loadedWorkspaceFilterMark->getFilterInstances()[0].expired() && loadedExactBaseCube &&
           loadedWorkspaceFilterMark->allowsSurfaceTarget(*loadedExactBaseCube),
           "SurfaceMark Workspace filter resolves and matches descendants after YAML round-trip");
    if (loadedFilterMark) {
        auto loadedModel = filterLoadedRoot->getChildByPath("Workspace\\ModelFilter");
        if (loadedModel) loadedModel->renameTo("RenamedModel");
        loadedFilterMark->refreshFilterPaths();
        expect(!loadedFilterMark->getFilterPaths().empty() && loadedFilterMark->getFilterPaths()[0].find("RenamedModel") != std::string::npos,
               "SurfaceMark filter path refresh follows rename");
        const auto renamedFilterYaml = std::filesystem::temp_directory_path() / "recubin_surface_mark_filter_renamed.yaml";
        expect(SceneLoader::saveSceneResult(filterLoadedRoot.get(), renamedFilterYaml.string()),
               "SurfaceMark filter rename YAML save succeeds");
        auto renamedRoot = SceneLoader::loadScene(renamedFilterYaml.string());
        auto renamedMark = renamedRoot ? dynamic_cast<SurfaceMark*>(renamedRoot->getChildByPath("Workspace\\SerializedMark")) : nullptr;
        expect(renamedMark && renamedMark->getFilterInstances().size() == 1 &&
               !renamedMark->getFilterInstances()[0].expired() && renamedMark->getFilterPaths()[0].find("RenamedModel") != std::string::npos,
               "SurfaceMark renamed filter path resolves after save and reload");
        std::filesystem::remove(renamedFilterYaml, filterRemoveError);
        loadedFilterMark->setFilterPaths({"Missing\\Target"});
        loadedFilterMark->resolveFilterInstances(filterLoadedRoot.get());
        expect(loadedFilterMark->getFilterPaths().size() == 1 && loadedFilterMark->getFilterInstances().size() == 1 &&
               loadedFilterMark->getFilterInstances()[0].expired(), "Unresolved SurfaceMark filter paths are retained");
    }
    std::filesystem::remove(filterYaml, filterRemoveError);
    child->Color = Color4(0.2f, 0.3f, 0.4f, 0.5f);
    child->setTexturePath("assets/mark.png");
    auto copy = std::dynamic_pointer_cast<SurfaceMark>(child->clone());
    expect(copy && copy->getCFrame().Position == child->getCFrame().Position && copy->Size == child->Size &&
           copy->Color == child->Color && copy->texturePath == child->texturePath,
           "SurfaceMark clone preserves authoring properties");
    const auto& schema = PropertyRegistry::schemaFor("SurfaceMark");
    const bool hasColor = std::any_of(schema.begin(), schema.end(), [](const auto& p) { return p.name == "Color"; });
    const bool hasTexture = std::any_of(schema.begin(), schema.end(), [](const auto& p) { return p.name == "TexturePath"; });
    expect(hasColor && hasTexture, "SurfaceMark property schema exposes Color and TexturePath");
    expect(SceneLoader::createInstance("SurfaceMark") != nullptr,
           "SceneLoader creates SurfaceMark instances");
    const auto tempPath = std::filesystem::temp_directory_path() / "recubin_surface_mark_regression.yaml";
    auto root = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto saved = std::make_shared<SurfaceMark>();
    saved->Name = "Paint";
    saved->setPosition(Vector3(3, 4, 5));
    saved->Size = Vector3(2, 3, 6);
    saved->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 30.0f));
    saved->Color = Color4(0.1f, 0.2f, 0.3f, 0.4f);
    saved->setTexturePath("assets/paint.png");
    workspace->addChild(saved); root->addChild(workspace);
    expect(SceneLoader::saveSceneResult(root.get(), tempPath.string()), "SurfaceMark YAML save succeeds");
    auto loadedRoot = SceneLoader::loadScene(tempPath.string());
    auto loaded = loadedRoot ? dynamic_cast<SurfaceMark*>(loadedRoot->getChildByPath("Workspace\\Paint")) : nullptr;
    expect(loaded && loaded->getCFrame().Position == saved->getCFrame().Position && loaded->Size == saved->Size &&
           loaded->Color == saved->Color && loaded->texturePath == saved->texturePath,
           "SurfaceMark YAML round-trip preserves transform, color and texture");
    expect(loaded && std::fabs(loaded->getCFrame().Rotation.w - saved->getCFrame().Rotation.w) < 1e-4f &&
           std::fabs(loaded->getCFrame().Rotation.x - saved->getCFrame().Rotation.x) < 1e-4f &&
           std::fabs(loaded->getCFrame().Rotation.y - saved->getCFrame().Rotation.y) < 1e-4f &&
           std::fabs(loaded->getCFrame().Rotation.z - saved->getCFrame().Rotation.z) < 1e-4f,
           "SurfaceMark YAML round-trip preserves rotation");
    std::error_code removeError; std::filesystem::remove(tempPath, removeError);

    {
        LuauEngine engine;
        auto luauSystem = std::make_shared<System>();
        auto luauWorkspace = std::make_shared<Workspace>();
        auto file = std::make_shared<FileRef>();
        file->Path = "assets/paint.png";
        luauSystem->addChild(luauWorkspace);
        luauWorkspace->addChild(file);
        engine.setWorkspace(luauWorkspace);
        engine.setSystem(luauSystem.get());
        bool luauMarker = false;
        const auto oldLogHook = g_luauLogHook;
        g_luauLogHook = [&](const std::string& message) {
            if (message.find("[SurfaceMarkLuau]") != std::string::npos) luauMarker = true;
        };
        auto script = std::make_shared<Script>();
        script->Source =
            "local mark = Instance.new('SurfaceMark') "
            "local f = workspace:WaitChild('FileRef') "
            "mark.Color = Color4.new(0.2, 0.4, 0.6, 0.8) "
            "mark.Source = f "
            "local expectedPath = mark.TexturePath "
            "mark.TexturePath = 'bad.png' "
            "mark.FilterMode = 'Include' "
            "mark.FilterInstances = { f } "
            "local filterSnapshot = mark.FilterInstances "
            "local filterOk = pcall(function() mark.FilterInstances = { 123 } end) "
            "local filterAtomic = #mark.FilterInstances == 1 and mark.FilterInstances[1].Name == f.Name "
            "mark.FilterInstances = {} "
            "if mark:IsA('Spatial') and not mark:IsA('BaseCube') and "
            "math.abs(mark.Color.r - 0.2) < 0.00001 and "
            "math.abs(mark.Color.g - 0.4) < 0.00001 and math.abs(mark.Color.b - 0.6) < 0.00001 and "
            "math.abs(mark.Color.a - 0.8) < 0.00001 and mark.TexturePath == expectedPath and "
            "mark.TexturePath == 'assets/paint.png' and not filterOk and filterAtomic and "
            "#mark.FilterInstances == 0 and "
            "type(mark.TexturePath) == 'string' then print('[SurfaceMarkLuau]') end";
        expect(engine.execute(*script), "SurfaceMark Luau factory script executes");
        g_luauLogHook = oldLogHook;
        expect(luauMarker, "SurfaceMark Luau exposes Color, Source and TexturePath");
    }
    return failures == 0 ? 0 : 1;
}

int runSceneLoadTransactionRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[SceneLoadTransaction] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto writeScene = [&](const std::filesystem::path& path,
                          const std::string& yaml) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << yaml;
        return static_cast<bool>(out);
    };

    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto scenePath = std::filesystem::temp_directory_path() /
        ("recubin_scene_transaction_" + suffix + ".yaml");
    const auto invalidPath = std::filesystem::temp_directory_path() /
        ("recubin_scene_transaction_invalid_" + suffix + ".yaml");
    const auto missingUserPath = std::filesystem::temp_directory_path() /
        ("recubin_scene_transaction_missing_user_" + suffix + ".yaml");
    const auto contextOnlyPath = std::filesystem::temp_directory_path() /
        ("recubin_scene_transaction_context_only_" + suffix + ".yaml");

    expect(writeScene(scenePath,
        "recubin:\n"
        "  type: scene\n"
        "  version: 0\n"
        "  assetRoot: ../shared_assets\n"
        "Root:\n"
        "  ClassName: System\n"
        "  Properties:\n"
        "    MaxClonesPerFrame: 77\n"
        "    DefaultCameraMode: Program\n"
        "    BaseResolution: [1280, 720]\n"
        "    UseNetwork: true\n"
        "  Children:\n"
        "    - ClassName: Users\n"
        "      Name: Users\n"
        "      Children:\n"
        "        - ClassName: User\n"
        "          Name: User\n"
        "          Properties:\n"
        "            ControlMode: Program\n"
        "            Speed: 0.75\n"
        "            RotationSpeed: 2.5\n"
        "            MouseRotationSpeed: 0.35\n"
        "            CharacterSmoothing: 0.75\n"
        "            MovementInputEnabled: false\n"
        "            CameraInputEnabled: false\n"
        "            HotkeyInputEnabled: false\n"
        "            ToolInputEnabled: false\n"
        "            CameraDistance: 14.0\n"
        "            ZoomSpeed: 0.25\n"
        "            MouseZoomSpeed: 1.5\n"
        "          Children:\n"
        "            - ClassName: Folder\n"
        "              Name: Inventory\n"
        "              Children:\n"
        "                - ClassName: Tool\n"
        "                  Name: Hammer\n"
        "    - ClassName: Workspace\n"
        "      Name: LoadedWorkspace\n"
        "      Children:\n"
        "        - ClassName: ObjectValue\n"
        "          Name: UserReference\n"
        "          Properties:\n"
        "            Value: 'Users\\User'\n"),
        "transaction scene fixture is written");
    expect(writeScene(invalidPath,
        "Root:\n"
        "  ClassName: System\n"
        "  Children:\n"
        "    - ClassName: Users\n"
        "      Children:\n"
        "        - ClassName: User\n"
        "          Properties:\n"
        "            Speed: [invalid]\n"),
        "invalid User property fixture is written");
    expect(writeScene(missingUserPath,
        "Root:\n"
        "  ClassName: System\n"
        "  Children:\n"
        "    - ClassName: Workspace\n"
        "      Name: EmptyWorkspace\n"),
        "missing User/Inventory fixture is written");
    expect(writeScene(contextOnlyPath,
        "Root:\n"
        "  ClassName: System\n"
        "  Properties:\n"
        "    MaxClonesPerFrame: 3\n"),
        "LoadContext isolation fixture is written");

    auto liveSystem = std::make_shared<System>();
    liveSystem->MaxClonesPerFrame = 321;
    liveSystem->BaseResolution = {1600.0f, 900.0f};
    auto oldWorkspace = std::make_shared<Workspace>();
    oldWorkspace->Name = "OldWorkspace";
    liveSystem->addChild(oldWorkspace);
    auto liveUsers = std::make_shared<Users>();
    liveSystem->addChild(liveUsers);
    auto liveUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    liveUser->speed = 0.5f;
    liveUser->cameraDistance = 9.0f;
    liveUser->initializeInventory();
    auto oldTool = std::make_shared<Tool>("OldTool");
    liveUser->Inventory->addChild(oldTool);
    liveUsers->addChild(liveUser);

    System* const liveSystemAddress = liveSystem.get();
    User* const liveUserAddress = liveUser.get();
    UserInput* const inputAddress = liveUser->Input.get();
    RCBNScriptSignal* const characterAddedAddress = liveUser->CharacterAdded.get();
    camera* const cameraAddress = &liveUser->current_camera;
    const camera cameraBefore = liveUser->current_camera;

    auto staged = SceneRuntime::stageSceneLoad(
        scenePath.string(), liveSystem, liveUser);
    expect(static_cast<bool>(staged),
           "User/Inventory/Tool scene stages successfully");
    expect(staged.metadata.assetRoot == "../shared_assets",
           "staging carries the scene asset base metadata");
    expect(staged.system &&
               staged.system->getChildByPath("Users\\User\\Inventory\\Hammer"),
           "staged tree retains User/Inventory/Tool without skipping User");
    Instance* stagedReferenceNode = staged.system
        ? staged.system->getChildByPath("LoadedWorkspace\\UserReference")
        : nullptr;
    auto stagedReference = stagedReferenceNode
        ? std::dynamic_pointer_cast<ObjectValue>(stagedReferenceNode->shared_from_this())
        : nullptr;
    expect(stagedReference && stagedReference->getTarget() == staged.user,
           "staged ObjectValue resolves Users\\User to the staged User");
    expect(liveSystem.get() == liveSystemAddress &&
               liveUser.get() == liveUserAddress &&
               liveSystem->getChild("OldWorkspace") == oldWorkspace.get() &&
               liveUser->Inventory->getChild("OldTool") == oldTool.get() &&
               liveSystem->MaxClonesPerFrame == 321 && liveUser->speed == 0.5f,
           "staging leaves the live tree and scalar values unchanged");
    expect(User::getInstance() == liveUser.get(),
           "remote staged User does not replace the local User singleton");

    const auto invalid = SceneRuntime::stageSceneLoad(
        invalidPath.string(), liveSystem, liveUser);
    expect(!invalid && invalid.status == SceneLoader::LoadStatus::YamlError,
           "invalid User property fails staging with YamlError");
    expect(liveSystem->getChild("OldWorkspace") == oldWorkspace.get() &&
               liveUser->Inventory->getChild("OldTool") == oldTool.get(),
           "failed staging preserves the current live scene");

    LuauEngine engine;
    const auto bound = SceneRuntime::commitAndBind(
        std::move(staged), liveSystem, liveUser, engine);
    const auto committedUsersIt = liveSystem->children.find("Users");
    auto committedUsers = committedUsersIt != liveSystem->children.end()
        ? std::dynamic_pointer_cast<Users>(committedUsersIt->second) : nullptr;
    expect(bound.workspace && bound.workspace->Name == "LoadedWorkspace" &&
               liveSystem->getChild("OldWorkspace") == nullptr,
           "commit replaces System children with the staged scene");
    expect(liveSystem.get() == liveSystemAddress && liveUser.get() == liveUserAddress &&
               committedUsers && committedUsers->getChild("User") == liveUser.get(),
           "commit preserves live System/User identities and replaces staged User");
    expect(stagedReference &&
               liveSystem->getChildByPath("LoadedWorkspace\\UserReference") ==
                   stagedReference.get() &&
               stagedReference->getTarget() == liveUser,
           "commit keeps the ObjectValue instance and re-resolves it to the live User");
    expect(liveUser->Input.get() == inputAddress &&
               liveUser->CharacterAdded.get() == characterAddedAddress &&
               &liveUser->current_camera == cameraAddress &&
               liveUser->current_camera.Position.x == cameraBefore.Position.x &&
               liveUser->current_camera.Position.y == cameraBefore.Position.y &&
               liveUser->current_camera.Position.z == cameraBefore.Position.z,
           "commit preserves input, signals, and camera runtime state");
    expect(liveSystem->MaxClonesPerFrame == 77 &&
               liveSystem->DefaultCameraMode == System::CameraMode::Program &&
               liveSystem->BaseResolution == Vector2(1280.0f, 720.0f) &&
               liveSystem->UseNetwork &&
               liveUser->getControlMode() == User::ControlMode::Program &&
               liveUser->speed == 0.75f && liveUser->characterSmoothing == 0.75f &&
               !liveUser->isMovementInputEnabled() && !liveUser->isCameraInputEnabled() &&
               !liveUser->isHotkeyInputEnabled() && !liveUser->isToolInputEnabled() &&
               liveUser->cameraDistance == 14.0f,
           "commit applies persisted System/User scalar values");
    expect(liveUser->Inventory && liveUser->Inventory->getChild("Hammer") &&
               liveUser->getToolInSlot(0) && liveUser->getToolInSlot(0)->Name == "Hammer",
           "commit adopts Inventory and synchronizes staged Tools");
    expect(liveSystem->getChild("PathfindingService") &&
               liveSystem->getChild("ChatService") &&
               liveSystem->getChild("MaterialService"),
           "commit supplies default runtime services");
    expect(AssetPath::sceneAssetBaseDirectory() ==
               AssetPath::sceneAssetBaseDirectory(scenePath.string(), "../shared_assets"),
           "commit activates the staged scene asset base");

    const auto previousAssetBase = AssetPath::sceneAssetBaseDirectory();
    SceneRuntime::StagedSceneLoad invalidStaged;
    invalidStaged.metadata.assetRoot = "../should_not_apply";
    invalidStaged.scenePath = scenePath.string();
    invalidStaged.status = SceneLoader::LoadStatus::YamlError;
    LuauEngine invalidEngine;
    const auto failedCommit = SceneRuntime::commitAndBind(
        std::move(invalidStaged), liveSystem, liveUser, invalidEngine);
    expect(!failedCommit.workspace && AssetPath::sceneAssetBaseDirectory() == previousAssetBase,
           "failed commit preserves the previously active scene asset base");

    auto missingUserSystem = std::make_shared<System>();
    auto missingUser = std::make_shared<User>(
        std::make_unique<NullInputBackend>(), true);
    auto missingStage = SceneRuntime::stageSceneLoad(
        missingUserPath.string(), missingUserSystem, missingUser);
    LuauEngine missingEngine;
    const auto missingBound = SceneRuntime::commitAndBind(
        std::move(missingStage), missingUserSystem, missingUser,
        missingEngine);
    const auto generatedUsersIt = missingUserSystem->children.find("Users");
    auto generatedUsers = generatedUsersIt != missingUserSystem->children.end()
        ? std::dynamic_pointer_cast<Users>(generatedUsersIt->second) : nullptr;
    expect(missingBound.workspace && generatedUsers &&
               generatedUsers->getChild("User") == missingUser.get() &&
               missingUser->Inventory &&
               missingUser->Inventory->Parent.lock().get() == missingUser.get(),
           "missing User and Inventory are supplied during commit");

    const auto notFoundPath = std::filesystem::temp_directory_path() /
        ("recubin_scene_transaction_not_found_" + suffix + ".yaml");
    const auto notFound = SceneRuntime::stageSceneLoad(
        notFoundPath.string(), liveSystem, liveUser);
    expect(!notFound && notFound.status == SceneLoader::LoadStatus::NotFound,
           "non-empty missing path is a staging failure");

    auto emptySystem = std::make_shared<System>();
    auto emptyUser = std::make_shared<User>(
        std::make_unique<NullInputBackend>(), true);
    auto emptyStage = SceneRuntime::stageSceneLoad({}, emptySystem, emptyUser);
    LuauEngine emptyEngine;
    const auto emptyBound = SceneRuntime::commitAndBind(
        std::move(emptyStage), emptySystem, emptyUser, emptyEngine);
    expect(emptyBound.workspace && emptyBound.workspace->getChild("Lighting"),
           "empty path commits a new scene with default Workspace and Lighting");
    expect(emptyBound.workspace && emptyBound.workspace->getChild("Sun") &&
               emptyBound.workspace->getChild("Sun")->IsA("Sun"),
           "a newly created default Workspace also gets a default Sun (it decides the light direction)");

    auto mappedSystem = std::make_shared<System>();
    SceneLoader::LoadContext firstContext;
    firstContext.registerMergeInstance("System", mappedSystem);
    const auto contextLoad = SceneLoader::loadSceneResult(
        contextOnlyPath.string(), firstContext);
    const auto contextFreeLoad = SceneLoader::loadSceneResult(contextOnlyPath.string());
    expect(contextLoad.root == mappedSystem && mappedSystem->MaxClonesPerFrame == 3,
           "LoadContext merges into its explicitly registered System");
    expect(contextFreeLoad && contextFreeLoad.root != mappedSystem,
           "LoadContext registrations do not leak into later loads");

    for (const auto& path : {scenePath, invalidPath, missingUserPath, contextOnlyPath}) {
        std::error_code error;
        std::filesystem::remove(path, error);
        expect(!error, "temporary fixture is removed: " + path.filename().string());
    }

    std::cout << "[SceneLoadTransaction] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runPhysicalFileInstanceRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[PhysicalFileInstance] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto directFontFile = std::make_shared<FontFile>();
    YAML::Node directPath;
    directPath = "assets\\fonts\\direct.ttf";
    directFontFile->setProperty("ContentPath", directPath);
    auto directClone = std::dynamic_pointer_cast<PhysicalFileInstance>(
        directFontFile->clone());
    expect(directFontFile->Path == "assets/fonts/direct.ttf" && directClone &&
               directClone->Path == directFontFile->Path,
           "direct construction initializes the shared schema before setProperty/clone");

    const auto& types = PhysicalFileInstanceRegistry::types();
    expect(!types.empty(), "registry exposes at least one physical file type");
#if RCBN_ENABLE_PROCESS
    expect(PhysicalFileInstanceRegistry::find("Process") != nullptr,
           "registry exposes Process while the feature gate is on");
#else
    expect(PhysicalFileInstanceRegistry::find("Process") == nullptr,
           "registry omits Process while the feature gate is off");
#endif
    const auto& screenGuiSchema = PropertyRegistry::schemaFor("ScreenGuiObject");
    const auto fontRef = std::find_if(screenGuiSchema.begin(), screenGuiSchema.end(),
        [](const PropertyDesc& desc) { return desc.name == "FontFile"; });
    expect(fontRef != screenGuiSchema.end() &&
               fontRef->instanceRefClass == "FontFile",
           "TextLabel FontFile uses the typed instance-reference metadata");

    const auto hasSignal = [](std::string_view className, std::string_view signalName) {
        const auto schema = PropertyRegistry::collectSchema(className);
        return std::any_of(schema.begin(), schema.end(), [&](const PropertyDesc* desc) {
            return desc->kind == PropKind::Signal && desc->name == signalName;
        });
    };
    expect(hasSignal("TextButton", "HoverEnded"),
           "TextButton exposes GuiButton HoverEnded signal schema");
    expect(hasSignal("ImageButton", "HoverEnded"),
           "ImageButton exposes GuiButton HoverEnded signal schema");

    bool hasFileRef = false;
    bool hasFontFile = false;
    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);
    std::vector<std::pair<std::string, std::string>> expectedPaths;

    for (const auto& type : types) {
        const std::string className(type.className);
        hasFileRef = hasFileRef || className == "FileRef";
        hasFontFile = hasFontFile || className == "FontFile";

        if (className == "TextFile")
            expect(!type.luaCreatable,
                   "TextFile is scene-owned and not Luau-creatable");
        if (className == "Program")
            expect(!type.luaCreatable,
                   "Program is scene-owned and not Luau-creatable");
        if (className == "Process")
            expect(!type.luaCreatable,
                   "Process is scene-owned and not Luau-creatable");

        auto created = PhysicalFileInstanceRegistry::create(type.className);
        expect(created && created->getClassName() == className &&
                   created->IsA(className) && created->IsA("PhysicalFileInstance") &&
                   created->IsA("Instance"),
               "registry create preserves class and IsA chain for " + className);

        auto sceneCreated = SceneLoader::createInstance(className);
        expect(sceneCreated && sceneCreated->getClassName() == className &&
                   sceneCreated->IsA("PhysicalFileInstance"),
               "SceneLoader factory delegates " + className + " to the registry");
        if (!created) continue;

        created->Name = className + "Asset";
        const std::string inputPath =
            "assets\\physical\\" + className + "\\日本語ファイル.dat";
        const std::string storedPath = AssetPath::normalize(inputPath);
        YAML::Node pathNode;
        pathNode = inputPath;
        created->setProperty("ContentPath", pathNode);
        expect(created->Path == storedPath,
               "ContentPath setter normalizes Path for " + className);

        auto clonedBase = created->clone();
        auto cloned = std::dynamic_pointer_cast<PhysicalFileInstance>(clonedBase);
        expect(cloned && cloned->getClassName() == className &&
                   cloned->Path == storedPath && cloned->Name == created->Name,
               "clone preserves type, Path, and Name for " + className);
        if (className == "TextFile") {
            auto* text = static_cast<TextFile*>(created.get());
            auto* textClone = dynamic_cast<TextFile*>(cloned.get());
            expect(textClone && textClone->StorageId != text->StorageId,
                   "TextFile clone receives a distinct StorageId");
        }

        expectedPaths.emplace_back(created->Name, storedPath);
        workspace->addChild(created);
    }
    expect(hasFileRef && hasFontFile,
           "registry retains the FileRef and FontFile compatibility class names");

    const auto scenePath = std::filesystem::temp_directory_path() /
        ("recubin_physical_file_instance_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
         ".yaml");
    SceneLoader::saveScene(system.get(), scenePath.string());
    const std::string savedYaml = FileLoader::readText(scenePath.string());
    expect(savedYaml.find("ClassName: FileRef") != std::string::npos &&
               savedYaml.find("ClassName: FontFile") != std::string::npos &&
               savedYaml.find("ContentPath:") != std::string::npos,
           "YAML keeps FileRef/FontFile class names and the ContentPath key");

    auto loadedRoot = SceneLoader::loadScene(scenePath.string());
    for (const auto& [name, expectedPath] : expectedPaths) {
        Instance* loadedNode = loadedRoot
            ? loadedRoot->getChildByPath("Workspace\\" + name)
            : nullptr;
        auto* loadedFile = loadedNode && loadedNode->IsA("PhysicalFileInstance")
            ? static_cast<PhysicalFileInstance*>(loadedNode)
            : nullptr;
        const std::string expectedClass =
            name.ends_with("Asset") ? name.substr(0, name.size() - 5) : name;
        expect(loadedFile && loadedFile->getClassName() == expectedClass &&
                   loadedFile->Path == expectedPath,
               "Scene YAML round-trip preserves ContentPath for " + expectedClass);
    }
    std::error_code removeError;
    std::filesystem::remove(scenePath, removeError);
    expect(!removeError, "temporary physical-file Scene is removed");

    {
        LuauEngine engine;
        auto luauSystem = std::make_shared<System>();
        auto luauWorkspace = std::make_shared<Workspace>();
        luauSystem->addChild(luauWorkspace);
        engine.setWorkspace(luauWorkspace);
        engine.setSystem(luauSystem.get());

        std::unordered_set<std::string> luauCreated;
        const auto oldLogHook = g_luauLogHook;
        g_luauLogHook = [&](const std::string& message) {
            constexpr std::string_view PREFIX = "[PhysicalFileLuau:";
            const size_t begin = message.find(PREFIX);
            if (begin == std::string::npos) return;
            const size_t nameBegin = begin + PREFIX.size();
            const size_t end = message.find(']', nameBegin);
            if (end != std::string::npos)
                luauCreated.insert(message.substr(nameBegin, end - nameBegin));
        };

        auto script = std::make_shared<Script>();
        script->Name = "PhysicalFileInstanceLuauFactory";
        for (const auto& type : types) {
            const std::string className(type.className);
            if (!type.luaCreatable) continue;
            script->Source +=
                "do local file = Instance.new('" + className + "') "
                "if file and file:IsA('" + className +
                "') and file:IsA('PhysicalFileInstance') and type(file.Path) == 'string' "
                "then print('[PhysicalFileLuau:" + className + "]') end end\n";
        }
        const bool executed = engine.execute(*script);
        g_luauLogHook = oldLogHook;
        expect(executed, "Luau physical-file factory script executes");
        for (const auto& type : types) {
            const std::string className(type.className);
            if (!type.luaCreatable) continue;
            expect(luauCreated.contains(className),
                   "Luau Instance.new creates " + className +
                       " and exposes readable Path");
        }
    }

    std::cout << "[PhysicalFileInstance] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runStringValueRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[StringValue] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto value = std::make_shared<StringValue>();
    expect(value->Value.empty(), "StringValue default value is empty");
    value->Value = std::string("A\0B\n", 4);
    auto copy = value->clone();
    expect(copy && static_cast<StringValue*>(copy.get())->Value == value->Value,
           "StringValue clone preserves embedded NUL");

    YAML::Emitter out;
    SceneLoader::emitNode(out, value.get());
    auto roundTrip = SceneLoader::parseNode(YAML::Load(out.c_str()));
    expect(roundTrip && static_cast<StringValue*>(roundTrip.get())->Value == value->Value,
           "StringValue YAML round-trip preserves embedded NUL");

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);
    auto script = std::make_shared<Script>();
    script->Name = "StringValueLuaRegression";
    script->Source =
        "local value = Instance.new('StringValue') "
        "assert(value:IsA('StringValue') and value.Value == '') "
        "local changed = false "
        "value.Changed:Connect(function(newValue) "
        "  changed = #newValue == 3 and string.byte(newValue, 2) == 0 "
        "end) "
        "value.Value = string.char(65, 0, 66) "
        "assert(#value.Value == 3 and string.byte(value.Value, 2) == 0 and changed) "
        "print('[StringValueRegression] pass')";
    workspace->addChild(script);
    LuauEngine engine;
    engine.setWorkspace(workspace);
    engine.setSystem(system.get());
    const auto oldLogHook = g_luauLogHook;
    bool passed = false;
    g_luauLogHook = [&](const std::string& message) {
        passed = passed || message.find("[StringValueRegression] pass") != std::string::npos;
    };
    const bool started = engine.execute(*script);
    g_luauLogHook = oldLogHook;
    expect(started && passed, "Luau StringValue Value and Changed preserve embedded NUL");
    return failures == 0 ? 0 : 1;
}

int runPropertySchemaRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[PropertySchema] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    const std::array<std::pair<std::string_view, std::shared_ptr<PhysicsConstraint>>, 6>
        constraints = {{{"Rope", std::make_shared<Rope>()},
                        {"Rod", std::make_shared<Rod>()},
                        {"BallSocket", std::make_shared<BallSocket>()},
                        {"Weld", std::make_shared<Weld>()},
                        {"Motor", std::make_shared<Motor>()},
                        {"NoCollision", std::make_shared<NoCollision>()}}};
    const auto findEnabled = [](const std::vector<const PropertyDesc*>& schema) {
        return std::find_if(schema.begin(), schema.end(),
            [](const PropertyDesc* desc) { return desc && desc->name == "Enabled"; });
    };
    const auto findSchemaProperty = [](const std::vector<const PropertyDesc*>& schema,
                                       std::string_view name) {
        return std::find_if(schema.begin(), schema.end(), [name](const PropertyDesc* desc) {
            return desc && desc->name == name;
        });
    };

    auto humanoid = std::make_shared<Humanoid>();
    const auto humanoidSchema = PropertyRegistry::collectApplicableSchema(humanoid.get());
    const auto hipHeight = findSchemaProperty(humanoidSchema, "HipHeight");
    expect(
        hipHeight != humanoidSchema.end() && (*hipHeight)->type == PropType::Float &&
            (*hipHeight)->editable && (*hipHeight)->get && (*hipHeight)->set,
        "Humanoid HipHeight uses the generic editable float schema"
    );
    expect(
        hipHeight != humanoidSchema.end() &&
            std::abs(humanoid->getHipHeight() - 3.0f) < 1.0e-5f,
        "a new Humanoid uses the default HipHeight of three studs"
    );
    if (hipHeight != humanoidSchema.end()) {
        YAML::Emitter defaultOutput;
        defaultOutput << YAML::BeginMap;
        PropertyRegistry::saveProperties(defaultOutput, humanoid.get(), "Humanoid");
        defaultOutput << YAML::EndMap;
        const YAML::Node defaultSaved = YAML::Load(defaultOutput.c_str());
        expect(defaultSaved["HipHeight"] &&
                   std::abs(defaultSaved["HipHeight"].as<float>() - 3.0f) < 1.0e-5f,
               "default HipHeight is always serialized");

        auto defaultClone = std::dynamic_pointer_cast<Humanoid>(humanoid->clone());
        expect(defaultClone && std::abs(defaultClone->getHipHeight() - 3.0f) < 1.0e-5f,
               "default HipHeight survives schema-driven clone");

        (*hipHeight)->set(humanoid.get(), PropValue(3.25f));
        expect(
            std::abs(humanoid->getHipHeight() - 3.25f) < 1.0e-5f,
            "generic HipHeight writes reach the Humanoid setter"
        );

        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveProperties(output, humanoid.get(), "Humanoid");
        output << YAML::EndMap;
        const YAML::Node saved = YAML::Load(output.c_str());
        auto loaded = std::make_shared<Humanoid>();
        loaded->setProperty("HipHeight", saved["HipHeight"]);
        expect(
            std::abs(loaded->getHipHeight() - 3.25f) < 1.0e-5f,
            "HipHeight survives YAML property round-trip"
        );

        auto clone = std::dynamic_pointer_cast<Humanoid>(humanoid->clone());
        expect(
            clone && std::abs(clone->getHipHeight() - 3.25f) < 1.0e-5f,
            "configured HipHeight survives schema-driven clone"
        );

        auto copied = std::make_shared<Humanoid>();
        PropertyRegistry::copyCompatibleProperties(humanoid.get(), copied.get());
        expect(
            std::abs(copied->getHipHeight() - 3.25f) < 1.0e-5f,
            "configured HipHeight survives generic instance copy"
        );
    }

    auto lighting = std::make_shared<Lighting>();
    const auto lightingSchema = PropertyRegistry::collectApplicableSchema(lighting.get());
    const auto shadowDistance = findSchemaProperty(lightingSchema, "ShadowDistance");
    const auto shadowFadeDistance = findSchemaProperty(lightingSchema, "ShadowFadeDistance");
    expect(shadowDistance != lightingSchema.end() && shadowFadeDistance != lightingSchema.end() &&
               (*shadowDistance)->type == PropType::Float && (*shadowFadeDistance)->type == PropType::Float,
           "Lighting shadow distance properties use the generic float schema");
    if (shadowDistance != lightingSchema.end() && shadowFadeDistance != lightingSchema.end()) {
        (*shadowDistance)->set(lighting.get(), PropValue(96.0f));
        (*shadowFadeDistance)->set(lighting.get(), PropValue(12.0f));
        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveProperties(output, lighting.get(), "Lighting");
        output << YAML::EndMap;
        const YAML::Node saved = YAML::Load(output.c_str());
        auto loaded = std::make_shared<Lighting>();
        loaded->setProperty("ShadowDistance", saved["ShadowDistance"]);
        loaded->setProperty("ShadowFadeDistance", saved["ShadowFadeDistance"]);
        auto clone = std::dynamic_pointer_cast<Lighting>(lighting->clone());
        auto copied = std::make_shared<Lighting>();
        PropertyRegistry::copyCompatibleProperties(lighting.get(), copied.get());
        expect(loaded->shadowDistance == 96.0f && loaded->shadowFadeDistance == 12.0f &&
                   clone && clone->shadowDistance == 96.0f && clone->shadowFadeDistance == 12.0f &&
                   copied->shadowDistance == 96.0f && copied->shadowFadeDistance == 12.0f,
               "Lighting shadow distances survive YAML, clone, and generic copy");
    }

    {
        auto weather = std::make_shared<Weather>();
        const auto weatherSchema = PropertyRegistry::collectApplicableSchema(weather.get());
        const auto cloudColor = findSchemaProperty(weatherSchema, "CloudColor");
        const auto cloudHeight = findSchemaProperty(weatherSchema, "CloudHeight");
        expect(cloudColor != weatherSchema.end() && (*cloudColor)->type == PropType::Color4 &&
                   cloudHeight != weatherSchema.end() && (*cloudHeight)->type == PropType::Float,
               "Weather exposes Color4 cloud color and world-space cloud height properties");
        if (cloudColor != weatherSchema.end() && cloudHeight != weatherSchema.end()) {
            const Color4 expectedColor(0.4f, 0.5f, 0.7f, 0.8f);
            (*cloudColor)->set(weather.get(), PropValue(expectedColor));
            (*cloudHeight)->set(weather.get(), PropValue(1234.0f));

            YAML::Emitter output;
            output << YAML::BeginMap;
            PropertyRegistry::saveProperties(output, weather.get(), "Weather");
            output << YAML::EndMap;
            const YAML::Node saved = YAML::Load(output.c_str());
            auto loaded = std::make_shared<Weather>();
            loaded->setProperty("CloudColor", saved["CloudColor"]);
            loaded->setProperty("CloudHeight", saved["CloudHeight"]);
            auto clone = std::dynamic_pointer_cast<Weather>(weather->clone());
            expect(loaded->CloudColor == expectedColor && loaded->CloudHeight == 1234.0f &&
                       clone && clone->CloudColor == expectedColor && clone->CloudHeight == 1234.0f,
                   "Weather cloud color and world height survive YAML and clone");
        }
    }

    auto postEffect = std::make_shared<PostEffect>();
    const auto postEffectSchema = PropertyRegistry::collectApplicableSchema(postEffect.get());
    const auto postEffectType = findSchemaProperty(postEffectSchema, "Type");
    const auto fragmentShaderFile = findSchemaProperty(postEffectSchema, "FragmentShaderFile");
    expect(postEffectType != postEffectSchema.end() && (*postEffectType)->type == PropType::Enum &&
               fragmentShaderFile != postEffectSchema.end() && (*fragmentShaderFile)->type == PropType::String &&
               (*fragmentShaderFile)->editorWidget == EditorWidget::FilePath,
           "PostEffect Custom type and fragment shader file are schema-driven");
    if (postEffectType != postEffectSchema.end() && fragmentShaderFile != postEffectSchema.end()) {
        (*postEffectType)->set(postEffect.get(), PropValue(static_cast<int>(PostEffectKind::Custom)));
        (*fragmentShaderFile)->set(postEffect.get(), PropValue(std::string("assets/effects/wobble.frag")));
        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveProperties(output, postEffect.get(), "PostEffect");
        output << YAML::EndMap;
        const YAML::Node saved = YAML::Load(output.c_str());
        auto loaded = std::make_shared<PostEffect>();
        loaded->setProperty("Type", saved["Type"]);
        loaded->setProperty("FragmentShaderFile", saved["FragmentShaderFile"]);
        auto clone = std::dynamic_pointer_cast<PostEffect>(postEffect->clone());
        expect(loaded->Type == PostEffectKind::Custom &&
                   loaded->FragmentShaderFile == "assets/effects/wobble.frag" && clone &&
                   clone->Type == PostEffectKind::Custom &&
                   clone->FragmentShaderFile == "assets/effects/wobble.frag",
               "Custom PostEffect survives YAML and schema-driven clone");

        // プロパティ表の名前 "Custom" は PostEffectKind::Custom の値を指す（エディターのドロップダウンと Luau が使う）。
        int customEnumValue = -1;
        for (const auto& [enumName, enumValue] : (*postEffectType)->enumNames) {
            if (enumName == "Custom") customEnumValue = enumValue;
        }
        expect(customEnumValue == static_cast<int>(PostEffectKind::Custom),
               "PostEffect Type name Custom maps to PostEffectKind::Custom");

        // 以前の表で保存された Type: 7 は Custom として読み込む（SceneLoader と同じ経路で読む）。
        auto legacy = std::make_shared<PostEffect>();
        PropertyRegistry::loadApplicableProperty(legacy.get(), "Type", YAML::Load("7"));
        expect(legacy->Type == PostEffectKind::Custom, "legacy PostEffect Type 7 loads as Custom");
    }

    for (const auto& [expectedClass, constraint] : constraints) {
        const auto schema = PropertyRegistry::collectApplicableSchema(constraint.get());
        const auto enabled = findEnabled(schema);
        const size_t enabledCount = std::count_if(schema.begin(), schema.end(),
            [](const PropertyDesc* desc) { return desc && desc->name == "Enabled"; });
        expect(constraint->getClassName() == expectedClass,
               std::string(expectedClass) + " constraint instance is covered");
        expect(enabled != schema.end() && (*enabled)->type == PropType::Bool &&
                   (*enabled)->get && (*enabled)->set && enabledCount == 1,
               std::string(expectedClass) +
                   " inherits one editable PhysicsConstraint.Enabled schema");
        if (enabled == schema.end()) continue;

        const PropValue before = PropertyRegistry::readValue(constraint.get(), **enabled);
        expect(std::holds_alternative<bool>(before) && std::get<bool>(before),
               std::string(expectedClass) + " Enabled schema reads its default value");
        SetPropertyCommand command(constraint, *enabled, before, PropValue(false));
        command.execute();
        expect(!constraint->Enabled,
               std::string(expectedClass) +
                   " generic property command executes the Enabled setter");
        command.undo();
        expect(constraint->Enabled,
               std::string(expectedClass) +
                   " generic property command undo restores Enabled");
    }

    {
        auto ballSocket = std::static_pointer_cast<BallSocket>(constraints[2].second);
        const auto ballSchema = PropertyRegistry::collectApplicableSchema(ballSocket.get());
        const auto findBallProperty = [&](std::string_view name) {
            return findSchemaProperty(ballSchema, name);
        };
        const std::array<std::string_view, 9> angularProperties = {
            "AngularXMode", "AngularXMin", "AngularXMax",
            "AngularYMode", "AngularYMin", "AngularYMax",
            "AngularZMode", "AngularZMin", "AngularZMax",
        };
        expect(std::all_of(angularProperties.begin(), angularProperties.end(),
                   [&](std::string_view name) {
                       const auto property = findBallProperty(name);
                       return property != ballSchema.end() && (*property)->get &&
                              (*property)->set;
                   }),
               "BallSocket angular limits are all exposed by the generic schema");
        expect(ballSocket->AngularXMode == BallSocketAngularMode::Free &&
                   ballSocket->AngularYMode == BallSocketAngularMode::Free &&
                   ballSocket->AngularZMode == BallSocketAngularMode::Free,
               "BallSocket angular modes default to Free for compatibility");

        const auto xMode = findBallProperty("AngularXMode");
        const auto xMin = findBallProperty("AngularXMin");
        const auto xMax = findBallProperty("AngularXMax");
        const auto yMode = findBallProperty("AngularYMode");
        const auto yMin = findBallProperty("AngularYMin");
        const auto yMax = findBallProperty("AngularYMax");
        const auto zMode = findBallProperty("AngularZMode");
        const auto zMin = findBallProperty("AngularZMin");
        const auto zMax = findBallProperty("AngularZMax");
        if (xMode != ballSchema.end() && xMin != ballSchema.end() &&
            xMax != ballSchema.end() && yMode != ballSchema.end() &&
            yMin != ballSchema.end() && yMax != ballSchema.end() &&
            zMode != ballSchema.end() && zMin != ballSchema.end() &&
            zMax != ballSchema.end()) {
            (*xMode)->set(ballSocket.get(), PropValue(1));
            (*xMin)->set(ballSocket.get(), PropValue(-35.0f));
            (*xMax)->set(ballSocket.get(), PropValue(35.0f));
            (*yMode)->set(ballSocket.get(), PropValue(1));
            (*yMin)->set(ballSocket.get(), PropValue(-70.0f));
            (*yMax)->set(ballSocket.get(), PropValue(70.0f));
            (*zMode)->set(ballSocket.get(), PropValue(2));
            (*zMin)->set(ballSocket.get(), PropValue(-30.0f));
            (*zMax)->set(ballSocket.get(), PropValue(30.0f));

            YAML::Emitter output;
            output << YAML::BeginMap;
            PropertyRegistry::saveProperties(output, ballSocket.get(), "BallSocket");
            output << YAML::EndMap;
            const YAML::Node saved = YAML::Load(output.c_str());
            auto loaded = std::make_shared<BallSocket>();
            loaded->setProperty("AngularXMode", saved["AngularXMode"]);
            loaded->setProperty("AngularXMin", saved["AngularXMin"]);
            loaded->setProperty("AngularXMax", saved["AngularXMax"]);
            loaded->setProperty("AngularYMode", saved["AngularYMode"]);
            loaded->setProperty("AngularYMin", saved["AngularYMin"]);
            loaded->setProperty("AngularYMax", saved["AngularYMax"]);
            loaded->setProperty("AngularZMode", saved["AngularZMode"]);
            loaded->setProperty("AngularZMin", saved["AngularZMin"]);
            loaded->setProperty("AngularZMax", saved["AngularZMax"]);
            auto clone = std::dynamic_pointer_cast<BallSocket>(ballSocket->clone());
            expect(saved["AngularXMode"].as<std::string>() == "Limited" &&
                       saved["AngularZMode"].as<std::string>() == "Locked" &&
                       loaded->AngularXMin == -35.0f && loaded->AngularYMax == 70.0f &&
                       loaded->AngularZMode == BallSocketAngularMode::Locked && clone &&
                       clone->AngularXMin == -35.0f &&
                       clone->AngularZMax == 30.0f,
                   "BallSocket angular limits survive YAML, setProperty, and clone");
        }
    }

    const auto ropeSchema = PropertyRegistry::collectApplicableSchema(constraints[0].second.get());
    const auto ropeDistance = findSchemaProperty(ropeSchema, "MaxDistance");
    expect(ropeDistance != ropeSchema.end() && (*ropeDistance)->type == PropType::Float &&
               (*ropeDistance)->get && (*ropeDistance)->set,
           "Rope exposes editable distance through its derived schema");
    if (ropeDistance != ropeSchema.end()) {
        auto rope = std::static_pointer_cast<Rope>(constraints[0].second);
        SetPropertyCommand distanceCommand(
            rope, *ropeDistance, PropertyRegistry::readValue(rope.get(), **ropeDistance),
            PropValue(3.25f));
        distanceCommand.execute();
        expect(std::abs(rope->getMaxDistance() - 3.25f) < 1.0e-5f,
               "Rope MaxDistance editor command reaches the runtime setter");
        distanceCommand.undo();
    }

    const auto motorSchema = PropertyRegistry::collectApplicableSchema(constraints[4].second.get());
    const auto motorAxis = findSchemaProperty(motorSchema, "Axis");
    expect(motorAxis != motorSchema.end() && (*motorAxis)->type == PropType::Vec3 &&
               (*motorAxis)->get && (*motorAxis)->set,
           "Motor exposes Axis through its derived schema");
    if (motorAxis != motorSchema.end()) {
        auto motor = std::static_pointer_cast<Motor>(constraints[4].second);
        SetPropertyCommand axisCommand(
            motor, *motorAxis, PropertyRegistry::readValue(motor.get(), **motorAxis),
            PropValue(Vector3(0.0f, 1.0f, 0.0f)));
        axisCommand.execute();
        expect(motor->Axis == Vector3(0.0f, 1.0f, 0.0f),
               "Motor Axis editor command reaches the runtime setter");
        axisCommand.undo();
    }

    auto tool = std::make_shared<Tool>("PropertySchemaTool");
    const auto toolSchema = PropertyRegistry::collectApplicableSchema(tool.get());
    const auto toolHand = findSchemaProperty(toolSchema, "Hand");
    const auto toolHandle = findSchemaProperty(toolSchema, "Handle");
    const auto toolEquipped = findSchemaProperty(toolSchema, "Equipped");
    expect(toolHand != toolSchema.end() && (*toolHand)->type == PropType::Enum &&
               (*toolHand)->get && (*toolHand)->set,
           "Tool exposes Hand as a typed enum property");
    expect(toolHandle != toolSchema.end() && (*toolHandle)->type == PropType::String &&
               (*toolHandle)->instanceRefClass == "BaseCube" && (*toolHandle)->set,
           "Tool exposes Handle as a typed BaseCube reference");
    expect(toolEquipped != toolSchema.end() && !(*toolEquipped)->editable &&
               (*toolEquipped)->noLuaWrite,
           "Tool Equipped remains runtime-state only for editor/Luau writes");
    if (toolHand != toolSchema.end()) {
        SetPropertyCommand handCommand(
            tool, *toolHand, PropertyRegistry::readValue(tool.get(), **toolHand),
            PropValue(1));
        handCommand.execute();
        expect(tool->Hand == Tool::ToolHand::Left,
               "Tool Hand editor command reaches the runtime enum field");
        handCommand.undo();
    }

    auto liquid = std::make_shared<LiquidCube>(Vector3(), Vector3(1.0f, 1.0f, 1.0f));
    auto spawn = std::make_shared<SpawnLocation>();
    auto seat = std::make_shared<Seat>(
        Vector3(), Vector3(1.0f, 1.0f, 1.0f));
    const auto liquidSchema = PropertyRegistry::collectApplicableSchema(liquid.get());
    const auto spawnSchema = PropertyRegistry::collectApplicableSchema(spawn.get());
    const auto seatSchema = PropertyRegistry::collectApplicableSchema(seat.get());
    const auto density = findSchemaProperty(liquidSchema, "Density");
    const auto spawnEnabled = findSchemaProperty(spawnSchema, "Enabled");
    const auto seatSteer = findSchemaProperty(seatSchema, "Steer");
    expect(density != liquidSchema.end() && (*density)->type == PropType::Float &&
               (*density)->get && (*density)->set,
           "LiquidCube inherits BaseCube schema and exposes Density");
    expect(spawnEnabled != spawnSchema.end() && (*spawnEnabled)->type == PropType::Bool &&
               (*spawnEnabled)->get && (*spawnEnabled)->set,
           "SpawnLocation inherits Cube schema and exposes Enabled");
    expect(seatSteer != seatSchema.end() && !(*seatSteer)->editable &&
               (*seatSteer)->noLuaWrite && !(*seatSteer)->serialize,
           "Seat live Steer remains visible to metadata but hidden from editor/YAML/Luau writes");

    // PropertiesPanel の和集合表示は ImGui に依存するため、ここではその入力となる
    // スキーマ可用性だけを検証する。Rope の Enabled は混在選択でも 1/2 件で残る。
    auto cube = std::make_shared<Folder>();
    const std::array<Instance*, 2> partialSelection = {
        constraints.front().second.get(), cube.get()};
    size_t enabledSupportCount = 0;
    for (Instance* instance : partialSelection) {
        const auto schema = PropertyRegistry::collectApplicableSchema(instance);
        if (findEnabled(schema) != schema.end()) ++enabledSupportCount;
    }
    expect(enabledSupportCount == 1,
           "partial Rope/Cube selection retains Enabled schema availability for 1/2 targets");

    const std::array<std::pair<std::string_view, std::shared_ptr<Script>>, 3> scripts = {{
        {"Script", std::make_shared<Script>()},
        {"LocalScript", std::make_shared<LocalScript>()},
        {"ModuleScript", std::make_shared<ModuleScript>()},
    }};
    const auto findProperty = [](const std::vector<const PropertyDesc*>& schema,
                                 std::string_view name) {
        return std::find_if(schema.begin(), schema.end(), [name](const PropertyDesc* desc) {
            return desc && desc->name == name;
        });
    };

    for (const auto& [expectedClass, script] : scripts) {
        const auto schema = PropertyRegistry::collectApplicableSchema(script.get());
        const auto enabled = findProperty(schema, "Enabled");
        const auto path = findProperty(schema, "Path");
        expect(script->getClassName() == expectedClass,
               std::string(expectedClass) + " script instance is covered");
        expect(enabled != schema.end() && (*enabled)->type == PropType::Bool &&
                   (*enabled)->get && (*enabled)->set,
               std::string(expectedClass) +
                   " inherits editable Script.Enabled schema");
        expect(path != schema.end() && (*path)->type == PropType::String &&
                   (*path)->get && (*path)->set && (*path)->effYamlKey() == "ContentPath",
               std::string(expectedClass) +
                   " inherits Script.Path schema with ContentPath YAML key");
        if (enabled == schema.end()) continue;

        SetPropertyCommand command(script, *enabled,
                                   PropertyRegistry::readValue(script.get(), **enabled),
                                   PropValue(false));
        command.execute();
        expect(!script->Enabled,
               std::string(expectedClass) + " generic property command disables Enabled");
        command.undo();
        expect(script->Enabled,
               std::string(expectedClass) + " generic property command restores Enabled");
    }

    const auto scriptPath = std::filesystem::temp_directory_path() /
                            "recubin_property_schema_script.luau";
    {
        std::ofstream out(scriptPath, std::ios::binary | std::ios::trunc);
        out << "return 'property-schema-script'";
    }
    auto aliasScript = std::make_shared<Script>();
    const std::string scriptPathString = scriptPath.string();
    YAML::Node aliasValue;
    aliasValue = scriptPathString;
    aliasScript->setProperty("ContentPath", aliasValue);
    expect(aliasScript->Path == scriptPathString &&
               aliasScript->Source == "return 'property-schema-script'" &&
               !aliasScript->isPrecompiled,
           "Script ContentPath schema setter loads source text");
    aliasScript->setProperty("Path", aliasValue);
    expect(aliasScript->Path == scriptPathString &&
               aliasScript->Source == "return 'property-schema-script'",
           "Script Path YAML alias preserves source loading");
    aliasScript->setProperty("Source", aliasValue);
    expect(aliasScript->Path == scriptPathString &&
               aliasScript->Source == "return 'property-schema-script'",
           "Script Source YAML alias preserves source loading");
    std::error_code removeError;
    std::filesystem::remove(scriptPath, removeError);
    expect(!removeError, "Script schema regression removes temporary source file");

    const auto sameQuaternion = [](const Quaternion& left, const Quaternion& right) {
        return std::abs(left.w - right.w) < 1e-5f &&
               std::abs(left.x - right.x) < 1e-5f &&
               std::abs(left.y - right.y) < 1e-5f &&
               std::abs(left.z - right.z) < 1e-5f;
    };
    const auto sameCFrame = [&](const CFrame& left, const CFrame& right) {
        return left.Position == right.Position && sameQuaternion(left.Rotation, right.Rotation);
    };

    auto cframeValue = std::make_shared<CFrameValue>();
    cframeValue->Value = CFrame(Vector3(-9.0f, 8.0f, -7.0f));
    Quaternion expectedCFrameRotation;
    Quaternion::tryFromComponents(1.0f, 0.25f, -0.5f, 0.75f,
                                   expectedCFrameRotation);
    const CFrame expectedCFrame(Vector3(1.0f, -2.0f, 3.0f),
                                expectedCFrameRotation);
    cframeValue->setProperty("Value", YAML::Load(
        "{Position: [1.0, -2.0, 3.0], Rotation: [0.25, -0.5, 0.75, 1.0]}"));
    const auto cframeSchema = PropertyRegistry::collectApplicableSchema(cframeValue.get());
    const auto cframeValueDesc = findProperty(cframeSchema, "Value");
    expect(cframeValueDesc != cframeSchema.end() &&
               (*cframeValueDesc)->type == PropType::CFrame &&
               (*cframeValueDesc)->get && (*cframeValueDesc)->set,
           "CFrameValue exposes an editable CFrame Value schema");
    expect(sameCFrame(cframeValue->Value, expectedCFrame),
           "CFrameValue YAML Value setter updates an existing value");
    const auto cframeClone = std::static_pointer_cast<CFrameValue>(cframeValue->clone());
    expect(sameCFrame(cframeClone->Value, expectedCFrame),
           "CFrameValue clone preserves Value");
    YAML::Emitter cframeOut;
    cframeOut << YAML::BeginMap;
    PropertyRegistry::saveProperties(cframeOut, cframeValue.get(), "CFrameValue");
    cframeOut << YAML::EndMap;
    const YAML::Node savedCFrame = YAML::Load(cframeOut.c_str())["Value"];
    expect(savedCFrame.IsMap() && savedCFrame["Position"].IsSequence() &&
               savedCFrame["Position"].size() == 3 &&
               savedCFrame["Position"][0].as<float>() == expectedCFrame.Position.x &&
               savedCFrame["Position"][1].as<float>() == expectedCFrame.Position.y &&
               savedCFrame["Position"][2].as<float>() == expectedCFrame.Position.z &&
               savedCFrame["Rotation"].IsSequence() && savedCFrame["Rotation"].size() == 4 &&
               savedCFrame["Rotation"][0].as<float>() == expectedCFrame.Rotation.x &&
               savedCFrame["Rotation"][1].as<float>() == expectedCFrame.Rotation.y &&
               savedCFrame["Rotation"][2].as<float>() == expectedCFrame.Rotation.z &&
               savedCFrame["Rotation"][3].as<float>() == expectedCFrame.Rotation.w,
           "CFrameValue save keeps the Position/Rotation YAML form");

    auto quaternionValue = std::make_shared<QuaternionValue>();
    quaternionValue->Value = Quaternion::fromEuler(Vector3(-11.0f, 23.0f, 7.0f));
    Quaternion expectedQuaternion;
    Quaternion::tryFromComponents(0.875f, -0.5f, 0.25f, -0.75f,
                                   expectedQuaternion);
    quaternionValue->setProperty("Value", YAML::Load("[-0.5, 0.25, -0.75, 0.875]"));
    const auto quaternionSchema = PropertyRegistry::collectApplicableSchema(quaternionValue.get());
    const auto quaternionValueDesc = findProperty(quaternionSchema, "Value");
    expect(quaternionValueDesc != quaternionSchema.end() &&
               (*quaternionValueDesc)->type == PropType::Quaternion &&
               (*quaternionValueDesc)->get && (*quaternionValueDesc)->set,
           "QuaternionValue exposes an editable Quaternion Value schema");
    expect(sameQuaternion(quaternionValue->Value, expectedQuaternion),
           "QuaternionValue YAML Value setter updates an existing value");
    const auto quaternionClone = std::static_pointer_cast<QuaternionValue>(quaternionValue->clone());
    expect(sameQuaternion(quaternionClone->Value, expectedQuaternion),
           "QuaternionValue clone preserves Value");
    YAML::Emitter quaternionOut;
    quaternionOut << YAML::BeginMap;
    PropertyRegistry::saveProperties(quaternionOut, quaternionValue.get(), "QuaternionValue");
    quaternionOut << YAML::EndMap;
    const YAML::Node savedQuaternion = YAML::Load(quaternionOut.c_str())["Value"];
    expect(savedQuaternion.IsSequence() && savedQuaternion.size() == 4 &&
               savedQuaternion[0].as<float>() == expectedQuaternion.x &&
               savedQuaternion[1].as<float>() == expectedQuaternion.y &&
               savedQuaternion[2].as<float>() == expectedQuaternion.z &&
               savedQuaternion[3].as<float>() == expectedQuaternion.w,
           "QuaternionValue save keeps the XYZW YAML sequence form");

    const auto hasSchemaProperties = [&](const std::vector<const PropertyDesc*>& schema,
                                         const auto& expectedProperties) {
        return std::all_of(expectedProperties.begin(), expectedProperties.end(),
            [&](const auto& expectedProperty) {
                const auto property = findProperty(schema, expectedProperty.first);
                return property != schema.end() && (*property)->type == expectedProperty.second &&
                       (*property)->get && (*property)->set;
            });
    };
    auto decal = std::make_shared<Decal>();
    const auto decalSchema = PropertyRegistry::collectApplicableSchema(decal.get());
    const std::array<std::pair<std::string_view, PropType>, 6> decalProperties = {{
        {"Texture", PropType::String}, {"Face", PropType::Enum}, {"Color", PropType::Color4},
        {"UVCenter", PropType::Vec2}, {"UVRadius", PropType::Float}, {"Mode", PropType::Enum},
    }};
    const auto decalTexture = findProperty(decalSchema, "Texture");
    const auto decalFace = findProperty(decalSchema, "Face");
    expect(hasSchemaProperties(decalSchema, decalProperties),
           "Decal exposes Texture, Face, and visual property schemas");
    if (decalTexture != decalSchema.end() && decalFace != decalSchema.end()) {
        SetPropertyCommand textureCommand(decal, *decalTexture,
                                          PropertyRegistry::readValue(decal.get(), **decalTexture),
                                          PropValue(std::string("assets/decal.png")));
        textureCommand.execute();
        expect(decal->texturePath == "assets/decal.png",
               "generic property command uses Decal Texture custom setter");
        textureCommand.undo();
        expect(decal->texturePath.empty(),
               "generic property command undo restores Decal Texture through its custom setter");
        SetPropertyCommand faceCommand(decal, *decalFace,
                                       PropertyRegistry::readValue(decal.get(), **decalFace),
                                       PropValue(static_cast<int>(Face::Top)));
        faceCommand.execute();
        expect(decal->face == Face::Top && decal->Name == "Decal_Top",
               "generic property command uses Decal Face custom setter");
        faceCommand.undo();
        expect(decal->face == Face::Front && decal->Name == "Decal_Front",
               "generic property command undo restores Decal Face through its custom setter");
    }

    auto texture = std::make_shared<Texture>();
    const auto textureSchema = PropertyRegistry::collectApplicableSchema(texture.get());
    const std::array<std::pair<std::string_view, PropType>, 5> textureProperties = {{
        {"Texture", PropType::String}, {"Face", PropType::Enum}, {"Color", PropType::Color4},
        {"StudsPerTileU", PropType::Float}, {"StudsPerTileV", PropType::Float},
    }};
    const auto texturePath = findProperty(textureSchema, "Texture");
    const auto textureFace = findProperty(textureSchema, "Face");
    expect(hasSchemaProperties(textureSchema, textureProperties),
           "Texture exposes Texture, Face, and tiling property schemas");
    if (texturePath != textureSchema.end() && textureFace != textureSchema.end()) {
        SetPropertyCommand textureCommand(texture, *texturePath,
                                          PropertyRegistry::readValue(texture.get(), **texturePath),
                                          PropValue(std::string("assets/texture.png")));
        textureCommand.execute();
        expect(texture->texturePath == "assets/texture.png",
               "generic property command uses Texture Texture custom setter");
        textureCommand.undo();
        expect(texture->texturePath.empty(),
               "generic property command undo restores Texture Texture through its custom setter");
        SetPropertyCommand faceCommand(texture, *textureFace,
                                       PropertyRegistry::readValue(texture.get(), **textureFace),
                                       PropValue(static_cast<int>(Face::Right)));
        faceCommand.execute();
        expect(texture->face == Face::Right && texture->Name == "Texture_Right",
               "generic property command uses Texture Face custom setter");
        faceCommand.undo();
        expect(texture->face == Face::Front && texture->Name == "Texture_Front",
               "generic property command undo restores Texture Face through its custom setter");
    }

    {
        namespace fs = std::filesystem;
        const fs::path svgDir = fs::temp_directory_path() / "recubin_svg_test";
        std::error_code svgEc;
        fs::create_directories(svgDir, svgEc);
        const fs::path goodSvg = svgDir / "top_red.svg";
        const fs::path badSvg = svgDir / "broken.svg";
        {
            std::ofstream out(goodSvg, std::ios::binary);
            out << "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"100\" height=\"50\" "
                   "viewBox=\"0 0 100 50\"><rect x=\"0\" y=\"0\" width=\"100\" height=\"25\" "
                   "fill=\"#ff0000\"/></svg>";
            std::ofstream bad(badSvg, std::ios::binary);
            bad << "not an svg";
        }
        std::vector<unsigned char> svgPixels;
        int svgW = 0, svgH = 0;
        const bool svgOk = SvgRaster::rasterizeFile(goodSvg, svgPixels, svgW, svgH);
        expect(svgOk && svgW == 512 && svgH == 256 && svgPixels.size() == 512u * 256u * 4u,
               "SvgRaster scales a small SVG so its long edge is 512px keeping aspect");
        if (svgOk && svgW == 512 && svgH == 256) {
            const size_t topRowOffset = (static_cast<size_t>(svgH - 1) * svgW + svgW / 2) * 4;
            const size_t bottomRowOffset = (static_cast<size_t>(0) * svgW + svgW / 2) * 4;
            expect(svgPixels[topRowOffset] == 255 && svgPixels[topRowOffset + 3] == 255,
                   "SvgRaster output is bottom-up so the SVG top is the last row (red, opaque)");
            expect(svgPixels[bottomRowOffset + 3] == 0,
                   "SvgRaster leaves uncovered area transparent");
        }
        expect(!SvgRaster::rasterizeFile(badSvg, svgPixels, svgW, svgH),
               "SvgRaster rejects content that is not a valid SVG image");
        expect(!SvgRaster::rasterizeFile(svgDir / "missing.svg", svgPixels, svgW, svgH),
               "SvgRaster rejects a missing file");
        expect(SvgRaster::isSvgPath("a/B.SVG") && !SvgRaster::isSvgPath("a/b.png"),
               "SvgRaster::isSvgPath matches .svg case-insensitively");
        fs::remove_all(svgDir, svgEc);
    }

    auto workspace = std::make_shared<Workspace>();
    const auto workspaceSchema = PropertyRegistry::collectApplicableSchema(workspace.get());
    const std::array<std::pair<std::string_view, PropType>, 3> workspaceProperties = {{
        {"Gravity", PropType::Vec3}, {"Wind", PropType::Vec3}, {"PhysicsEnabled", PropType::Bool},
    }};
    expect(hasSchemaProperties(workspaceSchema, workspaceProperties),
           "Workspace exposes Gravity, Wind, and PhysicsEnabled schemas");
    workspace->setProperty("Gravity", YAML::Load("[1.0, -2.0, 3.0]"));
    workspace->setProperty("Wind", YAML::Load("[-4.0, 5.0, -6.0]"));
    workspace->setProperty("PhysicsEnabled", YAML::Load("false"));
    expect(workspace->Gravity == Vector3(1.0f, -2.0f, 3.0f) &&
               workspace->Wind == Vector3(-4.0f, 5.0f, -6.0f) && !workspace->PhysicsEnabled,
           "Workspace YAML setters update Gravity, Wind, and PhysicsEnabled");

    workspace->Name = "CloneWorkspace";
    auto child = std::make_shared<Folder>();
    child->Name = "CloneChild";
    workspace->addChild(child);
    auto workspaceClone = workspace->cloneTree();
    auto typedWorkspaceClone = dynamic_cast<Workspace*>(workspaceClone.get());
    expect(typedWorkspaceClone != nullptr,
           "Workspace cloneTree preserves the Workspace type");
    expect(typedWorkspaceClone && typedWorkspaceClone->Name == workspace->Name &&
               typedWorkspaceClone->Gravity == workspace->Gravity &&
               typedWorkspaceClone->Wind == workspace->Wind &&
               typedWorkspaceClone->PhysicsEnabled == workspace->PhysicsEnabled,
           "Workspace cloneTree preserves Name and persistent properties");
    const auto clonedChild = typedWorkspaceClone
                                 ? typedWorkspaceClone->getChild("CloneChild")
                                 : nullptr;
    expect(clonedChild != nullptr && clonedChild != child.get() &&
               clonedChild->Parent.lock().get() == typedWorkspaceClone,
           "Workspace cloneTree clones children with the cloned parent");

    std::cout << "[PropertySchema] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runTransformInvariantRegression(const char* name) {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << '[' << name << "] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    Quaternion normalized;
    expect(Quaternion::tryFromComponents(0.948722f, -0.331362f,
                                          -0.0692405f, -0.0241901f,
                                          normalized) && normalized.isNormalized(),
           "normalizes the reported non-unit quaternion");
    Quaternion invalid;
    expect(!Quaternion::tryFromComponents(0.0f, 0.0f, 0.0f, 0.0f, invalid),
           "rejects a zero quaternion");
    expect(!Quaternion::tryFromComponents(
               std::numeric_limits<float>::quiet_NaN(), 0, 0, 0, invalid),
           "rejects a non-finite quaternion");

    const Quaternion source = Quaternion::fromEuler(Vector3(17, -31, 53));
    Matrix4 matrix = Matrix4::FromQuaternion(source);
    matrix.m[0] *= 3.0f; matrix.m[1] *= 3.0f; matrix.m[2] *= 3.0f;
    matrix.m[4] *= 0.25f; matrix.m[5] *= 0.25f; matrix.m[6] *= 0.25f;
    matrix.m[8] *= 2.0f; matrix.m[9] *= 2.0f; matrix.m[10] *= 2.0f;
    const CFrame extracted = CFrame::FromMatrix4(matrix);
    expect(extracted.Rotation.isNormalized(),
           "matrix extraction returns a unit quaternion after scale removal");
    const CFrame roundTrip = CFrame::FromMatrix4(extracted.toMatrix4());
    expect(roundTrip.Rotation.isNormalized() &&
               std::abs(roundTrip.Position.x) < 1e-5f,
           "CFrame matrix round-trip remains finite and normalized");

    Quaternion accumulated;
    const Quaternion step = Quaternion::fromAxisAngle(Vector3(0, 1, 0), 1.0f);
    for (int i = 0; i < 1000; ++i) accumulated = accumulated * step;
    expect(accumulated.isNormalized(), "repeated composition preserves unit length");
    return failures == 0 ? 0 : 1;
}

int runSpatialCoordinateAssertions() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[SpatialCoordinateRegression] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto parent = std::make_shared<Model>(Vector3(10, 2, -4));
    parent->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 35));
    auto folder = std::make_shared<Folder>();
    auto middle = std::make_shared<Model>(Vector3(2, 3, 1));
    auto leaf = std::make_shared<SurfaceMark>();
    leaf->setCFrame(CFrame(Vector3(1, 4, -2),
                           Quaternion::fromAxisAngle(Vector3(1, 0, 0), 12)));
    parent->addChild(folder); folder->addChild(middle); middle->addChild(leaf);
    const CFrame before = leaf->getWorldCFrame();
    parent->setCFrame(CFrame(Vector3(-7, 8, 3),
                              Quaternion::fromAxisAngle(Vector3(0, 0, 1), 48)));
    expect(sameCFrame(leaf->getWorldCFrame(), before),
           "three-level child through Folder keeps world pose after parent move");
    const CFrame oldWorld = leaf->getWorldCFrame();
    leaf->setWorldCFrame(CFrame(Vector3(5, 6, 7),
                                Quaternion::fromAxisAngle(Vector3(0, 1, 0), 20)));
    const CFrame roundTrip = leaf->getCFrame();
    leaf->setCFrame(roundTrip);
    expect(sameCFrame(leaf->getWorldCFrame(), oldWorld) == false &&
               sameCFrame(leaf->getWorldCFrame(), CFrame(Vector3(5, 6, 7),
                   Quaternion::fromAxisAngle(Vector3(0, 1, 0), 20))),
           "world/local CFrame round-trip preserves requested world pose");
    const CFrame reparentWorld = leaf->getWorldCFrame();
    leaf->setParent(nullptr);
    expect(sameCFrame(leaf->getWorldCFrame(), reparentWorld),
           "detach preserves world pose");

    auto luauWorkspace = std::make_shared<Workspace>();
    luauWorkspace->Gravity = {};
    luauWorkspace->initPhysics();
    auto directCube = std::make_shared<Cube>(Vector3(3, 2, -1), Vector3(2, 2, 2));
    directCube->Anchored = true;
    auto transformedParent = std::make_shared<Model>(Vector3(10, 4, -6));
    transformedParent->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 37));
    auto nestedCube = std::make_shared<Cube>(Vector3(1, 2, 3), Vector3(2, 2, 2));
    nestedCube->Anchored = true;
    luauWorkspace->addChild(directCube);
    luauWorkspace->addChild(transformedParent);
    transformedParent->addChild(nestedCube);
    luauWorkspace->getPhysicsEngine()->update(*luauWorkspace, 0.0f);

    LuauEngine worldPositionEngine;
    worldPositionEngine.setWorkspace(luauWorkspace);
    worldPositionEngine.setGlobalInstance("DirectCube", directCube);
    worldPositionEngine.setGlobalInstance("NestedCube", nestedCube);
    auto worldPositionScript = std::make_shared<Script>();
    worldPositionScript->Source =
        "DirectCube.WorldPosition = Vector3.new(21, 7, -9)\n"
        "NestedCube.WorldPosition = Vector3.new(-4, 8, 12)\n";
    expect(worldPositionEngine.execute(*worldPositionScript),
           "Luau WorldPosition assignment executes for direct and nested BaseCube");
    const Vector3 directTarget(21, 7, -9);
    const Vector3 nestedTarget(-4, 8, 12);
    expect(positionDistance(directCube->getWorldPosition(), directTarget) < 0.001f &&
               positionDistance(directCube->getPosition(), directTarget) < 0.001f,
           "Luau WorldPosition uses world coordinates for Workspace-direct BaseCube");
    const Vector3 nestedLocal =
        transformedParent->getWorldCFrame().inverse().pointToWorld(nestedTarget);
    expect(positionDistance(nestedCube->getWorldPosition(), nestedTarget) < 0.001f &&
               positionDistance(nestedCube->getPosition(), nestedLocal) < 0.001f,
           "Luau WorldPosition converts through a transformed Spatial parent");

    auto pivotModel = std::make_shared<Model>(
        Vector3(4, 2, -3), Vector3(1, 1, 1));
    auto pivotFolder = std::make_shared<Folder>();
    auto pivotChild = std::make_shared<Cube>(
        Vector3(2, 1, 5), Vector3(1, 1, 1));
    pivotChild->setRotation(Quaternion::fromAxisAngle(Vector3(1, 0, 0), 17));
    pivotModel->addChild(pivotFolder);
    pivotFolder->addChild(pivotChild);
    auto pivotParent = std::make_shared<Model>(
        Vector3(-20, 4, 7), Vector3(1, 1, 1));
    pivotParent->setRotation(
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 35));
    pivotParent->addChild(pivotModel);
    luauWorkspace->addChild(pivotParent);
    const CFrame pivotRelative =
        pivotModel->getWorldCFrame().inverse() * pivotChild->getWorldCFrame();
    auto pivotScript = std::make_shared<Script>();
    pivotScript->Source =
        "PivotModel:PivotTo(CFrame.new(30, 8, -11))\n";
    worldPositionEngine.setGlobalInstance("PivotModel", pivotModel);
    expect(worldPositionEngine.execute(*pivotScript),
           "Luau Model.PivotTo accepts a world CFrame");
    // PivotToは原点ではなくPivot(未設定なら子孫BaseCubeの重心)を指定姿勢へ動かす。
    expect(sameCFrame(pivotModel->getPivotCFrame(),
                      CFrame(Vector3(30, 8, -11))) &&
               sameCFrame(pivotModel->getWorldCFrame().inverse() *
                              pivotChild->getWorldCFrame(), pivotRelative),
           "Model.PivotTo preserves descendant relative world poses");

    auto weldedPivotModel = std::make_shared<Model>(Vector3(0, 0, 0));
    auto weldedA = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(2, 2, 2));
    auto weldedB = std::make_shared<Cube>(Vector3(4, 0, 0), Vector3(2, 2, 2));
    weldedA->Anchored = true;
    weldedB->Anchored = true;
    auto weldedAssembly = std::make_shared<Weld>(weldedA, weldedB);
    weldedPivotModel->addChild(weldedA);
    weldedPivotModel->addChild(weldedB);
    weldedPivotModel->addChild(weldedAssembly);
    luauWorkspace->addChild(weldedPivotModel);
    const CFrame weldedPivotBefore = weldedPivotModel->getPivotCFrame();
    const CFrame beforeWeldA = weldedA->getWorldCFrame();
    const CFrame beforeWeldB = weldedB->getWorldCFrame();
    const CFrame weldedTarget = CFrame(Vector3(18, 7, -9),
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 42));
    weldedPivotModel->pivotTo(weldedTarget);
    const CFrame weldedDelta = weldedTarget * weldedPivotBefore.inverse();
    const CFrame expectedA = weldedDelta * beforeWeldA;
    const CFrame expectedB = weldedDelta * beforeWeldB;
    expect(sameCFrame(weldedA->getWorldCFrame(), expectedA) &&
               sameCFrame(weldedB->getWorldCFrame(), expectedB),
           "Model.PivotTo moves each welded assembly only once");

    auto attachmentPivotModel = std::make_shared<Model>(Vector3(1, 2, 3));
    auto attachmentRoot = std::make_shared<Cube>(Vector3(2, 1, -4),
        Vector3(2, 2, 2));
    attachmentRoot->Anchored = true;
    auto attachmentParent = std::make_shared<Attachment>(Vector3(0.75f, 0.0f, 0.25f));
    auto attachmentChild = std::make_shared<Attachment>(Vector3(0.0f, 1.0f, -0.5f));
    attachmentParent->addChild(attachmentChild);
    attachmentRoot->addChild(attachmentParent);
    attachmentPivotModel->addChild(attachmentRoot);
    luauWorkspace->addChild(attachmentPivotModel);
    luauWorkspace->getPhysicsEngine()->update(*luauWorkspace, 0.0f);
    const CFrame attachmentRootBefore = attachmentRoot->getWorldCFrame();
    const CFrame attachmentRelative =
        attachmentRootBefore.inverse() * attachmentChild->getWorldCFrame();
    const CFrame attachmentTarget = CFrame(Vector3(19, 9, -13),
        Quaternion::fromAxisAngle(Vector3(0, 1, 0), 26));
    attachmentPivotModel->pivotTo(attachmentTarget);
    const CFrame expectedAttachmentWorld = attachmentTarget * attachmentRelative;
    std::cout << "[SpatialCoordinateRegression] debug attachment root="
              << attachmentRoot->getWorldCFrame().Position.x << ","
              << attachmentRoot->getWorldCFrame().Position.y << ","
              << attachmentRoot->getWorldCFrame().Position.z << " target="
              << attachmentTarget.Position.x << ","
              << attachmentTarget.Position.y << ","
              << attachmentTarget.Position.z << " child="
              << attachmentChild->getWorldCFrame().Position.x << ","
              << attachmentChild->getWorldCFrame().Position.y << ","
              << attachmentChild->getWorldCFrame().Position.z << " expected="
              << expectedAttachmentWorld.Position.x << ","
              << expectedAttachmentWorld.Position.y << ","
              << expectedAttachmentWorld.Position.z << "\n";
    expect(sameCFrame(attachmentRoot->getWorldCFrame(), attachmentTarget) &&
               sameCFrame(attachmentChild->getWorldCFrame(), expectedAttachmentWorld),
           "Model.PivotTo preserves attachment world transforms on physics-backed children");

    // PrimaryCube: 設定するとModelの原点/Pivotがその座標になり、子のワールド姿勢は変わらない
    auto primaryModel = std::make_shared<Model>(Vector3(0, 0, 0));
    primaryModel->Name = "PrimaryModel";
    auto primaryA = std::make_shared<Cube>(Vector3(-16, 1, 6), Vector3(4, 1, 4));
    primaryA->Name = "PrimaryA";
    primaryA->Anchored = true;
    auto primaryB = std::make_shared<Cube>(Vector3(-15.8f, 2.5f, 6.06f), Vector3(1, 1, 1));
    primaryB->Name = "PrimaryB";
    primaryB->Anchored = true;
    auto outsideCube = std::make_shared<Cube>(Vector3(50, 1, 50), Vector3(1, 1, 1));
    outsideCube->Name = "PrimaryOutside";
    outsideCube->Anchored = true;
    primaryModel->addChild(primaryA);
    primaryModel->addChild(primaryB);
    luauWorkspace->addChild(primaryModel);
    luauWorkspace->addChild(outsideCube);
    const CFrame primaryBBefore = primaryB->getWorldCFrame();

    primaryModel->setPrimaryCubePath(outsideCube->getWorkspaceRelativePath());
    expect(primaryModel->getPrimaryCube() == nullptr &&
               primaryModel->getPrimaryCubePath().empty(),
           "PrimaryCube rejects a BaseCube that is not a descendant of the Model");

    primaryModel->setPrimaryCubePath(primaryA->getWorkspaceRelativePath());
    expect(primaryModel->getPrimaryCube() == primaryA.get() &&
               primaryModel->getPrimaryCubePath() == primaryA->getWorkspaceRelativePath(),
           "PrimaryCube resolves a descendant BaseCube and round-trips its path");
    expect(positionDistance(primaryModel->getWorldPosition(), Vector3(-16, 1, 6)) < 0.001f &&
               positionDistance(primaryModel->getPivotCFrame().Position, Vector3(-16, 1, 6)) < 0.001f,
           "PrimaryCube makes the Model origin and pivot the PrimaryCube position");
    expect(sameCFrame(primaryB->getWorldCFrame(), primaryBBefore),
           "PrimaryCube origin sync preserves descendant world poses");

    primaryA->setWorldPosition(Vector3(-10, 3, 2));
    Model::syncPivotsToPrimaryCube(luauWorkspace->getRenderModels());
    expect(positionDistance(primaryModel->getWorldPosition(), Vector3(-10, 3, 2)) < 0.001f,
           "PrimaryCube origin follows the PrimaryCube after it moves");

    primaryModel->setWorldPosition(Vector3(5, 6, 7));
    expect(positionDistance(primaryA->getWorldPosition(), Vector3(5, 6, 7)) < 0.001f &&
               positionDistance(primaryModel->getWorldPosition(), Vector3(5, 6, 7)) < 0.001f,
           "Assigning Model.Position moves the PrimaryCube to that position");

    auto primaryClone = std::static_pointer_cast<Model>(primaryModel->clone());
    expect(primaryClone->getPrimaryCube() != nullptr &&
               primaryClone->getPrimaryCube() != primaryA.get() &&
               primaryClone->getPrimaryCube()->Name == "PrimaryA",
           "Cloned Model points PrimaryCube at its own cloned descendant");

    // Attachment: 回転した親のModel子Cubeへ追加しても親の原点に置かれ、localは単位になる
    auto attachModel = std::make_shared<Model>(Vector3(30, 5, -8));
    attachModel->Name = "AttachModel";
    auto attachCube = std::make_shared<Cube>(Vector3(2, 1, 3), Vector3(2, 2, 2));
    attachCube->Name = "AttachCube";
    attachCube->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 40));
    attachCube->Anchored = true;
    auto attachOther = std::make_shared<Cube>(Vector3(8, 1, 3), Vector3(2, 2, 2));
    attachOther->Name = "AttachOther";
    attachOther->Anchored = true;
    attachModel->addChild(attachCube);
    attachModel->addChild(attachOther);
    luauWorkspace->addChild(attachModel);
    auto newAttachment = Attachment::createAtParent(*attachCube);
    newAttachment->Name = "NewAttachment";
    attachCube->addChild(newAttachment);
    expect(sameCFrame(newAttachment->getWorldCFrame(), attachCube->getWorldCFrame()) &&
               positionDistance(newAttachment->getPosition(), Vector3(0, 0, 0)) < 0.001f,
           "New Attachment is placed at its parent origin with an identity local CFrame");

    // ピッカーが代入するWorkspace相対パスでも、制約のAttachment参照が解決される
    auto otherAttachment = std::make_shared<Attachment>(Vector3(0, 1, 0));
    otherAttachment->Name = "OtherAttachment";
    attachOther->addChild(otherAttachment);
    auto attachMotor = std::make_shared<Motor>(attachCube, attachOther);
    attachMotor->Name = "AttachMotor";
    luauWorkspace->addChild(attachMotor);
    YAML::Node attachPath0;
    attachPath0 = newAttachment->getWorkspaceRelativePath();
    YAML::Node attachPath1;
    attachPath1 = otherAttachment->getWorkspaceRelativePath();
    attachMotor->setProperty("Attachment0", attachPath0);
    attachMotor->setProperty("Attachment1", attachPath1);
    std::vector<Instance::InstanceReference> attachRefs;
    attachMotor->collectInstanceReferences(attachRefs);
    bool attachResolved0 = false, attachResolved1 = false;
    for (const auto& ref : attachRefs) {
        if (ref.ownerLabel == "Motor.Attachment0") attachResolved0 = ref.target == newAttachment;
        if (ref.ownerLabel == "Motor.Attachment1") attachResolved1 = ref.target == otherAttachment;
    }
    expect(attachResolved0 && attachResolved1,
           "Motor resolves Attachment references given as Workspace-relative paths");

    auto invalidPivotScript = std::make_shared<Script>();
    invalidPivotScript->Source =
        "PivotModel:PivotTo(Vector3.new(1, 2, 3))\n";
    expect(!worldPositionEngine.execute(*invalidPivotScript),
           "Model.PivotTo rejects non-CFrame arguments");
    auto cubePivotScript = std::make_shared<Script>();
    cubePivotScript->Source =
        "DirectCube:PivotTo(CFrame.new(1, 2, 3))\n";
    expect(!worldPositionEngine.execute(*cubePivotScript),
           "Model.PivotTo is not exposed on non-Model instances");

    luauWorkspace->getPhysicsEngine()->update(*luauWorkspace, 1.0f / 60.0f);
    expect(positionDistance(directCube->getWorldPosition(), directTarget) < 0.001f &&
               positionDistance(nestedCube->getWorldPosition(), nestedTarget) < 0.001f,
           "Luau WorldPosition assignment synchronizes anchored physics poses");
    return failures;
}

int runCoordinateRecalculateAssertions() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[CoordinateRecalculateRegression] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto parent = std::make_shared<Model>(Vector3(10, 0, 0));
    auto folder = std::make_shared<Folder>();
    auto child = std::make_shared<SurfaceMark>(Vector3(2, 3, 4));
    parent->addChild(folder); folder->addChild(child);
    const CFrame world = child->getWorldCFrame();
    const CFrame beforeLocal = child->getCFrame();
    const CFrame afterLocal = parent->getWorldCFrame().inverse() * world;
    std::vector<RecalculateSpatialCoordinatesCommand::Entry> entries;
    entries.push_back({child, beforeLocal, afterLocal});
    RecalculateSpatialCoordinatesCommand command(std::move(entries));
    command.execute();
    const CFrame executedLocal = child->getCFrame();
    expect(sameCFrame(child->getWorldCFrame(), world),
           "execute preserves immutable world snapshot");
    command.undo();
    expect(sameCFrame(child->getCFrame(), beforeLocal), "undo restores before local CFrame");
    command.execute();
    expect(sameCFrame(child->getCFrame(), executedLocal), "redo restores after local CFrame");
    command.execute();
    expect(sameCFrame(child->getCFrame(), executedLocal), "repeated execute is idempotent");
    return failures;
}

int runWeldAssemblyAssertions() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[WeldAssemblyStateRegression] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto workspace = std::make_shared<Workspace>();
    workspace->Gravity = {};
    workspace->initPhysics();
    auto root = std::make_shared<Cube>(Vector3(0, 4, 0), Vector3(2, 2, 2));
    auto member = std::make_shared<Cube>(Vector3(3, 4, 0), Vector3(1, 1, 1));
    auto anchored = std::make_shared<Cube>(Vector3(0, 4, 3), Vector3(1, 1, 1));
    root->Anchored = true;
    workspace->addChild(root); workspace->addChild(member); workspace->addChild(anchored);
    auto weld = std::make_shared<Weld>(root, member);
    workspace->addChild(weld);
    Physics* physics = workspace->getPhysicsEngine();
    physics->update(*workspace, 0.0f);
    expect(physics->hasBody(*root) && physics->hasBody(*member),
           "Weld members register native bodies");
    expect(physics->getBodyHandle(*root) == physics->getBodyHandle(*member),
           "Weld members share one native body");
    const CFrame relative = root->getWorldCFrame().inverse() * member->getWorldCFrame();
    const CFrame target(Vector3(8, 6, -2), Quaternion::fromEuler(Vector3(0, 35, 0)));
    physics->setMemberWorldCFrame(*member, target);
    physics->update(*workspace, 1.0f / 60.0f);
    const CFrame currentRelative = root->getWorldCFrame().inverse() * member->getWorldCFrame();
    expect(sameCFrame(relative, currentRelative), "moving one member preserves Weld relative pose");
    expect(member->getWorldCFrame().Rotation.isNormalized() &&
               std::isfinite(physics->getLinearVelocity(*member).x),
           "Weld member pose and velocity remain finite");
    const Vector3 size = member->Size;
    member->setSize(Vector3(2, 1, 1));
    physics->update(*workspace, 1.0f / 60.0f);
    expect(member->Size.x == 2.0f && member->Size.y == size.y && member->Size.z == size.z,
           "member size mutation is retained after assembly update");
    weld->setParent(nullptr);
    physics->update(*workspace, 1.0f / 60.0f);
    expect(physics->getBodyHandle(*root) != physics->getBodyHandle(*member),
           "removing Weld splits the native body");
    return failures;
}

int runDriftSoakAssertions() {
    int failures = 0;
    auto workspace = std::make_shared<Workspace>();
    workspace->Gravity = {};
    workspace->initPhysics();
    auto root = std::make_shared<Cube>(Vector3(0, 3, 0), Vector3(2, 2, 2));
    auto member = std::make_shared<Cube>(Vector3(2, 3, 0), Vector3(1, 1, 1));
    root->Anchored = true;
    workspace->addChild(root); workspace->addChild(member);
    auto weld = std::make_shared<Weld>(root, member);
    workspace->addChild(weld);
    Physics* physics = workspace->getPhysicsEngine();
    physics->update(*workspace, 0.0f);
    const Vector3 rootSize = root->Size;
    const Vector3 memberSize = member->Size;
    for (int step = 0; step < 300; ++step) {
        physics->update(*workspace, 1.0f / 60.0f);
        const CFrame rootPose = root->getWorldCFrame();
        const CFrame memberPose = member->getWorldCFrame();
        if (!rootPose.Rotation.isNormalized() || !memberPose.Rotation.isNormalized() ||
            !finiteCFrame(rootPose) || !finiteCFrame(memberPose) ||
            root->Size != rootSize || member->Size != memberSize) {
            ++failures;
            break;
        }
    }
    std::cout << "[CoordinateDriftSoakRegression] "
              << (failures == 0 ? "PASS: " : "FAIL: ")
              << "300 compound physics steps preserve finite unit poses and sizes\n";
    return failures;
}

int runCloneClassRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[CloneClass] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    // TextFileのStorageIdはclone()ごとに新規採番する仕様なので、比較から除く。
    const auto emit = [](Instance& instance) {
        YAML::Emitter out;
        SceneLoader::emitNode(out, &instance);
        std::istringstream lines(out.c_str());
        std::string result, line;
        while (std::getline(lines, line)) {
            if (line.find("StorageId") == std::string::npos) result += line + std::string(1, static_cast<char>(10));
        }
        return result;
    };

    const std::vector<std::string> classNames = {
        "Cube", "Cylinder", "TriangularPrism", "Wedge", "Truss", "Seat", "Sphere", "MeshCube",
        "LiquidCube", "SpawnLocation", "Skybox", "FileRef", "FontFile", "TextFile", "Program",
        "Workspace", "MaterialService", "Material", "Script",
        "Model", "Decal", "SurfaceMark", "Texture", "Canvas", "Highlight", "SignalEvent",
        "Sound", "Lighting", "Sun", "Moon", "PointLight", "SpotLight", "PostEffect", "AppImage",
        "Humanoid", "Animation", "StarterCharacter", "Terrain", "Instance", "Rope", "Rod", "Spring", "PrismaticConstraint",
        "BallSocket", "NoCollision", "IntValue", "BoolValue", "StringValue", "NumberValue", "Vector3Value",
        "Color4Value", "CFrameValue", "QuaternionValue", "ObjectValue", "Weld", "Motor", "Motor6D",
        "Gyro", "Attachment", "Force", "TextLabel", "TextButton", "ImageLabel", "ImageButton",
        "SurfaceGui", "BillboardGui", "ProximityPrompt", "Folder", "Users", "LocalScript",
        "ModuleScript", "Tool", "ParticleEmitter", "Weather"};

    // System/PathfindingService は単一のサービスで、cloneの対象にしない（PathfindingServiceは
    // 構築時にアクティブなサービスとして自身を登録するため、複製するとナビ要求を奪う）。

    for (const auto& className : classNames) {
        auto original = SceneLoader::createInstance(className);
        if (!original) {
            std::cout << "[CloneClass] SKIP: " << className << " cannot be created headless\n";
            continue;
        }
        auto copy = original->clone();
        expect(copy && copy->getClassName() == original->getClassName(),
               className + ".clone() keeps the class (" +
                   (copy ? copy->getClassName() : std::string("null")) + ")");
        if (!copy || copy->getClassName() != original->getClassName()) continue;
        expect(emit(*copy) == emit(*original),
               className + ".clone() copies the serialized properties");
    }
    // Soundは音声エンジンが要るため、ローカルのAudioServiceで個別に確認する（値も既定から変える）。
    {
        AudioService audio;
        auto sound = std::make_shared<Sound>(audio);
        sound->Name = "Boom";
        sound->setVolume(2.5f);
        sound->setLooping(true);
        sound->setPosition(Vector3(1, 2, 3));
        auto soundCopy = sound->clone();
        expect(soundCopy && soundCopy->getClassName() == "Sound",
               "Sound.clone() keeps the class");
        if (soundCopy && soundCopy->getClassName() == "Sound") {
            expect(emit(*soundCopy) == emit(*sound),
                   "Sound.clone() copies Volume, Looped and Position");
        }
    }

    // スキーマ駆動のcloneが、既定値から変えた値も落とさないことを確認する。
    {
        auto attachment = std::make_shared<Attachment>();
        attachment->Name = "Hand";
        attachment->setPosition(Vector3(1, 2, 3));
        attachment->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 30.0f));
        auto attachmentCopy = attachment->clone();
        const auto* attachmentRaw = static_cast<Attachment*>(attachmentCopy.get());
        expect(attachmentCopy && (attachmentRaw->getPosition() - attachment->getPosition()).length() < 1.0e-5f &&
                   std::abs(attachmentRaw->getCFrame().Rotation.y - attachment->getCFrame().Rotation.y) < 1.0e-5f,
               "Attachment.clone() copies position and rotation");

        auto gyro = std::make_shared<Gyro>();
        gyro->Name = "Balance";
        gyro->setAxisEnabled(GyroAxis::Y, true);
        gyro->setTargetAngle(GyroAxis::Y, 33.0f);
        gyro->setMaxTorque(GyroAxis::Y, 1234.0f);
        gyro->setMaxAngularSpeed(GyroAxis::Z, 45.0f);
        auto gyroCopy = gyro->clone();
        expect(gyroCopy && emit(*gyroCopy) == emit(*gyro) &&
                   std::abs(static_cast<Gyro*>(gyroCopy.get())->getAxisSettings(GyroAxis::Y).TargetAngle - 33.0f) < 1.0e-5f &&
                   static_cast<Gyro*>(gyroCopy.get())->getAxisSettings(GyroAxis::Y).Enabled,
               "Gyro.clone() copies per-axis settings");

        auto number = std::make_shared<NumberValue>();
        number->Name = "Pi";
        number->setValue(3.141592653589793238);
        auto numberCopy = number->clone();
        expect(numberCopy && static_cast<NumberValue*>(numberCopy.get())->Value == number->Value,
               "NumberValue.clone() keeps the exact double");
        YAML::Emitter numberOut;
        SceneLoader::emitNode(numberOut, number.get());
        auto numberRoundTrip = SceneLoader::parseNode(YAML::Load(numberOut.c_str()));
        expect(numberRoundTrip && static_cast<NumberValue*>(numberRoundTrip.get())->Value == number->Value,
               "NumberValue YAML round-trips the exact double through the schema");

        auto stringValue = std::make_shared<StringValue>();
        stringValue->Name = "Message";
        stringValue->Value = std::string("A\0B\n", 4);
        auto stringCopy = stringValue->clone();
        expect(stringCopy && static_cast<StringValue*>(stringCopy.get())->Value == stringValue->Value,
               "StringValue.clone() preserves embedded NUL and newline");
        YAML::Emitter stringOut;
        SceneLoader::emitNode(stringOut, stringValue.get());
        auto stringRoundTrip = SceneLoader::parseNode(YAML::Load(stringOut.c_str()));
        expect(stringRoundTrip && static_cast<StringValue*>(stringRoundTrip.get())->Value == stringValue->Value,
               "StringValue YAML round-trips embedded NUL and newline");

        auto holder = std::make_shared<Folder>();
        auto target = std::make_shared<Folder>();
        target->Name = "Target";
        auto pointer = std::make_shared<ObjectValue>();
        pointer->Name = "Pointer";
        holder->addChild(target);
        holder->addChild(pointer);
        pointer->setTarget(target);
        auto holderCopy = holder->cloneTree();
        auto* pointerCopy = holderCopy ? static_cast<ObjectValue*>(holderCopy->getChild("Pointer")) : nullptr;
        expect(pointerCopy && pointerCopy->getTarget() == holderCopy->getChild("Target")->shared_from_this() &&
                   pointerCopy->m_targetPathName == "Target",
               "ObjectValue.clone() is remapped to the cloned target");

        auto model = std::make_shared<Model>();
        model->Name = "Rig";
        auto part = std::make_shared<Cube>(Vector3(3, 4, 5), Vector3(2, 2, 2));
        part->Name = "Part";
        model->addChild(part);
        model->setPrimaryCube(part);
        model->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 45.0f));
        auto modelCopy = std::static_pointer_cast<Model>(model->cloneTree());
        auto* partCopy = modelCopy ? modelCopy->getChild("Part") : nullptr;
        expect(modelCopy && partCopy && modelCopy->getPrimaryCube() == partCopy &&
                   (modelCopy->getCFrame().Position - model->getCFrame().Position).length() < 1.0e-4f &&
                   std::abs(modelCopy->getCFrame().Rotation.y - model->getCFrame().Rotation.y) < 1.0e-4f,
               "Model clone keeps the pose and re-points PrimaryCube into the copy");
        // 子を持つModelの単体clone()は、addChildのワールド保存でローカルが崩れる（cloneForestが
        // 後で戻す設計）。単体の姿勢確認は子の無いModelで行う。
        auto bare = std::make_shared<Model>();
        bare->setCFrame(CFrame(Vector3(7, 8, 9), Quaternion::fromAxisAngle(Vector3(0, 1, 0), 20.0f)));
        auto bareCopy = std::static_pointer_cast<Model>(bare->clone());
        expect(bareCopy && (bareCopy->getCFrame().Position - bare->getCFrame().Position).length() < 1.0e-4f &&
                   std::abs(bareCopy->getCFrame().Rotation.y - bare->getCFrame().Rotation.y) < 1.0e-4f,
               "Model.clone() itself keeps the model's own pose");

        auto starter = std::make_shared<StarterCharacter>();
        starter->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 60.0f));
        auto starterCopy = starter->clone();
        expect(starterCopy && starterCopy->getClassName() == "StarterCharacter" &&
                   std::abs(static_cast<Model*>(starterCopy.get())->getCFrame().Rotation.y -
                            starter->getCFrame().Rotation.y) < 1.0e-4f,
               "StarterCharacter.clone() keeps its pose");

        auto textFile = SceneLoader::createInstance("TextFile");
        if (textFile) {
            textFile->Name = "Notes";
            textFile->setProperty("ContentPath", YAML::Node(std::string("assets/notes.txt")));
            auto textCopy = textFile->clone();
            expect(textCopy && emit(*textCopy) == emit(*textFile) &&
                       static_cast<TextFile*>(textCopy.get())->StorageId !=
                           static_cast<TextFile*>(textFile.get())->StorageId,
                   "TextFile.clone() copies the path and takes a new StorageId");
        }
    }

    // 親が複製されても、子の特殊クラスが保たれる（Explorerのコピー＆ペースト相当）。
    {
        auto holder = std::make_shared<Folder>();
        holder->Name = "Holder";
        auto users = std::make_shared<Users>();
        auto starter = std::make_shared<StarterCharacter>();
        holder->addChild(users);
        holder->addChild(starter);
        auto holderCopy = holder->cloneTree();
        expect(holderCopy && holderCopy->getChild("Users") &&
                   holderCopy->getChild("Users")->getClassName() == "Users" &&
                   holderCopy->getChild("StarterCharacter") &&
                   holderCopy->getChild("StarterCharacter")->getClassName() == "StarterCharacter",
               "nested Users/StarterCharacter keep their class through cloneTree");
    }
    return failures == 0 ? 0 : 1;
}

int runDeterministicRcbnSerializationRegression() {
    namespace fs = std::filesystem;
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[DeterministicRcbn] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto makeScene = [](bool reverseInsertionOrder) {
        auto system = std::make_shared<System>();
        auto parent = std::make_shared<Folder>();
        parent->Name = "OrderParent";
        system->addChild(parent);

        auto folder = std::make_shared<Folder>();
        folder->Name = "FolderChild";
        auto model = std::make_shared<Model>();
        model->Name = "ModelChild";
        auto value = std::make_shared<BoolValue>();
        value->Name = "BooleanValue";
        auto cube10 = std::static_pointer_cast<BaseCube>(createBaseCubeInstance("Cube"));
        cube10->Name = "Cube10";
        auto cube2 = std::static_pointer_cast<BaseCube>(createBaseCubeInstance("Cube"));
        cube2->Name = "Cube2";

        std::vector<std::shared_ptr<Instance>> children = {
            cube10, value, model, cube2, folder
        };
        if (reverseInsertionOrder)
            std::reverse(children.begin(), children.end());
        for (const auto& child : children)
            parent->addChild(child);
        return system;
    };

    const auto firstScene = SceneLoader::serializeSceneResult(makeScene(false).get());
    const auto reversedScene = SceneLoader::serializeSceneResult(makeScene(true).get());
    expect(firstScene.success && reversedScene.success,
           "both equivalent scenes serialize successfully");
    if (firstScene.success && reversedScene.success) {
        expect(firstScene.yaml == reversedScene.yaml,
               "scene YAML is independent of sibling insertion order");

        const YAML::Node document = YAML::Load(firstScene.yaml);
        std::function<YAML::Node(const YAML::Node&)> findOrderParent =
            [&](const YAML::Node& node) -> YAML::Node {
                if (node.IsMap() && node["Name"] &&
                    node["Name"].as<std::string>() == "OrderParent") {
                    return node;
                }
                const YAML::Node children = node["Children"];
                if (!children.IsSequence()) return YAML::Node();
                for (const YAML::Node& child : children) {
                    YAML::Node found = findOrderParent(child);
                    if (found) return found;
                }
                return YAML::Node();
            };
        const YAML::Node parent = findOrderParent(document["Root"]);
        expect(parent && parent["Children"].IsSequence(),
               "serialized scene contains the ordered parent and children");
        if (parent && parent["Children"].IsSequence()) {
            std::vector<std::pair<std::string, std::string>> childOrder;
            for (const YAML::Node& child : parent["Children"]) {
                childOrder.emplace_back(
                    child["ClassName"].as<std::string>(),
                    child["Name"].as<std::string>());
            }
            const std::vector<std::pair<std::string, std::string>> expected = {
                {"Folder", "FolderChild"},
                {"Model", "ModelChild"},
                {"BoolValue", "BooleanValue"},
                {"Cube", "Cube2"},
                {"Cube", "Cube10"}
            };
            expect(childOrder == expected,
                   "scene children follow Explorer categories and natural Name order");
        }
    }

    const fs::path work = fs::temp_directory_path() / "recubin_deterministic_rcbn_regression";
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    expect(!ec, "temporary conversion directory is available");
    if (ec) return failures;

    auto makePartXml = [](const std::string& referent, const std::string& name, float size) {
        return "    <Item class=\"Part\" referent=\"" + referent + "\">"
               "<Properties><string name=\"Name\">" + name +
               "</string><Vector3 name=\"size\"><X>" + std::to_string(size) +
               "</X><Y>1</Y><Z>1</Z></Vector3>" +
               "</Properties></Item>\n";
    };
    const std::string folderXml =
        "    <Item class=\"Folder\" referent=\"folder\">"
        "<Properties><string name=\"Name\">FolderChild</string></Properties></Item>\n";
    auto writeRbxFile = [&](const fs::path& path, bool reverseInputOrder) {
        std::vector<std::string> items = {
            makePartXml("part10", "Cube10", 10.0f),
            makePartXml("part2", "Cube2", 2.0f),
            makePartXml("", "DuplicatePart", 10.0f),
            makePartXml("", "DuplicatePart", 2.0f),
            folderXml
        };
        if (reverseInputOrder)
            std::reverse(items.begin(), items.end());

        std::ofstream out(path, std::ios::binary);
        out << "<roblox version=\"4\"><Item class=\"Workspace\" referent=\"workspace\">"
               "<Properties><string name=\"Name\">Workspace</string></Properties>";
        for (const std::string& item : items)
            out << item;
        out << "</Item></roblox>";
        return out.good();
    };

    const fs::path firstInput = work / "first.rbxlx";
    const fs::path reversedInput = work / "reversed.rbxlx";
    const fs::path firstOutput = work / "first.rcbn";
    const fs::path reversedOutput = work / "reversed.rcbn";
    expect(writeRbxFile(firstInput, false) && writeRbxFile(reversedInput, true),
           "RBXLX test inputs are written");

    const auto firstConversion = RbxlxConverter::convertFile(firstInput, firstOutput);
    const auto reversedConversion = RbxlxConverter::convertFile(reversedInput, reversedOutput);
#if !RCBN_ENABLE_ROBLOX_CONVERSION
    expect(!firstConversion && !reversedConversion &&
               firstConversion.message.find("disabled") != std::string::npos,
           "RBXLX conversion is refused while the feature gate is off");
    fs::remove_all(work, ec);
    std::cout << "[DeterministicRcbn] " << (failures == 0 ? "all passed" : "failures present")
              << " (failures=" << failures << ")\n";
    return failures == 0 ? 0 : 1;
#else
    expect(static_cast<bool>(firstConversion) && static_cast<bool>(reversedConversion),
           "RBXLX inputs convert successfully");
    if (firstConversion && reversedConversion) {
        const std::string firstYaml = FileLoader::readText(firstOutput.string());
        const std::string reversedYaml = FileLoader::readText(reversedOutput.string());
        expect(!firstYaml.empty() && !reversedYaml.empty(),
               "converted YAML files can be read");
        if (firstYaml.empty() || reversedYaml.empty()) {
            fs::remove_all(work, ec);
            return failures;
        }
        expect(firstYaml == reversedYaml,
               "converted .rcbn output is independent of RBXLX child order");

        const YAML::Node converted = YAML::Load(firstYaml);
        YAML::Node workspace;
        for (const YAML::Node& child : converted["Root"]["Children"]) {
            if (child["ClassName"].as<std::string>() == "Workspace") {
                workspace = child;
                break;
            }
        }
        expect(workspace && workspace["Children"].IsSequence(),
               "converted scene contains ordered Workspace children");
        if (workspace && workspace["Children"].IsSequence()) {
            std::vector<std::pair<std::string, std::string>> childOrder;
            for (const YAML::Node& child : workspace["Children"]) {
                childOrder.emplace_back(
                    child["ClassName"].as<std::string>(),
                    child["Name"].as<std::string>());
            }
            const std::vector<std::pair<std::string, std::string>> expected = {
                {"Folder", "FolderChild"},
                {"Cube", "Cube2"},
                {"Cube", "Cube10"},
                {"Cube", "DuplicatePart"},
                {"Cube", "DuplicatePart_2"},
                {"Lighting", "Lighting"}
            };
            expect(childOrder == expected,
                   "RBXLX output follows Explorer categories and natural Name order");

            std::vector<float> duplicateSizes;
            for (const YAML::Node& child : workspace["Children"]) {
                if (child["Name"].as<std::string>().find("DuplicatePart") != 0)
                    continue;
                duplicateSizes.push_back(child["Properties"]["Size"][0].as<float>());
            }
            std::sort(duplicateSizes.begin(), duplicateSizes.end());
            expect(duplicateSizes == std::vector<float>{2.0f, 10.0f},
                   "same-class, same-name siblings retain distinct properties");
        }
    }

    fs::remove_all(work, ec);
    std::cout << "[DeterministicRcbn] " << (failures == 0 ? "all passed" : "failures present")
              << " (failures=" << failures << ")\n";
    return failures == 0 ? 0 : 1;
#endif
}

// assets/scenes/AddonTest.rbxlx を変換し、SceneLoader で読み直して中身を確かめる。
int runRbxlxConvertRegression() {
    namespace fs = std::filesystem;
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[RbxlxConvert] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

#if !RCBN_ENABLE_ROBLOX_CONVERSION
    const fs::path work = fs::temp_directory_path() / "recubin_rbxlx_convert_gate";
    std::error_code gateError;
    fs::remove_all(work, gateError);
    fs::create_directories(work, gateError);
    const fs::path output = work / "disabled.rcbn";
    const RbxlxConverter::Result converted =
        RbxlxConverter::convertFile("assets/scenes/AddonTest.rbxlx", output);
    expect(!converted && converted.message.find("disabled") != std::string::npos,
           "convertFile refuses Roblox conversion while the feature gate is off");
    expect(!fs::exists(output), "disabled conversion does not write a scene");
    fs::remove_all(work, gateError);
    std::cout << "[RbxlxConvert] " << (failures == 0 ? "all passed" : "failures present")
              << " (failures=" << failures << ")\n";
    return failures == 0 ? 0 : 1;
#else
    const fs::path input = "assets/scenes/AddonTest.rbxlx";
    std::error_code ec;
    const fs::path work = fs::temp_directory_path(ec) / "recubin_rbxlx_convert_regression";
    fs::remove_all(work, ec);
    fs::create_directories(work, ec);
    const fs::path output = work / "AddonTest.rcbn";

    const RbxlxConverter::Result converted = RbxlxConverter::convertFile(input, output);
    expect(static_cast<bool>(converted), "convertFile succeeds: " + converted.message);
    if (!converted) return 1;

    auto loaded = SceneLoader::loadSceneResult(output.string());
    expect(static_cast<bool>(loaded), "converted scene loads: " + loaded.message);
    if (!loaded) return 1;

    int cubes = 0, models = 0, welds = 0, resolvedWelds = 0, motors = 0, resolvedMotors = 0;
    std::vector<std::array<float, 3>> loadedPositions;
    std::vector<std::string> loadedPaths;
    std::vector<std::array<float, 3>> loadedSizes;
    auto sortedSize = [](const Vector3& size) {
        std::array<float, 3> values = { size.x, size.y, size.z };
        std::sort(values.begin(), values.end());
        return values;
    };
    auto walk = [&](auto& self, Instance* node) -> void {
        for (auto& [name, child] : node->children) {
            Instance* inst = child.get();
            if (inst->IsA("BaseCube")) {
                ++cubes;
                auto* cube = static_cast<BaseCube*>(inst);
                const Vector3 position = cube->getWorldPosition();
                loadedPositions.push_back({ position.x, position.y, position.z });
                loadedPaths.push_back(cube->getFullPath());
                loadedSizes.push_back(sortedSize(cube->Size));
            } else if (inst->getClassName() == "Model") {
                ++models;
            } else if (inst->getClassName() == "Weld") {
                ++welds;
                auto* weld = static_cast<Weld*>(inst);
                if (weld->getCube0() && weld->getCube1()) ++resolvedWelds;
            } else if (inst->getClassName() == "Motor6D") {
                ++motors;
                auto* motor = static_cast<Motor6D*>(inst);
                if (motor->getPart0() && motor->getPart1()) ++resolvedMotors;
            }
            self(self, inst);
        }
    };
    walk(walk, loaded.root.get());

    expect(cubes == 577, "577 BaseCubes (got " + std::to_string(cubes) + ")");
    expect(models == 13, "13 Models (got " + std::to_string(models) + ")");
    expect(welds == 1020, "1020 Welds from Snap/Weld (got " + std::to_string(welds) + ")");
    expect(resolvedWelds == welds, "every Weld resolves both cubes");
    expect(motors == 6 && resolvedMotors == motors, "6 Motor6D with both parts resolved");

    // rbxlx 側の Part のワールド位置・サイズの集合と一致すること（親 Model からのローカル化の検証）。
    std::string error;
    auto document = RbxlxDocument::load(input, error);
    expect(document.has_value(), "rbxlx document reloads for comparison");
    if (!document) return 1;
    std::vector<std::array<float, 3>> sourcePositions;
    std::vector<std::array<float, 3>> sourceSizes;
    auto collect = [&](auto& self, const RbxlxDocument::Node& node) -> void {
        // Terrain も BasePart だが変換対象外
        if (auto cframe = node.getCFrame("CFrame"); cframe && node.getVector3("size") && node.className != "Terrain") {
            sourcePositions.push_back({ cframe->Position.x, cframe->Position.y, cframe->Position.z });
            sourceSizes.push_back(sortedSize(*node.getVector3("size")));
        }
        for (const auto& child : node.children) self(self, *child);
    };
    for (const auto& root : document->roots) collect(collect, *root);

    // 許容誤差つきの多重集合比較（ソートすると誤差で並びがずれるので、未使用の近い要素と 1 対 1 で対応付ける）。
    auto sameSet = [&](const std::vector<std::array<float, 3>>& actual,
                       const std::vector<std::array<float, 3>>& expected,
                       const std::vector<std::string>* actualNames) {
        if (actual.size() != expected.size()) {
            std::cout << "[RbxlxConvert]   count differs: " << actual.size() << " vs " << expected.size() << '\n';
            return false;
        }
        std::vector<bool> used(expected.size(), false);
        for (size_t i = 0; i < actual.size(); ++i) {
            const auto& p = actual[i];
            bool matched = false;
            for (size_t j = 0; j < expected.size() && !matched; ++j) {
                const auto& q = expected[j];
                if (!used[j] && std::fabs(p[0] - q[0]) <= 1e-3f && std::fabs(p[1] - q[1]) <= 1e-3f &&
                    std::fabs(p[2] - q[2]) <= 1e-3f) {
                    used[j] = true;
                    matched = true;
                }
            }
            if (!matched) {
                std::cout << "[RbxlxConvert]   unmatched " << (actualNames ? (*actualNames)[i] : std::string("value"))
                          << " (" << p[0] << ", " << p[1] << ", " << p[2] << ")\n";
                return false;
            }
        }
        return true;
    };
    expect(sameSet(loadedPositions, sourcePositions, &loadedPaths), "BaseCube world positions match the rbxlx CFrames");
    expect(sameSet(loadedSizes, sourceSizes, &loadedPaths), "BaseCube sizes match the rbxlx sizes");

    // RobloxScriptTranspiler の基本 API 変換とコメント・文字列非破壊の検証
    {
        const std::string rbxSrc =
            "-- Instance.new(\"Part\") FindFirstChild\n"
            "local label = \"FindFirstChild Color3.new\"\n"
            "local ws = game:GetService(\"Workspace\")\n"
            "local rs = game:GetService(\"RunService\")\n"
            "local p = Instance.new(\"Part\")\n"
            "local w = Instance.new('WedgePart')\n"
            "p.Color = Color3.fromRGB(255, 128, 0)\n"
            "local c0 = Color3.new()\n"
            "local c1 = Color3.new(0.1, 0.2, 0.3)\n"
            "local a = game.Workspace:FindFirstChild(\"Baseplate\")\n"
            "local b = ws:WaitForChild(\"SpawnLocation\")\n"
            "local pl = game:GetService(\"Players\")\n"
            "local model = ws:FindFirstChild(\"Obby\")\n"
            "local humanoid = model:FindFirstChildOfClass(\"Humanoid\")\n"
            "local part = model:FindFirstChildWhichIsA(\"BasePart\", true)\n"
            "local descendants = model:GetDescendants()\n"
            "local isPart = part:IsA(\"BasePart\")\n"
            "model.DescendantAdded:Connect(function(instance) end)\n"
            "part.Touched:Connect(function(otherPart)\n"
            "  local character = otherPart.Parent\n"
            "  local player = Players:GetPlayerFromCharacter(character)\n"
            "  local targetHumanoid = character:FindFirstChildOfClass(\"Humanoid\")\n"
            "  if player and targetHumanoid then targetHumanoid:TakeDamage(15) end\n"
            "end)\n"
            "local baseX = part:GetAttribute(\"BaseX\")\n"
            "task.spawn(function() task.wait(0.5) end)\n"
            "local now = tick()\n"
            "part.CFrame = CFrame.new(baseX + math.sin(now), part.Position.Y, part.Position.Z)\n";
        const RobloxScriptTranspiler::Result tr = RobloxScriptTranspiler::transpile(rbxSrc);
        expect(tr.source.find("-- Instance.new(\"Part\") FindFirstChild") != std::string::npos,
               "transpiler preserves comments");
        expect(tr.source.find("\"FindFirstChild Color3.new\"") != std::string::npos,
               "transpiler preserves string literals");
        expect(tr.source.find("local ws = workspace") != std::string::npos,
               "transpiler converts game:GetService(\"Workspace\") to workspace");
        expect(tr.source.find("local rs = System") != std::string::npos,
               "transpiler converts game:GetService(\"RunService\") to System");
        expect(tr.source.find("Instance.new(\"Cube\")") != std::string::npos,
               "transpiler converts Instance.new(\"Part\") to Cube");
        expect(tr.source.find("Instance.new('Wedge')") != std::string::npos,
               "transpiler converts Instance.new('WedgePart') to Wedge");
        expect(tr.source.find("Color4.fromRGBA(255, 128, 0)") != std::string::npos,
               "transpiler converts Color3.fromRGB to Color4.fromRGBA");
        expect(tr.source.find("Color4.new(0, 0, 0)") != std::string::npos,
               "transpiler converts Color3.new() to Color4.new(0, 0, 0)");
        expect(tr.source.find("Color4.new(0.1, 0.2, 0.3)") != std::string::npos,
               "transpiler converts Color3.new(...) to Color4.new(...)");
        expect(tr.source.find("workspace:FindChild(\"Baseplate\")") != std::string::npos,
               "transpiler converts game.Workspace:FindFirstChild to workspace:FindChild");
        expect(tr.source.find("ws:WaitChild(\"SpawnLocation\")") != std::string::npos,
               "transpiler converts :WaitForChild to :WaitChild");
        expect(tr.source.find("local pl = game:GetService(\"Players\")") != std::string::npos,
               "transpiler preserves unsupported Players service usage");
        expect(tr.source.find("FindFirstChildOfClass(\"Humanoid\")") != std::string::npos,
               "transpiler preserves unsupported FindFirstChildOfClass");
        expect(tr.source.find("FindFirstChildWhichIsA(\"BasePart\", true)") != std::string::npos,
               "transpiler preserves unsupported FindFirstChildWhichIsA");
        expect(tr.source.find("part:IsA(\"BaseCube\")") != std::string::npos,
               "transpiler converts BasePart IsA to BaseCube");
        expect(tr.source.find("model:GetDescendants()") != std::string::npos,
               "transpiler preserves unsupported GetDescendants");
        expect(!tr.warnings.empty(), "transpiler reports unsupported API warnings");
        auto hasTranspileWarning = [&](const std::string& fragment) {
            return std::any_of(tr.warnings.begin(), tr.warnings.end(), [&](const std::string& warning) {
                return warning.find(fragment) != std::string::npos;
            });
        };
        expect(hasTranspileWarning("Unsupported service: game:GetService(\"Players\")"),
               "transpiler warns for unsupported Players service");
        expect(hasTranspileWarning("FindFirstChildOfClass"),
               "transpiler warns for unsupported class lookup");
        expect(hasTranspileWarning("FindFirstChildWhichIsA"),
               "transpiler warns for unsupported type lookup");
        expect(hasTranspileWarning("GetDescendants"),
               "transpiler warns for unsupported descendant enumeration");
        expect(hasTranspileWarning("DescendantAdded"),
               "transpiler warns for unsupported descendant event");
        expect(hasTranspileWarning("GetAttribute") && hasTranspileWarning("SetAttribute"),
               "transpiler warns for unsupported attribute methods");
        expect(hasTranspileWarning("TakeDamage"),
               "transpiler warns for unsupported Humanoid damage method");
        expect(hasTranspileWarning("tick()"),
               "transpiler warns for unsupported tick global");
    }

    // .rbxlx の Script が埋め込み出力＋トランスパイルされることの検証
    {
        const fs::path scriptRbxlx = work / "ScriptTest.rbxlx";
        const fs::path scriptOut = work / "ScriptTest.rcbn";
        const std::string xml =
            "<roblox version=\"4\">\n"
            "  <Item class=\"Workspace\" referent=\"RBX1\">\n"
            "    <Properties><string name=\"Name\">Workspace</string></Properties>\n"
            "    <Item class=\"Script\" referent=\"RBX2\">\n"
            "      <Properties>\n"
            "        <string name=\"Name\">HelloScript</string>\n"
            "        <bool name=\"Disabled\">false</bool>\n"
            "        <ProtectedString name=\"Source\"><![CDATA[local p = Instance.new(\"Part\")\n"
            "local x = game.Workspace:FindFirstChild(\"Part\")\n"
            "]]></ProtectedString>\n"
            "      </Properties>\n"
            "    </Item>\n"
            "  </Item>\n"
            "</roblox>\n";
        {
            std::ofstream ofs(scriptRbxlx, std::ios::binary);
            ofs << xml;
        }
        const RbxlxConverter::Result scriptConv = RbxlxConverter::convertFile(scriptRbxlx, scriptOut);
        expect(static_cast<bool>(scriptConv), "script rbxlx convertFile succeeds");
        expect(!fs::exists(work / "ScriptTest_scripts"),
               "no external _scripts directory created when embedded");

        auto scriptScene = SceneLoader::loadSceneResult(scriptOut.string());
        expect(static_cast<bool>(scriptScene), "script converted scene loads");
        if (scriptScene && scriptScene.root) {
            std::shared_ptr<Script> foundScript;
            auto findScript = [&](auto& self, Instance* node) -> void {
                for (auto& [n, ch] : node->children) {
                    if (ch->IsA("Script") && ch->Name == "HelloScript") {
                        foundScript = std::static_pointer_cast<Script>(ch);
                        return;
                    }
                    self(self, ch.get());
                }
            };
            findScript(findScript, scriptScene.root.get());
            expect(foundScript != nullptr, "HelloScript found in loaded scene");
            if (foundScript) {
                expect(foundScript->IsEmbedded, "HelloScript is embedded");
                expect(foundScript->Path.empty(), "HelloScript Path is empty");
                expect(foundScript->Source.find("Instance.new(\"Cube\")") != std::string::npos &&
                           foundScript->Source.find("workspace:FindChild(\"Part\")") != std::string::npos,
                       "HelloScript source is transpiled");
            }
        }
    }

    // インポート時の警告は、対応する出力ノードか、削除された子の残存親へ記録する。
    {
        const fs::path warningRbxlx = work / "WarningTest.rbxlx";
        const fs::path warningOut = work / "WarningTest.rcbn";
        const std::string xml =
            "<roblox version=\"4\">"
            "<Item class=\"Workspace\" referent=\"RBX1\"><Properties>"
            "<string name=\"Name\">Workspace</string></Properties>"
            "<Item class=\"Part\" referent=\"RBX2\"><Properties>"
            "<string name=\"Name\">AssetOwner</string>"
            "</Properties><Item class=\"Texture\" referent=\"RBX3\"><Properties>"
            "<string name=\"Name\">TextureWarning</string>"
            "<Content name=\"Texture\"><url>rbxassetid://12345</url></Content>"
            "</Properties></Item>"
            "<Item class=\"Decal\" referent=\"RBX6\"><Properties>"
            "<string name=\"Name\">EmptyDecal</string>"
            "<Content name=\"Texture\"><null></null></Content>"
            "</Properties></Item></Item>"
            "<Item class=\"Script\" referent=\"RBX4\"><Properties>"
            "<string name=\"Name\">WarningScript</string>"
            "<ProtectedString name=\"Source\"><![CDATA["
            "local humanoid = character:FindFirstChildOfClass(\"Humanoid\")\n"
            "local unsupported = game:GetService(\"TweenService\")"
            "]]></ProtectedString></Properties></Item>"
            "<Item class=\"Atmosphere\" referent=\"RBX5\"><Properties>"
            "<string name=\"Name\">DroppedAtmosphere</string>"
            "</Properties></Item>"
            "</Item></roblox>";
        {
            std::ofstream ofs(warningRbxlx, std::ios::binary);
            ofs << xml;
        }

        const RbxlxConverter::Result warningConversion =
            RbxlxConverter::convertFile(warningRbxlx, warningOut);
        expect(static_cast<bool>(warningConversion),
               "warning rbxlx converts successfully");
        const auto hasWarning = [&](std::string_view fragment) {
            return std::any_of(warningConversion.warnings.begin(),
                warningConversion.warnings.end(), [&](const std::string& warning) {
                    return warning.find(fragment) != std::string::npos;
                });
        };
        expect(hasWarning("Texture.Texture: Roblox asset not imported"),
               "Roblox asset warning is reported");
        expect(hasWarning("FindFirstChildOfClass"),
               "unsupported script API warning is reported");
        expect(hasWarning("Unsupported service: game:GetService(\"TweenService\")"),
               "unsupported Roblox services still produce a conversion warning");
        expect(hasWarning("Skipped Atmosphere x1"),
               "dropped class warning is reported");

        if (warningConversion) {
            const auto warningScene = SceneLoader::loadSceneResult(warningOut.string());
            const auto findInstance = [&](auto& self, Instance* parent,
                                          const std::string& name) -> Instance* {
                if (!parent) return nullptr;
                for (auto& [childName, child] : parent->children) {
                    if (child->Name == name) return child.get();
                    if (Instance* found = self(self, child.get(), name)) return found;
                }
                return nullptr;
            };
            Instance* loadedWorkspace = warningScene && warningScene.root
                ? findInstance(findInstance, warningScene.root.get(), "Workspace")
                : nullptr;
            Instance* loadedTexture = warningScene && warningScene.root
                ? findInstance(findInstance, warningScene.root.get(), "TextureWarning")
                : nullptr;
            Instance* loadedEmptyDecal = warningScene && warningScene.root
                ? findInstance(findInstance, warningScene.root.get(), "EmptyDecal")
                : nullptr;
            Instance* loadedScript = warningScene && warningScene.root
                ? findInstance(findInstance, warningScene.root.get(), "WarningScript")
                : nullptr;
            expect(loadedWorkspace && loadedWorkspace->isAssetRepairRequired() &&
                       loadedTexture && loadedTexture->isAssetRepairRequired() &&
                       loadedScript && loadedScript->isAssetRepairRequired(),
                   "conversion warning labels survive YAML output and Scene loading");
            expect(loadedTexture && !loadedTexture->assetRepairWarnings().empty(),
                   "Roblox asset warning detail survives YAML output");
            expect(loadedEmptyDecal && loadedEmptyDecal->isAssetRepairRequired() &&
                       std::any_of(loadedEmptyDecal->assetRepairWarnings().begin(),
                           loadedEmptyDecal->assetRepairWarnings().end(),
                           [](const std::string& warning) {
                               return warning.find("Texture content is empty") != std::string::npos;
                           }),
                   "empty Decal Texture is warned and its reason survives Scene loading");
            expect(loadedWorkspace &&
                       std::any_of(loadedWorkspace->assetRepairWarnings().begin(),
                           loadedWorkspace->assetRepairWarnings().end(),
                           [](const std::string& warning) {
                               return warning.find("Atmosphere") != std::string::npos &&
                                      warning.find("DroppedAtmosphere") != std::string::npos;
                           }),
                   "dropped child class and name are visible on its surviving parent");
        }
    }

    fs::remove_all(work, ec);
    std::cout << "[RbxlxConvert] " << (failures == 0 ? "all passed" : "failures present")
              << " (failures=" << failures << ")\n";
    return failures == 0 ? 0 : 1;
#endif
}

int runYamlErrorRegression() {
    int failures = 0;
    std::error_code error;
    const auto path = std::filesystem::temp_directory_path() / "recubin_yaml_error_regression.yaml";
    const std::string original = "broken: [1, 2\n";
    { std::ofstream file(path, std::ios::binary); file << original; }
    const auto loaded = loadYamlFile(path.string());
    if (loaded.success || !loaded.loadFailed || loaded.error.empty() ||
        loaded.failureKind != YamlFailureKind::Parse) ++failures;
    const auto before = FileLoader::readText(path.string());
    const auto saved = saveYamlFileGuarded(path.string(), YAML::Node(YAML::NodeType::Map), loaded.loadFailed);
    const auto after = FileLoader::readText(path.string());
    if (saved.success || saved.error.empty() || before != after ||
        saved.failureKind != YamlFailureKind::Guard) ++failures;
    const auto textLoaded = loadYamlText("broken: [1, 2\n", "startup.yaml");
    if (textLoaded.success || textLoaded.error.empty() ||
        textLoaded.failureKind != YamlFailureKind::Parse) ++failures;
    const auto missingLoaded = loadYamlFile((path.string() + ".missing"));
    if (missingLoaded.success || missingLoaded.failureKind != YamlFailureKind::Io) ++failures;
    const auto ioSave = saveYamlFileGuarded(
        std::filesystem::temp_directory_path().string(),
        YAML::Node(YAML::NodeType::Map), false);
    if (ioSave.success || ioSave.failureKind != YamlFailureKind::Io) ++failures;
    const auto terrainDir = std::filesystem::temp_directory_path() / "recubin_yaml_error_terrain";
    std::filesystem::create_directories(terrainDir);
    const auto regionPath = terrainDir / "r_0_0.yaml";
    const std::string regionContent = "chunks: [broken\n";
    { std::ofstream region(regionPath, std::ios::binary); region << regionContent; }
    {
        auto terrainWorkspace = std::make_shared<Workspace>();
        TerrainStreamer streamer(terrainWorkspace.get(), nullptr, terrainDir.string(), 12345u, false);
        if (!streamer.validateRegionLoadFailure(0, 0)) ++failures;
    }
    if (FileLoader::readText(regionPath.string()) != regionContent) ++failures;
    std::filesystem::remove_all(terrainDir, error);
    std::filesystem::remove(path, error);
    std::cout << "[YamlErrorRegression] " << (failures == 0 ? "PASS" : "FAIL")
              << ": malformed YAML is reported and guarded save preserves content\n";
    return failures == 0 ? 0 : 1;
}
