#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runAppImageRegression() {
    int failures = 0;
    auto expect = [&failures](bool condition, const char* name) {
        std::cout << "[AppImage] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << '\n';
        if (!condition) ++failures;
    };

    MockPlatform mockPlatform;
    mockPlatform.showErrorDialog("title", "message");
    expect(mockPlatform.errorDialogs.size() == 1 &&
               mockPlatform.errorDialogs.front().title == "title" &&
               mockPlatform.errorDialogs.front().message == "message",
           "mock platform records native error dialogs");
    expect(mockPlatform.setApplicationIcon("") == ApplicationIconResult::Unsupported &&
               mockPlatform.setApplicationIcon("assets/image/hooo.png") ==
                   ApplicationIconResult::Unsupported,
           "unsupported platforms leave application icons to the window backend");

#ifdef __APPLE__
    MacPlatform macPlatform;
    const std::filesystem::path sourceRoot =
        std::filesystem::path(__FILE__).parent_path().parent_path();
    const std::string validIcon =
        AssetPath::normalize((sourceRoot / "assets/image/hooo.png").string());
    const std::string missingIcon =
        AssetPath::normalize((sourceRoot / "assets/image/app-image-missing.png").string());

    expect(macPlatform.setApplicationIcon("") == ApplicationIconResult::Applied,
           "an empty macOS icon path restores the default application icon");
    expect(macPlatform.setApplicationIcon(validIcon) == ApplicationIconResult::Applied,
           "macOS loads a valid image as the application icon");
    expect(macPlatform.setApplicationIcon(missingIcon) == ApplicationIconResult::Failed,
           "macOS reports a missing application icon");
    expect(macPlatform.setApplicationIcon("") == ApplicationIconResult::Applied,
           "macOS restores the default icon after the regression test");
#endif

    std::cout << "[AppImage] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runRuntimeLaunchArgsRegression() {
    int failures = 0;
    auto expect = [&failures](bool condition, const char* name) {
        std::cout << "[RuntimeLaunchArgs] " << (condition ? "PASS" : "FAIL")
                  << ": " << name << '\n';
        if (!condition) ++failures;
    };
    auto parse = [](std::vector<std::string> values) {
        std::vector<char*> arguments;
        arguments.reserve(values.size());
        for (std::string& value : values) arguments.push_back(value.data());
        return parseRuntimeLaunchArgs(
            static_cast<int>(arguments.size()), arguments.data());
    };

    const RuntimeLaunchArgs valid = parse({
        "RecubinEngine", "--direct-connect", "127.0.0.1:41000",
        "--scene", "assets/scenes/a snapshot.yaml", "--listen-port", "0",
        "--window-title", "Client 1",
    });
    expect(valid.valid && valid.scenePath == "assets/scenes/a snapshot.yaml" &&
               valid.windowTitle == "Client 1",
           "scene and title override while unrelated network arguments are ignored");
    const RuntimeLaunchArgs editorTest = parse({
        "RecubinEngine", "--scene", "assets/scenes/_snapshot.yaml",
        "--window-title", "Client 1", "--editor-test",
    });
    expect(editorTest.valid && editorTest.editorTest,
           "editor test flag is accepted without a value");
    expect(!parse({"RecubinEngine", "--editor-test", "--editor-test"}).valid,
           "duplicate editor test flag is rejected");
    expect(!parse({"RecubinEngine", "--editor-test=true"}).valid,
           "equals-form editor test flag is rejected");
    expect(!parse({"RecubinEngine", "--scene"}).valid,
           "missing scene value is rejected");
    expect(!parse({"RecubinEngine", "--window-title", "--listen-port", "0"}).valid,
           "missing window title value is rejected");
    expect(!parse({"RecubinEngine", "--scene", "a.yaml", "--scene", "b.yaml"}).valid,
           "duplicate scene override is rejected");
    expect(!parse({"RecubinEngine", "--scene=a.yaml"}).valid &&
               !parse({"RecubinEngine", "--window-title=Client"}).valid,
           "equals-form runtime options are rejected");
    const RuntimeLaunchArgs automationPair = parse({
        "RecubinEngine", "--ui-automation", "--ui-automation-scene", "fixture.yaml",
        "--ui-automation-settings", "settings.yaml"});
    expect(automationPair.valid && automationPair.uiAutomationScene == "fixture.yaml" &&
               automationPair.uiAutomationSettings == "settings.yaml",
           "GUI automation scene/settings pair is parsed");
    const RuntimeLaunchArgs missingAutomationSettings = parse({
        "RecubinEngine", "--ui-automation-scene", "fixture.yaml"});
    expect(missingAutomationSettings.valid && missingAutomationSettings.uiAutomationScene,
           "launch parser accepts individual values before main enforces the required pair");
    expect(!parse({"RecubinEngine", "--ui-automation-scene"}).valid &&
               !parse({"RecubinEngine", "--ui-automation-settings"}).valid,
           "missing GUI automation pair values are rejected");
    const RuntimeLaunchArgs gpu = parse({"RecubinEngine", "--gpu-driver=vulkan"});
    expect(gpu.valid && gpu.gpuDriver == SdlGpuDriver::Vulkan,
           "SDL GPU accepts an explicit driver");
    expect(!parse({"RecubinEngine", "--gpu-preview"}).valid,
           "removed GPU preview option is rejected");
    expect(parse({"RecubinEngine", "--gpu-driver", "direct3d12"}).gpuDriver ==
               SdlGpuDriver::Direct3D12,
           "SDL GPU driver accepts a separately supplied name");
    expect(!parse({"RecubinEngine", "--gpu-driver=opengl"}).valid &&
               !parse({"RecubinEngine", "--gpu-driver=auto", "--gpu-driver=metal"}).valid &&
               !parse({"RecubinEngine", "--gpu-driver"}).valid,
           "invalid, duplicate, and missing GPU drivers are rejected");

    MockPlatform mockPlatform;
    ChildProcessLaunchOptions options;
    options.executable = "RecubinEngine";
    expect(!mockPlatform.launchChildProcess(options),
           "mock platform reports child process launch as unsupported");

    std::cout << "[RuntimeLaunchArgs] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

