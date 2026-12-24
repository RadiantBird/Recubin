#include "intellilune/FileManager.hpp"

#include <fstream>
#include <sstream>

namespace intellilune {

std::filesystem::path FileManager::normalizePath(const std::filesystem::path& path) {
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (!ec) {
        return canonical;
    }
    return path.lexically_normal();
}

std::expected<std::string, std::string> FileManager::readText(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec) || ec) {
        return std::unexpected("File not found: " + path.string());
    }
    if (!std::filesystem::is_regular_file(path, ec) || ec) {
        return std::unexpected("Path is not a regular file: " + path.string());
    }

    std::ifstream file(path, std::ios::in | std::ios::binary);
    if (!file.is_open()) {
        return std::unexpected("Failed to open file for reading: " + path.string());
    }

    std::ostringstream buffer;
    buffer << file.rdbuf();
    if (file.bad()) {
        return std::unexpected("Failed while reading file: " + path.string());
    }

    return std::move(buffer).str();
}

std::expected<void, std::string> FileManager::writeText(
    const std::filesystem::path& path,
    std::string_view content) {
    std::ofstream file(path, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!file.is_open()) {
        return std::unexpected("Failed to open file for writing: " + path.string());
    }

    if (!content.empty()) {
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
    }
    file.flush();
    if (!file.good()) {
        return std::unexpected("Failed while writing file: " + path.string());
    }

    return {};
}

std::expected<std::size_t, std::string> FileManager::open(const std::filesystem::path& path) {
    const auto normalized = normalizePath(path);
    for (std::size_t i = 0; i < files_.size(); ++i) {
        if (files_[i].path == normalized) {
            return i;
        }
    }

    auto content = readText(normalized);
    if (!content) {
        return std::unexpected(content.error());
    }

    files_.push_back(OpenFile{
        .path = normalized,
        .content = std::move(*content),
        .dirty = false,
    });
    return files_.size() - 1;
}

std::expected<void, std::string> FileManager::save(std::size_t index) {
    if (index >= files_.size()) {
        return std::unexpected("Invalid file index");
    }

    auto& entry = files_[index];
    auto result = writeText(entry.path, entry.content);
    if (!result) {
        return result;
    }

    entry.dirty = false;
    return {};
}

std::expected<void, std::string> FileManager::saveAll() {
    for (std::size_t i = 0; i < files_.size(); ++i) {
        if (!files_[i].dirty) {
            continue;
        }
        auto result = save(i);
        if (!result) {
            return result;
        }
    }
    return {};
}

void FileManager::close(std::size_t index) {
    if (index >= files_.size()) {
        return;
    }
    files_.erase(files_.begin() + static_cast<std::ptrdiff_t>(index));
}

OpenFile* FileManager::get(std::size_t index) noexcept {
    return index < files_.size() ? &files_[index] : nullptr;
}

const OpenFile* FileManager::get(std::size_t index) const noexcept {
    return index < files_.size() ? &files_[index] : nullptr;
}

} // namespace intellilune
