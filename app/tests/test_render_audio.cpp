#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runMeshCubeFallbackRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[MeshCubeFallback] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    const std::string missingPath =
        "assets/models/__recubin_missing_mesh_fallback__.glb";
    auto mesh = std::make_shared<MeshCube>(
        Vector3(1, 2, 3), Vector3(4, 5, 6));
    const bool loaded = mesh->loadFromGLB(missingPath);
    expect(!loaded && mesh->MeshFile == missingPath &&
               mesh->isUsingFallback() && mesh->hasGeometry() &&
               mesh->cpuIndices().size() == 36,
           "missing GLB preserves its path and activates box fallback geometry");

    const auto vertices = mesh->getConvexVertices();
    bool unitCorners = vertices.size() == 8;
    for (const Vector3& vertex : vertices) {
        unitCorners = unitCorners && near(std::abs(vertex.x), 0.5f) &&
            near(std::abs(vertex.y), 0.5f) &&
            near(std::abs(vertex.z), 0.5f);
    }
    expect(unitCorners,
           "fallback physics hull contains the eight unit-box corners");

    auto clone = std::dynamic_pointer_cast<MeshCube>(mesh->clone());
    expect(clone && clone->MeshFile == missingPath &&
               clone->isUsingFallback() && clone->hasGeometry() &&
               clone->cpuIndices().size() == 36 &&
               clone->getConvexVertices().size() == 8,
           "clone preserves fallback state without discarding the requested path");

    auto empty = std::make_shared<MeshCube>(Vector3{}, Vector3(1, 1, 1));
    expect(!empty->loadFromGLB("") && empty->MeshFile.empty() &&
               !empty->isUsingFallback() && !empty->hasGeometry() &&
               empty->cpuIndices().empty() &&
               empty->getConvexVertices().empty(),
           "empty mesh request remains an explicit no-model state");

    std::cout << "[MeshCubeFallback] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runShadowModeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[ShadowMode] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto cube = std::make_shared<Cube>(Vector3{}, Vector3(1, 1, 1));
    expect(cube->ShadowMode == ShadowMode::Normal, "default mode is Normal");
    cube->Color.a = 0.0f;
    cube->CastShadow = true;
    for (const auto mode : {ShadowMode::Always, ShadowMode::Never, ShadowMode::Normal}) {
        cube->ShadowMode = mode;
        expect(cube->shouldCastShadow(false) == (mode == ShadowMode::Always),
               "transparent cube follows each ShadowMode");
        cube->Color.a = 1.0f;
        expect(cube->shouldCastShadow(false) == (mode != ShadowMode::Never),
               "opaque cube follows each ShadowMode");
        cube->Color.a = 0.0f;
    }
    cube->ShadowMode = ShadowMode::Always;
    cube->CastShadow = false;
    expect(!cube->shouldCastShadow(false), "CastShadow false overrides Always");
    cube->CastShadow = true;
    cube->setProperty("ShadowMode", YAML::Node("Always"));
    expect(cube->ShadowMode == ShadowMode::Always, "YAML setter accepts Always");
    cube->setProperty("ShadowMode", YAML::Node("Never"));
    expect(cube->ShadowMode == ShadowMode::Never, "YAML setter accepts Never");
    cube->setProperty("ShadowMode", YAML::Node("unknown"));
    expect(cube->ShadowMode == ShadowMode::Normal, "unknown YAML mode falls back to Normal");
    cube->CastShadow = false;
    cube->ShadowMode = ShadowMode::Always;
    auto clone = std::dynamic_pointer_cast<BaseCube>(cube->clone());
    expect(clone && clone->ShadowMode == ShadowMode::Always && !clone->CastShadow,
           "clone preserves ShadowMode and CastShadow");
    auto mesh = std::make_shared<MeshCube>(Vector3{}, Vector3(1, 1, 1));
    mesh->loadFromGLB("assets/models/__recubin_missing_shadow_mode__.glb");
    mesh->Color.a = 0.0f;
    mesh->ShadowMode = ShadowMode::Normal;
    expect(mesh->isUsingFallback() && mesh->shouldCastShadow(mesh->isUsingFallback()),
           "missing MeshCube fallback casts a Normal shadow");
    const auto path = std::filesystem::temp_directory_path() / "recubin_shadow_mode_regression.yaml";
    cube->CastShadow = true;
    cube->ShadowMode = ShadowMode::Always;
    cube->Name = "ShadowModeCube";
    auto saveRoot = std::make_shared<Instance>("ShadowModeSaveRoot");
    saveRoot->addChild(cube);
    SceneLoader::saveScene(saveRoot.get(), path.string());
    auto loadedRoot = SceneLoader::loadScene(path.string());
    Instance* loadedChild = loadedRoot ? loadedRoot->getChild("ShadowModeCube") : nullptr;
    auto loaded = loadedChild
        ? std::dynamic_pointer_cast<BaseCube>(loadedChild->shared_from_this())
        : nullptr;
    expect(loaded && loaded->ShadowMode == ShadowMode::Always,
           "Scene YAML round-trip preserves ShadowMode");
    std::ifstream saved(path);
    std::string yaml((std::istreambuf_iterator<char>(saved)), std::istreambuf_iterator<char>());
    const std::string key = "ShadowMode: Always\n";
    const std::size_t keyPos = yaml.find(key);
    expect(keyPos != std::string::npos, "Scene YAML writes ShadowMode");
    if (keyPos != std::string::npos) {
        const std::size_t lineStart = yaml.rfind('\n', keyPos);
        const std::size_t lineEnd = yaml.find('\n', keyPos);
        const std::size_t eraseStart = lineStart == std::string::npos ? 0 : lineStart + 1;
        const std::size_t eraseEnd = lineEnd == std::string::npos ? yaml.size() : lineEnd + 1;
        yaml.erase(eraseStart, eraseEnd - eraseStart);
        std::ofstream legacy(path, std::ios::trunc);
        legacy << yaml;
        legacy.close();
        auto legacyRoot = SceneLoader::loadScene(path.string());
        Instance* legacyChild = legacyRoot ? legacyRoot->getChild("ShadowModeCube") : nullptr;
        auto legacyLoaded = legacyChild
            ? std::dynamic_pointer_cast<BaseCube>(legacyChild->shared_from_this())
            : nullptr;
        expect(legacyLoaded && legacyLoaded->ShadowMode == ShadowMode::Normal,
               "legacy YAML without ShadowMode defaults to Normal");
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
    std::cout << "[ShadowMode] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

float estimateFrequency(const std::vector<float>& samples, std::uint32_t sampleRate) {
    if (samples.size() < 4) return 0.0f;
    const std::size_t begin = samples.size() / 4;
    const std::size_t end = samples.size() * 3 / 4;
    std::size_t crossings = 0;
    for (std::size_t i = begin + 1; i < end; ++i) {
        if (samples[i - 1] <= 0.0f && samples[i] > 0.0f) ++crossings;
    }
    const double seconds = static_cast<double>(end - begin) / sampleRate;
    return seconds > 0.0 ? static_cast<float>(crossings / seconds) : 0.0f;
}

int runSoundStretchRegression() {
    constexpr std::uint32_t sampleRate = 48000;
    constexpr float frequency = 440.0f;
    constexpr std::size_t inputFrames = sampleRate * 2;
    constexpr double pi = 3.14159265358979323846;

    std::vector<float> input(inputFrames);
    for (std::size_t frame = 0; frame < inputFrames; ++frame) {
        input[frame] = std::sin(
            static_cast<float>(2.0 * pi * frequency * frame / sampleRate));
    }

    int failures = 0;
    auto expect = [&](bool condition, const char* name) {
        std::cout << "[SoundStretchRegression] "
                  << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };
    CommandHistory liveEditHistory;
    bool liveEditNotified = false;
    liveEditHistory.setOnChange([&liveEditNotified] { liveEditNotified = true; });
    liveEditHistory.notifyChanged();
    expect(liveEditNotified && !liveEditHistory.canUndo(),
           "ライブ編集通知はdirtyを中継してUndo履歴を増やさない");

    AudioService spatialAudio;
    auto spatialRoot = std::make_shared<Model>(Vector3(10, 0, 0));
    spatialRoot->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 90.0f));
    auto spatialParent = std::make_shared<Model>(Vector3(0, 2, 0));
    spatialParent->setRotation(Quaternion::fromAxisAngle(Vector3(0, 0, 1), 90.0f));
    auto spatialSound = std::make_shared<Sound>(spatialAudio);
    spatialSound->setPosition(Vector3(3, 0, 0));
    spatialRoot->addChild(spatialParent);
    spatialParent->addChild(spatialSound);
    const Vector3 worldPosition = spatialSound->getWorldCFrame().Position;
    const Vector3 oldPosition = spatialParent->getPosition() + spatialSound->getPosition();
    const Vector3 listenerPosition(0, 0, 0);
    const Vector3 listenerRight(1, 0, 0);
    const SoundSpatialMix spatialMix = Sound::calculateSpatialMix(
        worldPosition, listenerPosition, listenerRight, 0.8f);
    const float distance = worldPosition.length();
    const float expectedVolume = 0.8f / (1.0f + distance / Sound::STUDS_PER_METER * Sound::ROLLOFF_PER_METER);
    const float expectedPan = Vector3::Dot(worldPosition.normalize(), listenerRight);
    expect(positionDistance(worldPosition, oldPosition) > 1e-4f &&
               std::abs(spatialMix.volume - expectedVolume) < 1e-5f &&
               std::abs(spatialMix.pan - expectedPan) < 1e-5f,
           "Sound uses rotated multi-level Spatial world position for volume and pan");

    for (float speed : {2.0f, 0.5f}) {
        std::vector<float> output;
        const bool processed = TimeStretchNode::processOffline(
            input, 1, sampleRate, speed, output);
        const std::size_t expectedFrames = static_cast<std::size_t>(
            std::llround(static_cast<double>(inputFrames) / speed));
        const bool finite = std::all_of(output.begin(), output.end(),
                                        [](float value) { return std::isfinite(value); });
        const float estimated = estimateFrequency(output, sampleRate);

        expect(processed, speed == 2.0f
            ? "Speed=2.0を処理できる"
            : "Speed=0.5を処理できる");
        expect(output.size() == expectedFrames, speed == 2.0f
            ? "Speed=2.0で出力時間が半分になる"
            : "Speed=0.5で出力時間が倍になる");
        expect(finite, speed == 2.0f
            ? "Speed=2.0の全出力がfinite"
            : "Speed=0.5の全出力がfinite");
        expect(std::abs(estimated - frequency) <= 20.0f, speed == 2.0f
            ? "Speed=2.0で440Hz付近を維持する"
            : "Speed=0.5で440Hz付近を維持する");
        std::cout << "[SoundStretchRegression] Speed=" << speed
                  << " frames=" << output.size()
                  << " estimatedHz=" << estimated << "\n";
    }

    double remainder = 0.0;
    std::uint64_t consumedFrames = 0;
    constexpr double fractionalSpeed = 1.3;
    constexpr std::uint32_t blockFrames = 127;
    constexpr std::uint32_t blockCount = 10000;
    for (std::uint32_t block = 0; block < blockCount; ++block) {
        consumedFrames += TimeStretchNode::calculateInputFrameCount(
            blockFrames, static_cast<float>(fractionalSpeed), remainder);
    }
    const double expectedInput =
        static_cast<double>(blockFrames) * blockCount * fractionalSpeed;
    expect(std::abs(static_cast<double>(consumedFrames) - expectedInput) <= 1.0,
           "複数ブロックのフレーム比累積誤差が1フレーム以内");
    expect(TimeStretchNode::clampSpeed(-1.0f) == 0.25f &&
           TimeStretchNode::clampSpeed(10.0f) == 4.0f &&
           TimeStretchNode::clampSpeed(
               std::numeric_limits<float>::quiet_NaN()) == 1.0f,
           "Speedを0.25〜4.0へクランプする");
    static AudioService* uninitializedAudioService = new AudioService();
    Sound unloadedSound(*uninitializedAudioService);
    unloadedSound.setSpeed(-1.0f);
    const bool clampsLow = unloadedSound.getSpeed() == 0.25f;
    unloadedSound.setSpeed(10.0f);
    const bool clampsHigh = unloadedSound.getSpeed() == 4.0f;
    unloadedSound.setSpeed(std::numeric_limits<float>::quiet_NaN());
    const bool handlesNaN = unloadedSound.getSpeed() == 1.0f;
    expect(clampsLow && clampsHigh && handlesNaN,
           "Sound::setSpeed/getSpeed経路でもSpeedをクランプする");
    unloadedSound.setVolume(-1.0f);
    expect(unloadedSound.getVolume() == 0.0f,
           "Sound::setVolume/getVolume経路でVolumeの下限を0にクランプする");
    unloadedSound.setVolume(10.0f);
    expect(unloadedSound.getVolume() == 8.0f,
           "Sound::setVolume/getVolume経路でVolumeの上限を8にクランプする");
    unloadedSound.setVolume(std::numeric_limits<float>::quiet_NaN());
    expect(unloadedSound.getVolume() == 1.0f,
           "Sound::setVolume/getVolume経路で非finite値を1に戻す");

    std::cout << "[SoundStretchRegression] "
              << (failures == 0 ? "PASS" : "FAIL") << "\n";
    return failures == 0 ? 0 : 1;
}

