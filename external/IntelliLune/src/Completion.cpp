#include "intellilune/Completion.hpp"

#include <nlohmann/json.hpp>

namespace intellilune {

void Completion::request(
    const ILanguageService& service,
    std::string_view source,
    std::size_t line,
    std::size_t character) {
    const nlohmann::json req{
        {"jsonrpc", "2.0"},
        {"id", 2},
        {"method", "textDocument/completion"},
        {"params",
         {
             {"textDocument", {{"text", source}}},
             {"position", {{"line", line}, {"character", character}}},
         }},
    };
    const std::string res = service.handleJsonRpc(req.dump());
    updateFromJsonResponse(res);
}

void Completion::updateFromJsonResponse(std::string_view responseJson) {
    clear();
    const nlohmann::json res = nlohmann::json::parse(responseJson, nullptr, false);
    if (res.is_discarded() || !res.is_object()) {
        return;
    }
    if (!res.contains("result") || !res["result"].is_object()) {
        return;
    }
    const nlohmann::json& result = res["result"];
    if (!result.contains("items") || !result["items"].is_array()) {
        return;
    }

    for (const nlohmann::json& item : result["items"]) {
        if (!item.is_object() || !item.contains("label") || !item["label"].is_string()) {
            continue;
        }
        CompletionCandidate candidate;
        candidate.label = item["label"].get<std::string>();
        candidate.insertText =
            (item.contains("insertText") && item["insertText"].is_string())
                ? item["insertText"].get<std::string>()
                : candidate.label;
        candidate.detail =
            (item.contains("detail") && item["detail"].is_string())
                ? item["detail"].get<std::string>()
                : std::string{};
        candidate.kind =
            (item.contains("kind") && item["kind"].is_number_integer())
                ? item["kind"].get<int>()
                : 0;
        items_.push_back(std::move(candidate));
    }
}

void Completion::clear() noexcept {
    items_.clear();
    selectedIndex_ = 0;
}

void Completion::selectNext() noexcept {
    if (items_.empty()) {
        return;
    }
    selectedIndex_ = (selectedIndex_ + 1) % items_.size();
}

void Completion::selectPrev() noexcept {
    if (items_.empty()) {
        return;
    }
    selectedIndex_ = (selectedIndex_ + items_.size() - 1) % items_.size();
}

const CompletionCandidate* Completion::selectedItem() const noexcept {
    if (items_.empty() || selectedIndex_ >= items_.size()) {
        return nullptr;
    }
    return &items_[selectedIndex_];
}

} // namespace intellilune
