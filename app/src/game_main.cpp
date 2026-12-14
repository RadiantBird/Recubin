#include <GL/glew.h>
#include <GLFW/glfw3.h>

#ifdef _WIN32
    #include <windows26.h>
#endif

#ifdef __APPLE__
    #include <mach-o/dyld.h>
#endif

#include <Instances/System.hpp>
#include <Instances/Workspace.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/AppImage.hpp>
#include <Instances/Decal.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/Weather.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/ChatService.hpp>
#include <Instances/PathfindingService.hpp>

#include <Core/Physics.hpp>
#include <Core/Renderer.hpp>
#include <Core/LuauEngine.hpp>
#include <Core/SceneLoader.hpp>
#include <Core/SceneRuntime.hpp>
#ifdef RECUBIN_SDL_GPU_PREVIEW
#include <Core/SdlScenePreview.hpp>
#include <Core/SdlInputBackend.hpp>
#include <Core/SdlImGuiBackend.hpp>
#include <Core/GameGuiDrawing.hpp>
#include <Core/SdlGameGuiResources.hpp>
#include <Core/SdlSurfaceGuiRenderer.hpp>
#include <Core/ScreenGuiLayout.hpp>
#include <Core/TerrainStreamer.hpp>
#endif
#include <Core/RuntimeFrame.hpp>
#include <Core/AudioService.hpp>
#include <Core/GLFWInputBackend.hpp>
#include <Core/SystemState.hpp>
#include <Editor/NullEditorManager.hpp>
#include <Network/NetworkManager.hpp>
#include <Network/NetworkIdentity.hpp>
#include <Network/Replication.hpp>
#include <include/imgui/imgui.h>

#include <Util/Logger.hpp>
#include <Util/AssetPath.hpp>
#include <Util/RuntimeContentRoot.hpp>
#include <Util/FrameProfiler.hpp>
#include <Util/AssetGuard.hpp>
#include <Util/Platform.hpp>
#include <Util/IPlatform.hpp>
#include <Util/RuntimeLaunchArgs.hpp>
#include <Util/PngWriter.hpp>
#include <Core/SelfCheck.hpp>
#include <Util/RuntimeFileSystem.hpp>
#include <Util/SystemExtensionPermissions.hpp>
#include <Util/YamlLoadResult.hpp>
#include <include/imgui/imgui_impl_glfw.h>
#include <include/imgui/imgui_impl_opengl3.h>
#include <yaml-cpp/yaml.h>
#include "include/stb_image.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <chrono>
#include <iostream>
#include <fstream>
#include <string>
#include <string_view>
#include <filesystem>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// ===================================================
//  startup.yaml からゲーム設定を読み込む
// ===================================================
struct GameConfig {
    std::string gameName  = "Recubin Game";
    std::string startScene = "assets/scenes/game.rcbn";
    bool debugLog = false; // ランタイムのコンソールを表示するかどうか（未実装）
    std::string stunServer;
    std::string rendezvousServer;
    // todo: debugLogの書き込み処理を追加しておく
};

// ===================================================
//  --host [listen-port] でルーム作成、--connect <room-code> で参加する。
//  --direct-host <port> / --direct-connect <host:port> で直接接続する。
//  引数なしなら従来通りNetworkRole::Offlineのまま動作する。
// ===================================================
static constexpr uint16_t kDefaultStunPort = 3478;
static constexpr uint16_t kDefaultRendezvousPort = 3479;

struct NetworkLaunchArgs {
    bool asHost = false;
    bool asClient = false;
    bool asDirectHost = false;
    bool asDirectClient = false;
    bool valid = true;
    std::string roomCode;
    std::string directHost;
    uint16_t directPort = 0;
    uint16_t listenPort = 0;
    std::string stunServer;
    std::string rendezvousServer;
    bool debugInjectNaNAvatarBatch = false; // 実機検証専用: HostがNaN座標のAvatarBatchを追加送信する
};

struct ConsoleChatQueue {
    std::mutex mutex;
    std::deque<std::string> lines;
};

static bool parsePort(std::string_view value, bool allowZero, uint16_t& port) {
    if (value.empty()) return false;
    uint32_t parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
        parsed > 65535 || (!allowZero && parsed == 0)) {
        return false;
    }
    port = static_cast<uint16_t>(parsed);
    return true;
}

static bool isValidDirectHost(const std::string& host) {
    if (host.empty() || host.size() > 253 ||
        host.front() == '.' || host.back() == '.') {
        return false;
    }
    size_t labelStart = 0;
    while (labelStart < host.size()) {
        const size_t labelEnd = host.find('.', labelStart);
        const size_t end = labelEnd == std::string::npos ? host.size() : labelEnd;
        if (end == labelStart || end - labelStart > 63 ||
            host[labelStart] == '-' || host[end - 1] == '-') {
            return false;
        }
        for (size_t index = labelStart; index < end; ++index) {
            const unsigned char c = static_cast<unsigned char>(host[index]);
            if (!std::isalnum(c) && c != '-') return false;
        }
        if (labelEnd == std::string::npos) break;
        labelStart = labelEnd + 1;
    }

    bool allNumericOrDots = true;
    for (const unsigned char c : host) {
        if (!std::isdigit(c) && c != '.') {
            allNumericOrDots = false;
            break;
        }
    }
    if (!allNumericOrDots || host.find('.') == std::string::npos) return true;

    size_t start = 0;
    int octets = 0;
    while (start < host.size()) {
        const size_t dot = host.find('.', start);
        const size_t end = dot == std::string::npos ? host.size() : dot;
        uint32_t octet = 0;
        const std::string_view value(host.data() + start, end - start);
        const auto result = std::from_chars(value.data(), value.data() + value.size(), octet);
        if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
            octet > 255 || ++octets > 4) {
            return false;
        }
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return octets == 4;
}

static bool parseDirectEndpoint(const std::string& value,
                                std::string& host,
                                uint16_t& port) {
    const size_t colon = value.find(':');
    if (colon == std::string::npos || colon != value.rfind(':') ||
        colon == 0 || colon + 1 >= value.size()) {
        return false;
    }
    host = value.substr(0, colon);
    return isValidDirectHost(host) &&
           parsePort(std::string_view(value).substr(colon + 1), false, port);
}

