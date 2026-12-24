#pragma once

#include <cstddef>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

struct OpenFile {
    std::filesystem::path path;
    std::string content;
    bool dirty = false;
};

class FileManager {
public:
    /// Reads the entire file contents in binary mode.
    [[nodiscard]] static std::expected<std::string, std::string>
    readText(const std::filesystem::path& path);

    /// Writes the full content to a file in binary mode (overwriting if it exists).
    [[nodiscard]] static std::expected<void, std::string>
    writeText(const std::filesystem::path& path, std::string_view content);

    /// Opens a file and returns its index in the open file list.
    /// If the same file is already open, returns the existing index without reloading.
    [[nodiscard]] std::expected<std::size_t, std::string>
    open(const std::filesystem::path& path);

    /// Saves the open file at the given index back to disk.
    [[nodiscard]] std::expected<void, std::string> save(std::size_t index);

    /// Saves all open files marked as dirty.
    [[nodiscard]] std::expected<void, std::string> saveAll();

    /// Closes the open file at the given index.
    void close(std::size_t index);

    [[nodiscard]] OpenFile* get(std::size_t index) noexcept;
    [[nodiscard]] const OpenFile* get(std::size_t index) const noexcept;
    [[nodiscard]] const std::vector<OpenFile>& files() const noexcept { return files_; }

private:
    static std::filesystem::path normalizePath(const std::filesystem::path& path);
    std::vector<OpenFile> files_;
};

} // namespace intellilune