namespace {
int* g_audioEngineInit = nullptr;
int* g_audioGroupInit = nullptr;
int* g_audioGroupUninit = nullptr;
int* g_audioEngineUninit = nullptr;
int g_audioFailAt = 0;
bool g_audioEngineFails = false;
ma_result testAudioEngineInit(const ma_engine_config*, ma_engine*) {
    ++*g_audioEngineInit; return g_audioEngineFails ? MA_ERROR : MA_SUCCESS;
}
ma_result testAudioGroupInit(ma_engine*, ma_uint32, ma_sound_group*, ma_sound_group*) {
    ++*g_audioGroupInit; return g_audioFailAt == *g_audioGroupInit ? MA_ERROR : MA_SUCCESS;
}
void testAudioGroupUninit(ma_sound_group*) { ++*g_audioGroupUninit; }
void testAudioEngineUninit(ma_engine*) { ++*g_audioEngineUninit; }
}

int runAudioServiceInitializationRegression() {
    int failures = 0;
    int engineInit = 0, groupInit = 0, groupUninit = 0, engineUninit = 0;
    g_audioEngineInit = &engineInit; g_audioGroupInit = &groupInit;
    g_audioGroupUninit = &groupUninit; g_audioEngineUninit = &engineUninit;
    g_audioFailAt = 2;
    AudioService::InitializationOps ops{testAudioEngineInit, testAudioGroupInit,
                                        testAudioGroupUninit, testAudioEngineUninit};
    AudioService service(ops);
    const bool first = service.initialize();
    service.uninit(); service.uninit();
    if (first || engineInit != 1 || groupInit != 2 || groupUninit != 1 || engineUninit != 1 ||
        AudioService::instance != nullptr) ++failures;
    engineInit = groupInit = groupUninit = engineUninit = 0;
    g_audioFailAt = 1;
    AudioService bgmFailure(ops);
    if (bgmFailure.initialize() || engineInit != 1 || groupInit != 1 ||
        groupUninit != 0 || engineUninit != 1 || AudioService::instance != nullptr) ++failures;
    engineInit = groupInit = groupUninit = engineUninit = 0;
    g_audioFailAt = 0;
    AudioService success(ops);
    const bool initialized = success.initialize();
    const bool reinitialized = success.initialize();
    success.uninit(); success.uninit();
    if (!initialized || !reinitialized || engineInit != 1 || groupInit != 2 ||
        groupUninit != 2 || engineUninit != 1 || AudioService::instance != nullptr) ++failures;
    engineInit = groupInit = groupUninit = engineUninit = 0;
    g_audioFailAt = 0; g_audioEngineFails = true;
    AudioService engineFailure(ops);
    if (engineFailure.initialize() || engineInit != 1 || groupInit != 0 ||
        engineUninit != 0 || AudioService::instance != nullptr) ++failures;
    g_audioEngineFails = false; g_audioFailAt = -1;
    AudioService firstService(ops);
    AudioService secondService(ops);
    if (!firstService.initialize()) ++failures;
    const int engineAfterFirst = engineInit;
    const int groupsAfterFirst = groupInit;
    if (secondService.initialize() || engineInit != engineAfterFirst ||
        groupInit != groupsAfterFirst ||
        AudioService::instance != &firstService) ++failures;
    firstService.uninit(); secondService.uninit();
    std::cout << "[AudioServiceInitialization] " << (failures == 0 ? "PASS" : "FAIL")
              << ": initialization and idempotent teardown\n";
    return failures == 0 ? 0 : 1;
}

int runAudioServiceRegistrationRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* name) {
        std::cout << "[AudioServiceRegistration] "
                  << (condition ? "PASS" : "FAIL") << ": " << name << "\n";
        if (!condition) ++failures;
    };

    AudioService* const previousInstance = AudioService::instance;
    AudioService::instance = nullptr;
    AudioService service;
    AudioService::instance = &service;
    auto workspace = std::make_shared<Workspace>();
    auto firstModel = std::make_shared<Model>(Vector3());
    auto secondModel = std::make_shared<Model>(Vector3());
    firstModel->Name = "FirstModel";
    secondModel->Name = "SecondModel";
    auto sound = std::make_shared<Sound>(service);
    workspace->addChild(firstModel);
    workspace->addChild(secondModel);
    firstModel->addChild(sound);
    expect(service.registeredSoundCount() == 1,
           "未初期化AudioServiceでもWorkspace内Soundを登録する");
    secondModel->addChild(sound);
    expect(service.registeredSoundCount() == 1,
           "同一SoundのWorkspace内reparentで登録数が1のままになる");
    sound->setParent(nullptr);
    expect(service.registeredSoundCount() == 0,
           "Workspace外detachでSound登録が解除される");

    {
        auto transient = std::make_shared<Sound>(service);
        service.addSound(transient);
        transient.reset();
        auto retained = std::make_shared<Sound>(service);
        service.addSound(retained);
        expect(service.registeredSoundCount() == 1,
               "次のSound登録時にexpired weak参照を掃除する");
        service.removeSound(retained);
        expect(service.registeredSoundCount() == 0,
               "Sound削除時にexpired weak参照も掃除する");
    }

    AudioService::instance = previousInstance;
    std::cout << "[AudioServiceRegistration] "
              << (failures == 0 ? "PASS" : "FAIL") << "\n";
    return failures == 0 ? 0 : 1;
}

int runMaterialMapRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[MaterialMap] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 1.0e-5f; };

    auto probe = std::static_pointer_cast<MaterialInstance>(SceneLoader::createInstance("Material"));
    const auto schema = PropertyRegistry::collectApplicableSchema(probe.get());
    const auto findProperty = [&](std::string_view name) -> const PropertyDesc* {
        for (const PropertyDesc* desc : schema)
            if (desc && desc->name == name) return desc;
        return nullptr;
    };
    bool mapsAreReferences = true;
    for (const char* name : {"BaseColorMap", "RoughnessMap", "MetallicMap", "NormalMap"}) {
        const PropertyDesc* desc = findProperty(name);
        mapsAreReferences = mapsAreReferences && desc && desc->instanceRefClass == "FileRef" &&
                            desc->editorWidget == EditorWidget::InstanceReference;
    }
    expect(mapsAreReferences, "map properties are FileRef instance references");
    expect(findProperty("TextureScale") && findProperty("NormalStrength"),
           "Material schema exposes TextureScale and NormalStrength");
    expect(!probe->hasMaps() && near(probe->TextureScale, 4.0f) && near(probe->NormalStrength, 1.0f),
           "a plain Material has no maps and default tiling");

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto materialService = std::make_shared<MaterialService>();
    system->addChild(workspace);
    system->addChild(materialService);

    // プリセット: 値・子のFileRef・マップ参照の解決・画像ファイルの実在と内容。
    struct Expected { MaterialPresets::Preset preset; const char* stem; int maps; float metallic; bool conductive; };
    const Expected expectedPresets[] = {
        {MaterialPresets::Preset::RoughPlastic,   "rough_plastic",   3, 0.0f, false},
        {MaterialPresets::Preset::WoodPlanks,     "wood_planks",     3, 0.0f, false},
        {MaterialPresets::Preset::ScratchedMetal, "scratched_metal", 4, 1.0f, true},
    };
    for (const Expected& expected : expectedPresets) {
        auto material = MaterialPresets::create(expected.preset);
        materialService->addChild(material);
        const std::string label = material->Name;
        expect(material->hasMaps() && near(material->Roughness, 1.0f) &&
                   near(material->Metallic, expected.metallic) &&
                   material->Conductive == expected.conductive,
               label + ": preset values (maps multiply Roughness/Metallic, only metal is Conductive)");

        int resolved = 0;
        bool filesValid = true;
        for (int slot = 0; slot < MaterialInstance::MAP_SLOT_COUNT; ++slot) {
            const auto mapSlot = static_cast<MaterialInstance::MapSlot>(slot);
            const std::string path = material->resolveMapPath(mapSlot);
            if (material->mapReference(mapSlot).empty()) {
                filesValid = filesValid && path.empty();
                continue;
            }
            ++resolved;
            int width = 0, height = 0, channels = 0;
            unsigned char* pixels = stbi_load(path.c_str(), &width, &height, &channels, 3);
            bool valid = pixels && width == 512 && height == 512;
            if (valid && mapSlot == MaterialInstance::MapSlot::Normal) {
                // 法線マップは大半が+Z向き(青が強い)で、平坦ではない(赤が一定でない)。
                double blue = 0.0;
                int minRed = 255, maxRed = 0;
                for (int i = 0; i < width * height; ++i) {
                    blue += pixels[i * 3 + 2];
                    minRed = std::min<int>(minRed, pixels[i * 3]);
                    maxRed = std::max<int>(maxRed, pixels[i * 3]);
                }
                valid = blue / (width * height) > 180.0 && maxRed - minRed > 20;
            }
            if (pixels) stbi_image_free(pixels);
            // 大文字小文字を区別するFSでも読めるよう、ファイル名を完全一致で確認する。
            static constexpr const char* SLOT_SUFFIX[MaterialInstance::MAP_SLOT_COUNT] =
                {"basecolor", "roughness", "metallic", "normal"};
            const std::string expectedFile = std::string("assets/materials/") + expected.stem + "_" +
                                             SLOT_SUFFIX[slot] + ".png";
            filesValid = filesValid && valid && path == expectedFile;
        }
        expect(resolved == expected.maps && filesValid,
               label + ": each map resolves to an existing 512x512 PNG (normal maps look like normals)");
    }

    // 参照は最上位の祖先(System)基準のパスでも解決でき、解決できない/FileRefでないものは空になる。
    auto wood = std::static_pointer_cast<MaterialInstance>(
        materialService->getChild("WoodPlanks")->shared_from_this());
    const std::string expectedWoodColor = wood->resolveMapPath(MaterialInstance::MapSlot::BaseColor);
    wood->setProperty("BaseColorMap", YAML::Node(std::string("MaterialService\\WoodPlanks\\BaseColor")));
    expect(!expectedWoodColor.empty() &&
               wood->resolveMapPath(MaterialInstance::MapSlot::BaseColor) == expectedWoodColor,
           "a System-relative reference resolves the same FileRef");
    wood->setProperty("BaseColorMap", YAML::Node(std::string("Missing")));
    expect(wood->resolveMapPath(MaterialInstance::MapSlot::BaseColor).empty() && wood->hasMaps(),
           "an unresolved reference yields no path");
    auto cube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    cube->Name = "NotAFile";
    workspace->addChild(cube);
    wood->setProperty("BaseColorMap", YAML::Node(std::string("Workspace\\NotAFile")));
    expect(wood->resolveMapPath(MaterialInstance::MapSlot::BaseColor).empty(),
           "a reference to a non-FileRef instance yields no path");
    wood->setProperty("BaseColorMap", YAML::Node(std::string("BaseColor")));

    // クローンはマップ参照と子のFileRefを持ち、YAML往復でも保たれる。
    auto copy = std::static_pointer_cast<MaterialInstance>(wood->clone());
    copy->Name = "WoodCopy";
    materialService->addChild(copy);
    expect(copy->hasMaps() && near(copy->TextureScale, wood->TextureScale) &&
               !copy->resolveMapPath(MaterialInstance::MapSlot::Normal).empty() &&
               copy->resolveMapPath(MaterialInstance::MapSlot::Normal) ==
                   wood->resolveMapPath(MaterialInstance::MapSlot::Normal),
           "clone keeps map references, tiling and its FileRef children");

    // ツリーに入れる前にMaterialパスだけ代入した場合(Luaで Instance.new 後に代入するパターン)は、
    // ツリーに入った時点で解決される。getFullPath()形式("System\...")のパスも受け付ける。
    auto earlyCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    earlyCube->Name = "EarlyCube";
    earlyCube->setProperty("Material", YAML::Node(std::string("MaterialService\\WoodPlanks")));
    expect(!earlyCube->getMaterialInstance(), "Material assigned to a detached cube is pending");
    workspace->addChild(earlyCube);
    expect(earlyCube->getMaterialInstance() == wood, "pending Material resolves when the cube enters the tree");
    auto fullPathCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    fullPathCube->Name = "FullPathCube";
    fullPathCube->setProperty("Material", YAML::Node(std::string("System\\MaterialService\\ScratchedMetal")));
    workspace->addChild(fullPathCube);
    auto metalMaterial = materialService->getChild("ScratchedMetal");
    expect(metalMaterial && fullPathCube->getMaterialInstance().get() == metalMaterial,
           "a Material path prefixed with the top-level name resolves");
    auto attachedCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    attachedCube->Name = "AttachedCube";
    workspace->addChild(attachedCube);
    attachedCube->setProperty("Material", YAML::Node(std::string("System\\MaterialService\\RoughPlastic")));
    auto plasticMaterial = materialService->getChild("RoughPlastic");
    expect(plasticMaterial && attachedCube->getMaterialInstance().get() == plasticMaterial,
           "a prefixed path assigned after attaching resolves immediately");

    // 参照元の登録(ハッシュ表)。重複登録は1件、解除・破棄で減り、アドレスが再利用されても取りこぼさない。
    auto usersProbe = std::static_pointer_cast<MaterialInstance>(SceneLoader::createInstance("Material"));
    usersProbe->Name = "UsersProbe";
    materialService->addChild(usersProbe);
    const auto countUsers = [&] {
        int users = 0;
        usersProbe->forEachUser([&](BaseCube&) { ++users; });
        return users;
    };
    std::vector<std::shared_ptr<BaseCube>> probeCubes;
    for (int i = 0; i < 3; ++i) {
        auto probeCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
        probeCube->Name = "UsersProbeCube" + std::to_string(i);
        workspace->addChild(probeCube);
        probeCube->setProperty("Material", YAML::Node(std::string("MaterialService\\UsersProbe")));
        probeCube->setProperty("Material", YAML::Node(std::string("MaterialService\\UsersProbe")));  // 重複代入
        probeCubes.push_back(probeCube);
    }
    expect(countUsers() == 3, "Material user registration ignores duplicates");
    probeCubes[0]->setProperty("Material", YAML::Node(std::string()));
    expect(countUsers() == 2, "clearing a Material reference unregisters the user");
    workspace->removeChild("UsersProbeCube1");
    probeCubes[1].reset();
    expect(countUsers() == 1, "a destroyed cube unregisters itself from its Material");
    auto reusedCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    reusedCube->Name = "UsersProbeReused";
    workspace->addChild(reusedCube);
    reusedCube->setProperty("Material", YAML::Node(std::string("MaterialService\\UsersProbe")));
    expect(countUsers() == 2, "a new cube is registered even if it reuses a destroyed cube's address");

    // pendingInstances(物理登録待ち)。付け替えで重複せず、外されると取り除かれ、
    // 物理バックエンドが取り込み後にclearしても、次の登録が正しく積まれる。
    auto pendingWorkspace = std::make_shared<Workspace>();
    auto pendingCube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    pendingWorkspace->addChild(pendingCube);
    expect(pendingWorkspace->pendingInstances.size() == 1, "a cube entering a Workspace is queued once");
    pendingCube->setParent(nullptr);
    expect(pendingWorkspace->pendingInstances.empty(), "a cube leaving the Workspace is removed from the queue");
    pendingWorkspace->addChild(pendingCube);
    pendingWorkspace->pendingInstances.clear();  // 物理バックエンドが取り込み後に行う操作
    pendingCube->setParent(nullptr);
    pendingWorkspace->addChild(pendingCube);
    expect(pendingWorkspace->pendingInstances.size() == 1,
           "the queue works again after the backend clears it");

    // 名前の衝突解決: base1, base2, ... の連番で、解除・改名で空いた番号は再利用される
    // (大量追加で二乗にならないよう次の候補を覚えているが、空きができたら破棄する)。
    auto nameParent = std::make_shared<Folder>();
    std::vector<std::shared_ptr<Folder>> namedChildren;
    for (int i = 0; i < 4; ++i) {
        auto child = std::make_shared<Folder>();
        child->Name = "Dup";
        nameParent->addChild(child);
        namedChildren.push_back(child);
    }
    expect(namedChildren[0]->Name == "Dup" && namedChildren[1]->Name == "Dup1" &&
               namedChildren[2]->Name == "Dup2" && namedChildren[3]->Name == "Dup3",
           "colliding names get consecutive suffixes");
    namedChildren[1]->setParent(nullptr);  // Dup1が空く
    auto refill = std::make_shared<Folder>();
    refill->Name = "Dup";
    nameParent->addChild(refill);
    expect(refill->Name == "Dup1", "a freed suffix is reused after a child leaves");
    namedChildren[2]->renameTo("Elsewhere");  // Dup2が空く
    auto refill2 = std::make_shared<Folder>();
    refill2->Name = "Dup";
    nameParent->addChild(refill2);
    expect(refill2->Name == "Dup2", "a freed suffix is reused after a rename");

    const auto yamlPath = std::filesystem::temp_directory_path() / "recubin_material_map_regression.yaml";
    expect(SceneLoader::saveSceneResult(system.get(), yamlPath.string()), "scene with map Materials saves");
    const auto loaded = SceneLoader::loadSceneResult(yamlPath.string());
    std::error_code removeError;
    std::filesystem::remove(yamlPath, removeError);
    expect(static_cast<bool>(loaded) && loaded.root != nullptr, "scene with map Materials loads");
    if (loaded.root) {
        auto* metal = dynamic_cast<MaterialInstance*>(
            loaded.root->getChildByPath("MaterialService\\ScratchedMetal"));
        expect(metal && metal->hasMaps() && metal->Conductive &&
                   metal->resolveMapPath(MaterialInstance::MapSlot::Metallic)
                           .find("scratched_metal_metallic") != std::string::npos &&
                   metal->resolveMapPath(MaterialInstance::MapSlot::Normal)
                           .find("scratched_metal_normal") != std::string::npos,
               "map references and FileRef paths survive the YAML round-trip");
    }

    std::cout << "[MaterialMap] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runMaterialServiceRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[MaterialService] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 1.0e-5f; };

    auto serviceBase = SceneLoader::createInstance("MaterialService");
    auto materialBase = SceneLoader::createInstance("Material");
    expect(serviceBase && serviceBase->getClassName() == "MaterialService",
           "createInstance builds MaterialService");
    expect(materialBase && materialBase->getClassName() == "Material" &&
               materialBase->IsA("Material"),
           "createInstance builds Material");

    const auto schema = PropertyRegistry::collectApplicableSchema(materialBase.get());
    const auto findProperty = [&](std::string_view name) -> const PropertyDesc* {
        for (const PropertyDesc* desc : schema)
            if (desc && desc->name == name) return desc;
        return nullptr;
    };
    const PropertyDesc* staticFriction = findProperty("StaticFriction");
    expect(staticFriction && !staticFriction->editable && staticFriction->noLuaRead &&
               staticFriction->noLuaWrite && staticFriction->serialize,
           "StaticFriction is hidden from editor/Lua but still serialized");
    expect(findProperty("Metallic") && findProperty("Roughness") &&
               findProperty("Reflectance") && findProperty("Conductive") &&
               findProperty("DynamicFriction") && findProperty("Restitution") &&
               findProperty("MassDensity"),
           "Material schema exposes PBR and physics properties");

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    auto materialService = std::make_shared<MaterialService>();
    system->addChild(workspace);
    system->addChild(materialService);

    auto brick = std::static_pointer_cast<MaterialInstance>(
        SceneLoader::createInstance("Material"));
    brick->Name = "Brick";
    materialService->addChild(brick);
    brick->setProperty("DynamicFriction", YAML::Node(0.9f));
    brick->setProperty("Restitution", YAML::Node(0.3f));
    brick->setProperty("MassDensity", YAML::Node(2.0f));
    brick->setProperty("Conductive", YAML::Node(true));
    brick->setProperty("MassDensity", YAML::Node(-1.0f));
    expect(near(brick->MassDensity, 2.0f), "invalid MassDensity is rejected");

    auto cube = std::static_pointer_cast<BaseCube>(SceneLoader::createInstance("Cube"));
    cube->Name = "TestCube";
    workspace->addChild(cube);

    expect(!cube->getMaterialInstance() && cube->getMaterialPath().empty() &&
               !cube->isConductive() && near(cube->effectiveMassDensity(), 1.0f),
           "cube without Material keeps legacy values");
    cube->setMaterial(Material::GetDefault(MaterialType::Metal));
    expect(cube->isConductive(), "legacy Metal MaterialType stays conductive");
    cube->setMaterial(Material::GetDefault(MaterialType::Plastic));

    {
        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveProperties(output, cube.get(), "BaseCube");
        output << YAML::EndMap;
        expect(!YAML::Load(output.c_str())["Material"],
               "cube without Material does not serialize a Material key");
    }

    cube->setProperty("Material", YAML::Node(std::string("MaterialService\\Brick")));
    expect(cube->getMaterialInstance() == brick, "Material path resolves to the instance");
    expect(cube->getMaterialPath() == "MaterialService\\Brick",
           "Material path is derived from the tree location");
    {
        const Material effective = cube->effectiveMaterial();
        expect(near(effective.dynamicFriction, 0.9f) && near(effective.restitution, 0.3f) &&
                   near(cube->effectiveMassDensity(), 2.0f) && cube->isConductive(),
               "referenced Material overrides friction, restitution, density and conductivity");
    }
    brick->setProperty("DynamicFriction", YAML::Node(0.4f));
    expect(near(cube->effectiveMaterial().dynamicFriction, 0.4f),
           "Material edits are visible through referencing cubes");

    auto clone = std::dynamic_pointer_cast<BaseCube>(cube->clone());
    expect(clone && clone->getMaterialInstance() == brick,
           "detached clone keeps the resolved Material reference");

    const auto yamlPath = std::filesystem::temp_directory_path() /
        "recubin_material_service_regression.yaml";
    expect(SceneLoader::saveSceneResult(system.get(), yamlPath.string()),
           "scene with Material saves");
    const auto loaded = SceneLoader::loadSceneResult(yamlPath.string());
    std::error_code removeError;
    std::filesystem::remove(yamlPath, removeError);
    expect(static_cast<bool>(loaded) && loaded.root != nullptr, "scene with Material loads");
    if (loaded.root) {
        Instance* loadedCube = loaded.root->getChildByPath("Workspace\\TestCube");
        Instance* loadedBrick = loaded.root->getChildByPath("MaterialService\\Brick");
        expect(loadedCube && loadedBrick && loadedCube->IsA("BaseCube") &&
                   static_cast<BaseCube*>(loadedCube)->getMaterialInstance().get() == loadedBrick,
               "Material reference survives YAML round-trip and resolves after load");
        expect(loadedBrick && near(static_cast<MaterialInstance*>(loadedBrick)->DynamicFriction, 0.4f) &&
                   static_cast<MaterialInstance*>(loadedBrick)->Conductive,
               "Material properties survive YAML round-trip");
    }

    // 未解決パスは保持し、Materialが現れてから後解決できる。
    cube->setProperty("Material", YAML::Node(std::string("MaterialService\\Late")));
    expect(!cube->getMaterialInstance() &&
               cube->getMaterialPath() == "MaterialService\\Late" &&
               near(cube->effectiveMaterial().dynamicFriction,
                    Material::GetDefault(MaterialType::Plastic).dynamicFriction),
           "unresolved Material path is kept and falls back to legacy values");
    auto late = std::static_pointer_cast<MaterialInstance>(
        SceneLoader::createInstance("Material"));
    late->Name = "Late";
    materialService->addChild(late);
    expect(cube->resolveMaterialRef(system.get()) && cube->getMaterialInstance() == late,
           "unresolved Material path resolves once the Material exists");

    // フェーズ②: Materialの子Decalは参照元の面へ投影され、直下のDecalが優先される。
    cube->setProperty("Material", YAML::Node(std::string("MaterialService\\Brick")));
    expect(!cube->hasMaterialFaceVisuals() && cube->getDecalTexture(Face::Top, "fallback.png") == "fallback.png",
           "Material without Decal children projects nothing");
    brick->addChild(std::make_shared<Decal>("material.png", Face::Top));
    expect(cube->hasMaterialFaceVisuals(),
           "Material with a Decal child opts out of plain instancing");
    expect(cube->getDecalTexture(Face::Top, "fallback.png") == "material.png" &&
               cube->getDecalTexture(Face::Front, "fallback.png") == "fallback.png",
           "Material Decal projects only onto its own face");
    auto directDecal = std::make_shared<Decal>("direct.png", Face::Top);
    cube->addChild(directDecal);
    expect(cube->getDecalTexture(Face::Top, "fallback.png") == "direct.png",
           "a Decal directly under the cube wins over the Material Decal");
    cube->removeChild(directDecal->Name);
    expect(cube->getDecalTexture(Face::Top, "fallback.png") == "material.png",
           "removing the direct Decal restores the Material Decal");

    cube->setProperty("Material", YAML::Node(std::string()));
    expect(!cube->getMaterialInstance() && cube->getMaterialPath().empty(),
           "empty path clears the Material reference");
    expect(!cube->hasMaterialFaceVisuals() && cube->getDecalTexture(Face::Top, "fallback.png") == "fallback.png",
           "clearing the Material removes its projected faces");

    return failures == 0 ? 0 : 1;
}

