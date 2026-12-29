#include <Core/Packager.hpp>
#include <Core/AssetDependencies.hpp>
#include <Core/FeatureGates.hpp>
#include <Util/AssetPath.hpp>
#include <Util/LuauCompile.hpp>
#include <Core/LuarCompiler.hpp>
#include <yaml-cpp/yaml.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_map>
#include <vector>

#ifdef __APPLE__
    #include "include/stb_image.h"
#endif

namespace fs = std::filesystem;

// ---- helpers ----

static bool endsWith(const std::string& s, const std::string& suffix) {
    if (s.size() < suffix.size()) return false;
    return s.rfind(suffix) == s.size() - suffix.size();
}

static bool isScript(const std::string& path) {
    return endsWith(path, ".luau") || endsWith(path, ".lua") || endsWith(path, ".luar");
}

static bool isShader(const std::string& path) {
    return endsWith(path, ".glsl");
}

static std::string assetSubdir(const std::string& path) {
    std::string ext = AssetPath::toStored(AssetPath::fromStored(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    if (ext == ".mp3" || ext == ".wav" || ext == ".ogg" || ext == ".flac")
        return "assets/sound";
    if (ext == ".luau" || ext == ".lua" || ext == ".luar" || ext == ".luauc")
        return "assets/scripts";
    if (ext == ".glb" || ext == ".gltf")
        return "assets/models";
    if (ext == ".rcanim")
        return "assets/anims";
    if (ext == ".glsl")
        return "assets/effects";
    if (ext == ".dll")
        return "assets/process";
    return "assets/image";
}

static bool isAnimationClip(const std::string& path) {
    std::string ext = AssetPath::toStored(AssetPath::fromStored(path).extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    return ext == ".rcanim";
}

// Editor recovery data must never leak into a packaged game.
static bool isAutosavePath(const fs::path& path) {
    for (const auto& component : path) {
        if (component == ".autosave") return true;
    }
    return false;
}

// Copy a file, creating parent dirs as needed. Returns false on error.
static bool copyFile(const fs::path& src, const fs::path& dst,
                     std::function<void(const std::string&)>& log) {
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (ec) { log("[WARN] mkdir failed: " + AssetPath::toStored(dst.parent_path())); }
    fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        log("[WARN] Copy failed: " + AssetPath::toStored(src) + " -> " + AssetPath::toStored(dst) + " : " + ec.message());
        return false;
    }
    return true;
}

static bool writeTextFile(const fs::path& path, const std::string& contents,
                          std::function<void(const std::string&)>& log) {
    std::ofstream output(path, std::ios::out | std::ios::trunc);
    const std::string storedPath = AssetPath::toStored(path);
    if (!output.is_open()) {
        log("[ERROR] Failed to open output file: " + storedPath);
        return false;
    }

    output.write(contents.data(), static_cast<std::streamsize>(contents.size()));
    if (!output) {
        log("[ERROR] Failed to write output file: " + storedPath);
        return false;
    }

    output.flush();
    if (!output) {
        log("[ERROR] Failed to flush output file: " + storedPath);
        return false;
    }

    output.close();
    if (output.fail()) {
        log("[ERROR] Failed to close output file: " + storedPath);
        return false;
    }

    return true;
}

static bool copyDirectoryWithoutAutosave(const fs::path& src, const fs::path& dst,
                                         std::function<void(const std::string&)>& log) {
    std::error_code ec;
    fs::create_directories(dst, ec);
    if (ec) {
        log("[WARN] Terrain mkdir failed: " + AssetPath::toStored(dst) + " : " + ec.message());
        return false;
    }
    for (fs::directory_iterator it(src, ec), end; !ec && it != end; it.increment(ec)) {
        const fs::path entry = it->path();
        if (entry.filename() == ".autosave") {
            log("[WARN] Skipping editor autosave directory: " + AssetPath::toStored(entry));
            continue;
        }
        const fs::path target = dst / entry.filename();
        if (it->is_directory(ec)) {
            if (!copyDirectoryWithoutAutosave(entry, target, log)) return false;
        } else if (it->is_regular_file(ec) && !copyFile(entry, target, log)) {
            return false;
        }
    }
    if (ec) {
        log("[WARN] Terrain directory enumeration failed: " + AssetPath::toStored(src) +
            " : " + ec.message());
        return false;
    }
    return true;
}

// Compile a .luau/.luar source file to .luauc bytecode in-process. Returns output path, or "" on failure.
// .luar is first transpiled to Luau (resolving !include), so the packaged game needs no Luar DLL.
static std::string compileLuauInProc(const fs::path& src, const fs::path& dstDir,
                                      const std::vector<std::string>& extraMutableGlobals,
                                      std::function<void(const std::string&)>& log) {
    std::error_code ec;
    fs::create_directories(dstDir, ec);

    std::ifstream f(src, std::ios::binary);
    if (!f) {
        log("[WARN] Cannot read script: " + AssetPath::toStored(src));
        return "";
    }
    std::string source((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());

    if (src.extension() == ".luar") {
        source = LuarCompiler::instance().compile(source, src.string());
        if (source.empty()) {
            log("[WARN] Luar transpile failed (" + AssetPath::toStored(src.filename()) + ")");
            return "";
        }
    }

    size_t bytecodeSize = 0;
    char* bytecode = LuauCompile::compile(source, bytecodeSize, extraMutableGlobals);

    // First byte == 0 means compile error; rest of buffer is the error message
    if (!bytecode || bytecodeSize == 0 || (unsigned char)bytecode[0] == 0) {
        std::string errMsg = (bytecode && bytecodeSize > 1)
            ? std::string(bytecode + 1, bytecodeSize - 1)
            : "unknown compile error";
        if (bytecode) free(bytecode);
        log("[WARN] Compile failed (" + AssetPath::toStored(src.filename()) + "): " + errMsg);
        return "";
    }

    fs::path outPath = dstDir / AssetPath::fromStored(AssetPath::toStored(src.stem()) + ".luauc");
    std::ofstream out(outPath, std::ios::binary);
    out.write(bytecode, (std::streamsize)bytecodeSize);
    free(bytecode);
    return AssetPath::toStored(outPath);
}

// candidate が base の内側(base 自身は含まない)にあるか。字句的な正規化のみで判定する。
static bool isInsideDirectory(const fs::path& base, const fs::path& candidate) {
    const fs::path relative = candidate.lexically_normal().lexically_relative(base.lexically_normal());
    if (relative.empty() || relative == ".") return false;
    return *relative.begin() != "..";
}

// コピー先(正規化・小文字化) -> 元パス の対応表。異なる元パスが同じコピー先になるのを防ぐ。
using DestinationTable = std::unordered_map<std::string, std::string>;

static std::string destinationKey(const fs::path& path) {
    std::string key = AssetPath::toStored(path.lexically_normal());
    std::transform(key.begin(), key.end(), key.begin(), ::tolower);
    return key;
}

static std::string sourceKey(const fs::path& source) {
    return AssetPath::toStored(source.lexically_normal());
}

// 別の元パスが使用済みでなければ true。
static bool isDestinationFree(const DestinationTable& used, const fs::path& dst, const std::string& source) {
    const auto found = used.find(destinationKey(dst));
    return found == used.end() || found->second == source;
}

// wanted が他の元パスと衝突するなら stem_1.ext, stem_2.ext ... (ディレクトリは name_1 ...) を選び、予約する。
static fs::path reserveDestination(DestinationTable& used, const fs::path& wanted,
                                   const fs::path& source, bool isDirectory) {
    const std::string src = sourceKey(source);
    fs::path chosen = wanted;
    for (int i = 1; !isDestinationFree(used, chosen, src); ++i) {
        const std::string suffix = "_" + std::to_string(i);
        if (isDirectory) {
            chosen = wanted.parent_path() / (wanted.filename().generic_string() + suffix);
        } else {
            chosen = wanted.parent_path() / (wanted.stem().generic_string() + suffix +
                                             wanted.extension().generic_string());
        }
    }
    used[destinationKey(chosen)] = src;
    return chosen;
}

// スクリプトの出力先ディレクトリを選ぶ。出力(.luauc)とフォールバックのソースコピーの
// どちらも他の元パスと衝突しない dstDir を返し、両方を予約する。
static fs::path reserveScriptDirectory(DestinationTable& used, const fs::path& baseDir,
                                       const fs::path& source) {
    const std::string src = sourceKey(source);
    const std::string stem = AssetPath::toStored(source.stem());
    const fs::path filename = source.filename();
    fs::path dstDir = baseDir;
    for (int i = 1;
         !isDestinationFree(used, dstDir / AssetPath::fromStored(stem + ".luauc"), src) ||
         !isDestinationFree(used, dstDir / filename, src);
         ++i) {
        dstDir = baseDir / ("dup_" + std::to_string(i));
    }
    used[destinationKey(dstDir / AssetPath::fromStored(stem + ".luauc"))] = src;
    used[destinationKey(dstDir / filename)] = src;
    return dstDir;
}

// ファイル参照のキーは AssetDependencies と共有する（Image や Weather の環境音などを集め損ねないため）
static bool hasKey(const std::vector<std::string_view>& keys, const std::string& key) {
    return std::find(keys.begin(), keys.end(), key) != keys.end();
}
static bool isFileKey(const std::string& key) { return hasKey(AssetDependencies::fileKeys(), key); }
static bool isSequenceKey(const std::string& key) { return hasKey(AssetDependencies::sequenceKeys(), key); }
static bool isDirectoryKey(const std::string& key) { return hasKey(AssetDependencies::directoryKeys(), key); }
static YAML::Node findYamlMapValue(const YAML::Node& map, const char* key);

// Walk YAML tree and collect file-referencing values for given keys.
// out: vector of (yamlNodeRef-like info isn't trackable, so we collect string paths)
// DataPath はディレクトリ参照（Terrainのチャンク保存先）のため、ファイルパスとは別に dirPaths に集める。
static void collectPaths(const YAML::Node& node, std::vector<std::string>& paths,
                         std::vector<std::string>& dirPaths,
                         std::vector<std::string>& fragmentShaderPaths,
                         std::vector<std::string>* processDllPaths = nullptr,
                         bool processNode = false,
                         bool* processMissingDll = nullptr) {
    if (node.IsMap()) {
        const YAML::Node classNode = findYamlMapValue(node, "ClassName");
        const bool isProcess = processNode || (classNode.IsScalar() &&
            classNode.as<std::string>("") == "Process");
        const bool processRequiresDll = isProcess &&
            (!findYamlMapValue(node, "Enabled") ||
             findYamlMapValue(node, "Enabled").as<bool>(true));
        bool sawProcessDllPath = false;
        for (auto it = node.begin(); it != node.end(); ++it) {
            std::string key = it->first.as<std::string>();
            if (isFileKey(key) && it->second.IsScalar()) {
                if (isProcess && key == "ContentPath") continue;
                std::string v = it->second.as<std::string>();
                if (processNode && key == "DllPath") sawProcessDllPath = true;
                if (processRequiresDll && key == "DllPath" && v.empty()) {
                    if (processMissingDll) *processMissingDll = true;
                    continue;
                }
                if (!v.empty()) {
                    if (key == "FragmentShaderFile") {
                        fragmentShaderPaths.push_back(v);
                    } else {
                        paths.push_back(v);
                    }
                    if (isProcess && key == "DllPath" && processDllPaths)
                        processDllPaths->push_back(v);
                }
            } else if (isSequenceKey(key) && it->second.IsSequence()) {
                const YAML::Node skyboxPaths = it->second;
                for (const auto& elem : skyboxPaths) {
                    if (elem.IsScalar()) {
                        std::string v = elem.as<std::string>();
                        if (!v.empty()) paths.push_back(v);
                    }
                }
            } else if (isDirectoryKey(key) && it->second.IsScalar()) {
                std::string v = it->second.as<std::string>();
                if (!v.empty()) dirPaths.push_back(v);
            } else {
                const bool isProcessProperties = processRequiresDll && key == "Properties";
                collectPaths(it->second, paths, dirPaths, fragmentShaderPaths, processDllPaths,
                             isProcessProperties, processMissingDll);
            }
        }
        if (processNode && processRequiresDll && !sawProcessDllPath &&
            processMissingDll) {
            *processMissingDll = true;
        }
    } else if (node.IsSequence()) {
        for (const auto& child : node) {
            collectPaths(child, paths, dirPaths, fragmentShaderPaths, processDllPaths, false,
                         processMissingDll);
        }
    }
}

// Rewrite file-referencing paths inside a YAML node tree.
// pathMap: old absolute/relative path -> new relative path inside the package
static void rewritePaths(YAML::Node node,
                         const std::unordered_map<std::string, std::string>& pathMap,
                         const std::unordered_map<std::string, std::string>& shaderPathMap) {
    if (node.IsMap()) {
        for (auto it = node.begin(); it != node.end(); ++it) {
            std::string key = it->first.as<std::string>();
            if ((isFileKey(key) || isDirectoryKey(key)) && it->second.IsScalar()) {
                std::string v = it->second.as<std::string>();
                const auto& references = key == "FragmentShaderFile" ? shaderPathMap : pathMap;
                auto found = references.find(v);
                it->second = found != references.end()
                    ? found->second : AssetPath::normalize(v);
            } else if (isSequenceKey(key) && it->second.IsSequence()) {
                YAML::Node seq = it->second;
                for (std::size_t i = 0; i < seq.size(); ++i) {
                    if (seq[i].IsScalar()) {
                        std::string v = seq[i].as<std::string>();
                        auto found = pathMap.find(v);
                        seq[i] = found != pathMap.end()
                            ? found->second : AssetPath::normalize(v);
                    }
                }
            } else {
                rewritePaths(it->second, pathMap, shaderPathMap);
            }
        }
    } else if (node.IsSequence()) {
        for (auto child : node) {
            rewritePaths(child, pathMap, shaderPathMap);
        }
    }
}

// The first AppImage directly under Root is also the application icon.  Keep
// this separate from the recursive asset walk: nested AppImages are runtime
// images, not the bundle icon.
static YAML::Node findYamlMapValue(const YAML::Node& map, const char* key) {
    if (!map.IsMap()) return {};
    for (auto it = map.begin(); it != map.end(); ++it) {
        if (it->first.IsScalar() && it->first.as<std::string>() == key) {
            return it->second;
        }
    }
    return {};
}

static std::string findRootAppIconPath(const YAML::Node& sceneNode) {
    const YAML::Node root = findYamlMapValue(sceneNode, "Root");
    if (!root.IsMap()) return {};
    const YAML::Node children = findYamlMapValue(root, "Children");
    if (!children.IsSequence()) return {};

    for (const auto& child : children) {
        const YAML::Node className = findYamlMapValue(child, "ClassName");
        if (!className.IsScalar() || className.as<std::string>() != "AppImage") {
            continue;
        }
        const YAML::Node iconPath = findYamlMapValue(findYamlMapValue(child, "Properties"), "IconPath");
        if (iconPath.IsScalar()) return iconPath.as<std::string>();
        return {};
    }
    return {};
}

static std::string findLegacyWalkContentPath(const YAML::Node& sceneNode) {
    const YAML::Node recubin = findYamlMapValue(sceneNode, "recubin");
    const YAML::Node animations = findYamlMapValue(recubin, "animations");
    const YAML::Node walk = findYamlMapValue(animations, "r6_walk");
    const YAML::Node contentPath = findYamlMapValue(walk, "ContentPath");
    return contentPath.IsScalar() ? contentPath.as<std::string>() : std::string();
}

static void collectWorkspaceGlobalNames(const YAML::Node& node, std::vector<std::string>& names) {
    if (!node) {
        return;
    }
    if (node.IsMap()) {
        const YAML::Node className = findYamlMapValue(node, "ClassName");
        if (className.IsScalar() && className.as<std::string>("") == "Workspace") {
            const YAML::Node nameNode = findYamlMapValue(node, "Name");
            std::string workspaceName = "Workspace";
            if (nameNode.IsScalar()) {
                workspaceName = nameNode.as<std::string>();
            }
            if (!workspaceName.empty() &&
                std::find(names.begin(), names.end(), workspaceName) == names.end()) {
                names.push_back(workspaceName);
            }
        }
        for (auto it = node.begin(); it != node.end(); ++it) {
            collectWorkspaceGlobalNames(it->second, names);
        }
        return;
    }
    if (node.IsSequence()) {
        for (const auto& child : node) {
            collectWorkspaceGlobalNames(child, names);
        }
    }
}

#ifdef __APPLE__
struct IconPng {
    std::vector<unsigned char> bytes;
};

static void appendBigEndian32(std::vector<unsigned char>& output, std::uint32_t value) {
    output.push_back(static_cast<unsigned char>((value >> 24) & 0xff));
    output.push_back(static_cast<unsigned char>((value >> 16) & 0xff));
    output.push_back(static_cast<unsigned char>((value >> 8) & 0xff));
    output.push_back(static_cast<unsigned char>(value & 0xff));
}

static std::uint32_t crc32(const unsigned char* data, std::size_t size) {
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t i = 0; i < size; ++i) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static std::uint32_t adler32(const std::vector<unsigned char>& data) {
    constexpr std::uint32_t kAdlerMod = 65521;
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (unsigned char value : data) {
        a = (a + value) % kAdlerMod;
        b = (b + a) % kAdlerMod;
    }
    return (b << 16) | a;
}

static void appendPngChunk(std::vector<unsigned char>& png,
                           const char type[4],
                           const std::vector<unsigned char>& data) {
    appendBigEndian32(png, static_cast<std::uint32_t>(data.size()));
    const std::size_t typeOffset = png.size();
    png.insert(png.end(), type, type + 4);
    png.insert(png.end(), data.begin(), data.end());
    appendBigEndian32(png, crc32(png.data() + typeOffset, 4 + data.size()));
}

// Encode RGBA pixels as a PNG without depending on zlib or external tools.
// Stored DEFLATE blocks are intentionally used here: icons are small and this
// keeps the packager portable across every supported macOS installation.
static bool encodeRgbaPng(const std::vector<unsigned char>& rgba,
                          int size,
                          IconPng& output,
                          std::string& error) {
    if (size <= 0 || rgba.size() != static_cast<std::size_t>(size) * size * 4) {
        error = "invalid RGBA buffer size";
        return false;
    }

    std::vector<unsigned char> scanlines;
    scanlines.reserve(static_cast<std::size_t>(size) * (1 + size * 4));
    for (int y = 0; y < size; ++y) {
        scanlines.push_back(0); // PNG filter type: none
        const auto begin = rgba.begin() + static_cast<std::size_t>(y) * size * 4;
        scanlines.insert(scanlines.end(), begin, begin + size * 4);
    }

    std::vector<unsigned char> compressed{0x78, 0x01}; // zlib, no compression
    std::size_t offset = 0;
    while (offset < scanlines.size()) {
        const std::size_t blockSize = std::min<std::size_t>(65535, scanlines.size() - offset);
        const bool finalBlock = offset + blockSize == scanlines.size();
        compressed.push_back(finalBlock ? 0x01 : 0x00);
        const auto length = static_cast<std::uint16_t>(blockSize);
        compressed.push_back(static_cast<unsigned char>(length & 0xff));
        compressed.push_back(static_cast<unsigned char>((length >> 8) & 0xff));
        const auto inverse = static_cast<std::uint16_t>(~length);
        compressed.push_back(static_cast<unsigned char>(inverse & 0xff));
        compressed.push_back(static_cast<unsigned char>((inverse >> 8) & 0xff));
        compressed.insert(compressed.end(), scanlines.begin() + offset,
                          scanlines.begin() + offset + blockSize);
        offset += blockSize;
    }
    appendBigEndian32(compressed, adler32(scanlines));

    output.bytes = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    std::vector<unsigned char> header(13, 0);
    header[3] = static_cast<unsigned char>(size & 0xff);
    header[2] = static_cast<unsigned char>((size >> 8) & 0xff);
    header[1] = static_cast<unsigned char>((size >> 16) & 0xff);
    header[0] = static_cast<unsigned char>((size >> 24) & 0xff);
    header[7] = header[3];
    header[6] = header[2];
    header[5] = header[1];
    header[4] = header[0];
    header[8] = 8;  // bit depth
    header[9] = 6;  // RGBA
    appendPngChunk(output.bytes, "IHDR", header);
    appendPngChunk(output.bytes, "IDAT", compressed);
    appendPngChunk(output.bytes, "IEND", {});
    return true;
}

static bool resizeToSquareRgba(const unsigned char* source,
                               int sourceWidth,
                               int sourceHeight,
                               int size,
                               std::vector<unsigned char>& output,
                               std::string& error) {
    if (!source || sourceWidth <= 0 || sourceHeight <= 0 || size <= 0) {
        error = "invalid decoded image dimensions";
        return false;
    }

    output.assign(static_cast<std::size_t>(size) * size * 4, 0);
    const double scale = std::min(static_cast<double>(size) / sourceWidth,
                                  static_cast<double>(size) / sourceHeight);
    const int drawWidth = std::max(1, static_cast<int>(std::round(sourceWidth * scale)));
    const int drawHeight = std::max(1, static_cast<int>(std::round(sourceHeight * scale)));
    const int offsetX = (size - drawWidth) / 2;
    const int offsetY = (size - drawHeight) / 2;

    for (int y = 0; y < drawHeight; ++y) {
        const double sourceY = std::clamp((y + 0.5) * sourceHeight / drawHeight - 0.5,
                                          0.0, static_cast<double>(sourceHeight - 1));
        const int y0 = static_cast<int>(sourceY);
        const int y1 = std::min(y0 + 1, sourceHeight - 1);
        const double fy = sourceY - y0;
        for (int x = 0; x < drawWidth; ++x) {
            const double sourceX = std::clamp((x + 0.5) * sourceWidth / drawWidth - 0.5,
                                              0.0, static_cast<double>(sourceWidth - 1));
            const int x0 = static_cast<int>(sourceX);
            const int x1 = std::min(x0 + 1, sourceWidth - 1);
            const double fx = sourceX - x0;
            const int destinationX = offsetX + x;
            const int destinationY = offsetY + y;
            unsigned char* destination = output.data() +
                (static_cast<std::size_t>(destinationY) * size + destinationX) * 4;
            for (int channel = 0; channel < 4; ++channel) {
                const auto pixel = [source, sourceWidth, channel](int px, int py) -> double {
                    return source[(static_cast<std::size_t>(py) * sourceWidth + px) * 4 + channel];
                };
                const double top = pixel(x0, y0) * (1.0 - fx) + pixel(x1, y0) * fx;
                const double bottom = pixel(x0, y1) * (1.0 - fx) + pixel(x1, y1) * fx;
                destination[channel] = static_cast<unsigned char>(std::clamp(
                    std::round(top * (1.0 - fy) + bottom * fy), 0.0, 255.0));
            }
        }
    }
    return true;
}

struct IcnsEntrySpec {
    const char type[5];
    int size;
};

static bool generateMacIcon(const fs::path& source,
                            const fs::path& resourcesDir,
                            std::function<void(const std::string&)>& log) {
    if (!fs::exists(source) || !fs::is_regular_file(source)) {
        log("[ERROR] AppImage icon source not found: " + AssetPath::toStored(source));
        return false;
    }

    int sourceWidth = 0;
    int sourceHeight = 0;
    int sourceChannels = 0;
    // Renderer uses bottom-left texture orientation globally.  Filesystem
    // images used for Finder icons are top-left oriented, so explicitly
    // disable that renderer setting for this decode and restore it after.
    stbi_set_flip_vertically_on_load(0);
    unsigned char* decoded = stbi_load(source.string().c_str(), &sourceWidth, &sourceHeight,
                                       &sourceChannels, 4);
    stbi_set_flip_vertically_on_load(1);
    if (!decoded) {
        const char* reason = stbi_failure_reason();
        log("[ERROR] Cannot decode AppImage icon " + AssetPath::toStored(source) + ": " +
            (reason ? reason : "unknown image decode error"));
        return false;
    }

    constexpr IcnsEntrySpec entries[] = {
        {{'i', 'c', 'p', '4', '\0'}, 16},
        {{'i', 'c', 'p', '5', '\0'}, 32},
        {{'i', 'c', 'p', '6', '\0'}, 64},
        {{'i', 'c', '0', '7', '\0'}, 128},
        {{'i', 'c', '0', '8', '\0'}, 256},
        {{'i', 'c', '0', '9', '\0'}, 512},
        {{'i', 'c', '1', '0', '\0'}, 1024},
        {{'i', 'c', '1', '1', '\0'}, 32},
        {{'i', 'c', '1', '2', '\0'}, 64},
        {{'i', 'c', '1', '3', '\0'}, 256},
        {{'i', 'c', '1', '4', '\0'}, 512},
        {{'i', 'c', '1', '5', '\0'}, 1024}
    };

    struct EncodedEntry {
        const char* type;
        IconPng png;
    };
    std::vector<EncodedEntry> encoded;
    encoded.reserve(std::size(entries));

    for (const IcnsEntrySpec& entry : entries) {
        std::vector<unsigned char> rgba;
        std::string error;
        if (!resizeToSquareRgba(decoded, sourceWidth, sourceHeight, entry.size, rgba, error)) {
            stbi_image_free(decoded);
            log("[ERROR] Cannot resize AppImage icon " + AssetPath::toStored(source) + " to " +
                std::to_string(entry.size) + "x" + std::to_string(entry.size) + ": " + error);
            return false;
        }

        IconPng png;
        if (!encodeRgbaPng(rgba, entry.size, png, error)) {
            stbi_image_free(decoded);
            log("[ERROR] Cannot encode AppImage icon PNG " + AssetPath::toStored(source) + " at " +
                std::to_string(entry.size) + "x" + std::to_string(entry.size) + ": " + error);
            return false;
        }
        encoded.push_back({entry.type, std::move(png)});
    }
    stbi_image_free(decoded);

    std::size_t totalSize = 8;
    for (const EncodedEntry& entry : encoded) totalSize += 8 + entry.png.bytes.size();
    if (totalSize > std::numeric_limits<std::uint32_t>::max()) {
        log("[ERROR] Generated AppIcon.icns is too large");
        return false;
    }

    std::vector<unsigned char> icns{'i', 'c', 'n', 's'};
    appendBigEndian32(icns, static_cast<std::uint32_t>(totalSize));
    for (const EncodedEntry& entry : encoded) {
        icns.insert(icns.end(), entry.type, entry.type + 4);
        appendBigEndian32(icns, static_cast<std::uint32_t>(8 + entry.png.bytes.size()));
        icns.insert(icns.end(), entry.png.bytes.begin(), entry.png.bytes.end());
    }

    const unsigned char pngSignature[] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    bool containsPng = false;
    for (std::size_t i = 8; i + sizeof(pngSignature) <= icns.size(); ++i) {
        if (std::equal(std::begin(pngSignature), std::end(pngSignature), icns.begin() + i)) {
            containsPng = true;
            break;
        }
    }
    if (icns.size() != totalSize || !containsPng) {
        log("[ERROR] Generated AppIcon.icns failed internal validation");
        return false;
    }

    const fs::path output = resourcesDir / "AppIcon.icns";
    std::ofstream file(output, std::ios::binary);
    if (!file) {
        log("[ERROR] Cannot open AppIcon.icns for writing: " + AssetPath::toStored(output));
        return false;
    }
    file.write(reinterpret_cast<const char*>(icns.data()), static_cast<std::streamsize>(icns.size()));
    if (!file) {
        log("[ERROR] Failed writing AppIcon.icns: " + AssetPath::toStored(output));
        return false;
    }
    file.close();

    std::error_code ec;
    const auto writtenSize = fs::file_size(output, ec);
    if (ec || writtenSize != totalSize) {
        log("[ERROR] AppIcon.icns size validation failed: " + AssetPath::toStored(output));
        return false;
    }
    log("[OK] AppIcon.icns generated internally from " + AssetPath::toStored(source));
    return true;
}

static std::string xmlEscape(const std::string& value) {
    std::string escaped;
    escaped.reserve(value.size());
    for (char c : value) {
        switch (c) {
        case '&': escaped += "&amp;"; break;
        case '<': escaped += "&lt;"; break;
        case '>': escaped += "&gt;"; break;
        case '"': escaped += "&quot;"; break;
        case '\'': escaped += "&apos;"; break;
        default: escaped += c; break;
        }
    }
    return escaped;
}

static std::string makeBundleIdentifier(const std::string& gameName) {
    std::string suffix;
    for (unsigned char c : gameName) {
        if (std::isalnum(c)) suffix += static_cast<char>(std::tolower(c));
        else suffix += '_';
    }
    if (suffix.empty()) suffix = "game";
    return "com.recubin." + suffix;
}

static bool writeMacInfoPlist(const fs::path& bundleDir,
                              const std::string& gameName,
                              bool hasIcon,
                              std::function<void(const std::string&)>& log) {
    const fs::path plistPath = bundleDir / "Contents/Info.plist";
    std::ofstream plist(plistPath);
    if (!plist) {
        log("[ERROR] Cannot write Info.plist: " + AssetPath::toStored(plistPath));
        return false;
    }

    const std::string escapedName = xmlEscape(gameName);
    plist << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          << "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
             "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
          << "<plist version=\"1.0\">\n<dict>\n"
          << "\t<key>CFBundleDevelopmentRegion</key>\n\t<string>en</string>\n"
          << "\t<key>CFBundleDisplayName</key>\n\t<string>" << escapedName << "</string>\n"
          << "\t<key>CFBundleExecutable</key>\n\t<string>RecubinEngine</string>\n"
          << "\t<key>CFBundleIdentifier</key>\n\t<string>" << xmlEscape(makeBundleIdentifier(gameName)) << "</string>\n"
          << "\t<key>CFBundleInfoDictionaryVersion</key>\n\t<string>6.0</string>\n"
          << "\t<key>CFBundleName</key>\n\t<string>" << escapedName << "</string>\n"
          << "\t<key>CFBundlePackageType</key>\n\t<string>APPL</string>\n"
          << "\t<key>CFBundleShortVersionString</key>\n\t<string>1.0</string>\n"
          << "\t<key>CFBundleVersion</key>\n\t<string>1</string>\n";
    if (hasIcon) {
        plist << "\t<key>CFBundleIconFile</key>\n\t<string>AppIcon.icns</string>\n";
    }
    plist << "\t<key>NSHighResolutionCapable</key>\n\t<true/>\n</dict>\n</plist>\n";
    if (!plist) {
        log("[ERROR] Failed while writing Info.plist: " + AssetPath::toStored(plistPath));
        return false;
    }
    log("[OK] Info.plist written");
    return true;
}

static std::string shellQuote(const fs::path& path) {
    std::string quoted = "'";
    for (const char c : AssetPath::toStored(path)) {
        if (c == '\'') quoted += "'\\''";
        else quoted += c;
    }
    quoted += "'";
    return quoted;
}

static bool signMacBundle(const fs::path& bundleDir,
                          std::function<void(const std::string&)>& log) {
    // RecubinEngine is built with a linker ad-hoc signature.  Once copied
    // into an App Bundle, sign the finished bundle so Finder sees one
    // consistent signature covering its executable and resources.
    const std::string quotedBundle = shellQuote(bundleDir);
    const std::string signCommand = "/usr/bin/codesign --force --deep --sign - " + quotedBundle;
    if (std::system(signCommand.c_str()) != 0) {
        log("[ERROR] macOS ad-hoc signing failed for: " + AssetPath::toStored(bundleDir));
        return false;
    }

    const std::string verifyCommand =
        "/usr/bin/codesign --verify --deep --strict --verbose=2 " + quotedBundle;
    if (std::system(verifyCommand.c_str()) != 0) {
        log("[ERROR] macOS signature verification failed for: " + AssetPath::toStored(bundleDir));
        return false;
    }
    log("[OK] macOS App Bundle ad-hoc signed and verified");
    return true;
}
#endif

// ---- public API ----

bool Packager::package(const Config& cfg, std::function<void(const std::string&)> log) {
    // Keep the package content root at the same relative location on every
    // platform.  On macOS it is Contents/Resources so startup.yaml and all
    // existing assets remain addressable as assets/... and shaders/....
    const fs::path gameName = AssetPath::fromStored(cfg.gameName);
#ifdef __APPLE__
    const fs::path outputDir = AssetPath::fromStored(cfg.outputDir);
    const fs::path bundleDir = outputDir / AssetPath::fromStored(cfg.gameName + ".app");
    const fs::path contentsDir = bundleDir / "Contents";
    const fs::path macOsDir = contentsDir / "MacOS";
    const fs::path resourcesDir = contentsDir / "Resources";
    fs::path gameDir = resourcesDir;
#else
    const fs::path outputDir = AssetPath::fromStored(cfg.outputDir);
    const fs::path bundleDir = outputDir / gameName;
    fs::path gameDir = bundleDir;
#endif
    std::error_code ec;
    fs::create_directories(gameDir, ec);
    if (ec) { log("[ERROR] Cannot create output folder: " + AssetPath::toStored(gameDir)); return false; }

    log("Output: " + AssetPath::toStored(bundleDir));

    // Create subdirs
    for (const char* sub : { "assets/image", "assets/sound", "assets/scripts", "assets/scenes", "assets/models", "assets/anims", "assets/fonts" }) {
        fs::create_directories(gameDir / sub, ec);
    }

    // GUI文字の字形と縮小計算はフォントメトリクスに依存するため、ゲームから直接参照
    // されていなくてもエンジン標準フォントを必ず同梱する。起動場所の違いに対応して、
    // CWD、エディター実行ファイルの隣、その親、macOS App BundleのResourcesを探索する。
    {
        const fs::path editorDir = AssetPath::fromStored(cfg.engineExePath).parent_path();
        const std::vector<fs::path> fontCandidates = {
            fs::path("assets/fonts"),
            editorDir / "assets/fonts",
            editorDir.parent_path() / "assets/fonts",
            editorDir.parent_path() / "Resources/assets/fonts"
        };
        fs::path fontSrcDir;
        for (const fs::path& candidate : fontCandidates) {
            if (fs::exists(candidate / "MPLUS1p-Regular.ttf") &&
                fs::is_regular_file(candidate / "MPLUS1p-Regular.ttf")) {
                fontSrcDir = candidate;
                break;
            }
        }
        if (fontSrcDir.empty()) {
            log("[ERROR] Required runtime font not found: assets/fonts/MPLUS1p-Regular.ttf");
            return false;
        }

        int fontCount = 0;
        std::error_code fontEc;
        for (fs::recursive_directory_iterator it(fontSrcDir, fontEc), end;
             !fontEc && it != end; it.increment(fontEc)) {
            if (!it->is_regular_file()) continue;
            const fs::path relative = fs::relative(it->path(), fontSrcDir, fontEc);
            if (fontEc || !copyFile(it->path(), gameDir / "assets/fonts" / relative, log)) {
                log("[ERROR] Failed to package runtime font: " + AssetPath::toStored(it->path()));
                return false;
            }
            ++fontCount;
        }
        if (fontEc || fontCount == 0) {
            log("[ERROR] Failed to enumerate runtime fonts: " + AssetPath::toStored(fontSrcDir));
            return false;
        }
        log("[OK] Runtime fonts copied: " + std::to_string(fontCount) + " file(s)");
    }

    // Copy shader files (shaders/*.glsl) — Renderer looks for them at "shaders/..." relative to cwd
    {
        const fs::path editorDir = AssetPath::fromStored(cfg.engineExePath).parent_path();
        const std::vector<fs::path> shaderCandidates = {
            fs::path("shaders"),
            editorDir / "shaders",
            editorDir.parent_path() / "shaders"
        };
        fs::path shaderSrcDir;
        for (const fs::path& candidate : shaderCandidates) {
            std::error_code candidateEc;
            if (!fs::is_directory(candidate, candidateEc)) continue;
            for (fs::directory_iterator it(candidate, candidateEc), end;
                 !candidateEc && it != end; it.increment(candidateEc)) {
                if (it->is_regular_file(candidateEc) && it->path().extension() == ".glsl") {
                    shaderSrcDir = candidate;
                    break;
                }
            }
            if (!shaderSrcDir.empty()) break;
        }
        fs::path shaderDstDir = gameDir / "shaders";
        fs::create_directories(shaderDstDir, ec);
        if (ec) {
            log("[ERROR] Cannot create shader output folder: " + AssetPath::toStored(shaderDstDir) +
                " : " + ec.message());
            return false;
        }
        int shaderCount = 0;
        if (!shaderSrcDir.empty()) {
            for (auto& entry : fs::directory_iterator(shaderSrcDir, ec)) {
                if (ec) break;
                if (entry.path().extension() == ".glsl") {
                    if (!copyFile(entry.path(), shaderDstDir / entry.path().filename(), log)) {
                        log("[ERROR] Failed to package runtime shader: " + AssetPath::toStored(entry.path()));
                        return false;
                    }
                    ++shaderCount;
                }
            }
        }
        if (ec) {
            log("[ERROR] Shader directory enumeration failed: " + AssetPath::toStored(shaderSrcDir) +
                " : " + ec.message());
            return false;
        }
        if (shaderCount > 0) {
            log("[OK] Shaders copied: " + std::to_string(shaderCount) + " file(s)");
        } else {
            log("[WARN] No .glsl files found in shaders/ — rendering may be broken");
        }
    }

    // Studio script diagnostics load this definition from the package or the
    // editor directory. Games do not read it at runtime, but the shipped tree
    // keeps the same file Studio loaded.
    {
        const fs::path editorDir = AssetPath::fromStored(cfg.engineExePath).parent_path();
        const std::vector<fs::path> candidates = {
            fs::path("RCBN.luah"),
            editorDir / "RCBN.luah",
            editorDir.parent_path() / "RCBN.luah"
        };
        fs::path luahSrc;
        for (const fs::path& candidate : candidates) {
            std::error_code existsError;
            if (fs::is_regular_file(candidate, existsError)) {
                luahSrc = candidate;
                break;
            }
        }
        if (luahSrc.empty()) {
            log("[WARN] RCBN.luah not found; Studio script definitions will be missing from the package");
        } else if (!copyFile(luahSrc, gameDir / "RCBN.luah", log)) {
            log("[ERROR] Failed to copy RCBN.luah into the package");
            return false;
        } else {
            log("[OK] Copied RCBN.luah");
        }
    }

    // Load scene YAML
    const fs::path scenePath = AssetPath::fromStored(cfg.scenePath);
    std::ifstream sceneFile(scenePath, std::ios::binary);
    if (!sceneFile.is_open()) {
        log("[ERROR] Cannot open scene: " + cfg.scenePath);
        return false;
    }
    std::stringstream ss;
    ss << sceneFile.rdbuf();
    YAML::Node sceneNode;
    try {
        sceneNode = YAML::Load(ss.str());
    } catch (const std::exception& e) {
        log("[ERROR] Failed to parse scene YAML: " + std::string(e.what()));
        return false;
    }

#if !RCBN_ENABLE_PROCESS
    auto sceneContainsProcess = [](auto& self, const YAML::Node& node) -> bool {
        if (!node) {
            return false;
        }
        if (node.IsMap()) {
            const YAML::Node classNode = findYamlMapValue(node, "ClassName");
            if (classNode.IsScalar() && classNode.as<std::string>("") == "Process") {
                return true;
            }
            for (auto it = node.begin(); it != node.end(); ++it) {
                if (self(self, it->second)) {
                    return true;
                }
            }
        } else if (node.IsSequence()) {
            for (const auto& child : node) {
                if (self(self, child)) {
                    return true;
                }
            }
        }
        return false;
    };
    if (sceneContainsProcess(sceneContainsProcess, sceneNode)) {
        log("[ERROR] Process is disabled in this build");
        return false;
    }
#endif

    const std::string rawAppIconPath = findRootAppIconPath(sceneNode);
    const std::string legacyWalkContentPath = findLegacyWalkContentPath(sceneNode);
    const YAML::Node header = findYamlMapValue(sceneNode, "recubin");
    const YAML::Node assetRootNode = findYamlMapValue(header, "assetRoot");
    const bool hasAssetRoot = assetRootNode.IsDefined() && !assetRootNode.IsNull();
    if (hasAssetRoot && !assetRootNode.IsScalar()) {
        log("[ERROR] Scene assetRoot must be a scalar path");
        return false;
    }
    const std::string assetRoot = hasAssetRoot ? assetRootNode.as<std::string>() : "";
    const bool validAssetRoot =
#if RCBN_STORE_ABSOLUTE_ASSET_PATHS
        AssetPath::fromStored(assetRoot).is_absolute() ||
        AssetPath::isPortableRelative(assetRoot);
#else
        AssetPath::isPortableRelative(assetRoot);
#endif
    if (!assetRoot.empty() && !validAssetRoot) {
        log("[ERROR] Scene assetRoot must be an absolute or portable path: " + assetRoot);
        return false;
    }
    const fs::path assetBaseDirectory =
        AssetPath::sceneAssetBaseDirectory(AssetPath::toStored(scenePath), assetRoot);

    std::vector<std::string> workspaceGlobalNames;
    collectWorkspaceGlobalNames(sceneNode, workspaceGlobalNames);

    // Collect all asset paths referenced in the scene
    std::vector<std::string> rawPaths;
    std::vector<std::string> rawDirPaths;
    std::vector<std::string> fragmentShaderPaths;
    std::vector<std::string> processDllPaths;
    bool processMissingDll = false;
    collectPaths(sceneNode, rawPaths, rawDirPaths, fragmentShaderPaths, &processDllPaths, false,
                 &processMissingDll);
    if (processMissingDll) {
        log("[ERROR] Enabled Process has an empty DllPath");
        return false;
    }

    // Deduplicate
    std::sort(rawPaths.begin(), rawPaths.end());
    rawPaths.erase(std::unique(rawPaths.begin(), rawPaths.end()), rawPaths.end());
    std::sort(fragmentShaderPaths.begin(), fragmentShaderPaths.end());
    fragmentShaderPaths.erase(std::unique(fragmentShaderPaths.begin(), fragmentShaderPaths.end()),
                              fragmentShaderPaths.end());
    std::sort(rawDirPaths.begin(), rawDirPaths.end());
    rawDirPaths.erase(std::unique(rawDirPaths.begin(), rawDirPaths.end()), rawDirPaths.end());

    // Process each referenced file
    std::unordered_map<std::string, std::string> pathMap; // old -> new (relative to gameDir)
    std::unordered_map<std::string, std::string> shaderPathMap;
    std::vector<std::pair<std::string, bool>> fileReferences;
    for (const std::string& path : rawPaths) fileReferences.emplace_back(path, false);
    for (const std::string& path : fragmentShaderPaths) fileReferences.emplace_back(path, true);
    DestinationTable usedDestinations; // コピー先 -> 元パス（衝突回避用）
    for (const auto& [rawPath, isFragmentShader] : fileReferences) {
        auto& referenceMap = isFragmentShader ? shaderPathMap : pathMap;
        const bool isRequiredShader = isFragmentShader || isShader(rawPath);
        const bool isProcessDll = !isFragmentShader &&
            std::ranges::find(processDllPaths, rawPath) != processDllPaths.end();
        if (isAutosavePath(AssetPath::fromStored(rawPath))) {
            if (isRequiredShader || isProcessDll) {
                log("[ERROR] Required asset refers to editor autosave data: " + rawPath);
                return false;
            }
            log("[WARN] Skipping editor autosave reference: " + rawPath);
            continue;
        }
        fs::path src = AssetPath::resolveAgainst(rawPath, assetBaseDirectory);
        // Only the retired scene-header reference used scene-relative paths.
        // Animation Instance ContentPath values follow normal project lookup.
        if (!fs::exists(src) && rawPath == legacyWalkContentPath &&
            AssetPath::fromStored(rawPath).is_relative()) {
            const fs::path legacySource = scenePath.parent_path() /
                                          AssetPath::fromStored(rawPath);
            if (fs::exists(legacySource)) src = legacySource;
        }
        if (!fs::exists(src)) {
            if (isRequiredShader || isProcessDll) {
                log(isRequiredShader
                    ? "[ERROR] Shader file not found: " + rawPath
                    : "[ERROR] Process DLL not found: " + rawPath);
                return false;
            }
            log("[WARN] File not found, skipping: " + rawPath);
            continue;
        }

        if (!isFragmentShader && isScript(rawPath)) {
            fs::path dstDir = reserveScriptDirectory(usedDestinations, gameDir / "assets/scripts", src);
            std::string compiled = compileLuauInProc(src, dstDir, workspaceGlobalNames, log);
            if (!compiled.empty()) {
                fs::path rel = fs::relative(AssetPath::fromStored(compiled), gameDir, ec);
                const std::string storedRel = AssetPath::toStored(rel);
                referenceMap[rawPath] = storedRel;
                log("[OK] Compiled: " + AssetPath::toStored(src.filename()) + " -> " + storedRel);
            } else {
                // Fallback: copy source (compile failed)
                fs::path dst = dstDir / src.filename();
                if (copyFile(src, dst, log))
                    referenceMap[rawPath] = AssetPath::toStored(fs::relative(dst, gameDir, ec));
            }
        } else {
            // Fragment shader references have a destination independent of extension.
            std::string sub = isFragmentShader ? "assets/effects" : assetSubdir(rawPath);
            // For relative paths, preserve directory structure under the subdir
            const fs::path stored = AssetPath::fromStored(rawPath);
            const bool isRel = stored.is_relative();
            fs::path dst;
            // Animation clips use the normal project-relative lookup rule and
            // are collected into the package's stable assets/anims namespace.
            if (!isFragmentShader && isAnimationClip(rawPath)) {
                dst = gameDir / "assets/anims" / src.filename();
            } else if (isRel && isInsideDirectory(gameDir, gameDir / stored)) {
                dst = gameDir / stored;
            } else {
                if (isRel) {
                    log("[WARN] Asset path escapes the package, relocating: " + rawPath);
                }
                dst = gameDir / sub / src.filename();
            }
            dst = reserveDestination(usedDestinations, dst, src, false);
            if (copyFile(src, dst, log)) {
                fs::path rel = fs::relative(dst, gameDir, ec);
                const std::string storedRel = AssetPath::toStored(rel);
                referenceMap[rawPath] = storedRel;
                log("[OK] Copied: " + rawPath + " -> " + storedRel);
            } else if (isRequiredShader || isProcessDll) {
                log("[ERROR] Failed to package required asset: " + rawPath);
                return false;
            }
        }
    }

    // Terrain の DataPath はチャンク保存先ディレクトリなので、ファイル用の copyFile 経路ではなく
    // ディレクトリごと再帰コピーする。未編集（ディレクトリ未作成）の地形はシードから自動生成
    // されるため、存在しない場合は警告のみでスキップする。
    for (const std::string& rawDir : rawDirPaths) {
        if (isAutosavePath(AssetPath::fromStored(rawDir))) {
            log("[WARN] Skipping editor autosave terrain directory: " + rawDir);
            continue;
        }
        fs::path src = AssetPath::resolveAgainst(rawDir, assetBaseDirectory);
        if (!fs::exists(src) || !fs::is_directory(src)) {
            log("[WARN] Terrain data dir not found, skipping: " + rawDir);
            continue;
        }
        fs::path dst;
        std::string newRel;
        const fs::path stored = AssetPath::fromStored(rawDir);
        if (stored.is_relative() && isInsideDirectory(gameDir, gameDir / stored)) {
            dst = gameDir / stored;
        } else {
            if (stored.is_relative()) {
                log("[WARN] Terrain data path escapes the package, relocating: " + rawDir);
            }
            dst = gameDir / "terrain" / src.filename();
        }
        dst = reserveDestination(usedDestinations, dst, src, true);
        newRel = AssetPath::toStored(fs::relative(dst, gameDir, ec));
        std::error_code dirEc;
        fs::create_directories(dst.parent_path(), dirEc);
        if (!copyDirectoryWithoutAutosave(src, dst, log)) {
            log("[WARN] Terrain data copy failed: " + rawDir);
            continue;
        }
        if (newRel != rawDir) pathMap[rawDir] = newRel;
        log("[OK] Terrain data: " + rawDir + " -> " + newRel);
    }

    // Rewrite paths in YAML and write the scene file
    rewritePaths(sceneNode, pathMap, shaderPathMap);
    if (YAML::Node outputHeader = findYamlMapValue(sceneNode, "recubin");
        outputHeader && outputHeader.IsMap()) {
        outputHeader.remove("assetRoot");
    }
    {
        YAML::Emitter emit;
        emit << sceneNode;
        fs::path sceneOut = gameDir / "assets/scenes" / AssetPath::fromStored(cfg.gameName + ".rcbn");
        std::ofstream outFile(sceneOut);
        if (!outFile) { log("[ERROR] Cannot write scene YAML to: " + AssetPath::toStored(sceneOut)); return false; }
        outFile << emit.c_str();
        log("[OK] Scene written: " + AssetPath::toStored(sceneOut));
    }

#ifdef __APPLE__
    // The editor executable is passed in engineExePath, but the game runtime
    // is always the sibling RecubinEngine binary.  Never silently package the
    // editor: a missing runtime makes the package unusable.
    if (cfg.engineExePath.empty()) {
        log("[ERROR] Editor executable path is empty; cannot locate RecubinEngine");
        return false;
    }
    const fs::path exeDir = AssetPath::fromStored(cfg.engineExePath).parent_path();
    const fs::path runtime = exeDir / "RecubinEngine";
    if (!fs::exists(runtime) || !fs::is_regular_file(runtime)) {
        log("[ERROR] RecubinEngine not found next to editor executable: " + AssetPath::toStored(runtime));
        return false;
    }
    fs::create_directories(macOsDir, ec);
    if (ec || !copyFile(runtime, macOsDir / "RecubinEngine", log)) {
        log("[ERROR] Failed to package RecubinEngine");
        return false;
    }
    const fs::path packagedRuntime = macOsDir / "RecubinEngine";
    fs::permissions(packagedRuntime,
                    fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                    fs::perm_options::add, ec);
    if (ec) {
        log("[ERROR] Failed to set executable permission on " + AssetPath::toStored(packagedRuntime) +
            " : " + ec.message());
        return false;
    }
    log("[OK] Runtime: " + AssetPath::toStored(packagedRuntime));
#else
    // Windows keeps the existing folder package layout, but must also require
    // the actual game runtime instead of falling back to the editor binary.
    if (cfg.engineExePath.empty()) {
        log("[ERROR] Editor executable path is empty; cannot locate RecubinEngine.exe");
        return false;
    }
    const fs::path exeDir = fs::absolute(AssetPath::fromStored(cfg.engineExePath)).parent_path();
    const fs::path runtime = exeDir / "RecubinEngine.exe";
    if (!fs::exists(runtime) || !fs::is_regular_file(runtime)) {
        log("[ERROR] RecubinEngine.exe not found next to editor executable: " + AssetPath::toStored(runtime));
        return false;
    }
    if (!copyFile(runtime, gameDir / "RecubinEngine.exe", log)) {
        log("[ERROR] Failed to package RecubinEngine.exe");
        return false;
    }
    log("[OK] Runtime: RecubinEngine.exe");

    // The Windows package entry point must be present beside the runtime.
    fs::path launcher = exeDir / "launcher.exe";
    if (!fs::is_regular_file(launcher) || !copyFile(launcher, gameDir / "launcher.exe", log)) {
        log("[ERROR] Required launcher.exe could not be packaged: " + AssetPath::toStored(launcher));
        return false;
    }
    log("[OK] launcher.exe");

    // SDL GPU and shader compiler DLLs are required by RecubinEngine.  xmake
    // emits luar_compiler.dll into the target's dlls subdirectory; do not
    // depend on the editor's build PATH to find any of these files.
    const std::vector<std::pair<std::string, fs::path>> requiredRuntimeDlls = {
        {"SDL3.dll", exeDir / "SDL3.dll"},
        {"glslang.dll", exeDir / "glslang.dll"},
        {"glslang-default-resource-limits.dll", exeDir / "glslang-default-resource-limits.dll"},
        {"dxcompiler.dll", exeDir / "dxcompiler.dll"},
        {"dxil.dll", exeDir / "dxil.dll"},
        {"luar_compiler.dll", exeDir / "dlls" / "luar_compiler.dll"}
    };
    for (const auto& [name, source] : requiredRuntimeDlls) {
        if (!fs::is_regular_file(source)) {
            log("[ERROR] Required runtime DLL not found: " + name +
                " (expected " + AssetPath::toStored(source) + ")");
            return false;
        }
        if (!copyFile(source, gameDir / name, log)) {
            log("[ERROR] Failed to package required runtime DLL: " + name);
            return false;
        }
        log("[OK] Required runtime DLL: " + name);
    }

#endif

#ifdef __APPLE__
    bool hasMacIcon = false;
    if (!rawAppIconPath.empty()) {
        const auto iconMapping = pathMap.find(rawAppIconPath);
        if (iconMapping == pathMap.end()) {
            log("[ERROR] Root AppImage icon was not packaged: " + rawAppIconPath);
            return false;
        }
        const fs::path packagedIcon = gameDir / AssetPath::fromStored(iconMapping->second);
        if (!generateMacIcon(packagedIcon, resourcesDir, log)) return false;
        hasMacIcon = true;
    }
    if (!writeMacInfoPlist(bundleDir, cfg.gameName, hasMacIcon, log)) return false;
#endif

    // Write startup.yaml (read by RecubinEngine on launch)
    YAML::Emitter startup;
    startup << YAML::BeginMap
            << YAML::Key << "GameName"   << YAML::Value << cfg.gameName
            << YAML::Key << "StartScene" << YAML::Value
            << ("assets/scenes/" + AssetPath::toStored(gameName) + ".rcbn")
            << YAML::EndMap;
    if (!writeTextFile(gameDir / "startup.yaml", startup.c_str(), log)) return false;
    log("[OK] startup.yaml written");

    // Write README.txt
    std::ostringstream readme;
    readme << cfg.gameName << "\n\n";
    readme << "起動方法:\n";
#ifdef __APPLE__
    readme << "  Finderで「" << cfg.gameName << ".app」をダブルクリックします。\n";
#else
    readme << "  RecubinEngine.exe\n\n";
    readme << "または launcher.exe から起動するとデスクトップショートカットを作成できます。\n";
#endif
    if (!writeTextFile(gameDir / "README.txt", readme.str(), log)) return false;

#ifdef __APPLE__
    if (!signMacBundle(bundleDir, log)) return false;
#endif

    log("[DONE] Package created: " + AssetPath::toStored(bundleDir));
    return true;
}