namespace PackageIntegrity {

namespace fs = std::filesystem;

constexpr const char* GAME_NAME = "IntegrityCheck";
constexpr const char* SCENE_PATH = "assets/scenes/IntegrityCheck.rcbn";
constexpr const char* SCRIPT_MARKER = "[IntegrityScript] ran";
constexpr double MAX_DIFFERING_RATIO = 0.01;  // 1% を超える画素が変わったら見た目の差とみなす
constexpr double MIN_LUMINANCE_STDDEV = 4.0;  // これ未満は「何も描かれていない」画面とみなす

// プロジェクト内のアセット（拡張子 → プロジェクト相対パス）
struct AssetTable {
    std::map<std::string, std::string> byExtension;
    std::string font;
    std::string text;
};

bool copyAsset(const fs::path& repo, const fs::path& project, const std::string& from, const std::string& to) {
    std::error_code error;
    fs::create_directories((project / to).parent_path(), error);
    fs::copy_file(repo / from, project / to, fs::copy_options::overwrite_existing, error);
    if (error) std::cerr << "[PackageIntegrity] cannot copy " << from << ": " << error.message() << '\n';
    return !error;
}

bool writeFile(const fs::path& path, const std::string& text) {
    std::error_code error;
    fs::create_directories(path.parent_path(), error);
    std::ofstream file(path, std::ios::binary);
    file << text;
    return static_cast<bool>(file);
}

// 元シーンの実行に要る shaders/ と assets/fonts/、テスト用アセットをプロジェクトへ用意する
bool prepareProject(const fs::path& repo, const fs::path& project, AssetTable& assets) {
    std::error_code error;
    fs::create_directories(project / "assets", error);  // fs::copy はコピー先の親を作らない
    fs::copy(repo / "shaders", project / "shaders",
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
    if (error) return false;
    fs::copy(repo / "assets/fonts", project / "assets/fonts",
             fs::copy_options::recursive | fs::copy_options::overwrite_existing, error);
    if (error) return false;

    bool ok = true;
    ok &= copyAsset(repo, project, "assets/image/Recubin.png", "assets/image/recubin.png");
    ok &= copyAsset(repo, project, "assets/image/bliss.jpg", "assets/image/bliss.jpg");
    ok &= copyAsset(repo, project, "assets/models/newHead.glb", "assets/models/head.glb");
    ok &= copyAsset(repo, project, "assets/anims/r6_walk.rcanim", "assets/anims/walk.rcanim");
    ok &= copyAsset(repo, project, "assets/imported/SMG/external/shootpistol.mp3", "assets/sound/shoot.mp3");
    ok &= writeFile(project / "assets/scripts/integrity.luau", std::string("print(\"") + SCRIPT_MARKER + "\")\n");
    ok &= writeFile(project / "assets/text/notes.txt", "package integrity text file\n");
    ok &= writeFile(project / "assets/effects/integrity.glsl",
                    "#version 450\nvoid main() { }\n");
    assets.byExtension = {
        {".png", "assets/image/recubin.png"}, {".jpg", "assets/image/bliss.jpg"},
        {".glb", "assets/models/head.glb"},   {".rcanim", "assets/anims/walk.rcanim"},
        {".mp3", "assets/sound/shoot.mp3"},   {".luau", "assets/scripts/integrity.luau"},
    };
    assets.font = "assets/fonts/DotGothic16-Regular.ttf";
    assets.text = "assets/text/notes.txt";
    return ok;
}

// "*.png;*.jpg"（画像など）や "mp3,wav"（音声）のようなフィルターから、用意したアセットを1つ選ぶ
std::string assetForFilter(const AssetTable& assets, std::string_view filter) {
    std::size_t start = 0;
    while (start < filter.size()) {
        const std::size_t end = std::min(filter.find_first_of(";,", start), filter.size());
        std::string pattern(filter.substr(start, end - start));
        if (pattern.starts_with("*")) pattern.erase(0, 1);
        if (!pattern.empty() && pattern.front() != '.') pattern.insert(pattern.begin(), '.');
        std::transform(pattern.begin(), pattern.end(), pattern.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (auto it = assets.byExtension.find(pattern); it != assets.byExtension.end()) return it->second;
        start = end + 1;
    }
    return {};
}

// フィルターの無い物理ファイル系（FileRef/FontFile/TextFile）はクラスで選ぶ
std::string assetForClass(const AssetTable& assets, const std::string& className) {
    if (className == "FontFile") return assets.font;
    if (className == "TextFile") return assets.text;
    if (className == "FileRef") return assets.byExtension.at(".png");
    return {};  // Program は実行ファイルを指すため割り当てない
}

void writeProperty(Instance& instance, std::string_view name, const PropValue& value) {
    for (const PropertyDesc* desc : PropertyRegistry::collectApplicableSchema(&instance)) {
        if (desc && desc->name == name && desc->set) {
            PropertyRegistry::writeValue(&instance, *desc, value);
            return;
        }
    }
}

// プロパティごとに別名のファイルを作る。同じファイルを複数のプロパティで共有すると、
// あるキーをPackagerが集め損ねても他のキー経由でコピーされ、欠落が見えなくなるため
std::string uniqueAssetCopy(const fs::path& project, const std::string& source, const std::string& stem) {
    static int counter = 0;
    const fs::path from(source);
    const std::string target = (from.parent_path() / (stem + "_" + std::to_string(++counter) + from.extension().string()))
                                   .generic_string();
    std::error_code error;
    fs::copy_file(project / from, project / target, fs::copy_options::overwrite_existing, error);
    if (error) {
        std::cerr << "[PackageIntegrity] cannot copy " << source << ": " << error.message() << '\n';
        return source;
    }
    return target;
}

// ファイル参照プロパティ（エディターでファイル選択になるもの）に、型の合うアセットを入れる
void assignFileProperties(Instance& instance, const AssetTable& assets, const fs::path& project) {
    for (const PropertyDesc* desc : PropertyRegistry::collectApplicableSchema(&instance)) {
        if (!desc || desc->editorWidget != EditorWidget::FilePath || !desc->set) continue;
        std::string path = assetForFilter(assets, desc->editorDialogFilter);
        if (path.empty() && desc->editorDialogFilter.empty()) path = assetForClass(assets, instance.getClassName());
        if (path.empty()) continue;
        path = uniqueAssetCopy(project, path, instance.Name + "_" + std::string(desc->name));
        PropertyRegistry::writeValue(&instance, *desc, PropValue(path));
    }
    for (const auto& [name, child] : instance.getChildren()) {
        (void)name;
        if (child) assignFileProperties(*child, assets, project);
    }
}

std::shared_ptr<Instance> create(const std::string& className, const std::string& name) {
    auto instance = SceneLoader::createInstance(className);
    if (instance) instance->Name = name;
    else std::cerr << "[PackageIntegrity] cannot create " << className << '\n';
    return instance;
}

// 固定カメラ（RecubinEngine --self-check）から見える範囲に、ほぼ全クラスを並べたシーンを作る
std::shared_ptr<System> buildScene(const AssetTable& assets, const fs::path& project,
                                   std::vector<std::string>& createdClasses) {
    auto system = std::make_shared<System>();
    system->EnableIOAPI = false;
    system->EnableIPCAPI = false;
    system->EnableExternalFileAccess = false;
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "Workspace";
    system->addChild(workspace);
    auto materialService = create("MaterialService", "MaterialService");
    if (materialService) {
        system->addChild(materialService);
        if (auto material = create("Material", "IntegrityMaterial")) materialService->addChild(material);
    }

    auto floor = std::make_shared<Cube>(Vector3(0.0f, -0.5f, 0.0f), Vector3(80.0f, 1.0f, 60.0f));
    floor->Name = "Floor";
    floor->Anchored = true;
    workspace->addChild(floor);

    // 空間に置くクラス（Workspace直下・格子状に並べる）
    const std::vector<std::string> spatialClasses = {
        "Cube", "Cylinder", "TriangularPrism", "Wedge", "Truss", "Seat", "Sphere", "MeshCube",
        "LiquidCube", "SpawnLocation", "Model", "Tool"};
    // 親のCubeを要するクラス（Cubeを1つずつ作って子にする）
    const std::vector<std::string> cubeChildClasses = {
        "Decal", "Texture", "SurfaceMark", "SurfaceGui", "BillboardGui", "Attachment",
        "ParticleEmitter", "PointLight", "SpotLight", "ProximityPrompt", "Highlight", "Canvas",
        "Force", "Gyro", "Sound"};
    // 位置を持たない／サービス的なクラス（Workspace直下）
    const std::vector<std::string> plainClasses = {
        "Skybox", "Lighting", "Sun", "Moon", "PostEffect", "Weather", "Terrain", "Folder", "Instance",
        "Animation", "AppImage", "SignalEvent", "StarterCharacter", "FileRef", "FontFile", "TextFile",
        "Program", "Script", "LocalScript", "ModuleScript", "IntValue", "BoolValue", "StringValue", "NumberValue",
        "Vector3Value", "Color4Value", "CFrameValue", "QuaternionValue", "ObjectValue",
        "Rope", "Rod", "Spring", "PrismaticConstraint", "BallSocket", "NoCollision", "Weld", "Motor",
        "Motor6D"};
    const std::vector<std::string> screenGuiClasses = {"TextLabel", "TextButton", "ImageLabel", "ImageButton"};

    int slot = 0;
    auto place = [&slot](Instance& instance) {
        auto* spatial = dynamic_cast<Spatial*>(&instance);
        if (!spatial) return;
        const int column = slot % 9;
        const int row = slot / 9;
        ++slot;
        spatial->setPosition(Vector3(-24.0f + 6.0f * static_cast<float>(column), 1.5f,
                                     -8.0f + 7.0f * static_cast<float>(row)));
        // 物理で動かないよう固定する（画面比較を決定的にする）
        writeProperty(instance, "Anchored", PropValue(true));
    };

    for (const std::string& className : spatialClasses) {
        auto instance = create(className, "Integrity" + className);
        if (!instance) continue;
        workspace->addChild(instance);
        place(*instance);
        createdClasses.push_back(className);
    }
    for (const std::string& className : cubeChildClasses) {
        auto instance = create(className, "Integrity" + className);
        if (!instance) continue;
        auto host = std::make_shared<Cube>(Vector3(), Vector3(4.0f, 4.0f, 4.0f));
        host->Name = "Host" + className;
        workspace->addChild(host);
        place(*host);
        // 固定カメラは +Z 側から見るので、面に貼るものは見える Back 面（ローカル+Z）に貼る
        if (className == "Decal" || className == "Texture" || className == "SurfaceGui")
            writeProperty(*instance, "Face", PropValue(static_cast<int>(Face::Back)));
        host->addChild(instance);
        if (className == "SurfaceGui" || className == "BillboardGui") {
            if (auto label = create("TextLabel", "Label")) {
                if (TextContent* text = static_cast<GuiObject*>(label.get())->textContent()) text->Text = className;
                instance->addChild(label);
            }
        }
        createdClasses.push_back(className);
    }
    for (const std::string& className : plainClasses) {
        auto instance = create(className, "Integrity" + className);
        if (!instance) continue;
        // 既定の PostEffect（CRT）は画面全体を歪めて目視確認しにくくするので、存在だけ確かめる。
        // Custom shader path is still included to verify shader references survive packaging.
        if (className == "PostEffect") {
            writeProperty(*instance, "Enabled", PropValue(false));
            writeProperty(*instance, "Type", PropValue(static_cast<int>(PostEffectKind::Custom)));
            writeProperty(*instance, "FragmentShaderFile", PropValue("assets/effects/integrity.glsl"));
        }
        workspace->addChild(instance);
        createdClasses.push_back(className);
    }
    int guiIndex = 0;
    for (const std::string& className : screenGuiClasses) {
        auto instance = create(className, "Integrity" + className);
        if (!instance) continue;
        auto* gui = static_cast<ScreenGuiObject*>(instance.get());
        gui->Position = Vector2(40.0f + 300.0f * static_cast<float>(guiIndex++), 860.0f);
        gui->Size = Vector2(260.0f, 160.0f);
        if (TextContent* text = gui->textContent()) text->Text = className;
        workspace->addChild(instance);
        createdClasses.push_back(className);
    }

    // Humanoid・Motor6D を含むリグ（NPC）
    auto npc = std::make_shared<Model>();
    npc->Name = "IntegrityNpc";
    CharacterRig::buildDefaultRigParts(npc, Vector3(20.0f, 3.0f, 6.0f));
    workspace->addChild(npc);
    createdClasses.push_back("Humanoid");

    assignFileProperties(*system, assets, project);
    // Skybox の6面はファイル選択プロパティではないので個別に入れる
    for (const auto& [name, child] : workspace->getChildren()) {
        (void)name;
        if (!child || child->getClassName() != "Skybox") continue;
        YAML::Node faces(YAML::NodeType::Sequence);
        for (int i = 0; i < 6; ++i)
            faces.push_back(uniqueAssetCopy(project, assets.byExtension.at(".png"), "Skybox_face"));
        child->setProperty("SkyboxPaths", faces);
    }
    return system;
}

// 子プロセスを cwd で実行し、標準出力・標準エラーを log へ書く
int runProcess(const fs::path& cwd, const std::string& commandLine, const fs::path& log) {
    const fs::path previous = fs::current_path();
    fs::current_path(cwd);
    const std::string command = "\"" + commandLine + " > \"" + log.string() + "\" 2>&1\"";
    const int result = std::system(command.c_str());
    fs::current_path(previous);
    return result;
}

std::string readText(const fs::path& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream stream(text);
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(line);
    }
    return lines;
}

// 片方にだけある行（多重集合の差）
std::vector<std::string> onlyIn(const std::vector<std::string>& a, const std::vector<std::string>& b) {
    std::map<std::string, int> counts;
    for (const auto& line : b) ++counts[line];
    std::vector<std::string> result;
    for (const auto& line : a) {
        if (counts[line] > 0) --counts[line];
        else result.push_back(line);
    }
    return result;
}

std::vector<std::string> problemLines(const std::string& log) {
    std::vector<std::string> result;
    for (const auto& line : splitLines(log)) {
        if (line.find("RCBN_ERROR") != std::string::npos || line.find("RCBN_WARN") != std::string::npos ||
            line.find("Error") != std::string::npos || line.find("[ERROR]") != std::string::npos)
            result.push_back(line);
    }
    return result;
}

std::size_t countOccurrences(const std::string& text, const std::string& needle) {
    std::size_t count = 0;
    for (std::size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) ++count;
    return count;
}

} // namespace PackageIntegrity

int runPackageIntegrity(int argc, char* argv[]) {
    using namespace PackageIntegrity;
    // 異常終了しても途中経過が残るよう、出力を逐次書き出す
    std::cout << std::unitbuf;
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[PackageIntegrity] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto printLines = [](const char* title, const std::vector<std::string>& lines, std::size_t limit = 40) {
        if (lines.empty()) return;
        std::cout << "[PackageIntegrity]   " << title << " (" << lines.size() << ")\n";
        for (std::size_t i = 0; i < lines.size() && i < limit; ++i) std::cout << "      " << lines[i] << '\n';
        if (lines.size() > limit) std::cout << "      ...\n";
    };

    const fs::path repo = fs::current_path();
    const fs::path work = argc >= 3 ? fs::absolute(argv[2]) : fs::temp_directory_path() / "recubin_package_integrity";
    const fs::path project = work / "project";
    const fs::path packageRoot = work / "package";
    const fs::path sourceOut = work / "source";
    const fs::path packagedOut = work / "packaged";
#ifdef _WIN32
    const fs::path engine = fs::absolute(argv[0]).parent_path() / "RecubinEngine.exe";
#else
    const fs::path engine = fs::absolute(argv[0]).parent_path() / "RecubinEngine";
#endif
    std::error_code error;
    fs::remove_all(work, error);
    fs::create_directories(work, error);
    std::cout << "[PackageIntegrity] work dir: " << work.string() << '\n';
    if (!fs::is_regular_file(engine)) {
        expect(false, "RecubinEngine is built: " + engine.string());
        return 1;
    }

    // Sound の生成には AudioService が要る
    auto audioService = std::make_unique<AudioService>();
    audioService->initialize();

    // 1. プロジェクトとシーンを作る
    AssetTable assets;
    const bool prepared = prepareProject(repo, project, assets);
    expect(prepared, "project assets are prepared");
    if (!prepared) return 1;
    std::vector<std::string> createdClasses;
    // 生成はリポジトリをCWDにしたまま行う。プロジェクト相対のアセットがここでは解決できないので、
    // 読み込み失敗の警告が出るが、GLの無いこのプロセスでテクスチャ/メッシュをアップロードさせない
    // ための意図的な順序（プロジェクトをCWDにすると GLB 等の読み込みで落ちる）
    auto system = buildScene(assets, project, createdClasses);
    std::cout << "[PackageIntegrity] classes in scene: " << createdClasses.size() << '\n';
    fs::create_directories(project / "assets/scenes", error);
    fs::current_path(project);
    const bool saved = SceneLoader::saveSceneResult(system.get(), SCENE_PATH);
    fs::current_path(repo);
    expect(saved, "integrity scene is saved");
    if (!saved) return 1;

    // 2. パッケージする（Packager は shaders/ と assets/fonts をCWDから探すので、プロジェクトで実行する）
    Packager::Config config;
    config.gameName = GAME_NAME;
    config.outputDir = packageRoot.string();
    config.scenePath = (project / SCENE_PATH).string();
    config.engineExePath = engine.string();
    std::vector<std::string> packagerLog;
    fs::current_path(project);
    const bool packaged = Packager::package(config, [&packagerLog](const std::string& message) {
        packagerLog.push_back(message);
    });
    fs::current_path(repo);
    expect(packaged, "Packager succeeds");
    std::vector<std::string> packagerWarnings;
    for (const auto& line : packagerLog) {
        if (line.find("WARN") != std::string::npos || line.find("Warn") != std::string::npos ||
            line.find("missing") != std::string::npos || line.find("Missing") != std::string::npos)
            packagerWarnings.push_back(line);
    }
    printLines("packager warnings", packagerWarnings);
    if (!packaged) return 1;
    const fs::path gameDir = packageRoot / GAME_NAME;
    const fs::path packagedScenePath = gameDir / "assets/scenes/IntegrityCheck.rcbn";
    const std::string packagedScene = readText(packagedScenePath);
    expect(std::filesystem::is_regular_file(gameDir / "assets/effects/integrity.glsl") &&
               packagedScene.find("FragmentShaderFile: assets/effects/integrity.glsl") != std::string::npos,
           "packaged custom GLSL shader and scene reference are present");
    const std::vector<std::string> requiredRuntimeFiles = {
        "RecubinEngine.exe",
        "SDL3.dll",
        "glslang.dll",
        "glslang-default-resource-limits.dll",
        "dxcompiler.dll",
        "dxil.dll",
        "luar_compiler.dll"
    };
    bool requiredRuntimeFilesPresent = true;
    for (const std::string& fileName : requiredRuntimeFiles) {
        const bool present = fs::is_regular_file(gameDir / fileName);
        requiredRuntimeFilesPresent &= present;
        if (!present) {
            std::cout << "[PackageIntegrity] missing packaged runtime dependency: "
                      << (gameDir / fileName).string() << '\n';
        }
    }
    expect(packaged && requiredRuntimeFilesPresent,
           "packaged game contains all SDL GPU runtime dependencies");

    // 3. パッケージ前（元シーン）とパッケージ後で自己チェックを実行する
    const int sourceExit = runProcess(project,
        "\"" + engine.string() + "\" --gpu-driver vulkan --scene " + SCENE_PATH +
            " --self-check \"" + sourceOut.string() + "\"",
        work / "source.log");
    const int packagedExit = runProcess(gameDir,
        "\"" + (gameDir / "RecubinEngine.exe").string() + "\" --gpu-driver vulkan --self-check \"" +
            packagedOut.string() + "\"",
        work / "packaged.log");
    expect(sourceExit == 0, "source scene self-check exits cleanly (exit " + std::to_string(sourceExit) + ")");
    expect(packagedExit == 0, "packaged game self-check exits cleanly (exit " + std::to_string(packagedExit) + ")");

    // 4. インスタンスツリー（欠損・プロパティ・アセット内容）
    const std::string sourceTree = readText(sourceOut / "tree.yaml");
    const std::string packagedTree = readText(packagedOut / "tree.yaml");
    expect(!sourceTree.empty() && !packagedTree.empty(), "both runs write an instance tree");
    const auto sourceLines = splitLines(sourceTree);
    const auto packagedLines = splitLines(packagedTree);
    const auto lostInPackage = onlyIn(sourceLines, packagedLines);
    const auto addedInPackage = onlyIn(packagedLines, sourceLines);
    expect(lostInPackage.empty() && addedInPackage.empty(), "instance tree matches after packaging");
    printLines("only before packaging", lostInPackage);
    printLines("only after packaging", addedInPackage);
    std::vector<std::string> missingAssets;
    for (const auto& line : packagedLines)
        if (line.find("missing:") != std::string::npos) missingAssets.push_back(line);
    expect(missingAssets.empty(), "every referenced asset resolves in the packaged game");
    printLines("unresolved assets after packaging", missingAssets);
    std::vector<std::string> missingSourceAssets;
    for (const auto& line : sourceLines)
        if (line.find("missing:") != std::string::npos) missingSourceAssets.push_back(line);
    expect(missingSourceAssets.empty(), "every referenced asset resolves in the source project");
    printLines("unresolved assets before packaging", missingSourceAssets);
    for (const std::string& className : createdClasses) {
        if (sourceTree.find("ClassName: " + className + "\n") == std::string::npos)
            expect(false, "source tree contains " + className);
    }

    // 5. ログ（スクリプトの実行・パッケージ後にだけ出る警告/エラー）
    const std::string sourceLog = readText(work / "source.log");
    const std::string packagedLog = readText(work / "packaged.log");
    const std::size_t sourceMarkers = countOccurrences(sourceLog, SCRIPT_MARKER);
    const std::size_t packagedMarkers = countOccurrences(packagedLog, SCRIPT_MARKER);
    expect(sourceMarkers > 0 && sourceMarkers == packagedMarkers,
           "scripts run the same number of times (" + std::to_string(sourceMarkers) + " / " +
               std::to_string(packagedMarkers) + ")");
    const auto packagedOnlyProblems = onlyIn(problemLines(packagedLog), problemLines(sourceLog));
    expect(packagedOnlyProblems.empty(), "no new warnings or errors after packaging");
    printLines("warnings/errors only after packaging", packagedOnlyProblems);
    printLines("warnings/errors in both runs (for reference)", problemLines(sourceLog), 20);

    // 6. 画面
    SelfCheck::Image sourceImage, packagedImage;
    const bool sourceImageOk = SelfCheck::readRawImage((sourceOut / "render.rgba").string(), sourceImage);
    const bool packagedImageOk = SelfCheck::readRawImage((packagedOut / "render.rgba").string(), packagedImage);
    expect(sourceImageOk && packagedImageOk, "both runs capture the screen");
    if (sourceImageOk && packagedImageOk) {
        const double sourceDeviation = SelfCheck::luminanceStdDev(sourceImage);
        const double packagedDeviation = SelfCheck::luminanceStdDev(packagedImage);
        expect(sourceDeviation > MIN_LUMINANCE_STDDEV && packagedDeviation > MIN_LUMINANCE_STDDEV,
               "screens are not blank (luminance stddev " + std::to_string(sourceDeviation) + " / " +
                   std::to_string(packagedDeviation) + ")");
        const SelfCheck::ImageDiff diff = SelfCheck::compare(sourceImage, packagedImage);
        expect(diff.sizeMatches, "screen sizes match");
        expect(diff.differingRatio <= MAX_DIFFERING_RATIO,
               "packaged screen matches the source (differing " + std::to_string(diff.differingRatio * 100.0) +
                   "%, mean abs " + std::to_string(diff.meanAbsolute) + ")");
    }
    std::cout << "[PackageIntegrity] screens: " << (sourceOut / "render.png").string() << " / "
              << (packagedOut / "render.png").string() << '\n';
    std::cout << "[PackageIntegrity] failures=" << failures << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runSystemExtensionSmokePackaging(int argc, char* argv[]) {
    if (argc < 3) {
        std::cerr << "usage: RecubinTest --package-system-extension-smoke <output-dir>\n";
        return 2;
    }
    Packager::Config config;
    config.gameName = "SystemExtensionSmokePackage";
    config.scenePath = "TestCases/SystemExtensionSmoke/SystemExtensionSmoke.yaml";
    config.outputDir = argv[2];
#ifdef __APPLE__
    config.engineExePath =
        (std::filesystem::current_path() / "build-mac/Recubin").string();
#else
    config.engineExePath =
        (std::filesystem::current_path() / "build/Release/Recubin.exe").string();
#endif
    const bool packaged = Packager::package(config, [](const std::string& message) {
        std::cout << "[SystemExtensionPackage] " << message << '\n';
    });
    return packaged ? 0 : 1;
}

int runIpcEchoChild() {
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::cout << "echo:" << line << '\n' << std::flush;
    }
    return 7;
}

// Programのロジックを検証するための差し替え用パイププロセス。
class FakePipedProcess final : public IPipedProcess {
public:
    std::function<std::string(const std::string&)> autoReply;  // 書き込み行への応答(空=返さない)
    std::string output;              // readAvailableが返す未読データ
    std::vector<std::string> written;
    bool stdinClosed = false;
    bool terminated = false;
    bool exitOnStdinClose = false;
    std::optional<int> exit;

