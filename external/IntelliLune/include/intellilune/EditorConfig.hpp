#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace intellilune {

/// Editor behavior options persisted as TOML via toml++.
struct EditorConfig {
    bool autoCloseBlocks = true;
    bool autoIndent = true;
    bool autoCloseQuotes = true;
    bool autoCloseBrackets = true;
    bool enableCompletion = true;
    bool useSpaces = true;
    std::size_t indentSize = 4;
    float fontScale = 1.0f;

    /// Returns the string inserted for a single indentation level.
    [[nodiscard]] std::string indentUnit() const;

    /// Serializes this configuration to a TOML document string.
    [[nodiscard]] std::string toToml() const;

    /// Parses a TOML document string into an EditorConfig.
    [[nodiscard]] static std::expected<EditorConfig, std::string> fromToml(
        std::string_view tomlText);

    /// Loads an EditorConfig from a TOML file on disk.
    [[nodiscard]] static std::expected<EditorConfig, std::string> loadFromFile(
        const std::filesystem::path& path);

    /// Saves this EditorConfig to a TOML file on disk (creating parent directories if needed).
    [[nodiscard]] std::expected<void, std::string> saveToFile(
        const std::filesystem::path& path) const;
};

} // namespace intellilune