static NetworkLaunchArgs parseNetworkArgs(int argc, char* argv[]) {
    NetworkLaunchArgs args;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--host") {
            args.asHost = true;
            if (i + 1 < argc) {
                std::string maybePort = argv[i + 1];
                if (!maybePort.empty() && maybePort[0] != '-') {
                    if (!parsePort(maybePort, true, args.listenPort)) args.valid = false;
                    ++i;
                }
            }
        } else if (arg == "--connect") {
            args.asClient = true;
            if (i + 1 >= argc || argv[i + 1][0] == '-') {
                args.valid = false;
            } else {
                args.roomCode = argv[++i];
            }
        } else if (arg == "--direct-host") {
            args.asDirectHost = true;
            if (i + 1 >= argc ||
                !parsePort(argv[++i], false, args.directPort)) {
                args.valid = false;
            }
        } else if (arg == "--direct-connect") {
            args.asDirectClient = true;
            if (i + 1 >= argc ||
                !parseDirectEndpoint(argv[++i], args.directHost, args.directPort)) {
                args.valid = false;
            }
        } else if (arg == "--listen-port") {
            if (i + 1 >= argc ||
                !parsePort(argv[++i], true, args.listenPort)) {
                args.valid = false;
            }
        } else if (arg == "--stun") {
            if (i + 1 < argc) { args.stunServer = argv[i + 1]; ++i; }
        } else if (arg == "--rendezvous") {
            if (i + 1 < argc) { args.rendezvousServer = argv[i + 1]; ++i; }
        } else if (arg == "--debug-inject-nan-avatar-batch") {
            args.debugInjectNaNAvatarBatch = true;
        }
    }
    return args;
}

static bool parseServerAddress(const std::string& value,
                               uint16_t defaultPort,
                               std::string& host,
                               uint16_t& port) {
    if (value.empty()) return false;
    const size_t colon = value.rfind(':');
    if (colon == std::string::npos) {
        host = value;
        port = defaultPort;
        return true;
    }
    if (colon == 0 || colon + 1 >= value.size()) return false;
    host = value.substr(0, colon);
    try {
        const int parsed = std::stoi(value.substr(colon + 1));
        if (parsed <= 0 || parsed > 65535) return false;
        port = static_cast<uint16_t>(parsed);
    } catch (...) {
        return false;
    }
    return true;
}

#ifdef RECUBIN_SDL_GPU_PREVIEW
static bool clearSdlSwapchain(SDL_GPUCommandBuffer& command,
                              SDL_GPUTexture& swapchain,
                              std::string& error) {
    SDL_GPUColorTargetInfo target{};
    target.texture = &swapchain;
    target.load_op = SDL_GPU_LOADOP_CLEAR;
    target.store_op = SDL_GPU_STOREOP_STORE;
    target.clear_color = SDL_FColor{0.0f, 0.0f, 0.0f, 1.0f};
    SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(&command, &target, 1, nullptr);
    if (!pass) {
        error = std::string("SDL swapchain clear failed: ") + SDL_GetError();
        return false;
    }
    SDL_EndGPURenderPass(pass);
    return true;
}

static void blitSdlSceneFrameToArea(SDL_GPUCommandBuffer& command,
                                    SDL_GPUTexture& source,
                                    SDL_GPUTexture& destination,
                                    unsigned sourceWidth, unsigned sourceHeight,
                                    unsigned destinationX, unsigned destinationY,
                                    unsigned destinationWidth, unsigned destinationHeight) {
    SDL_GPUBlitInfo blit{};
    blit.source = {&source, 0, 0, 0, 0, sourceWidth, sourceHeight};
    blit.destination = {&destination, 0, 0, destinationX, destinationY,
                       destinationWidth, destinationHeight};
    blit.load_op = SDL_GPU_LOADOP_LOAD;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(&command, &blit);
}
#endif

// ===================================================
//  --self-check: パッケージ前後の比較用に、画面とインスタンスツリーを書き出す
// ===================================================
constexpr int SELF_CHECK_WIDTH = 960;
constexpr int SELF_CHECK_HEIGHT = 540;
constexpr int SELF_CHECK_FRAMES = 30;

// 原点付近を斜め上から見下ろす固定カメラ（RecubinTest --package-integrity の配置に合わせる）
static CFrame selfCheckCamera() {
    return CFrame(Vector3(0.0f, 14.0f, 34.0f), Quaternion::fromEuler(Vector3(-18.0f, 0.0f, 0.0f)));
}

static bool writeSelfCheckTree(const std::string& outputDir, Instance& root) {
    std::error_code error;
    std::filesystem::create_directories(std::filesystem::u8path(outputDir), error);
    std::ofstream file(std::filesystem::u8path(outputDir) / "tree.yaml", std::ios::binary);
    if (!file) {
        RCBN_ERROR("Self-check: cannot write tree.yaml to " << outputDir);
        return false;
    }
    file << SelfCheck::describeTree(root);
    return static_cast<bool>(file);
}

// 画面を入れ替える前のバックバッファを読み出し、PNG（目視用）と生RGBA（比較用）で保存する
static bool writeSelfCheckImage(const std::string& outputDir, GLFWwindow* window) {
    SelfCheck::Image image;
    glfwGetFramebufferSize(window, &image.width, &image.height);
    if (image.width <= 0 || image.height <= 0) {
        RCBN_ERROR("Self-check: framebuffer has no size");
        return false;
    }
    image.rgba.resize(static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, image.width, image.height, GL_RGBA, GL_UNSIGNED_BYTE, image.rgba.data());
    // 半透明の描画でバックバッファのアルファも書き換わるが、画面表示では使われないので不透明にする
    for (std::size_t i = 3; i < image.rgba.size(); i += 4) image.rgba[i] = 255;

    // PngWriter は glReadPixels と同じ下から上の並びを受け取る
    std::string pngError;
    const bool pngOk = PngWriter::writeRgba8(outputDir + "/render.png", image.width, image.height,
                                             image.rgba, &pngError);
    const bool rawOk = SelfCheck::writeRawImage(outputDir + "/render.rgba", image);
    if (!pngOk || !rawOk) {
        RCBN_ERROR("Self-check: cannot write render output: " << pngError);
        return false;
    }
    std::cout << "[SelfCheck] captured " << image.width << "x" << image.height << std::endl;
    return true;
}

static GameConfig loadStartup() {
    GameConfig cfg;
    const YamlLoadResult loaded = loadYamlFile("startup.yaml");
    if (!loaded.success) {
        // startup.yaml is optional, but a present and malformed file must not
        // fail silently and fall back to defaults.
        if (std::filesystem::exists("startup.yaml")) {
            RCBN_ERROR("Failed to load startup.yaml: " << loaded.error);
        }
        return cfg;
    }
    try {
        YAML::Node node = loaded.node;
        if (node["GameName"])   cfg.gameName   = node["GameName"].as<std::string>();
        if (node["StartScene"]) cfg.startScene = node["StartScene"].as<std::string>();
        if (node["DebugLog"])   cfg.debugLog   = node["DebugLog"].as<bool>();
        if (node["StunServer"]) cfg.stunServer = node["StunServer"].as<std::string>();
        if (node["RendezvousServer"]) cfg.rendezvousServer = node["RendezvousServer"].as<std::string>();
    } catch (const std::exception& error) {
        RCBN_ERROR("Invalid startup.yaml values: " << error.what());
    } catch (...) {
        RCBN_ERROR("Invalid startup.yaml values: unknown error");
    }
    return cfg;
}

