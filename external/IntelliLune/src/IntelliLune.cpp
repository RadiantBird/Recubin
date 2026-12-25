#include "intellilune/IntelliLune.hpp"

#include "intellilune/FileManager.hpp"

#include <utility>

namespace intellilune {

IntelliLune::IntelliLune() {
    bindTextField();
}

IntelliLune::IntelliLune(std::string initialSource)
    : textField_(std::move(initialSource)) {
    bindTextField();
}

IntelliLune::IntelliLune(IntelliLune&& other) noexcept
    : languageService_(std::move(other.languageService_))
    , externalLanguageService_(other.externalLanguageService_)
    , textField_(std::move(other.textField_))
    , filePath_(std::move(other.filePath_))
    , lastSaveError_(std::move(other.lastSaveError_))
    , beforeCloseCallback_(std::move(other.beforeCloseCallback_)) {
    bindTextField();
}

IntelliLune& IntelliLune::operator=(IntelliLune&& other) noexcept {
    if (this != &other) {
        languageService_ = std::move(other.languageService_);
        externalLanguageService_ = other.externalLanguageService_;
        textField_ = std::move(other.textField_);
        filePath_ = std::move(other.filePath_);
        lastSaveError_ = std::move(other.lastSaveError_);
        beforeCloseCallback_ = std::move(other.beforeCloseCallback_);
        bindTextField();
    }
    return *this;
}

void IntelliLune::bindTextField() {
    textField_.setLanguageService(
        externalLanguageService_ != nullptr ? externalLanguageService_ : &languageService_);
    textField_.setSaveCallback([this]() { (void)save(); });
}

void IntelliLune::render(const char* id, const ImVec2& size) {
    textField_.render(id, size);
}

void IntelliLune::setSource(std::string source) {
    textField_.setSource(std::move(source));
}

std::expected<void, std::string> IntelliLune::loadConfig(const std::filesystem::path& path) {
    auto cfg = EditorConfig::loadFromFile(path);
    if (!cfg) {
        return std::unexpected(cfg.error());
    }
    textField_.setConfig(*cfg);
    return {};
}

std::expected<void, std::string> IntelliLune::saveConfig(
    const std::filesystem::path& path) const {
    return textField_.config().saveToFile(path);
}

std::expected<void, std::string> IntelliLune::open(const std::filesystem::path& path) {
    auto content = FileManager::readText(path);
    if (!content) {
        return std::unexpected(content.error());
    }
    textField_.setSource(std::move(*content));
    textField_.clearDirty();
    filePath_ = path;
    lastSaveError_.reset();
    return {};
}

std::expected<void, std::string> IntelliLune::save() {
    if (!filePath_) {
        lastSaveError_ = "No file path associated with this editor";
        return std::unexpected(*lastSaveError_);
    }
    return saveAs(*filePath_);
}

std::expected<void, std::string> IntelliLune::saveAs(const std::filesystem::path& path) {
    auto result = FileManager::writeText(path, textField_.getSource());
    if (!result) {
        lastSaveError_ = result.error();
        return std::unexpected(result.error());
    }
    filePath_ = path;
    textField_.clearDirty();
    lastSaveError_.reset();
    return {};
}

void IntelliLune::setBeforeCloseCallback(std::function<bool(IntelliLune&)> callback) {
    beforeCloseCallback_ = std::move(callback);
}

bool IntelliLune::requestClose() {
    if (beforeCloseCallback_) {
        return beforeCloseCallback_(*this);
    }
    return true;
}

void IntelliLune::setDefinition(std::string name, std::string dluauContent) {
    languageService_.setDefinition(std::move(name), std::move(dluauContent));
}

std::expected<void, std::string> IntelliLune::loadDefinitionFile(
    std::string name,
    const std::filesystem::path& path) {
    auto content = FileManager::readText(path);
    if (!content) {
        return std::unexpected(content.error());
    }
    languageService_.setDefinition(std::move(name), std::move(*content));
    return {};
}

void IntelliLune::removeDefinition(std::string_view name) {
    languageService_.removeDefinition(name);
}

void IntelliLune::clearDefinitions() noexcept {
    languageService_.clearDefinitions();
}

void IntelliLune::setSceneTree(SceneNode root) {
    languageService_.setSceneTree(std::move(root));
}

void IntelliLune::clearSceneTree() noexcept {
    languageService_.clearSceneTree();
}

void IntelliLune::setCurrentScriptPath(std::string path) {
    languageService_.setCurrentScriptPath(std::move(path));
}

void IntelliLune::clearCurrentScriptPath() noexcept {
    languageService_.clearCurrentScriptPath();
}

void IntelliLune::setLanguageService(const ILanguageService* service) {
    externalLanguageService_ = service;
    textField_.setLanguageService(
        externalLanguageService_ != nullptr ? externalLanguageService_ : &languageService_);
}

} // namespace intellilune
