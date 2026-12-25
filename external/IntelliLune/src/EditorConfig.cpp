#include "intellilune/EditorConfig.hpp"

#include <toml++/toml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>

namespace intellilune {

namespace {

[[nodiscard]] std::size_t clampIndentSize(std::size_t size) noexcept {
    return std::clamp<std::size_t>(size, 1, 16);
}

[[nodiscard]] float clampFontScale(float scale) noexcept {
    return std::clamp(scale, 0.5f, 3.0f);
}

} // namespace

std::string EditorConfig::indentUnit() const {
    if (!useSpaces) {
        return "\t";
    }
    return std::string(clampIndentSize(indentSize), ' ');
}

std::string EditorConfig::toToml() const {
    toml::table editor;
    editor.insert("auto_close_blocks", autoCloseBlocks);
    editor.insert("auto_indent", autoIndent);
    editor.insert("auto_close_quotes", autoCloseQuotes);
    editor.insert("auto_close_brackets", autoCloseBrackets);
    editor.insert("enable_completion", enableCompletion);
    editor.insert("use_spaces", useSpaces);
    editor.insert("indent_size", static_cast<int64_t>(clampIndentSize(indentSize)));
    editor.insert("font_scale", static_cast<double>(clampFontScale(fontScale)));

    toml::table root;
    root.insert("editor", std::move(editor));

    std::ostringstream oss;
    oss << root << '\n';
    return oss.str();
}

std::expected<EditorConfig, std::string> EditorConfig::fromToml(std::string_view tomlText) {
    try {
        const toml::table root = toml::parse(tomlText);
        EditorConfig config;

        const auto* editor = root["editor"].as_table();
        const toml::table& section = editor != nullptr ? *editor : root;

        if (const auto val = section["auto_close_blocks"].value<bool>()) {
            config.autoCloseBlocks = *val;
        }
        if (const auto val = section["auto_indent"].value<bool>()) {
            config.autoIndent = *val;
        }
        if (const auto val = section["auto_close_quotes"].value<bool>()) {
            config.autoCloseQuotes = *val;
        }
        if (const auto val = section["auto_close_brackets"].value<bool>()) {
            config.autoCloseBrackets = *val;
        }
        if (const auto val = section["enable_completion"].value<bool>()) {
            config.enableCompletion = *val;
        }
        if (const auto val = section["use_spaces"].value<bool>()) {
            config.useSpaces = *val;
        }
        if (const auto val = section["indent_size"].value<int64_t>()) {
            if (*val > 0) {
                config.indentSize = clampIndentSize(static_cast<std::size_t>(*val));
            }
        }
        if (const auto val = section["font_scale"].value<double>()) {
            config.fontScale = clampFontScale(static_cast<float>(*val));
        }

        return config;
    } catch (const toml::parse_error& err) {
        return std::unexpected(std::string(err.description()));
    }
}

std::expected<EditorConfig, std::string> EditorConfig::loadFromFile(
    const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs.is_open()) {
        return std::unexpected("Failed to open config file: " + path.string());
    }
    std::ostringstream oss;
    oss << ifs.rdbuf();
    return fromToml(oss.str());
}

std::expected<void, std::string> EditorConfig::saveToFile(
    const std::filesystem::path& path) const {
    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return std::unexpected("Failed to write config file: " + path.string());
    }
    ofs << toToml();
    if (!ofs.good()) {
        return std::unexpected("Failed to flush config file: " + path.string());
    }
    return {};
}

} // namespace intellilune