    bool isRunning() override { return !exit.has_value(); }
    std::optional<int> exitCode() override { return exit; }
    bool write(const std::string& data) override {
        if (stdinClosed) return false;
        written.push_back(data);
        if (autoReply) {
            std::string reply = autoReply(data.substr(0, data.size() - 1));
            if (!reply.empty()) output += reply + "\n";
        }
        return true;
    }
    bool readAvailable(std::string& out) override {
        out += output;
        output.clear();
        return isRunning();
    }
    void closeStdin() override {
        stdinClosed = true;
        if (exitOnStdinClose) exit = 5;
    }
    bool terminate() override {
        terminated = true;
        exit = 1;
        return true;
    }
};

int runProgramIpcRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[ProgramIpc] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    // --- メッセージのエスケープ ---
    const std::string tricky = "a\nb\r\\n終";
    expect(Program::decodeMessage(Program::encodeMessage(tricky)) == tricky &&
               Program::encodeMessage(tricky).find('\n') == std::string::npos,
           "message escaping round-trips and contains no raw newline");

    // --- Call / Send / Receive / Disconnect / Connect / Close (fake process) ---
    {
        Program program;
        auto fakeOwner = std::make_unique<FakePipedProcess>();
        FakePipedProcess* fake = fakeOwner.get();
        fake->autoReply = [](const std::string& request) { return "re:" + request; };
        std::string error;
        expect(!program.send("x", error) && !error.empty(), "Send before Start fails");
        expect(program.attachProcess(std::move(fakeOwner)) && program.isConnected(),
               "attached process is connected");
        const uint64_t callId = program.beginCall("ping", error);
        std::string text;
        expect(callId != 0 && program.pollCall(callId, text) == Program::CallStatus::Pending,
               "Call is pending before the reply is read");
        program.poll();
        expect(program.pollCall(callId, text) == Program::CallStatus::Ready && text == "re:ping",
               "Call receives its response");
        expect(fake->written.size() == 1 && fake->written[0] == "ping\n", "request is one line");

        error.clear();
        expect(program.send("s1", error), "Send succeeds");
        program.poll();
        auto received = program.receive(error);
        expect(received && *received == "re:s1" && error.empty(), "Send response arrives via Receive");
        expect(!program.receive(error) && error.empty(), "Receive returns nothing when empty");
        error.clear();

        // 切断中: Callは失敗、Callの応答は破棄、Sendの応答は溜まる
        const uint64_t pendingCall = program.beginCall("late", error);
        fake->autoReply = nullptr;
        expect(program.send("kept", error), "Send before Disconnect");
        expect(program.disconnect(error), "Disconnect succeeds");
        expect(program.pollCall(pendingCall, text) == Program::CallStatus::Failed,
               "pending Call fails on Disconnect");
        expect(!program.send("x", error) && !program.receive(error) && !error.empty(),
               "Send/Receive fail while disconnected");
        fake->output = "re:late\nre:kept\n";
        program.poll();
        expect(program.connect(error), "Connect succeeds");
        received = program.receive(error);
        expect(received && *received == "re:kept" && !program.receive(error),
               "Call response is dropped, Send response is buffered across Disconnect");

        // Close: stdinを閉じ、終了コードを返す
        fake->exitOnStdinClose = true;
        expect(program.beginClose(std::chrono::seconds(3), error), "beginClose succeeds");
        const auto code = program.pollClose();
        expect(code && *code == 5 && !program.isStarted(), "Close returns the exit code and resets");
    }
    {
        // 猶予超過で強制終了される
        Program program;
        auto fakeOwner = std::make_unique<FakePipedProcess>();
        FakePipedProcess* fake = fakeOwner.get();
        program.attachProcess(std::move(fakeOwner));
        std::string error;
        expect(program.beginClose(std::chrono::seconds(0), error), "beginClose with zero grace");
        auto code = program.pollClose();
        expect(fake->terminated && !code, "process is terminated once the grace period has passed");
        code = program.pollClose();
        expect(code && *code == 1, "terminated process reports its exit code");
    }