// Sun / Moon（非BaseCubeの軽量Instance）と、Lighting.Direction廃止に伴う旧シーン移行を検証する。
int runSkyBodyRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[SkyBody] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    const auto near = [](float a, float b, float tolerance = 1.0e-4f) {
        return std::abs(a - b) < tolerance;
    };
    const auto nearVector = [&](const Vector3& a, const Vector3& b) {
        return near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z);
    };

    // ---- 座標規約: +Xが北、+Zが東。方角は北0°・東90°の時計回り、高度は水平0°・天頂90° ----
    expect(nearVector(Sun::directionFromAngle(Vector2(90.0f, 0.0f)), Vector3(0, 0, 1)),
           "azimuth 90 / elevation 0 points east (+Z)");
    expect(nearVector(Sun::directionFromAngle(Vector2(0.0f, 0.0f)), Vector3(1, 0, 0)),
           "azimuth 0 / elevation 0 points north (+X)");
    expect(nearVector(Sun::directionFromAngle(Vector2(123.0f, 90.0f)), Vector3(0, 1, 0)),
           "elevation 90 points at the zenith regardless of azimuth");
    expect(nearVector(Sun::directionFromAngle(Vector2(270.0f, -90.0f)), Vector3(0, -1, 0)),
           "elevation -90 points at the nadir");
    expect(near(Sun::directionFromAngle(Vector2(40.0f, 200.0f)).y, 1.0f),
           "elevation is clamped to [-90, 90]");
    expect(nearVector(Sun::lightDirectionFromAngle(Vector2(90.0f, 30.0f)),
                      -Sun::directionFromAngle(Vector2(90.0f, 30.0f))),
           "light direction is the opposite of the sun direction");
    {
        bool roundTrips = true;
        for (const Vector2 angle : {Vector2(10.0f, 5.0f), Vector2(200.0f, 60.0f),
                                    Vector2(300.0f, -30.0f), Vector2(90.0f, 0.0f)}) {
            const Vector2 back = Sun::angleFromDirection(Sun::directionFromAngle(angle));
            roundTrips = roundTrips && near(back.x, angle.x, 1.0e-3f) && near(back.y, angle.y, 1.0e-3f);
        }
        expect(roundTrips, "angleFromDirection inverts directionFromAngle");
    }
    expect(nearVector(Sun::directionFromAngle(Vector2(std::nanf(""), 0.0f)),
                      Sun::directionFromAngle(Sun::defaultAngle())),
           "a non-finite angle falls back to the default direction instead of NaN");

    // ---- 旧スカラーAngle（方向 (0, sin a, cos a)）の移行 ----
    {
        const Vector2 east = Sun::angleFromLegacyScalar(0.0f);
        const Vector2 mid = Sun::angleFromLegacyScalar(45.0f);
        const Vector2 west = Sun::angleFromLegacyScalar(180.0f);
        expect(near(east.x, 90.0f, 1.0e-3f) && near(east.y, 0.0f, 1.0e-3f) &&
                   near(mid.x, 90.0f, 1.0e-3f) && near(mid.y, 45.0f, 1.0e-3f) &&
                   near(west.x, 270.0f, 1.0e-3f) && near(west.y, 0.0f, 1.0e-3f),
               "legacy scalar angle maps 0->(90,0), 45->(90,45), 180->(270,0)");
        // DayCycle.luau が手で入れていた旧式の光の向き (0, -sin a, -cos a) と一致する。
        bool matchesOldDayCycle = true;
        for (float degrees : {0.0f, 45.0f, 100.0f, 180.0f, 250.0f, 330.0f}) {
            const float radians = degrees * 3.14159265f / 180.0f;
            const Vector3 oldDirection(0.0f, -std::sin(radians), -std::cos(radians));
            matchesOldDayCycle = matchesOldDayCycle &&
                nearVector(Sun::lightDirectionFromAngle(Sun::angleFromLegacyScalar(degrees)), oldDirection);
        }
        expect(matchesOldDayCycle, "migrated Sun gives the light direction the old DayCycle script set by hand");
    }
    {
        // 旧 Lighting.Direction (1,-1,-1) が指していた太陽は (135°, 35.26°)。既定の見た目と一致する。
        const Vector2 fromDirection = Sun::angleFromDirection(-Vector3(1.0f, -1.0f, -1.0f));
        const Vector2 defaults = Sun::defaultAngle();
        expect(near(fromDirection.x, 135.0f, 1.0e-3f) && near(fromDirection.y, 35.264f, 1.0e-2f) &&
                   near(defaults.x, fromDirection.x, 1.0e-3f) && near(defaults.y, fromDirection.y, 1.0e-3f),
               "default Sun angle reproduces the old default Lighting.Direction");
    }

    // ---- 型: BaseCubeではない軽量Instance ----
    auto sunBase = SceneLoader::createInstance("Sun");
    auto moonBase = SceneLoader::createInstance("Moon");
    expect(sunBase && sunBase->getClassName() == "Sun" && sunBase->IsA("CelestialBody") &&
               sunBase->IsA("Instance") && !sunBase->IsA("BaseCube") && !sunBase->IsA("Spatial"),
           "Sun is a CelestialBody Instance, not a BaseCube");
    expect(moonBase && moonBase->getClassName() == "Moon" && moonBase->IsA("CelestialBody") &&
               !moonBase->IsA("BaseCube"),
           "Moon is a CelestialBody Instance, not a BaseCube");
    {
        const auto schema = PropertyRegistry::collectApplicableSchema(sunBase.get());
        const auto has = [&](std::string_view name) {
            return std::any_of(schema.begin(), schema.end(),
                [name](const PropertyDesc* d) { return d && d->name == name; });
        };
        expect(has("Angle") && has("Distance") && has("Color") && !has("Size") && !has("Position"),
               "Sun schema exposes Angle/Distance/Color and no longer Size/Position");
    }

    // ---- スキーマの往復・クローン・非有限値の拒否 ----
    auto sun = std::static_pointer_cast<Sun>(sunBase);
    sun->Name = "Sun";
    sun->setAngle(Vector2(200.0f, 30.0f));
    sun->Distance = 500.0f;
    sun->Color = Color4(0.5f, 0.6f, 0.7f, 1.0f);
    auto sunClone = std::dynamic_pointer_cast<Sun>(sun->clone());
    expect(sunClone && sunClone->Angle == Vector2(200.0f, 30.0f) && sunClone->Distance == 500.0f &&
               sunClone->Color.g == 0.6f,
           "Sun clone keeps Angle, Distance and Color");
    sun->setAngle(Vector2(std::nanf(""), 10.0f));
    expect(sun->Angle == Vector2(200.0f, 30.0f), "a non-finite Angle is rejected");
    expect(near(sun->apparentDiameter(), Sun::BASE_DIAMETER * 2.0f),
           "Distance 500 doubles the apparent diameter (angular size is 1/Distance)");
    sun->Distance = 0.0f;
    expect(std::isfinite(sun->apparentDiameter()) && sun->apparentDiameter() > 0.0f,
           "an out-of-range Distance is clamped instead of dividing by zero");
    sun->Distance = CelestialBody::DEFAULT_DISTANCE;
    auto moon = std::static_pointer_cast<Moon>(moonBase);
    expect(near(sun->apparentDiameter(), 200.0f) && near(moon->apparentDiameter(), 150.0f),
           "default Distance keeps the previous 200/150 stud look");

    // ---- 逆光(グロー+ベール)と光条(スパイク)のプロパティ。描画自体はヘッドレスでは検証できない ----
    {
        const auto hasProperty = [](Instance* instance, std::string_view name) {
            const auto schema = PropertyRegistry::collectApplicableSchema(instance);
            return std::any_of(schema.begin(), schema.end(),
                [name](const PropertyDesc* d) { return d && d->name == name; });
        };
        bool bothHaveAll = true;
        for (Instance* instance : {static_cast<Instance*>(sun.get()), static_cast<Instance*>(moon.get())}) {
            for (std::string_view name : {"GlowIntensity", "GlowRadius", "VeilIntensity", "VeilFalloff",
                                          "SpikeIntensity", "SpikeCount", "SpikeLength", "SpikeRotation",
                                          "HorizonFade"})
                bothHaveAll = bothHaveAll && hasProperty(instance, name);
        }
        expect(bothHaveAll, "Sun and Moon share the backlight and spike properties through CelestialBody");

        auto effectSun = std::make_shared<Sun>();
        expect(!effectSun->hasFlareEffect() && effectSun->HorizonFade && effectSun->SpikeCount == 4,
               "flare effects are off by default so existing scenes look unchanged");

        effectSun->setProperty("GlowIntensity", YAML::Node(0.7f));
        effectSun->setProperty("GlowRadius", YAML::Node(9.0f));
        effectSun->setProperty("VeilIntensity", YAML::Node(0.3f));
        effectSun->setProperty("SpikeIntensity", YAML::Node(0.5f));
        effectSun->setProperty("SpikeCount", YAML::Node(6));
        effectSun->setProperty("SpikeLength", YAML::Node(20.0f));
        effectSun->setProperty("SpikeRotation", YAML::Node(15.0f));
        effectSun->setProperty("HorizonFade", YAML::Node(false));
        expect(effectSun->hasFlareEffect() && near(effectSun->GlowIntensity, 0.7f) &&
                   effectSun->SpikeCount == 6 && !effectSun->HorizonFade,
               "flare properties load from YAML values");

        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(output, effectSun.get());
        output << YAML::EndMap;
        const YAML::Node saved = YAML::Load(output.c_str());
        expect(saved["SpikeCount"] && saved["SpikeCount"].as<int>() == 6 &&
                   saved["GlowRadius"] && near(saved["GlowRadius"].as<float>(), 9.0f) &&
                   saved["HorizonFade"] && !saved["HorizonFade"].as<bool>(),
               "flare properties are serialized");

        auto effectClone = std::dynamic_pointer_cast<Sun>(effectSun->clone());
        expect(effectClone && near(effectClone->VeilIntensity, 0.3f) && effectClone->SpikeCount == 6 &&
                   near(effectClone->SpikeRotation, 15.0f) && !effectClone->HorizonFade,
               "flare properties survive clone");

        auto effectMoon = std::make_shared<Moon>();
        expect(!effectMoon->hasFlareEffect(), "Moon has no flare effect by default either");
        effectMoon->VeilIntensity = 0.1f;
        expect(effectMoon->hasFlareEffect(), "any single flare effect counts as active");

        // ---- 月の満ち欠け（Moon専用）----
        expect(hasProperty(moon.get(), "Phase") && hasProperty(moon.get(), "PhaseRotation") &&
                   hasProperty(moon.get(), "Earthshine") && !hasProperty(sun.get(), "Phase"),
               "Phase, PhaseRotation and Earthshine belong to Moon only");
        auto phasedMoon = std::make_shared<Moon>();
        expect(near(phasedMoon->Phase, 0.5f) && !phasedMoon->hasPhase() && near(phasedMoon->Earthshine, 0.08f),
               "a new Moon is a full moon, so it keeps the plain disc look");
        phasedMoon->Phase = 0.25f;
        expect(phasedMoon->hasPhase() && near(phasedMoon->wrappedPhase(), 0.25f),
               "a first-quarter Moon is drawn with the phase disc");
        phasedMoon->Phase = 1.5f;
        expect(near(phasedMoon->wrappedPhase(), 0.5f) && !phasedMoon->hasPhase(),
               "Phase wraps as a cycle (1.5 is a full moon again)");
        phasedMoon->Phase = 1.0f;
        expect(near(phasedMoon->wrappedPhase(), 0.0f) && phasedMoon->hasPhase(),
               "Phase 1 wraps to a new moon");
        phasedMoon->Phase = -0.25f;
        expect(near(phasedMoon->wrappedPhase(), 0.75f), "a negative Phase wraps into the cycle");
        phasedMoon->Phase = std::nanf("");
        expect(!phasedMoon->hasPhase(), "a non-finite Phase is treated as a full moon");

        auto savedMoon = std::make_shared<Moon>();
        savedMoon->setProperty("Phase", YAML::Node(0.75f));
        savedMoon->setProperty("PhaseRotation", YAML::Node(20.0f));
        savedMoon->setProperty("Earthshine", YAML::Node(0.2f));
        YAML::Emitter moonOutput;
        moonOutput << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(moonOutput, savedMoon.get());
        moonOutput << YAML::EndMap;
        const YAML::Node moonSaved = YAML::Load(moonOutput.c_str());
        auto moonClone = std::dynamic_pointer_cast<Moon>(savedMoon->clone());
        expect(moonSaved["Phase"] && near(moonSaved["Phase"].as<float>(), 0.75f) &&
                   moonSaved["Earthshine"] && near(moonSaved["Earthshine"].as<float>(), 0.2f) &&
                   moonClone && near(moonClone->Phase, 0.75f) && near(moonClone->PhaseRotation, 20.0f) &&
                   near(moonClone->Earthshine, 0.2f),
               "Moon phase properties are serialized and survive clone");
    }

    // ---- Workspaceへの登録 ----
    {
        auto workspace = std::make_shared<Workspace>();
        auto registeredSun = std::make_shared<Sun>();
        auto registeredMoon = std::make_shared<Moon>();
        workspace->addChild(registeredSun);
        workspace->addChild(registeredMoon);
        expect(workspace->getRenderCelestialBodies().size() == 2, "Sun and Moon register with the Workspace");
        workspace->removeChild(registeredSun->Name);
        expect(workspace->getRenderCelestialBodies().size() == 1 &&
                   workspace->getRenderCelestialBodies().front() == registeredMoon.get(),
               "removing the Sun unregisters it from the Workspace");
    }

    // ---- 旧形式のYAML（BaseCube派生のSun/Moon、Lighting.Direction）の読み込み ----
    const auto yamlPath = std::filesystem::temp_directory_path() / "recubin_sky_body_regression.yaml";
    {
        std::ofstream out(yamlPath, std::ios::binary | std::ios::trunc);
        out << "recubin:\n  type: scene\n  version: 0\n"
               "Root:\n"
               "  ClassName: System\n"
               "  Children:\n"
               "    - ClassName: Workspace\n"
               "      Name: Workspace\n"
               "      Children:\n"
               "        - ClassName: Lighting\n"
               "          Name: Lighting\n"
               "          Properties:\n"
               "            Direction: [1.0, -1.0, -1.0]\n"
               "            Brightness: 0.8\n"
               "        - ClassName: Sun\n"
               "          Name: OldSun\n"
               "          Properties:\n"
               "            Position: [0, 100, 1000]\n"
               "            Size: [400, 400, 400]\n"
               "            Anchored: true\n"
               "            Unlit: true\n"
               "            CanCollide: false\n"
               "            Angle: 45\n"
               "            Color: [1.0, 0.9, 0.7, 1.0]\n"
               "        - ClassName: Moon\n"
               "          Name: OldMoon\n"
               "          Properties:\n"
               "            Size: [150, 150, 150]\n"
               "            MaterialType: 0\n";
    }
    const auto loaded = SceneLoader::loadSceneResult(yamlPath.string());
    std::error_code removeError;
    std::filesystem::remove(yamlPath, removeError);
    expect(static_cast<bool>(loaded) && loaded.root != nullptr, "legacy sky scene loads");
    if (loaded.root) {
        Instance* loadedSun = loaded.root->getChildByPath("Workspace\\OldSun");
        Instance* loadedMoon = loaded.root->getChildByPath("Workspace\\OldMoon");
        Instance* loadedLighting = loaded.root->getChildByPath("Workspace\\Lighting");
        expect(loadedSun && loadedSun->IsA("Sun") && !loadedSun->IsA("BaseCube"),
               "a legacy Sun node loads as the lightweight Sun");
        if (loadedSun && loadedSun->IsA("Sun")) {
            const auto* legacySun = static_cast<const Sun*>(loadedSun);
            expect(legacySun->Angle == Sun::angleFromLegacyScalar(45.0f) &&
                       near(legacySun->Distance, 500.0f) && near(legacySun->Color.g, 0.9f),
                   "legacy scalar Angle becomes a Vector2, Size 400 becomes Distance 500, Color is kept");
        }
        if (loadedMoon && loadedMoon->IsA("Moon")) {
            expect(near(static_cast<const Moon*>(loadedMoon)->Distance, 1000.0f),
                   "legacy Moon Size 150 becomes the default Distance");
        } else {
            expect(false, "a legacy Moon node loads as the lightweight Moon");
        }
        expect(loadedLighting && loadedLighting->IsA("Lighting") &&
                   static_cast<Lighting*>(loadedLighting)->legacyDirection.has_value() &&
                   near(static_cast<Lighting*>(loadedLighting)->brightness, 0.8f),
               "legacy Lighting.Direction is held for migration and Brightness is kept");

        // Sunが既にあるなら、旧Directionがあってもその向きを上書きするSunは生成しない。
        auto* loadedWorkspace = static_cast<Workspace*>(loaded.root->getChild("Workspace"));
        expect(loadedWorkspace && !SceneRuntime::migrateLegacyLightingDirection(*loadedWorkspace),
               "an existing Sun is kept and no second Sun is generated");
    }

    // ---- Lighting.Direction廃止の移行 ----
    {
        auto workspace = std::make_shared<Workspace>();
        auto lighting = std::make_shared<Lighting>();
        lighting->Name = "Lighting";
        workspace->addChild(lighting);

        const auto noLegacy = SceneRuntime::migrateLegacyLightingDirection(*workspace);
        expect(!noLegacy && workspace->getRenderCelestialBodies().empty(),
               "no Sun is generated without a legacy Direction (an intentional no-sun scene)");

        YAML::Node direction;
        direction.push_back(1.0f);
        direction.push_back(-1.0f);
        direction.push_back(-1.0f);
        lighting->setProperty("Direction", direction);
        expect(lighting->legacyDirection.has_value(), "Lighting keeps a legacy Direction only for migration");
        {
            YAML::Emitter output;
            output << YAML::BeginMap;
            PropertyRegistry::saveApplicableProperties(output, lighting.get());
            output << YAML::EndMap;
            expect(!YAML::Load(output.c_str())["Direction"], "Lighting no longer serializes Direction");
        }
        auto lightingClone = std::dynamic_pointer_cast<Lighting>(lighting->clone());
        expect(lightingClone && !lightingClone->legacyDirection.has_value(),
               "Lighting clone does not copy the legacy Direction");

        const auto generated = SceneRuntime::migrateLegacyLightingDirection(*workspace);
        const auto* generatedSun = static_cast<const Sun*>(generated.get());
        expect(generated && generated->IsA("Sun") && generated->Parent.lock().get() == workspace.get() &&
                   near(generatedSun->Angle.x, 135.0f, 1.0e-3f) &&
                   near(generatedSun->Angle.y, 35.264f, 1.0e-2f),
               "a legacy Direction generates a Sun that inherits its direction");
        expect(!lighting->legacyDirection.has_value() &&
                   !SceneRuntime::migrateLegacyLightingDirection(*workspace),
               "the migration runs only once");
    }

    return failures == 0 ? 0 : 1;
}