#ifdef __APPLE__
// Finder launches an app with an unspecified working directory.  Resolve the
// bundle's Resources directory from the executable location before reading
// startup.yaml so all existing relative asset paths continue to work.
static void prepareMacBundleResources() {
    uint32_t bufferSize = 0;
    _NSGetExecutablePath(nullptr, &bufferSize);
    if (bufferSize == 0) return;

    std::vector<char> buffer(bufferSize + 1, '\0');
    if (_NSGetExecutablePath(buffer.data(), &bufferSize) != 0) return;

    std::error_code ec;
    const std::filesystem::path executable =
        std::filesystem::weakly_canonical(std::filesystem::path(buffer.data()), ec);
    if (ec) return;

    const auto resources = resolveRuntimeContentRoot(
        executable, RuntimeContentPlatform::MacOS, false,
        std::filesystem::is_regular_file(
            executable.parent_path().parent_path() / "Resources" / "startup.yaml", ec));
    if (resources) std::filesystem::current_path(*resources, ec);
}
#endif

#ifdef _WIN32
// Explorer starts an executable with an arbitrary CWD. Resolve packaged
// resources beside the runtime before reading startup.yaml.
static void prepareWindowsPackageResources() {
    std::vector<wchar_t> buffer(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, buffer.data(),
                                             static_cast<DWORD>(buffer.size()));
    if (length == 0 || length >= buffer.size()) return;
    const std::filesystem::path executable(std::wstring(buffer.data(), length));
    std::error_code ec;
    const auto packageRoot = resolveRuntimeContentRoot(
        executable, RuntimeContentPlatform::Windows, false,
        std::filesystem::is_regular_file(executable.parent_path() / L"startup.yaml", ec));
    if (packageRoot) std::filesystem::current_path(*packageRoot, ec);
}
#endif