    // --- 実プロセス(Windowsのみ): 子の標準入出力パイプ ---
#ifdef _WIN32
    {
        ChildProcessLaunchOptions options;
        options.executable = std::filesystem::absolute(
            std::filesystem::path(g_testExecutablePath)).string();
        options.arguments = {"--ipc-echo-child"};
        Program program;
        auto process = getPlatform().launchPipedProcess(options);
        expect(process != nullptr && program.attachProcess(std::move(process)),
               "real piped child process launches");
        std::string error;
        const uint64_t callId = program.beginCall("héllo\nworld", error);
        std::string text;
        Program::CallStatus status = Program::CallStatus::Pending;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (status == Program::CallStatus::Pending &&
               std::chrono::steady_clock::now() < deadline) {
            program.poll();
            status = program.pollCall(callId, text);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(status == Program::CallStatus::Ready && text == "echo:héllo\nworld",
               "real child echoes a UTF-8 multi-line message");
        expect(program.beginClose(std::chrono::seconds(5), error), "real child Close starts");
        std::optional<int> code;
        while (!code && std::chrono::steady_clock::now() < deadline) {
            code = program.pollClose();
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        expect(code && *code == 7, "real child exit code is returned by Close");
    }
#endif

    // --- Luau: 権限・yield・タイムアウト・Close ---
    {
        const auto system = std::make_shared<System>();
        LuauEngine engine;
        engine.setSystem(system.get());
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        engine.setWorkspace(workspace);
        auto program = std::make_shared<Program>();
        program->Name = "Prog";
        workspace->addChild(program);
        engine.setGlobalInstance("Prog", program);

        auto fakeOwner = std::make_unique<FakePipedProcess>();
        FakePipedProcess* fake = fakeOwner.get();
        fake->autoReply = [](const std::string& request) {
            return request == "ping" ? std::string("pong") : std::string();
        };
        program->attachProcess(std::move(fakeOwner));

        auto denied = std::make_shared<Script>();
        denied->Source = "assert(pcall(function() Prog:Send('x') end) == false) "
                         "assert(pcall(function() Instance.new('Program') end) == false)";
        expect(engine.execute(*denied), "Program methods require EnableIPCAPI; Instance.new is rejected");

        system->EnableIPCAPI = true;
        auto callScript = std::make_shared<Script>();
        callScript->Source = "Prog.Name = Prog:Call('ping')";
        workspace->addChild(callScript);
        engine.execute(*callScript);
        expect(program->Name == "Prog", "Call yields without returning immediately");
        engine.update(0.016f);
        expect(program->Name == "pong", "Call resumes the script with the response");

        auto timeoutScript = std::make_shared<Script>();
        timeoutScript->Source =
            "local ok = pcall(function() return Prog:Call('silent', 0.05) end) "
            "Prog.Name = 'timeout:' .. tostring(ok)";
        workspace->addChild(timeoutScript);
        engine.execute(*timeoutScript);
        std::this_thread::sleep_for(std::chrono::milliseconds(120));
        engine.update(0.016f);
        expect(program->Name == "timeout:false", "Call timeout surfaces as a catchable Luau error");

        fake->exitOnStdinClose = true;
        auto closeScript = std::make_shared<Script>();
        closeScript->Source = "Prog.Name = 'closed:' .. tostring(Prog:Close(1))";
        workspace->addChild(closeScript);
        engine.execute(*closeScript);
        engine.update(0.016f);
        expect(program->Name == "closed:5" && !program->isStarted(),
               "Close yields and returns the exit code");
    }
    return failures == 0 ? 0 : 1;
}

int runAssetRegression() {
    namespace fs = std::filesystem;
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[Asset] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    const auto containsText = [](const std::vector<std::string>& lines, std::string_view text) {
        return std::any_of(lines.begin(), lines.end(), [&](const std::string& line) {
            return line.find(text) != std::string::npos;
        });
    };
    const auto readAll = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const auto writeAll = [](const fs::path& path, const std::string& data) {
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out.write(data.data(), static_cast<std::streamsize>(data.size()));
    };

    const fs::path root = fs::temp_directory_path() / "recubin_asset_regression";
    std::error_code removeError;
    fs::remove_all(root, removeError);
    fs::create_directories(root);

    // --- SHA-256 ---
    expect(Sha256::hex("", 0) ==
               "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855",
           "SHA-256 of the empty input");
    expect(Sha256::hex("abc", 3) ==
               "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
           "SHA-256 of 'abc'");
    {
        const std::string longInput = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        expect(Sha256::hex(longInput.data(), longInput.size()) ==
                   "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1",
               "SHA-256 across a block boundary");
    }

    // --- 論理パス・安全なパス ---
    expect(AssetDependencies::logicalPath("assets/image/x.png") == "image/x.png",
           "logicalPath strips the assets/ prefix");
    expect(AssetDependencies::logicalPath("scripts/a.luau") == "scripts/a.luau",
           "logicalPath keeps other relative paths");
    expect(AssetDependencies::logicalPath("C:/a/b/x.png") == "external/x.png" &&
               AssetDependencies::logicalPath("../x.png") == "external/x.png",
           "absolute and escaping paths become external/<name>");
    expect(AssetContainer::isSafeRelativePath("image/x.png") &&
               !AssetContainer::isSafeRelativePath("../x") &&
               !AssetContainer::isSafeRelativePath("a/../x") &&
               !AssetContainer::isSafeRelativePath("/x") &&
               !AssetContainer::isSafeRelativePath("C:/x") &&
               !AssetContainer::isSafeRelativePath("a//b") &&
               !AssetContainer::isSafeRelativePath(""),
           "isSafeRelativePath rejects absolute, drive and '..' paths");
    expect(AssetDependencies::isExecutablePath("tool.EXE") &&
               AssetDependencies::isExecutablePath("x/y.dll") &&
               !AssetDependencies::isExecutablePath("a.luau"),
           "executable extensions are detected case-insensitively");

    // --- 依存キーとスキーマの乖離検知 ---
    {
        const auto& fileKeys = AssetDependencies::fileKeys();
        bool allCovered = true;
        std::string missing;
        for (const char* className : {"Script", "LocalScript", "ModuleScript", "FileRef", "FontFile",
                                      "TextFile", "Program", "Decal", "Texture", "SurfaceMark",
                                      "ImageLabel", "ImageButton", "MeshCube", "Sound", "Weather",
                                      "Animation", "PostEffect", "Skybox", "AppImage", "Material"}) {
            auto instance = SceneLoader::createInstance(className);
            if (!instance) continue;
            for (const PropertyDesc* desc : PropertyRegistry::collectApplicableSchema(instance.get())) {
                if (!desc || desc->editorWidget != EditorWidget::FilePath) continue;
                const std::string_view key = desc->effYamlKey();
                if (std::find(fileKeys.begin(), fileKeys.end(), key) == fileKeys.end()) {
                    allCovered = false;
                    missing += std::string(className) + "." + std::string(key) + " ";
                }
            }
        }
        expect(allCovered, "every FilePath schema property is covered by AssetDependencies keys " +
                               missing);
    }

    // --- コンテナ round-trip / 構造のみ / 破損検出 ---
    {
        YAML::Node document = YAML::Load(
            "recubin: {type: asset, version: 1}\nAsset:\n  Name: Box\n  Roots:\n"
            "    - {ClassName: Folder, Name: F}\n");
        std::vector<AssetContainer::EmbeddedFile> files(3);
        files[0].source = "a/one.bin"; files[0].file = "one.bin";
        files[0].data = {'1', '2', '3'};
        files[1].source = "dir"; files[1].directory = true; files[1].file = "x.txt";
        files[1].data = {'x'};
        files[2].source = "dir"; files[2].directory = true; files[2].file = "sub/y.txt";
        const std::string path = AssetPath::toStored(root / "container.rcaet");
        expect(static_cast<bool>(AssetContainer::write(path, document, files)), "container writes");

        AssetContainer::Document read;
        const auto readResult = AssetContainer::read(path, read);
        expect(static_cast<bool>(readResult) && read.files.size() == 3 &&
                   read.files[0].data == std::vector<char>({'1', '2', '3'}) &&
                   read.files[1].directory && read.files[1].source == "dir" &&
                   read.files[2].file == "sub/y.txt" && read.files[2].data.empty() &&
                   read.yaml["Asset"]["Name"].as<std::string>() == "Box" && !read.yaml["Embedded"],
               "container round-trips files, directory members and empty files " + readResult.message);

        const std::string bytes = readAll(path);
        expect(bytes.rfind("#rcaet 1 yaml=", 0) == 0, "first line is the #rcaet header comment");

        // 末尾領域は "123x"（y.txtは空）。最後の1バイト(x)を反転する。
        AssetContainer::Document bad;
        std::string flipped = bytes;
        flipped.back() = static_cast<char>(flipped.back() ^ 0x01);
        writeAll(root / "flipped.rcaet", flipped);
        const auto flippedResult = AssetContainer::read(AssetPath::toStored(root / "flipped.rcaet"), bad);
        expect(!flippedResult && flippedResult.message.find("hash mismatch") != std::string::npos,
               "a flipped byte in the blob region is rejected " + flippedResult.message);

        writeAll(root / "truncated.rcaet", bytes.substr(0, bytes.size() - 1));
        expect(!AssetContainer::read(AssetPath::toStored(root / "truncated.rcaet"), bad),
               "a truncated blob region is rejected");

        std::string versionTwo = bytes;
        versionTwo[std::string("#rcaet ").size()] = '2';
        writeAll(root / "v2.rcaet", versionTwo);
        expect(!AssetContainer::read(AssetPath::toStored(root / "v2.rcaet"), bad),
               "an unsupported container version is rejected");

        const std::string sceneYaml = "recubin: {type: scene, version: 0}\nRoot: {}\n";
        writeAll(root / "notasset.rcaet",
                 "#rcaet 1 yaml=" + std::to_string(sceneYaml.size()) + "\n" + sceneYaml);
        expect(!AssetContainer::read(AssetPath::toStored(root / "notasset.rcaet"), bad),
               "a scene document is not accepted as an asset");

        const std::string unsafeYaml =
            "recubin: {type: asset, version: 1}\nAsset: {Name: X, Roots: [{ClassName: Folder, Name: F}]}\n"
            "Embedded:\n  - {Source: a, File: ../evil.txt, Size: 0, "
            "Hash: 'sha256:e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855', Offset: 0}\n";
        writeAll(root / "unsafe.rcaet",
                 "#rcaet 1 yaml=" + std::to_string(unsafeYaml.size()) + "\n" + unsafeYaml);
        const auto unsafeResult = AssetContainer::read(AssetPath::toStored(root / "unsafe.rcaet"), bad);
        expect(!unsafeResult && unsafeResult.message.find("unsafe") != std::string::npos,
               "an embedded path escaping the bundle is rejected " + unsafeResult.message);

        std::vector<AssetContainer::EmbeddedFile> escaping(1);
        escaping[0].source = "a"; escaping[0].file = "../x"; escaping[0].data = {'x'};
        expect(!AssetContainer::write(AssetPath::toStored(root / "escaping.rcaet"), document, escaping),
               "write refuses unsafe logical paths");

        std::vector<AssetContainer::EmbeddedFile> none;
        const std::string plainPath = AssetPath::toStored(root / "plain.rcaet");
        expect(static_cast<bool>(AssetContainer::write(plainPath, document, none)),
               "structure-only container writes");
        YAML::Node whole;
        bool wholeLoads = true;
        try { whole = YAML::LoadFile(plainPath); } catch (...) { wholeLoads = false; }
        expect(wholeLoads && whole["Asset"]["Name"].as<std::string>("") == "Box",
               "a structure-only file is plain YAML as a whole");
    }

    // --- 取り込み先をダイアログが生かし続けない（終了時に解放済みの音声エンジンへ触れるクラッシュの回帰） ---
    {
        auto parent = std::make_shared<Folder>();
        std::weak_ptr<Instance> watcher = parent;
        {
            AssetDialogs dialogs;
            dialogs.requestImport(parent, AssetPath::toStored(root / "does_not_exist.rcaet"));
            parent.reset();
            expect(watcher.expired(), "AssetDialogs does not keep the import parent alive");
        }
    }

    // --- Tool.Handleは書き出しでアセット内のパスになり、別の場所へ取り込んでも解決する ---
    {
        auto toolScene = std::make_shared<System>();
        auto toolWorkspace = std::make_shared<Workspace>();
        toolScene->addChild(toolWorkspace);
        auto deepFolder = std::make_shared<Folder>();
        deepFolder->Name = "Deep";
        toolWorkspace->addChild(deepFolder);
        auto gun = std::make_shared<Tool>("Gun");
        deepFolder->addChild(gun);
        auto gunHandle = std::make_shared<Cube>(Vector3(1, 2, 3), Vector3(1, 1, 1));
        gunHandle->Name = "Handle";
        gun->addChild(gunHandle);
        gun->setHandleReference(gunHandle);
        expect(gun->getHandlePath() == "Deep\\Gun\\Handle", "the source tool stores a Workspace-relative Handle path");

        auto toolClone = std::static_pointer_cast<Tool>(gun->cloneTree());
        expect(toolClone && toolClone->Handle && toolClone->Handle.get() == toolClone->getChild("Handle") &&
                   toolClone->getHandlePath() == "Gun\\Handle",
               "Tool.clone() re-points Handle into the copy and refreshes its path");

        auto toolPlan = AssetExporter::prepare({gun.get()});
        const std::string toolAsset = AssetPath::toStored(root / "tool.rcaet");
        expect(static_cast<bool>(AssetExporter::write(toolPlan, {}, toolAsset)), "a Tool asset exports");
        AssetImporter::Loaded toolLoaded;
        AssetImporter::Imported toolImported;
        expect(static_cast<bool>(AssetImporter::load(toolAsset, toolLoaded)) &&
                   toolLoaded.document.yaml["Asset"]["Roots"][0]["Properties"]["Handle"].as<std::string>("") == "Gun\\Handle",
               "the exported Handle path is relative to the asset root");
        expect(static_cast<bool>(AssetImporter::instantiate(toolLoaded, {}, nullptr, toolImported)) &&
                   toolImported.roots.size() == 1,
               "the Tool asset imports");
        if (toolImported.roots.size() == 1) {
            auto importedTool = std::static_pointer_cast<Tool>(toolImported.roots.front());
            expect(importedTool->Handle && importedTool->Handle.get() == importedTool->getChild("Handle"),
                   "the imported Tool has its Handle resolved");
            // 別の場所（Inventory相当）へ入れて名前が変わっても、Handleが追従する。
            auto inventoryScene = std::make_shared<System>();
            auto inventoryHolder = std::make_shared<Folder>();
            inventoryHolder->Name = "Inventory";
            auto existingTool = std::make_shared<Tool>("Gun");
            inventoryHolder->addChild(existingTool);
            inventoryScene->addChild(inventoryHolder);
            importedTool->Name = "Gun1";
            inventoryHolder->addChild(importedTool);
            expect(importedTool->Handle && importedTool->Handle.get() == importedTool->getChild("Handle") &&
                       importedTool->getHandlePath().find("Gun1") != std::string::npos,
                   "the Handle path follows the Tool to a new location and name");
        }
    }

    // --- Folderがクローンでも書き出しでもFolderのまま残る ---
    {
        auto tree = std::make_shared<Folder>();
        tree->Name = "Outer";
        auto inner = std::make_shared<Folder>();
        inner->Name = "Inner";
        tree->addChild(inner);
        auto cloned = tree->cloneTree();
        expect(cloned && cloned->getClassName() == "Folder" && cloned->getChild("Inner") &&
                   cloned->getChild("Inner")->getClassName() == "Folder",
               "cloning a Folder keeps the Folder class");
        auto folderPlan = AssetExporter::prepare({tree.get()});
        expect(static_cast<bool>(folderPlan) && !containsText(folderPlan.warnings, "Class changed"),
               "exporting nested Folders reports no class change");
        const std::string folderAsset = AssetPath::toStored(root / "folders.rcaet");
        AssetImporter::Loaded folderLoaded;
        AssetImporter::Imported folderImported;
        expect(static_cast<bool>(AssetExporter::write(folderPlan, {}, folderAsset)) &&
                   static_cast<bool>(AssetImporter::load(folderAsset, folderLoaded)) &&
                   static_cast<bool>(AssetImporter::instantiate(folderLoaded, {}, nullptr, folderImported)) &&
                   folderImported.roots.size() == 1,
               "a Folder asset exports and imports");
        if (folderImported.roots.size() == 1) {
            Instance* importedInner = folderImported.roots.front()->getChild("Inner");
            expect(folderImported.roots.front()->getClassName() == "Folder" && importedInner &&
                       importedInner->getClassName() == "Folder",
                   "imported Folders are Folders, not plain Instances");
        }
    }

    // --- シーンからの書き出し ---
    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto materialService = std::make_shared<MaterialService>();
    system->addChild(workspace);
    system->addChild(materialService);
    auto brick = std::static_pointer_cast<MaterialInstance>(SceneLoader::createInstance("Material"));
    brick->Name = "Brick";
    brick->setProperty("Roughness", YAML::Node(0.25f));
    materialService->addChild(brick);

    const fs::path scriptPath = root / "src" / "brain.luau";
    writeAll(scriptPath, "print('brain')\n");
    const std::string scriptStored = AssetPath::toStored(scriptPath);

    auto folder = std::make_shared<Folder>();
    folder->Name = "Stuff";
    workspace->addChild(folder);
    auto robot = std::make_shared<Model>();
    robot->Name = "Robot";
    folder->addChild(robot);
    auto body = std::make_shared<Cube>(Vector3(1, 5, 2), Vector3(2, 2, 2));
    body->Name = "Body";
    auto arm = std::make_shared<Cube>(Vector3(4, 5, 2), Vector3(1, 1, 3));
    arm->Name = "Arm";
    robot->addChild(body);
    robot->addChild(arm);
    body->setProperty("Material", YAML::Node(std::string("MaterialService\\Brick")));
    auto joint = std::make_shared<Weld>(body, arm);
    joint->Name = "Joint";
    robot->addChild(joint);
    robot->setPrimaryCube(body);
    auto outside = std::make_shared<Cube>(Vector3(20, 5, 2), Vector3(1, 1, 1));
    outside->Name = "Outside";
    workspace->addChild(outside);
    auto external = std::make_shared<Weld>(body, outside);
    external->Name = "ExternalJoint";
    robot->addChild(external);
    auto brain = std::make_shared<Script>(scriptStored);
    brain->Name = "Brain";
    robot->addChild(brain);
    expect(body->getMaterialInstance() == brick && static_cast<bool>(joint->getCube0()),
           "test scene is wired (material, weld)");

    const Vector3 bodyLocal = body->getPosition();
    auto plan = AssetExporter::prepare({robot.get()});
    expect(static_cast<bool>(plan) && plan.defaultName == "Robot" && plan.rootCount == 1,
           "prepare builds a plan for one root");
    expect(plan.materialNames == std::vector<std::string>({"Brick"}),
           "the referenced Material is bundled");
    expect(containsText(plan.warnings, "External reference cleared"),
           "references leaving the subtree are reported");
    expect(external->getCube1() == outside && external->getCube0() == body,
           "prepare leaves the live scene untouched");
    const auto scriptDependency = std::find_if(
        plan.dependencies.begin(), plan.dependencies.end(),
        [&](const AssetDependencies::Dependency& d) { return d.source == scriptStored; });
    expect(scriptDependency != plan.dependencies.end() && scriptDependency->exists &&
               scriptDependency->absolute && !scriptDependency->executable &&
               scriptDependency->size == 15,
           "the script is listed as an existing absolute file dependency");
    expect(AssetExporter::prepare({workspace.get(), system.get(), materialService.get()}).rootCount == 0,
           "services cannot be exported");

    AssetExporter::Options structureOnly;
    const std::string structurePath = AssetPath::toStored(root / "robot_structure.rcaet");
    expect(static_cast<bool>(AssetExporter::write(plan, structureOnly, structurePath)),
           "structure-only export writes");
    AssetExporter::Options embedAll;
    embedAll.embedSources = {scriptStored};
    const std::string embeddedPath = AssetPath::toStored(root / "robot_embedded.rcaet");
    expect(static_cast<bool>(AssetExporter::write(plan, embedAll, embeddedPath)),
           "export with an embedded script writes");
    expect(readAll(root / "robot_embedded.rcaet").size() > readAll(root / "robot_structure.rcaet").size(),
           "the embedded export carries the script bytes");

    // --- 取り込み ---
    auto system2 = std::make_shared<System>();
    auto workspace2 = std::make_shared<Workspace>();
    auto materialService2 = std::make_shared<MaterialService>();
    system2->addChild(workspace2);
    system2->addChild(materialService2);

    AssetImporter::Options importOptions;
    importOptions.extractRoot = AssetPath::toStored(root / "imported");

    AssetImporter::Loaded loaded;
    expect(static_cast<bool>(AssetImporter::load(embeddedPath, loaded)) && loaded.name == "Robot" &&
               loaded.executables.empty(),
           "load reads the embedded asset");
    AssetImporter::Imported first;
    const auto firstResult = AssetImporter::instantiate(loaded, importOptions, materialService2.get(), first);
    expect(static_cast<bool>(firstResult) && first.roots.size() == 1 && first.materialsToAdd.size() == 1,
           "instantiate builds the roots and one new Material " + firstResult.message);
    if (first.roots.size() == 1) {
        for (const auto& material : first.materialsToAdd) materialService2->addChild(material);
        workspace2->addChild(first.roots.front());
        auto* importedRobot = static_cast<Model*>(first.roots.front().get());
        auto* importedBody = static_cast<BaseCube*>(importedRobot->getChild("Body"));
        auto* importedArm = static_cast<BaseCube*>(importedRobot->getChild("Arm"));
        auto* importedJoint = static_cast<Weld*>(importedRobot->getChild("Joint"));
        auto* importedExternal = static_cast<Weld*>(importedRobot->getChild("ExternalJoint"));
        auto* importedScript = static_cast<Script*>(importedRobot->getChild("Brain"));
        expect(importedBody && importedArm && importedJoint && importedExternal && importedScript,
               "the whole subtree is imported");
        if (importedBody && importedArm && importedJoint && importedExternal && importedScript) {
            expect(std::abs(importedBody->getPosition().x - bodyLocal.x) < 1.0e-4f &&
                       std::abs(importedBody->getPosition().y - bodyLocal.y) < 1.0e-4f,
                   "local CFrames are preserved");
            expect(importedJoint->getCube0().get() == importedBody &&
                       importedJoint->getCube1().get() == importedArm,
                   "constraint references resolve inside the imported subtree");
            expect(importedRobot->getPrimaryCube() == importedBody,
                   "Model.PrimaryCube resolves to the imported cube");
            expect(!importedExternal->getCube1() && importedExternal->getCube0().get() == importedBody,
                   "the reference that left the subtree stays cleared");
            const auto material = importedBody->getMaterialInstance();
            expect(material && material->Name == "Brick" &&
                       material->Parent.lock() == materialService2 &&
                       std::abs(material->Roughness - 0.25f) < 1.0e-5f,
                   "the bundled Material is added to MaterialService and referenced");
            const fs::path extracted = AssetPath::fromStored(importedScript->Path);
            expect(importedScript->Path.find("imported/Robot/") != std::string::npos &&
                       readAll(extracted) == "print('brain')\n",
                   "the embedded script is extracted and the path rewritten");
            expect(importedScript->Source.find("brain") != std::string::npos,
                   "the extracted script loads its source");
        }
    }

    // 2回目: 名前が衝突しても内部参照が自分のサブツリーへ向き、Material・ファイルは再利用される。
    AssetImporter::Imported second;
    const auto secondResult = AssetImporter::instantiate(loaded, importOptions, materialService2.get(), second);
    expect(static_cast<bool>(secondResult) && second.roots.size() == 1 && second.materialsToAdd.empty(),
           "a second import reuses the existing Material");
    if (second.roots.size() == 1) {
        workspace2->addChild(second.roots.front());
        auto* importedRobot = static_cast<Model*>(second.roots.front().get());
        auto* importedBody = static_cast<BaseCube*>(importedRobot->getChild("Body"));
        auto* importedJoint = static_cast<Weld*>(importedRobot->getChild("Joint"));
        auto* importedScript = static_cast<Script*>(importedRobot->getChild("Brain"));
        expect(importedRobot->Name != "Robot", "the colliding root is renamed on attach");
        expect(importedBody && importedJoint && importedScript,
               "the second import contains the subtree");
        if (importedBody && importedJoint && importedScript) {
            expect(importedJoint->getCube0().get() == importedBody &&
                       importedRobot->getPrimaryCube() == importedBody,
                   "references point into the renamed subtree");
            const auto material = importedBody->getMaterialInstance();
            expect(material && material->Parent.lock() == materialService2 &&
                       material == materialService2->children["Brick"],
                   "the cube references the pre-existing Material");
            expect(importedScript->Path.find("_1") == std::string::npos,
                   "identical files are reused instead of duplicated");
        }
    }

    // 内容の違うファイルが既にあれば、上書きせず別名で展開する。
    {
        const fs::path occupied = root / "imported" / "Robot" / "external" / "brain.luau";
        writeAll(occupied, "print('someone else')\n");
        AssetImporter::Imported third;
        const auto thirdResult = AssetImporter::instantiate(loaded, importOptions, materialService2.get(), third);
        expect(static_cast<bool>(thirdResult) && third.roots.size() == 1, "third import succeeds");
        if (third.roots.size() == 1) {
            auto* importedScript = static_cast<Script*>(third.roots.front()->getChild("Brain"));
            expect(readAll(occupied) == "print('someone else')\n",
                   "an existing different file is never overwritten");
            expect(importedScript && importedScript->Path.find("brain_1.luau") != std::string::npos &&
                       readAll(AssetPath::fromStored(importedScript->Path)) == "print('brain')\n",
                   "a conflicting file gets a numbered name");
        }
    }

    // 構造のみのアセットは元のパスを保ったまま取り込める。
    {
        AssetImporter::Loaded structure;
        AssetImporter::Imported imported;
        expect(static_cast<bool>(AssetImporter::load(structurePath, structure)) &&
                   static_cast<bool>(AssetImporter::instantiate(structure, importOptions,
                                                                materialService2.get(), imported)) &&
                   imported.roots.size() == 1,
               "a structure-only asset imports");
        if (imported.roots.size() == 1) {
            auto* importedScript = static_cast<Script*>(imported.roots.front()->getChild("Brain"));
            expect(importedScript && importedScript->Path == scriptStored,
                   "a structure-only import keeps the original dependency path");
        }
    }

    // --- Loadedを再利用・コピーしても、保持している別の読み込み結果が壊れない ---
    // （YAML::Nodeの代入は共有実体の中身を書き換えるため、代入でLoadedを入れ替えると
    //   コピー元のRootsまで消えて「Asset has no importable roots」になった回帰）
    {
        AssetImporter::Loaded reused;
        expect(static_cast<bool>(AssetImporter::load(embeddedPath, reused)), "load into a fresh Loaded");
        AssetImporter::Loaded kept = reused;  // ノードを共有するコピー
        const std::string otherPath = AssetPath::toStored(root / "other.rcaet");
        auto otherFolder = std::make_shared<Folder>();
        otherFolder->Name = "Other";
        const auto otherPlan = AssetExporter::prepare({otherFolder.get()});
        expect(static_cast<bool>(AssetExporter::write(otherPlan, {}, otherPath)), "second asset writes");
        expect(static_cast<bool>(AssetImporter::load(otherPath, reused)) && reused.name == "Other",
               "load can reuse an existing Loaded");
        AssetImporter::Imported fromKept;
        const auto keptResult = AssetImporter::instantiate(kept, importOptions, materialService2.get(), fromKept);
        expect(static_cast<bool>(keptResult) && fromKept.roots.size() == 1 &&
                   fromKept.roots.front()->getClassName() == "Model",
               "a copy made before reuse still imports its own roots " + keptResult.message);
    }

    // --- 実行形式: 既定では展開せず参照を空にし、許可すれば展開する ---
    {
        const fs::path exePath = root / "bin" / "helper.exe";
        writeAll(exePath, "MZ-not-really-an-exe");
        auto program = SceneLoader::createInstance("Program");
        expect(program != nullptr, "Program can be created");
        if (program) {
            program->Name = "Helper";
            program->setProperty("ContentPath", YAML::Node(AssetPath::toStored(exePath)));
            auto programPlan = AssetExporter::prepare({program.get()});
            expect(static_cast<bool>(programPlan) && programPlan.dependencies.size() == 1 &&
                       programPlan.dependencies.front().executable,
                   "Program is exportable and its exe is flagged as executable");
            AssetExporter::Options embedExe;
            embedExe.embedSources = {AssetPath::toStored(exePath)};
            const std::string exeAsset = AssetPath::toStored(root / "program.rcaet");
            expect(static_cast<bool>(AssetExporter::write(programPlan, embedExe, exeAsset)),
                   "an executable can be embedded when explicitly chosen");
            AssetImporter::Loaded exeLoaded;
            expect(static_cast<bool>(AssetImporter::load(exeAsset, exeLoaded)) &&
                       exeLoaded.executables.size() == 1 &&
                       exeLoaded.executables.front().file.find("helper.exe") != std::string::npos,
                   "load lists embedded executables for confirmation");

            AssetImporter::Options excluded = importOptions;
            excluded.extractRoot = AssetPath::toStored(root / "imported_excluded");
            AssetImporter::Imported skipped;
            expect(static_cast<bool>(AssetImporter::instantiate(exeLoaded, excluded, nullptr, skipped)) &&
                       skipped.roots.size() == 1,
                   "importing without allowing executables succeeds");
            if (skipped.roots.size() == 1) {
                auto* importedProgram = static_cast<Program*>(skipped.roots.front().get());
                expect(importedProgram->Path.empty() &&
                           !fs::exists(root / "imported_excluded" / "Helper"),
                       "the executable is not extracted and the reference is emptied");
            }
            AssetImporter::Options allowed = importOptions;
            allowed.extractRoot = AssetPath::toStored(root / "imported_allowed");
            allowed.allowExecutables = true;
            AssetImporter::Imported extracted;
            expect(static_cast<bool>(AssetImporter::instantiate(exeLoaded, allowed, nullptr, extracted)) &&
                       extracted.roots.size() == 1,
                   "importing with executables allowed succeeds");
            if (extracted.roots.size() == 1) {
                auto* importedProgram = static_cast<Program*>(extracted.roots.front().get());
                expect(!importedProgram->Path.empty() &&
                           readAll(AssetPath::fromStored(importedProgram->Path)) == "MZ-not-really-an-exe" &&
                           containsText(extracted.warnings, "Executable extracted"),
                       "the executable is extracted with a warning");
            }
        }
    }

    // --- ディレクトリ依存（Terrain.DataPathと同じキー）の埋め込み ---
    {
        const fs::path dataDir = root / "terrain_data";
        writeAll(dataDir / "r_0_0.yaml", "chunk: 0\n");
        writeAll(dataDir / "sub" / "r_1_0.yaml", "chunk: 1\n");
        writeAll(dataDir / ".autosave" / "recovery.yaml", "must not be bundled\n");
        const std::string dataStored = AssetPath::toStored(dataDir);
        AssetExporter::Plan plan2;
        plan2.rootCount = 1;
        plan2.defaultName = "DirAsset";
        plan2.document = YAML::Load(
            "recubin: {type: asset, version: 1}\nAsset:\n  Name: DirAsset\n  Roots:\n"
            "    - ClassName: Folder\n      Name: F\n      Properties:\n        DataPath: \"" +
            dataStored + "\"\n");
        AssetDependencies::collect(plan2.document["Asset"], plan2.dependencies);
        expect(plan2.dependencies.size() == 1 && plan2.dependencies.front().directory &&
                   plan2.dependencies.front().exists && plan2.dependencies.front().size > 0,
               "DataPath is collected as a directory dependency");
        AssetExporter::Options options;
        options.embedSources = {dataStored};
        const std::string dirAsset = AssetPath::toStored(root / "dir.rcaet");
        expect(static_cast<bool>(AssetExporter::write(plan2, options, dirAsset)),
               "a directory dependency can be embedded");
        AssetContainer::Document read;
        expect(static_cast<bool>(AssetContainer::read(dirAsset, read)) && read.files.size() == 2 &&
                   std::all_of(read.files.begin(), read.files.end(),
                               [](const auto& f) {
                                   return f.directory && f.file.find(".autosave") == std::string::npos;
                               }),
               "the directory is stored per file and skips .autosave");
        AssetImporter::Loaded dirLoaded;
        AssetImporter::Imported dirImported;
        AssetImporter::Options dirOptions = importOptions;
        dirOptions.extractRoot = AssetPath::toStored(root / "imported_dir");
        expect(static_cast<bool>(AssetImporter::load(dirAsset, dirLoaded)) &&
                   static_cast<bool>(AssetImporter::instantiate(dirLoaded, dirOptions, nullptr, dirImported)),
               "the directory asset imports");
        const fs::path extractedDir = root / "imported_dir" / "DirAsset" / "external" / "terrain_data";
        expect(readAll(extractedDir / "r_0_0.yaml") == "chunk: 0\n" &&
                   readAll(extractedDir / "sub" / "r_1_0.yaml") == "chunk: 1\n" &&
                   !fs::exists(extractedDir / ".autosave"),
               "directory members are extracted under the asset folder");
    }

    fs::remove_all(root, removeError);
    return failures == 0 ? 0 : 1;
}

int runProcessPackagerRegression() {
    namespace fs = std::filesystem;
    const fs::path repo = fs::current_path();
    const fs::path root = fs::temp_directory_path() / "recubin_process_packager_regression";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "assets/process", ec);
    fs::create_directories(root / "assets/scripts", ec);
    fs::create_directories(root / "assets/fonts", ec);
    for (const char* font : {"MPLUS1p-Regular.ttf", "DotGothic16-Regular.ttf", "fa-solid-900.ttf"}) {
        fs::copy_file(repo / "assets/fonts" / font, root / "assets/fonts" / font,
                      fs::copy_options::overwrite_existing, ec);
    }
    ec.clear();
    std::ofstream(root / "assets/process/source.cpp") << "void start() {}\n";
    std::ofstream(root / "assets/process/runtime.dll", std::ios::binary) << "dll";
    std::ofstream(root / "assets/scripts/child.luau") << "print('child')\n";
    const auto scene = root / "scene.yaml";
    std::ofstream(scene) <<
        "recubin:\n  type: scene\n  version: 0\nRoot:\n  ClassName: System\n"
        "  Name: System\n  Children:\n    - ClassName: Process\n"
        "      Name: P\n      Properties:\n        ContentPath: assets/process/source.cpp\n"
        "        DllPath: assets/process/runtime.dll\n      Children:\n"
        "        - ClassName: Script\n          Name: ProcessChild\n          Properties:\n"
        "            ContentPath: assets/scripts/child.luau\n";
    const auto oldCwd = fs::current_path();
    fs::current_path(root, ec);
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ProcessPackager] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    Packager::Config config;
    config.gameName = "ProcessPackage";
    config.outputDir = (root / "out").string();
    config.scenePath = scene.filename().generic_string();
#ifdef _WIN32
    config.engineExePath = (repo / "build/windows/x64/release/Recubin.exe").string();
#else
    config.engineExePath = (repo / "build/Recubin").string();
#endif
    bool packaged = false;
    try {
        packaged = Packager::package(config, [](const std::string& message) {
            std::cout << "[ProcessPackager] " << message << '\n';
        });
    } catch (const std::exception& exception) {
        std::cerr << "[ProcessPackager] exception: " << exception.what() << '\n';
    }
#if !RCBN_ENABLE_PROCESS
    expect(!packaged, "packaging a Process scene is refused while the feature gate is off");
    fs::current_path(oldCwd, ec);
    fs::remove_all(root, ec);
    return failures == 0 ? 0 : 1;
#else
    const fs::path packageRoot = root / "out" / "ProcessPackage";
    const std::string packagedScene = FileLoader::readText(
        fs::relative(packageRoot / "assets/scenes/ProcessPackage.rcbn", root).generic_string());
    expect(packaged && !fs::exists(packageRoot / "assets/process/source.cpp") &&
               fs::exists(packageRoot / "assets/process/runtime.dll") &&
               packagedScene.find("assets/process/runtime.dll") != std::string::npos &&
               fs::exists(packageRoot / "assets/scripts/child.luauc") &&
               packagedScene.find("assets/scripts/child.luauc") != std::string::npos,
           "Process source is omitted while DLL and child Script are packaged");
    auto failureScene = [&](const char* name, const char* dll) {
        const fs::path path = root / (std::string(name) + ".yaml");
        std::ofstream out(path);
        out << "recubin:\n  type: scene\n  version: 0\nRoot:\n  ClassName: System\n"
               "  Children:\n    - ClassName: Process\n      Properties:\n        Enabled: true\n"
            << "        DllPath: " << dll << "\n";
        return path;
    };
    for (const auto& [name, dll] : {std::pair{"ProcessEmpty", "''"},
                                    std::pair{"ProcessMissing", "assets/process/no.dll"}}) {
        Packager::Config invalid = config;
        invalid.gameName = name;
        invalid.scenePath = failureScene(name, dll).filename().generic_string();
        expect(!Packager::package(invalid, [](const std::string&) {}),
               "enabled Process with empty or missing DLL is rejected");
    }
    fs::current_path(oldCwd, ec);
    fs::remove_all(root, ec);
    return failures == 0 ? 0 : 1;
#endif
}

