#pragma once

#include "intellilune/EditorConfig.hpp"
#include "intellilune/EditorTheme.hpp"
#include "intellilune/LanguageService.hpp"
#include "intellilune/TextField.hpp"

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace intellilune {

/// Returns the library version string.
[[nodiscard]] constexpr std::string_view version() noexcept {
    return "0.1.0";
}

/// High-level editor facade combining TextField, file I/O, EditorConfig,
/// and LuauLanguageService for single- or multi-tab editor instances.
class IntelliLune {
public:
    IntelliLune();
    explicit IntelliLune(std::string initialSource);

    IntelliLune(const IntelliLune&) = delete;
    IntelliLune& operator=(const IntelliLune&) = delete;
    IntelliLune(IntelliLune&& other) noexcept;
    IntelliLune& operator=(IntelliLune&& other) noexcept;
    ~IntelliLune() = default;

    // --- Rendering & Editing ---

    /// Renders the editor widget filling the available region when size is (0, 0).
    void render(const char* id = "##IntelliLune", const ImVec2& size = ImVec2(0.0f, 0.0f));

    void setSource(std::string source);
    [[nodiscard]] const std::string& source() const noexcept { return textField_.getSource(); }
    [[nodiscard]] bool isDirty() const noexcept { return textField_.isDirty(); }
    void clearDirty() noexcept { textField_.clearDirty(); }

    void undo() { textField_.undo(); }
    void redo() { textField_.redo(); }
    [[nodiscard]] const Diagnostics& diagnostics() const noexcept {
        return textField_.diagnostics();
    }

    // --- Configuration ---

    void setConfig(const EditorConfig& config) { textField_.setConfig(config); }
    [[nodiscard]] const EditorConfig& config() const noexcept { return textField_.config(); }
    void setFont(ImFont* font) noexcept { textField_.setFont(font); }
    [[nodiscard]] ImFont* font() const noexcept { return textField_.font(); }
    void setTheme(const EditorTheme& theme) noexcept { textField_.setTheme(theme); }
    [[nodiscard]] const EditorTheme& theme() const noexcept { return textField_.theme(); }
    [[nodiscard]] std::expected<void, std::string> loadConfig(const std::filesystem::path& path);
    [[nodiscard]] std::expected<void, std::string> saveConfig(
        const std::filesystem::path& path) const;

    // --- File I/O & Close Hook ---

    /// Loads a file from disk into the editor buffer and records its path.
    [[nodiscard]] std::expected<void, std::string> open(const std::filesystem::path& path);

    /// Writes the current buffer to the associated filePath() (also triggered by Ctrl+S).
    [[nodiscard]] std::expected<void, std::string> save();

    /// Writes the current buffer to `path` and updates filePath().
    [[nodiscard]] std::expected<void, std::string> saveAs(const std::filesystem::path& path);

    [[nodiscard]] bool hasFilePath() const noexcept { return filePath_.has_value(); }
    [[nodiscard]] const std::optional<std::filesystem::path>& filePath() const noexcept {
        return filePath_;
    }
    [[nodiscard]] const std::optional<std::string>& lastSaveError() const noexcept {
        return lastSaveError_;
    }

    /// Registers a hook invoked by requestClose() (e.g. to prompt when isDirty() is true).
    /// Returning true allows closing; returning false cancels/defers closing.
    void setBeforeCloseCallback(std::function<bool(IntelliLune&)> callback);

    /// Runs the before-close hook if registered (returns true when no hook is set).
    [[nodiscard]] bool requestClose();

    // --- Definitions & Language Service ---

    void setBuiltinGlobalsEnabled(bool enabled) noexcept {
        languageService_.setBuiltinGlobalsEnabled(enabled);
    }
    void setDefinition(std::string name, std::string dluauContent);
    [[nodiscard]] std::expected<void, std::string> loadDefinitionFile(
        std::string name,
        const std::filesystem::path& path);
    void removeDefinition(std::string_view name);
    void clearDefinitions() noexcept;
    void setSceneTree(SceneNode root);
    void clearSceneTree() noexcept;
    void setCurrentScriptPath(std::string path);
    void clearCurrentScriptPath() noexcept;

    /// Overrides the language service used by this instance (nullptr restores the built-in one).
    void setLanguageService(const ILanguageService* service);

    // --- Underlying Component Access ---

    [[nodiscard]] TextField& textField() noexcept { return textField_; }
    [[nodiscard]] const TextField& textField() const noexcept { return textField_; }
    [[nodiscard]] LuauLanguageService& languageService() noexcept { return languageService_; }
    [[nodiscard]] const LuauLanguageService& languageService() const noexcept {
        return languageService_;
    }

private:
    void bindTextField();

    LuauLanguageService languageService_;
    const ILanguageService* externalLanguageService_ = nullptr;
    TextField textField_;
    std::optional<std::filesystem::path> filePath_;
    std::optional<std::string> lastSaveError_;
    std::function<bool(IntelliLune&)> beforeCloseCallback_;
};

} // namespace intellilune