static ma_result noDeviceEngineInit(const ma_engine_config*, ma_engine* engine) {
    ma_engine_config config = ma_engine_config_init();
    config.noDevice = MA_TRUE;
    config.channels = 2;
    config.sampleRate = 48000;
    return ma_engine_init(&config, engine);
}

static void writeTestWav(const std::filesystem::path& path, double seconds, double amplitude) {
    const std::uint32_t sampleRate = 48000;
    const std::uint32_t frames = static_cast<std::uint32_t>(seconds * sampleRate);
    std::vector<std::int16_t> samples(frames);
    for (std::uint32_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        samples[i] = static_cast<std::int16_t>(
            32767.0 * amplitude * std::exp(-3.0 * t) * std::sin(2.0 * 3.14159265358979 * 440.0 * t));
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    const auto put32 = [&](std::uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    const auto put16 = [&](std::uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };
    out.write("RIFF", 4); put32(36 + frames * 2); out.write("WAVE", 4);
    out.write("fmt ", 4); put32(16); put16(1); put16(1); put32(sampleRate); put32(sampleRate * 2); put16(2); put16(16);
    out.write("data", 4); put32(frames * 2);
    out.write(reinterpret_cast<const char*>(samples.data()), static_cast<std::streamsize>(samples.size() * 2));
}

int runAudioDiagnosticsRegression() {
    namespace fs = std::filesystem;
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[AudioDiag] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    const fs::path wav = fs::temp_directory_path() / "recubin_audio_diag_test.wav";
    writeTestWav(wav, 0.5, 0.8);
    const std::string wavPath = AssetPath::toStored(wav);

    // 波形解析
    const auto analysis = AudioDiagnostics::analyzeWaveform(wavPath);
    expect(analysis.ok && std::abs(analysis.duration - 0.5) < 0.01 && std::abs(analysis.peak - 0.8f) < 0.02f,
           "waveform analysis reads duration and peak");
    const auto cuts = AudioDiagnostics::analyzeCuts(analysis, 0.2);
    expect(cuts.size() == 2 && std::abs(cuts[0].time - 0.2) < 1.0e-9 && std::abs(cuts[1].time - 0.4) < 1.0e-9,
           "cut analysis lists a cut every interval");

    AudioService* const previousInstance = AudioService::instance;
    AudioService::instance = nullptr;
    {
        AudioService audio({noDeviceEngineInit, ma_sound_group_init, ma_sound_group_uninit, ma_engine_uninit});
        expect(audio.initialize(), "the no-device engine initializes");
        auto& diag = AudioDiagnostics::get();
        expect(diag.tapInstalled(), "the output tap is installed");
        diag.clear();
        diag.setEnabled(true);

        auto workspace = std::make_shared<Workspace>();
        // 100 stud = 5 m の位置（距離減衰は 1 / (1 + 5 * 0.1) = 1 / 1.5）
        auto holder = std::make_shared<Cube>(Vector3(100, 0, 0), Vector3(1, 1, 1));
        workspace->addChild(holder);
        auto sound = std::make_shared<Sound>(audio);
        sound->Name = "Gun";
        sound->setVolume(1.0f);
        holder->addChild(sound);
        sound->setPosition(Vector3(0, 0, 0));
        sound->loadFromFile(wavPath);
        expect(std::abs(sound->getLength() - 0.5f) < 0.01f, "the test sound loads");
        expect(audio.liveSounds().size() == 1, "the sound is registered with the audio service");

        // 連射（0.2秒ごとに Reset + Play）を、16.7msのフレームで駆動する。
        const auto runShots = [&](int frames) {
            std::vector<float> buffer(800 * 2);
            double time = 0.0, nextShot = 0.0;
            std::vector<float> output;
            for (int frame = 0; frame < frames; ++frame) {
                if (time >= nextShot - 1.0e-9) {
                    sound->reset();
                    sound->play();
                    nextShot += 0.2;
                }
                audio.updateSounds(Vector3(0, 0, 0), Vector3(1, 0, 0));
                ma_uint64 got = 0;
                ma_engine_read_pcm_frames(&audio.engine, buffer.data(), 800, &got);
                output.insert(output.end(), buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(got * 2));
                time += 800.0 / 48000.0;
            }
            return output;
        };
        const auto peakOf = [](const std::vector<float>& samples) {
            float peak = 0.0f;
            for (const float sample : samples) peak = std::max(peak, std::fabs(sample));
            return peak;
        };

        const auto spatialOutput = runShots(60);
        // 距離5での減衰: 1 / (1 + 5 * 0.1) = 0.667。パンは右へ振り切る（左右の合計は一定ではないので上限だけ見る）。
        const float spatialPeak = peakOf(spatialOutput);
        expect(spatialPeak > 0.3f && spatialPeak < 0.8f * 0.667f * 1.05f + 0.01f,
               "distance attenuation is applied to the rendered output");
        expect(diag.stats().blocks > 0 && diag.stats().maxPeak > 0.3f && diag.stats().nonFiniteBlocks == 0,
               "the tap measured the output blocks");
        expect(diag.stats().maxDelta > 0.0f, "the tap measured sample-to-sample deltas");

        const auto& events = diag.events();
        const auto playEvents = std::count_if(events.begin(), events.end(),
            [](const AudioDiag::SoundEvent& e) { return e.call == "Play"; });
        const auto resetEvents = std::count_if(events.begin(), events.end(),
            [](const AudioDiag::SoundEvent& e) { return e.call == "Reset"; });
        expect(playEvents >= 4 && playEvents == resetEvents, "Play/Reset calls are logged as events");
        const bool laterPlaysAreNoOps = std::any_of(events.begin(), events.end(),
            [](const AudioDiag::SoundEvent& e) { return e.call == "Play" && e.playingBefore && e.playingAfter; });
        expect(laterPlaysAreNoOps, "a Play while already playing is logged with playing before and after");
        expect(!diag.soundSeries().empty() && diag.soundSeries().begin()->second.size() >= 50,
               "per-frame sound state is sampled");
        const auto snapshot = diag.latestSnapshots().begin()->second;
        expect(std::abs(snapshot.distance - 100.0f) < 0.01f && std::abs(snapshot.mixVolume - 1.0f / 1.5f) < 0.01f,
               "the snapshot reports the listener distance and the attenuated volume");

        // Play/Volume変更が、距離減衰を無視した素のVolumeを設定しない（連射の「ぷっ」の回帰）。
        {
            sound->stop();
            sound->reset();
            sound->play();
            const float expectedMix = 1.0f / 1.5f;
            expect(std::abs(sound->debugSnapshot().appliedVolume - expectedMix) < 0.01f,
                   "Play() starts at the attenuated volume, not the raw Volume");
            sound->setVolume(0.9f);
            expect(std::abs(sound->debugSnapshot().appliedVolume - 0.9f / 1.5f) < 0.01f,
                   "changing Volume keeps the distance attenuation");
            sound->setVolume(1.0f);
            audio.updateSounds(Vector3(0, 0, 0), Vector3(1, 0, 0));
        }

        // クローンが Speed / PreservePitch / SoundGroup を落とさない。
        {
            sound->setSpeed(2.0f);
            sound->setSoundGroup("BGM");
            auto copy = std::static_pointer_cast<Sound>(sound->clone());
            expect(copy && std::abs(copy->getSpeed() - 2.0f) < 1.0e-6f && copy->getSoundGroup() == "BGM",
                   "Sound.clone() keeps Speed and SoundGroup");
            sound->setSpeed(1.0f);
            sound->setSoundGroup("SFX");
        }

        diag.settings().bypassSpatial = true;
        diag.clear();
        diag.setEnabled(true);
        const auto bypassOutput = runShots(60);
        diag.settings().bypassSpatial = false;
        expect(peakOf(bypassOutput) > spatialPeak * 1.2f,
               "bypassing the spatial mix gives the unattenuated (louder) output");

        const std::string report = diag.buildReport();
        const std::string csv = diag.buildCsv();
        expect(report.find("Audio debug report") != std::string::npos &&
                   report.find("Last events") != std::string::npos &&
                   csv.find("time,frames,peakL") != std::string::npos,
               "the report and CSV are produced");

        diag.setEnabled(false);
        diag.clear();
        sound.reset();
        holder.reset();
        workspace.reset();
    }
    expect(!AudioDiagnostics::get().tapInstalled(), "the tap is removed when the audio service shuts down");
    AudioService::instance = previousInstance;
    std::error_code removeError;
    fs::remove(wav, removeError);
    return failures == 0 ? 0 : 1;
}