int runProcessRegression() {
    namespace fs = std::filesystem;
    int failures = 0;
    const auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[Process] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

#if !RCBN_ENABLE_PROCESS
    expect(!SceneLoader::createInstance("Process"),
           "Process factory is closed while the feature gate is off");
    expect(PhysicalFileInstanceRegistry::find("Process") == nullptr,
           "Process is not registered while the feature gate is off");
    const auto scenePath = std::filesystem::temp_directory_path() /
        ("recubin_process_gate_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
    {
        std::ofstream scene(scenePath);
        scene << "recubin:\n  type: scene\n  version: 0\nRoot:\n  ClassName: System\n"
                 "  Name: System\n  Children:\n    - ClassName: Workspace\n"
                 "      Name: Workspace\n      Children:\n        - ClassName: Process\n"
                 "          Name: NativeProcess\n";
    }
    auto loaded = SceneLoader::loadScene(scenePath.string());
    expect(loaded && loaded->getChildByPath("Workspace\\NativeProcess") == nullptr,
           "loading a Process instance skips it while the feature gate is off");
    std::error_code error;
    std::filesystem::remove(scenePath, error);
    return failures == 0 ? 0 : 1;
#else
    expect(ProcessBuilder::compilerKindForPath("C:/toolchains/cl.exe") ==
               ProcessBuilder::CompilerKind::Msvc &&
           ProcessBuilder::compilerKindForPath("C:/toolchains/clang-cl.exe") ==
               ProcessBuilder::CompilerKind::ClangCl &&
           ProcessBuilder::compilerKindForPath("C:/toolchains/g++.exe") ==
               ProcessBuilder::CompilerKind::Gnu &&
           ProcessBuilder::compilerKindForPath("C:/toolchains/gcc.exe") ==
               ProcessBuilder::CompilerKind::Gnu &&
           !ProcessBuilder::compilerKindForPath("C:/toolchains/not-a-compiler.exe"),
           "Process recognizes supported compiler selections");

    auto process = std::make_shared<Process>();
    process->Name = "NativeProcess";
    YAML::Node sourcePath;
    sourcePath = "native\\process.cpp";
    process->setProperty("ContentPath", sourcePath);
    YAML::Node dllPath;
    dllPath = "native\\process.dll";
    process->setProperty("DllPath", dllPath);
    process->Enabled = false;
    expect(process->Path == "native/process.cpp" && process->DllPath == "native/process.dll",
           "Process normalizes source and DLL paths");

    auto clone = std::dynamic_pointer_cast<Process>(process->clone());
    expect(clone && clone->Path == process->Path && clone->DllPath == process->DllPath &&
               clone->Enabled == process->Enabled,
           "Process clone preserves persistent configuration");

    auto root = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    root->addChild(workspace);
    workspace->addChild(process);
    ProcessInstanceBridge bridge(root);
    const auto callbacks = bridge.callbacks();
    RCBNProcessInstanceHandle systemHandle{};
    RCBNProcessInstanceHandle workspaceHandle{};
    RCBNProcessInstanceHandle processHandle{};
    expect(callbacks.getSystem(callbacks.userdata, &systemHandle) &&
               callbacks.findChild(callbacks.userdata, systemHandle, "Workspace", &workspaceHandle) &&
               callbacks.findChild(callbacks.userdata, workspaceHandle, "NativeProcess", &processHandle),
           "Process bridge resolves System, Workspace, and Process handles");
    RCBNProcessInstanceHandle parentHandle{};
    expect(callbacks.getParent(callbacks.userdata, processHandle, &parentHandle) &&
               parentHandle.id == workspaceHandle.id && parentHandle.generation == workspaceHandle.generation,
           "Process bridge resolves the current parent");
    expect(!callbacks.getParent(callbacks.userdata, systemHandle, &parentHandle),
           "Process bridge reports no parent for the root");
    expect(callbacks.isInstanceOf(callbacks.userdata, processHandle, "Process") &&
               !callbacks.isInstanceOf(callbacks.userdata, processHandle, "Cube"),
           "Process bridge enforces safe exact/derived type checks");
    std::size_t requiredName = 0;
    expect(callbacks.getName(callbacks.userdata, processHandle, nullptr, 0, &requiredName) &&
               requiredName == std::string("NativeProcess").size(),
           "Process bridge reports instance name length");
    std::vector<char> nameBuffer(requiredName + 1, '\0');
    expect(callbacks.getName(callbacks.userdata, processHandle, nameBuffer.data(),
                             nameBuffer.size(), &requiredName) &&
               std::string(nameBuffer.data()) == "NativeProcess",
           "Process bridge reads instance name");
    expect(callbacks.setName(callbacks.userdata, processHandle, "RenamedProcess") &&
               process->Name == "RenamedProcess",
           "Process bridge changes instance name");
    RCBNProcessInstanceHandle cubeHandle{};
    expect(callbacks.createInstance(callbacks.userdata, "Cube", &cubeHandle),
           "Process bridge creates an unattached Instance");
    expect(!callbacks.setParent(callbacks.userdata, cubeHandle, cubeHandle) &&
               callbacks.isInstanceValid(callbacks.userdata, cubeHandle),
           "rejected parent preserves unattached Instance ownership");
    expect(
               callbacks.setParent(callbacks.userdata, cubeHandle, workspaceHandle) &&
               workspace->getChild("Cube") != nullptr,
           "Process bridge creates an Instance and sets its parent");
    const auto scenePath = std::filesystem::temp_directory_path() /
        ("recubin_process_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
    const bool saved = SceneLoader::saveSceneResult(root.get(), scenePath.string());
    auto loaded = SceneLoader::loadScene(scenePath.string());
    auto loadedNode = loaded ? loaded->getChildByPath("Workspace\\RenamedProcess") : nullptr;
    auto loadedProcess = loadedNode ? dynamic_cast<Process*>(loadedNode) : nullptr;
    const std::string expectedProcessPath =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        AssetPath::toStored(std::filesystem::absolute(process->Path).lexically_normal());
#else
        process->Path;
#endif
    const std::string expectedProcessDllPath =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        AssetPath::toStored(std::filesystem::absolute(process->DllPath).lexically_normal());
#else
        process->DllPath;
#endif
    expect(saved && loadedProcess && loadedProcess->Path == expectedProcessPath &&
               loadedProcess->DllPath == expectedProcessDllPath && !loadedProcess->Enabled,
           "Process YAML save/load preserves source, DLL, and Enabled");

    YAML::Node document = YAML::Load(FileLoader::readText(scenePath.string()));
    std::vector<AssetDependencies::Dependency> dependencies;
    AssetDependencies::collect(document, dependencies,
                                scenePath.parent_path());
    const auto hasDependency = [&](const std::string& source) {
        return std::any_of(dependencies.begin(), dependencies.end(),
            [&](const AssetDependencies::Dependency& dependency) {
                return dependency.source == source;
            });
    };
    expect(hasDependency(expectedProcessPath) && hasDependency(expectedProcessDllPath),
           "AssetDependencies includes Process source and DLL for editor operations");

    std::error_code error;
    std::filesystem::remove(scenePath, error);
    expect(!error, "temporary Process scene is removed");

    const auto probe = fs::absolute("build/windows/x64/release/RecubinProcessWatchdogProbe.exe");
    const auto heartbeatLog = fs::temp_directory_path() / "recubin_process_watchdog_heartbeat.log";
    const auto timeoutLog = fs::temp_directory_path() / "recubin_process_watchdog_timeout.log";
    if (fs::is_regular_file(probe)) {
        const int heartbeatExit = PackageIntegrity::runProcess(probe.parent_path(),
            "\"" + probe.filename().string() + "\" --heartbeat", heartbeatLog);
        expect(heartbeatExit == 0, "watchdog heartbeat probe exits normally");
        const int timeoutExit = PackageIntegrity::runProcess(probe.parent_path(),
            "\"" + probe.filename().string() + "\" --timeout", timeoutLog);
        expect(timeoutExit != 0, "watchdog timeout probe terminates the child process");
    } else {
        expect(false, "watchdog probe executable is available");
    }
    fs::remove(heartbeatLog, error);
    fs::remove(timeoutLog, error);

    const auto runtimeProbe = fs::absolute("build/windows/x64/release/RecubinProcessRuntimeProbe.exe");
    const auto waitFixture = fs::absolute("build/windows/x64/release/RecubinProcessWaitFixture.dll");
    const auto infiniteFixture = fs::absolute("build/windows/x64/release/RecubinProcessInfiniteFixture.dll");
    const auto waitSource = fs::absolute("scripts/ProcessWaitFixture.cpp");
    const auto infiniteSource = fs::absolute("app/src/ProcessInfiniteFixture.cpp");
    const auto runtimeLog = fs::temp_directory_path() / "recubin_process_runtime_probe.log";
    if (fs::is_regular_file(runtimeProbe) && fs::is_regular_file(waitFixture) &&
        fs::is_regular_file(infiniteFixture)) {
        const std::string probeExe = runtimeProbe.string();
        expect(PackageIntegrity::runProcess(fs::current_path(),
            "\"" + probeExe + "\" --handler \"" + waitFixture.string() + "\"", runtimeLog) == 0,
            "ProcessHandler loads wait fixture and stops it");
        expect(PackageIntegrity::runProcess(fs::current_path(),
            "\"" + probeExe + "\" --handler-two \"" + waitFixture.string() + "\"", runtimeLog) == 0,
            "ProcessHandler runs two instances from the same DLL");
        expect(PackageIntegrity::runProcess(fs::current_path(),
            "\"" + probeExe + "\" --manager \"" + waitFixture.string() +
            "\" \"" + waitSource.string() + "\"", runtimeLog) == 0,
            "ProcessRuntimeManager builds and runs wait fixture");
        expect(PackageIntegrity::runProcess(fs::current_path(),
            "\"" + probeExe + "\" --manager-infinite \"" + infiniteFixture.string() +
            "\" \"" + infiniteSource.string() + "\"", runtimeLog) != 0,
            "ProcessRuntimeManager watchdog terminates infinite fixture");
    } else {
        expect(false, "Process runtime fixture binaries are available");
    }
    fs::remove(runtimeLog, error);
    return failures == 0 ? 0 : 1;
#endif
}
