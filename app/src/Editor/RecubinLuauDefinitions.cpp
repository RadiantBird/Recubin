#include <Editor/RecubinLuauDefinitions.hpp>

#include <Util/Logger.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

constexpr std::string_view WORKSPACE_DECLARE = "declare workspace: Workspace";
constexpr const char* DEFINITION_FILE_NAME = "RCBN.luah";

std::string trimCopy(std::string_view text) {
    std::size_t begin = 0;
    while (begin < text.size() &&
           (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r')) {
        ++begin;
    }
    std::size_t end = text.size();
    while (end > begin &&
           (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r')) {
        --end;
    }
    return std::string(text.substr(begin, end - begin));
}

std::filesystem::path executableDirectory() {
#ifdef _WIN32
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length >= MAX_PATH) {
        RCBN_ERROR("RecubinLuauDefinitions: GetModuleFileNameW failed while locating "
                   << DEFINITION_FILE_NAME);
        return {};
    }
    return std::filesystem::path(buffer).parent_path();
#else
    std::error_code error;
    const std::filesystem::path executable =
        std::filesystem::read_symlink("/proc/self/exe", error);
    if (error) {
        RCBN_ERROR("RecubinLuauDefinitions: cannot resolve executable path: "
                   << error.message());
        return {};
    }
    return executable.parent_path();
#endif
}

void appendCandidate(std::vector<std::filesystem::path>& candidates,
                     const std::filesystem::path& directory) {
    if (directory.empty()) return;
    const std::filesystem::path candidate = directory / DEFINITION_FILE_NAME;
    for (const std::filesystem::path& existing : candidates) {
        if (existing == candidate) return;
    }
    candidates.push_back(candidate);
}

std::string readDefinitionFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        RCBN_ERROR("RecubinLuauDefinitions: failed to open " << path.string());
        return {};
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    if (!input && !input.eof()) {
        RCBN_ERROR("RecubinLuauDefinitions: failed while reading " << path.string());
        return {};
    }
    std::string content = buffer.str();
    if (content.empty()) {
        RCBN_ERROR("RecubinLuauDefinitions: " << path.string() << " is empty");
        return {};
    }
    return content;
}

std::string loadLuahContent() {
    std::vector<std::filesystem::path> candidates;
    std::error_code error;
    appendCandidate(candidates, std::filesystem::current_path(error));
    if (error) {
        RCBN_ERROR("RecubinLuauDefinitions: current_path failed: " << error.message());
    }

    const std::filesystem::path executableDir = executableDirectory();
    appendCandidate(candidates, executableDir);
    if (!executableDir.empty()) {
        appendCandidate(candidates, executableDir.parent_path());
    }

    for (const std::filesystem::path& candidate : candidates) {
        std::error_code existsError;
        if (!std::filesystem::is_regular_file(candidate, existsError)) {
            continue;
        }
        std::string content = readDefinitionFile(candidate);
        if (!content.empty()) return content;
    }

    std::ostringstream searched;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (i > 0) searched << ", ";
        searched << candidates[i].string();
    }
    RCBN_ERROR("RecubinLuauDefinitions: " << DEFINITION_FILE_NAME
               << " was not found. Searched: " << searched.str());
    return {};
}

std::string omitWorkspaceDeclare(const std::string& content) {
    std::istringstream input(content);
    std::ostringstream output;
    std::string line;
    bool omitted = false;
    while (std::getline(input, line)) {
        if (!omitted && trimCopy(line) == WORKSPACE_DECLARE) {
            omitted = true;
            continue;
        }
        output << line << '\n';
    }
    if (!omitted) {
        RCBN_ERROR("RecubinLuauDefinitions: " << DEFINITION_FILE_NAME
                   << " is missing `" << WORKSPACE_DECLARE << "`");
    }
    return output.str();
}

} // namespace

std::string buildRecubinLuauDefinitions(bool declareWorkspaceGlobal) {
    std::string content = loadLuahContent();
    if (content.empty()) return {};
    if (declareWorkspaceGlobal) return content;
    return omitWorkspaceDeclare(content);
}