// ===================================================
//  main
// ===================================================
int main(int argc, char* argv[]) {
    // コンソールの出力/入力コードページをUTF-8にする
    // (Windows日本語版等では既定のANSIコードページのままだと、UTF-8で書かれた
    //  ログやLuauのprint出力が文字化けする)
    getPlatform().setupConsoleUtf8();
    getPlatform().setupDllSearchPath();
    if (!Physics::configureBackendFromCommandLine(argc, argv)) return -1;

    const RuntimeLaunchArgs runtimeArgs = parseRuntimeLaunchArgs(argc, argv);
    if (!runtimeArgs.valid) {
        RCBN_ERROR("Invalid runtime arguments: " << runtimeArgs.error);
        return -1;
    }

    if (!runtimeArgs.scenePath.has_value()) {
#ifdef _WIN32
        prepareWindowsPackageResources();
#elif defined(__APPLE__)
        prepareMacBundleResources();
#endif
    }
    GameConfig cfg = loadStartup();
    if (runtimeArgs.scenePath.has_value()) {
        std::error_code sceneError;
        if (!std::filesystem::is_regular_file(AssetPath::fromStored(*runtimeArgs.scenePath), sceneError)) {
            RCBN_ERROR("Invalid --scene path: " << *runtimeArgs.scenePath);
            return -1;
        }
        cfg.startScene = *runtimeArgs.scenePath;
    }
    if (runtimeArgs.windowTitle.has_value()) cfg.gameName = *runtimeArgs.windowTitle;

    // ---- ルームコード/STUNネットワーク起動引数 ----
    NetworkLaunchArgs netArgs = parseNetworkArgs(argc, argv);
    const int networkModeCount =
        static_cast<int>(netArgs.asHost) + static_cast<int>(netArgs.asClient) +
        static_cast<int>(netArgs.asDirectHost) + static_cast<int>(netArgs.asDirectClient);
    if (!netArgs.valid || networkModeCount > 1) {
        RCBN_ERROR("Invalid network arguments: choose one of --host, --connect, "
                   "--direct-host, or --direct-connect and use valid ports");
        return -1;
    }
    const bool networkRequested = networkModeCount == 1;
    const bool sdlRuntime = runtimeArgs.gpuDriver && !runtimeArgs.gpuPreview;
    if (sdlRuntime && (runtimeArgs.uiAutomationScene || runtimeArgs.uiAutomationSettings)) {
        RCBN_ERROR("--gpu-driver does not support runtime UI automation");
        return -1;
    }
#ifndef RECUBIN_SDL_GPU_PREVIEW
    if (sdlRuntime) {
        RCBN_ERROR("--gpu-driver requires an xmake build with --sdl-gpu-preview=y");
        return -1;
    }
#endif
    if (runtimeArgs.gpuPreview) {
        if (networkRequested || runtimeArgs.editorTest || runtimeArgs.uiAutomationScene ||
            runtimeArgs.uiAutomationSettings) {
            RCBN_ERROR("--gpu-preview is a scene preview and requires a standalone launch");
            return -1;
        }
#ifdef RECUBIN_SDL_GPU_PREVIEW
        return runSdlScenePreview(cfg.startScene, cfg.gameName,
                                  runtimeArgs.gpuDriver.value_or(SdlGpuDriver::Auto), runtimeArgs.selfCheckDir);
#else
        RCBN_ERROR("--gpu-preview requires an xmake build with --sdl-gpu-preview=y");
        return -1;
#endif
    }
    if (runtimeArgs.editorTest &&
        (!runtimeArgs.scenePath.has_value() || !runtimeArgs.windowTitle.has_value() ||
         !netArgs.asDirectClient || netArgs.directHost != "127.0.0.1")) {
        RCBN_ERROR("Invalid --editor-test usage: requires --scene, --window-title, "
                   "and --direct-connect 127.0.0.1:<port>");
        return -1;
    }
    // System.UseNetwork is loaded from the scene, so networking starts after loadAndBind.

    // 標準入力はblockingなので、レンダー/ネットワークスレッドから分離する。
    // readerはゲーム本体を参照せずshared queueだけを所有するため、getline待ちのまま
    // ウィンドウを閉じてもjoinで終了を妨げない。
    std::shared_ptr<ConsoleChatQueue> consoleChat;
    if (networkRequested) {
        consoleChat = std::make_shared<ConsoleChatQueue>();
        std::thread([queue = consoleChat]() {
            std::string line;
            while (std::getline(std::cin, line)) {
                std::lock_guard<std::mutex> lock(queue->mutex);
                queue->lines.push_back(std::move(line));
            }
        }).detach();
        std::cout << "[Chat] Type a message and press Enter (maximum 512 UTF-8 bytes)." << std::endl;
    }

    // 通常ランタイムはゲームフォルダ(cwd)外のアセット読み込みを禁止する。
    // localhost専用のEditorテストクライアントだけは、未パッケージの絶対アセットを
    // Editorと同様に参照できるようAssetGuardを有効化しない。
    // AssetGuard is configured after Scene bind, once System's external-file
    // permission is known.

    // ---- ウィンドウ作成 ----
#ifdef _WIN32
    if (!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
        SetProcessDPIAware();
    }
#endif
    const bool selfCheck = runtimeArgs.selfCheckDir.has_value();
    GLFWwindow* window = nullptr;
    std::unique_ptr<IInputBackend> input;
#ifdef RECUBIN_SDL_GPU_PREVIEW
    std::unique_ptr<SdlGpuWindow> sdlWindow;
    std::unique_ptr<SdlLiveScene> sdlScene;
    std::unique_ptr<ImGuiContext, void(*)(ImGuiContext*)> sdlImGuiContext(nullptr, ImGui::DestroyContext);
    std::unique_ptr<SdlImGuiBackend> sdlImGui;
    std::unique_ptr<SdlGameGuiResources> sdlGuiResources;
    std::unique_ptr<SdlSurfaceGuiRenderer> sdlSurfaceGui;
    if (sdlRuntime) {
        sdlWindow = std::make_unique<SdlGpuWindow>();
        SdlGpuWindowConfig config;
        config.title = cfg.gameName.c_str();
        config.width = selfCheck ? SELF_CHECK_WIDTH : 1280;
        config.height = selfCheck ? SELF_CHECK_HEIGHT : 720;
        config.visible = !selfCheck;
        config.present = !selfCheck;
        config.createWindowOffscreen = selfCheck;
        config.driver = *runtimeArgs.gpuDriver;
        config.shaderFormats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                               SDL_GPU_SHADERFORMAT_MSL;
        std::string error;
        if (!sdlWindow->initialize(config, &error)) {
            RCBN_ERROR("SDL GPU runtime initialization failed: " << error);
            return -1;
        }
        sdlScene = std::make_unique<SdlLiveScene>();
        if (!sdlScene->initialize(*sdlWindow->device(), error)) {
            RCBN_ERROR("SDL GPU scene initialization failed: " << error);
            return -1;
        }
        input = std::make_unique<SDLInputBackend>(sdlWindow->window());
        sdlImGuiContext.reset(ImGui::CreateContext());
        if (!sdlImGuiContext) {
            RCBN_ERROR("SDL GPU runtime ImGui context creation failed");
            return -1;
        }
        ImGui::SetCurrentContext(sdlImGuiContext.get());
        ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_ViewportsEnable;
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().LogFilename = nullptr;
        sdlImGui = std::make_unique<SdlImGuiBackend>();
        if (!sdlImGui->initialize(*sdlImGuiContext, *sdlWindow->window(), *sdlWindow->device(),
                                  SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, error)) {
            RCBN_ERROR("SDL GPU runtime ImGui initialization failed: " << error);
            return -1;
        }
        sdlGuiResources = std::make_unique<SdlGameGuiResources>(*sdlWindow->device());
        sdlGuiResources->initializeFonts();
        sdlSurfaceGui = std::make_unique<SdlSurfaceGuiRenderer>(*sdlWindow->device());
        RCBN_LOG("SDL GPU runtime: " << sdlWindow->driverName());
    }
#endif
    if (!sdlRuntime) {
        if (!glfwInit()) return -1;
        // Mac対応: OpenGL 4.1 Core Profileを明示指定（macOSは未指定だとレガシー2.1しか得られない）
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 1);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
        // --self-check: 非表示ウィンドウ・固定サイズで描画し、結果を書き出して終了する
        if (selfCheck) glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
        window = selfCheck
            ? glfwCreateWindow(SELF_CHECK_WIDTH, SELF_CHECK_HEIGHT, cfg.gameName.c_str(), nullptr, nullptr)
            : glfwCreateWindow(1280, 720, cfg.gameName.c_str(), nullptr, nullptr);
        if (!window) { glfwTerminate(); return -1; }
        glfwMakeContextCurrent(window);
        glfwSwapInterval(selfCheck ? 0 : 1);
        glewExperimental = GL_TRUE; // Core Profileで必要
        if (glewInit() != GLEW_OK) return -1;
        input = std::make_unique<GLFWInputBackend>(window);
    }

    // ---- コアシステム初期化 ----
    std::unique_ptr<Renderer> renderer;
    auto audioService = std::make_unique<AudioService>();
    auto system       = std::make_shared<System>();
    auto luauEngine   = std::make_unique<LuauEngine>();
    auto user         = std::make_shared<User>(std::move(input));

    NullEditorManager* runtimeEditorPtr = nullptr;
    if (window) {
        renderer = std::make_unique<Renderer>();
        renderer->init(window);
        auto runtimeEditor = std::make_unique<NullEditorManager>();
        runtimeEditorPtr = runtimeEditor.get();
        renderer->editor = std::move(runtimeEditor);
    }

    if (!audioService->initialize()) {
        RCBN_LOG("[ERROR] Failed to initialize AudioService.");
        return -1;
    }

    // ---- シーンのロード（共通初期化） ----
    auto bound     = SceneRuntime::loadAndBind(cfg.startScene, system, user, *luauEngine, window);
    if (bound.loadStatus != SceneLoader::LoadStatus::Success &&
        !(cfg.startScene.empty() && bound.loadStatus == SceneLoader::LoadStatus::NotFound)) {
        std::cerr << "[Runtime] Scene load failed: " << bound.loadMessage << std::endl;
        return -1;
    }
    auto workspaces = bound.workspaces;
    auto workspace  = bound.workspace;
    // ロード直後（スクリプト実行・物理更新の前）のツリーを書き出す
    if (selfCheck && !writeSelfCheckTree(*runtimeArgs.selfCheckDir, *system)) return -1;

    auto runtimeFs = std::make_shared<RuntimeFileSystem>(
        system->EnableExternalFileAccess);
    luauEngine->setRuntimeFileSystem(runtimeFs);
    if (runtimeArgs.editorTest) {
        std::cout << "[EditorTest] AssetGuard disabled for localhost editor test client."
                  << std::endl;
    } else if (!system->EnableExternalFileAccess) {
        AssetGuard::enableSandbox(std::filesystem::current_path());
    }

    // Consent is deliberately checked after binding the scene (so the live
    // System flags are authoritative), but before network/physics/scripts.
    if (!runtimeArgs.editorTest) {
        SystemExtensionPermissions permissions{
            system->EnableIOAPI, system->EnableIPCAPI, system->EnableExternalFileAccess};
        const auto applicationRoot = runtimeFs->root();
        const bool anyEnabled = permissions.io || permissions.ipc || permissions.external;
        if (!anyEnabled) {
            if (!SystemExtensionConsent::write(applicationRoot, permissions))
                RCBN_WARN("System extension receipt could not be written; it will be retried.");
        } else if (SystemExtensionConsent::shouldWarn(applicationRoot, permissions)) {
            // 非表示ウィンドウでは同意ダイアログに応答できず止まるため、自己チェックは失敗にする
            if (selfCheck) {
                RCBN_ERROR("Self-check cannot answer the system extension consent dialog");
                return -1;
            }
            bool continueRuntime = false;
            bool quitRuntime = false;
#ifdef RECUBIN_SDL_GPU_PREVIEW
            if (sdlWindow) {
                std::string message = "This game requests the following system extensions:";
                if (permissions.io) message += "\nI/O API: read and write game data files.";
                if (permissions.ipc) message += "\nIPC API: communicate with external processes.";
                if (permissions.external) message += "\nExternal File Access: access files outside the game data directory.";
                const SDL_MessageBoxButtonData buttons[] = {
                    {0, 1, "Continue"},
                    {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, "Quit"}
                };
                SDL_MessageBoxData dialog{};
                dialog.flags = SDL_MESSAGEBOX_WARNING;
                dialog.window = sdlWindow->window();
                dialog.title = "System extensions";
                dialog.message = message.c_str();
                dialog.numbuttons = 2;
                dialog.buttons = buttons;
                int selected = 0;
                if (!SDL_ShowMessageBox(&dialog, &selected)) {
                    RCBN_ERROR("System extension consent dialog failed: " << SDL_GetError());
                    return -1;
                }
                continueRuntime = selected == 1;
                quitRuntime = !continueRuntime;
            }
#endif
            while (!continueRuntime && !quitRuntime && window && !glfwWindowShouldClose(window)) {
                glfwPollEvents();
                ImGui_ImplOpenGL3_NewFrame();
                ImGui_ImplGlfw_NewFrame();
                ImGui::NewFrame();
                const ImGuiViewport* viewport = ImGui::GetMainViewport();
                ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_Always, ImVec2(.5f, .5f));
                ImGui::SetNextWindowSize(ImVec2(520.f, 0.f), ImGuiCond_Always);
                ImGui::Begin("System extensions###SystemExtensionConsent", nullptr,
                    ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                    ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);
                ImGui::TextWrapped("This game requests the following system extensions:");
                if (permissions.io) ImGui::BulletText("I/O API - read and write game data files.");
                if (permissions.ipc) ImGui::BulletText("IPC API - communicate with external processes.");
                if (permissions.external) ImGui::BulletText("External File Access - access files outside the game data directory.");
                ImGui::Spacing();
                ImGui::TextWrapped("These permissions may read, modify, or communicate outside the game sandbox.");
                if (ImGui::Button("Continue", ImVec2(120, 0))) continueRuntime = true;
                ImGui::SameLine();
                if (ImGui::Button("Quit", ImVec2(120, 0))) quitRuntime = true;
                ImGui::End();
                ImGui::Render();
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                glfwSwapBuffers(window);
            }
            if (!continueRuntime) {
                if (window) {
                    glfwDestroyWindow(window);
                    glfwTerminate();
                }
                return 0;
            }
            if (!SystemExtensionConsent::write(applicationRoot, permissions))
                RCBN_WARN("System extension receipt could not be written; it will be shown next launch.");
        }
    }

    // Networked games do not start scripts, character spawning, physics, or replication
    // until the host-authoritative PeerId is known.
    if (system->UseNetwork && networkRequested) {
        const bool directMode = netArgs.asDirectHost || netArgs.asDirectClient;
        bool configOk = true;
        bool started = false;
        if (directMode) {
            started = netArgs.asDirectHost
                ? NetworkManager::get().startHost(netArgs.directPort)
                : NetworkManager::get().connect(
                    netArgs.directHost, netArgs.directPort, netArgs.listenPort);
        } else {
            NatConfig natConfig;
            natConfig.listenPort = netArgs.listenPort;
            const std::string stun =
                netArgs.stunServer.empty() ? cfg.stunServer : netArgs.stunServer;
            const std::string rendezvous =
                netArgs.rendezvousServer.empty() ? cfg.rendezvousServer : netArgs.rendezvousServer;
            configOk =
                parseServerAddress(stun, kDefaultStunPort, natConfig.stunHost, natConfig.stunPort) &&
                parseServerAddress(rendezvous, kDefaultRendezvousPort,
                                   natConfig.rendezvousHost, natConfig.rendezvousPort);
            if (configOk) {
                started = netArgs.asHost
                    ? NetworkManager::get().createRoom(natConfig)
                    : NetworkManager::get().joinRoom(netArgs.roomCode, natConfig);
            } else {
                RCBN_ERROR("NetworkManager: MissingConfig: configure StunServer and RendezvousServer");
            }
        }
        if (!started) {
            const ConnectionError error = configOk
                ? NetworkManager::get().getConnectionError()
                : ConnectionError::MissingConfig;
            if (window) glfwTerminate();
            return -(10 + static_cast<int>(error));
        }

        auto lastTick = std::chrono::steady_clock::now();
        bool networkWindowClosed = false;
        while (true) {
            const auto now = std::chrono::steady_clock::now();
            const float delta = std::chrono::duration<float>(now - lastTick).count();
            NetworkManager::get().update(delta);
            lastTick = now;
#ifdef RECUBIN_SDL_GPU_PREVIEW
            if (sdlWindow) {
                SDL_Event event;
                while (SDL_PollEvent(&event)) {
                    if (event.type == SDL_EVENT_QUIT ||
                        event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                        networkWindowClosed = true;
                    }
                    SDLInputBackend::processEvent(event);
                }
            } else
#endif
            {
                if (glfwWindowShouldClose(window)) networkWindowClosed = true;
                glfwPollEvents();
            }
            const ConnectionState state = NetworkManager::get().getConnectionState();
            if (networkWindowClosed || state == ConnectionState::Connected ||
                state == ConnectionState::Failed) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        if (NetworkManager::get().getConnectionState() == ConnectionState::Failed) {
            const ConnectionError error = NetworkManager::get().getConnectionError();
            RCBN_ERROR("Network startup failed: "
                       << NetworkManager::connectionErrorToString(error));
            NetworkManager::get().shutdown();
            if (window) glfwTerminate();
            return -(10 + static_cast<int>(error));
        }
        if (networkWindowClosed) {
            NetworkManager::get().shutdown();
            if (window) glfwTerminate();
            return 0;
        }
        if (netArgs.asHost) {
            std::cout << "[Network] Room code: "
                      << NetworkManager::get().getRoomCode() << std::endl;
        }
    }

    if (system->UseNetwork && networkRequested) {
        const PeerId id = NetworkManager::get().getLocalPeerId();
        if (id == 0 || !user->applyNetworkIdentity(id)) {
            RCBN_ERROR("Failed to apply canonical local network identity");
            NetworkManager::get().shutdown();
            if (window) glfwTerminate();
            return -1;
        }
        const std::string characterName = NetworkIdentity::characterName(id);
        if (workspace->children.contains(characterName)) {
            RCBN_ERROR("Canonical local character collision for " << characterName);
            NetworkManager::get().shutdown();
            if (window) glfwTerminate();
            return -1;
        }
    }
    std::shared_ptr<ChatService> chatService;
    if (auto it = system->children.find("ChatService"); it != system->children.end()) {
        chatService = std::dynamic_pointer_cast<ChatService>(it->second);
    }
    // Chat is a network feature.  ChatService still exists for Luau/API
    // compatibility, but the runtime overlay must not be installed when the
    // scene explicitly disables networking.
    if (chatService && system->UseNetwork) {
        chatService->onSendRequested = [](const std::string& text) {
            NetworkManager::get().sendChatMessage(text);
        };
        if (renderer) renderer->setChatService(chatService);
    }

    SceneRuntime::applyDefaultCameraMode(*system, *user);

    // 全Workspaceの物理初期化
    for (auto& ws : workspaces) {
        if (!ws->getPhysicsEngine()) ws->initPhysics();
    }

    // 古い形式のYAML対応: System直下のLightingを見つけたら、WorkspaceのLightingにプロパティを移して削除
    for (auto it = system->children.begin(); it != system->children.end(); ) {
        if (it->second->IsA("Lighting")) {
            auto oldLighting = std::static_pointer_cast<Lighting>(it->second);
            for (auto& [n, child] : workspace->children) {
                if (child->IsA("Lighting")) {
                    auto wsLighting = std::static_pointer_cast<Lighting>(child);
                    wsLighting->legacyDirection = oldLighting->legacyDirection;
                    wsLighting->brightness = oldLighting->brightness;
                    break;
                }
            }
            it = system->children.erase(it);
            break;
        } else {
            ++it;
        }
    }
    // 上の移行で旧Directionを持つLightingが現れうるため、Sunへの引き継ぎをここでも行う。
    for (const auto& ws : workspaces) SceneRuntime::migrateLegacyLightingDirection(*ws);
    ReplicationManager replication(workspace, user, system.get());
    if (netArgs.debugInjectNaNAvatarBatch) {
        if (netArgs.asHost || netArgs.asDirectHost)
            replication.setDebugInjectNaNAvatarBatch(true);
        else
            RCBN_WARN("--debug-inject-nan-avatar-batch is ignored unless started as host");
    }
    NetworkManager::get().onGameMessage = [&](uint8_t type, const uint8_t* payload, size_t len, PeerId senderId) {
        replication.onGameMessage(type, payload, len, senderId);
    };
    NetworkManager::get().onChatMessage = [chatService, &luauEngine](PeerId senderId, const std::string& text) {
        std::cout << "[Chat][Peer " << senderId << "] " << text << std::endl;
        if (chatService) {
            chatService->receiveMessage(senderId, text);
            luauEngine->fireChatMessage(chatService.get(), senderId, text);
        }
    };

    Physics::s_touchCallback = [&](BaseCube* a, BaseCube* b) {
        luauEngine->onTouched(a, b);
    };
    Physics::s_touchEndCallback = [&](BaseCube* a, BaseCube* b) {
        luauEngine->onTouchEnded(a, b);
    };
    NetworkManager::get().onRoleChanged = [&](NetworkRole oldRole, NetworkRole newRole) {
        RCBN_LOG("NetworkManager: role changed " << NetworkManager::roleToString(oldRole)
                  << " -> " << NetworkManager::roleToString(newRole));
        luauEngine->fireNetworkRoleChanged(oldRole, newRole);
        replication.onNetworkRoleChanged(oldRole, newRole);
    };
    if (renderer) {
        renderer->m_onButtonActivated = [&](GuiButton* btn) {
            luauEngine->onGuiButtonActivated(btn);
        };
    }

    auto syncCharacterWorkspace = [&] {
        Workspace* characterWorkspace = user->getCharacterWorkspace();
        if (!characterWorkspace || characterWorkspace == workspace.get()) return;
        workspace = std::static_pointer_cast<Workspace>(characterWorkspace->shared_from_this());
        if (!workspace->getPhysicsEngine()) workspace->initPhysics();
        replication.setWorkspace(workspace);
        luauEngine->setGlobalInstance("workspace", workspace);
        luauEngine->setWorkspace(workspace);
    };

    // ---- ゲーム開始 ----
    // 先にスクリプトを実行開始する
    luauEngine->executeWorkspaceScripts(*workspace);
    luauEngine->executeSystemScripts();

    // その後にキャラクターをスポーンする
    if (system->AutoSpawnPlayerCharacter) {
        user->spawnCharacter(system.get(), workspace.get());
    }
    audioService->playAutoPlaySounds();
    if (user->character) workspace->addChild(user->character);

    // ランタイムは常にプレイ状態。エディターと違いフラグを設定する箇所が無いため明示する
    // （ProximityPrompt 表示・キー判定・GUIボタンのクリック・物理の enqueue 経路に必要）
    SystemState::get().isPlaying       = true;
    SystemState::get().viewportFocused = true;
    SystemState::get().inputState      = InputState::Gameplay;

    using FrameClock = std::chrono::steady_clock;
    auto lastFrame = FrameClock::now();
    float effectTime = 0.0f;
    int networkExitCode = 0;

    // --self-check: 固定カメラ・固定dtで SELF_CHECK_FRAMES フレーム進め、最後のフレームを読み出す
    int selfCheckFrame = 0;
    bool selfCheckCaptured = false;
    bool selfCheckCaptureOk = false;
    if (selfCheck) {
        user->setControlMode(User::ControlMode::Program);
        if (renderer) renderer->m_beforeSwap = [&](GLFWwindow* target) {
            if (selfCheckFrame + 1 < SELF_CHECK_FRAMES || selfCheckCaptured) return;
            selfCheckCaptured = true;
            selfCheckCaptureOk = writeSelfCheckImage(*runtimeArgs.selfCheckDir, target);
        };
    }

    // ---- メインループ（常にプレイ状態） ----
    while (!window || !glfwWindowShouldClose(window)) {
        auto now = FrameClock::now();
        float deltaTime = std::chrono::duration<float>(now - lastFrame).count();
        lastFrame       = now;
        if (selfCheck) deltaTime = 1.0f / 60.0f;  // 実行時間に左右されない固定dt
        effectTime += deltaTime;
        SystemState::get().deltaTime = deltaTime;
        bool focused = true;
        bool hovered = true;
#ifdef RECUBIN_SDL_GPU_PREVIEW
        if (sdlWindow) {
            SDL_Window* nativeWindow = sdlWindow->window();
            const auto windowId = SDL_GetWindowID(nativeWindow);
            bool closing = false;
            SDL_Event event;
            while (SDL_PollEvent(&event)) {
                SDLInputBackend::processEvent(event);
                if (sdlImGui) sdlImGui->processEvent(event);
                closing = closing || event.type == SDL_EVENT_QUIT ||
                    (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED && event.window.windowID == windowId);
            }
            if (closing) break;
            const auto flags = SDL_GetWindowFlags(nativeWindow);
            focused = (flags & SDL_WINDOW_INPUT_FOCUS) != 0;
            hovered = (flags & SDL_WINDOW_MOUSE_FOCUS) != 0;
            int width = 0;
            int height = 0;
            int pixelWidth = 0;
            int pixelHeight = 0;
            if (SDL_GetWindowSize(nativeWindow, &width, &height) && width > 0 && height > 0 &&
                SDL_GetWindowSizeInPixels(nativeWindow, &pixelWidth, &pixelHeight) &&
                pixelWidth > 0 && pixelHeight > 0) {
                user->setGameViewport(0, 0, static_cast<float>(width), static_cast<float>(height),
                    static_cast<float>(pixelWidth) / pixelHeight, user->cpos,
                    user->forward, user->right, user->up,
                    width * 0.5, height * 0.5, focused);
            }
        }
#endif
        syncCharacterWorkspace();

        // ---- ネットワークポーリング（物理更新より前＝受信内容を反映してからシミュレートする） ----
        NetworkManager::get().update(deltaTime);
        if (NetworkManager::get().getConnectionState() == ConnectionState::Failed) {
            const ConnectionError error = NetworkManager::get().getConnectionError();
            RCBN_ERROR("Network connection failed: "
                       << NetworkManager::connectionErrorToString(error));
            networkExitCode = -(10 + static_cast<int>(error));
            break;
        }
        // ナビメッシュ生成中も完了通知と接続維持は進めるが、世界シミュレーションは止める。
        luauEngine->pollPathfindingRequests();
        bool navMeshBusy = PathfindingService::IsBuildActive();
        const PeerId authoritativeId = NetworkManager::get().isActive()
            ? NetworkManager::get().getLocalPeerId() : 0;
        if (authoritativeId != 0 && user->peerId != authoritativeId) {
            if (!user->applyNetworkIdentity(authoritativeId)) {
                RCBN_ERROR("Canonical identity rename failed after authority change");
                break;
            }
        }
        if (consoleChat) {
            std::deque<std::string> pending;
            {
                std::lock_guard<std::mutex> lock(consoleChat->mutex);
                pending.swap(consoleChat->lines);
            }
            for (const auto& line : pending) {
                if (NetworkManager::get().getLocalPeerId() == 0) {
                    std::cout << "[Chat] Not connected yet; message was not sent." << std::endl;
                } else {
                    if (chatService) chatService->sendMessage(line);
                }
            }
        }

        // レプリケーション(受信姿勢の適用と自姿勢の送信)。物理更新より前に行う
        if (!navMeshBusy)
            replication.update(deltaTime, workspace->getPhysicsEngine());
        if (replication.hasFatalIdentityError()) break;

        const bool debugInput = runtimeEditorPtr && runtimeEditorPtr->isDebugCapturingKeyboard();
        const bool chatInput = renderer &&
            (renderer->isChatCapturingKeyboard() || ImGui::GetIO().WantTextInput);
        const bool uiInput = chatInput || debugInput;
        SystemState::get().viewportFocused = focused && !uiInput;

        if (!navMeshBusy) {
            FrameProfiler::get().beginSection("simulation");
            const bool simulationOk = RuntimeFrame::simulateScripts(
                *luauEngine, *workspace, deltaTime,
                workspace->getPhysicsEngine());
            syncCharacterWorkspace();
            FrameProfiler::get().endSection("simulation");
            if (!simulationOk) break;
        }
        navMeshBusy = PathfindingService::IsBuildActive();
        if (luauEngine->consumeSafetyHaltRequest()) break;

        // エディタが存在しないため、常にゲームプレイ入力として扱う
        // L キーでの Free/Character 切り替えは System.AllowControlModeSwitch で許可されたゲームだけ
        // RuntimeFrame consumes exit requests even while NavMesh work pauses
        // gameplay input, matching the original runtime loop.
        if (!RuntimeFrame::processInput(
                *user, *workspace, *system, deltaTime,
                focused && !uiInput, hovered && !uiInput, focused && !uiInput, uiInput)) break;

        // ---- Workspace切り替え（User:RequestWorkspaceSwitch）。System.AllowWorkspaceSwitch が false なら要求を捨てる ----
        if (!navMeshBusy && user->consumeWorkspaceSwitchRequest() && system->AllowWorkspaceSwitch) {
            workspaces = SceneRuntime::collectWorkspaces(system);
            std::vector<Workspace*> ptrs;
            for (auto& ws : workspaces) ptrs.push_back(ws.get());
            if (ptrs.size() > 1) {
                auto it = std::find(ptrs.begin(), ptrs.end(), workspace.get());
                Workspace* next = (it != ptrs.end() && std::next(it) != ptrs.end())
                    ? *std::next(it) : ptrs.front();
                if (next != workspace.get()) {
                    if (user->character && !user->moveCharacterToWorkspace(*next)) continue;
                    workspace = std::static_pointer_cast<Workspace>(next->shared_from_this());
                    if (!workspace->getPhysicsEngine()) workspace->initPhysics();
                    replication.setWorkspace(workspace);
                    luauEngine->setGlobalInstance("workspace", workspace);
                    luauEngine->setWorkspace(workspace);
                }
            }
        }

        // 再生中のAnimationを評価し、対象Cubeのcframeを上書きする(main.cppの対応処理と同じ)
        // workspace内の全Humanoid(NPC含む)が対象
        if (!navMeshBusy)
            RuntimeFrame::simulateAfterInput(*user, *workspace, deltaTime,
                                             workspace->getPhysicsEngine(), sdlRuntime);

        if (selfCheck) user->setCameraCFrame(selfCheckCamera());
#ifdef RECUBIN_SDL_GPU_PREVIEW
        if (sdlWindow) {
            std::string error;
            if (selfCheck && selfCheckFrame + 1 >= SELF_CHECK_FRAMES) {
                const auto terrainDeadline = FrameClock::now() + std::chrono::seconds(30);
                const auto terrainSettled = [](const Terrain* terrain) {
                    return !terrain || !terrain->Enabled || terrain->DataPath.empty() ||
                           (terrain->streamer && terrain->streamer->isSettled());
                };
                // Finish async geometry without advancing the fixed simulation frames.
                while (!std::ranges::all_of(workspace->getRenderTerrains(), terrainSettled)) {
                    RuntimeFrame::updateTerrainForUser(*user, *workspace, true);
                    if (FrameClock::now() >= terrainDeadline) {
                        RCBN_ERROR("SDL GPU runtime capture timed out waiting for Terrain");
                        networkExitCode = -1;
                        break;
                    }
                    SDL_Delay(1);
                }
                if (networkExitCode != 0) break;
            }
            if (!sdlScene->sync(*workspace, error)) {
                RCBN_ERROR("SDL GPU scene update failed: " << error);
                networkExitCode = -1;
                break;
            }
            auto frame = sdlWindow->beginFrame(&error);
            if (!frame) {
                RCBN_ERROR("SDL GPU frame acquisition failed: " << error);
                networkExitCode = -1;
                break;
            }
            if (!selfCheck && !frame.swapchain) {
                if (!sdlWindow->cancel(frame, &error)) {
                    RCBN_ERROR("SDL GPU frame cancellation failed: " << error);
                    networkExitCode = -1;
                    break;
                }
                SDL_Delay(16);
                FrameProfiler::get().endFrame();
                continue;
            }
            if (sdlImGui) {
                if (!sdlImGui->beginFrame(error)) {
                    RCBN_ERROR("SDL GPU runtime ImGui frame failed: " << error);
                    if (!sdlWindow->submit(frame, nullptr, &error)) RCBN_ERROR(error);
                    networkExitCode = -1;
                    break;
                }
                sdlGuiResources->prepareFonts(*workspace);
                ImGui::NewFrame();
                if (!sdlSurfaceGui->bake(*workspace, *frame.command, *sdlImGui,
                                         sdlGuiResources->drawing(), error)) {
                    RCBN_ERROR("SDL GPU runtime SurfaceGui bake failed: " << error);
                    ImGui::EndFrame();
                    if (!sdlWindow->submit(frame, nullptr, &error)) RCBN_ERROR(error);
                    networkExitCode = -1;
                    break;
                }
            }
            const unsigned windowWidth = selfCheck ? SELF_CHECK_WIDTH : frame.width;
            const unsigned windowHeight = selfCheck ? SELF_CHECK_HEIGHT : frame.height;
            ScreenGuiLayout::Rect lockedArea{
                0.0f, 0.0f, static_cast<float>(windowWidth), static_cast<float>(windowHeight)};
            const bool aspectLocked = !selfCheck &&
                ScreenGuiLayout::lockedAspectArea(
                    *workspace, lockedArea, lockedArea);
            const unsigned drawWidth = static_cast<unsigned>(std::max(1.0f, lockedArea.w));
            const unsigned drawHeight = static_cast<unsigned>(std::max(1.0f, lockedArea.h));
            const Matrix4 projection = sdlSceneViewProjection(
                *user, static_cast<float>(drawWidth) / drawHeight);
            if (!sdlScene->draw(*workspace, projection, user->cpos, user->forward, user->up,
                                60.0f, effectTime, *frame.command, drawWidth, drawHeight,
                                error, {}, &sdlSurfaceGui->layers())) {
                RCBN_ERROR("SDL GPU scene draw failed: " << error);
                if (sdlImGui) ImGui::EndFrame();
                if (!sdlWindow->submit(frame, nullptr, &error)) RCBN_ERROR(error);
                networkExitCode = -1;
                break;
            }
            if (sdlImGui) {
                int logicalWindowWidth = static_cast<int>(windowWidth);
                int logicalWindowHeight = static_cast<int>(windowHeight);
                SDL_GetWindowSize(sdlWindow->window(), &logicalWindowWidth, &logicalWindowHeight);
                const float pixelScaleX = static_cast<float>(windowWidth) /
                    static_cast<float>((std::max)(1, logicalWindowWidth));
                const float pixelScaleY = static_cast<float>(windowHeight) /
                    static_cast<float>((std::max)(1, logicalWindowHeight));
                const float logicalWidth = static_cast<float>((std::max)(1, logicalWindowWidth));
                const float logicalHeight = static_cast<float>((std::max)(1, logicalWindowHeight));
                const float logicalAreaX = lockedArea.x / pixelScaleX;
                const float logicalAreaY = lockedArea.y / pixelScaleY;
                const float logicalAreaWidth = lockedArea.w / pixelScaleX;
                const float logicalAreaHeight = lockedArea.h / pixelScaleY;
                GameGuiRenderContext context = GameGuiDrawing::makeContext(
                    logicalAreaX, logicalAreaY, logicalAreaWidth, logicalAreaHeight,
                    user->cpos, user->forward, user->right, user->up,
                    drawHeight > 0 ? static_cast<float>(drawWidth) /
                        static_cast<float>(drawHeight) : 1.0f,
                    false);
                const bool inputEnabled = focused;
                ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
                ImGui::SetNextWindowSize(ImVec2(logicalWidth, logicalHeight), ImGuiCond_Always);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
                ImGui::Begin("##RecubinGameGui", nullptr,
                    ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                    ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus |
                    ImGuiWindowFlags_NoBackground);
                bool activated = false;
                GameGuiDrawing::draw(*workspace, user.get(), context, sdlGuiResources->drawing(),
                    [&](GuiButton* button) {
                        activated = true;
                        luauEngine->onGuiButtonActivated(button);
                    },
                    inputEnabled);
                if (inputEnabled && !activated && (!aspectLocked ||
                    ScreenGuiLayout::Rect{logicalAreaX, logicalAreaY,
                        logicalAreaWidth, logicalAreaHeight}.contains(ImGui::GetMousePos().x,
                                                                       ImGui::GetMousePos().y))) {
                    if (auto* button = sdlSurfaceGui->clickedButton(*workspace, context)) {
                        luauEngine->onGuiButtonActivated(button);
                    }
                }
                ImGui::End();
                ImGui::PopStyleVar();
                ImGui::Render();
                if (!sdlImGui->render(*ImGui::GetDrawData(), *frame.command,
                                      *sdlScene->colorTarget(), error, true)) {
                    RCBN_ERROR("SDL GPU runtime ImGui render failed: " << error);
                    if (!sdlWindow->submit(frame, nullptr, &error)) RCBN_ERROR(error);
                    networkExitCode = -1;
                    break;
                }
            }
            if (frame.swapchain) {
                if (!clearSdlSwapchain(*frame.command, *frame.swapchain, error)) {
                    RCBN_ERROR(error);
                    networkExitCode = -1;
                    break;
                }
                if (aspectLocked) {
                    blitSdlSceneFrameToArea(*frame.command, *sdlScene->colorTarget(),
                        *frame.swapchain, drawWidth, drawHeight,
                        static_cast<unsigned>(lockedArea.x),
                        static_cast<unsigned>(lockedArea.y),
                        drawWidth, drawHeight);
                } else {
                    blitSdlSceneFrame(*frame.command, *sdlScene->colorTarget(),
                                      *frame.swapchain, drawWidth, drawHeight);
                }
            }
            if (selfCheck && selfCheckFrame + 1 >= SELF_CHECK_FRAMES) {
                selfCheckCaptured = true;
                selfCheckCaptureOk = captureSdlSceneFrame(*sdlWindow, frame, sdlScene->colorTarget(),
                    drawWidth, drawHeight, *runtimeArgs.selfCheckDir, error);
                if (!selfCheckCaptureOk) RCBN_ERROR("SDL GPU capture failed: " << error);
            } else if (!sdlWindow->submit(frame, nullptr, &error)) {
                RCBN_ERROR("SDL GPU frame submission failed: " << error);
                networkExitCode = -1;
                break;
            }
        } else
#endif
        {
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            renderer->render(*user, window, *workspace);
        }
        if (selfCheck && selfCheckCaptured) {
            if (!selfCheckCaptureOk) networkExitCode = -1;
            break;
        }
        if (selfCheck) ++selfCheckFrame;

        audioService->updateSounds(user->cpos, user->right);
        FrameProfiler::get().endFrame();
    }

    // ---- クリーンアップ ----
    NetworkManager::get().shutdown();
    NetworkManager::get().onRoleChanged = nullptr;
    NetworkManager::get().onGameMessage = nullptr;
    NetworkManager::get().onChatMessage = nullptr;
    if (chatService) chatService->onSendRequested = nullptr;
    luauEngine->cancelAllTasks();
    SceneRuntime::releaseTerrainStreamers(workspaces);
    for (auto& ws : workspaces) {
        if (ws && ws->getPhysicsEngine()) {
            ws->getPhysicsEngine()->clearCubes();
            ws->setPhysicsEngine(nullptr);
        }
    }
    workspace.reset();
    workspaces.clear();
    system.reset();

    if (window) glfwTerminate();
    return networkExitCode;
}
