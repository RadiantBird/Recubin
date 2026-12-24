#pragma once

#include "intellilune/LanguageService.hpp"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

struct CompletionCandidate {
    std::string label;
    std::string insertText;
    std::string detail;
    int kind = 0;
};

/// Requests and decodes LSP "textDocument/completion" JSON-RPC responses
/// and tracks popup selection state.
class Completion {
public:
    /// Requests completion items for the given cursor line/column (0-based).
    void request(
        const ILanguageService& service,
        std::string_view source,
        std::size_t line,
        std::size_t character);

    /// Decodes a raw LSP completion JSON-RPC response directly.
    void updateFromJsonResponse(std::string_view responseJson);

    void clear() noexcept;
    void selectNext() noexcept;
    void selectPrev() noexcept;

    [[nodiscard]] bool isOpen() const noexcept { return !items_.empty(); }
    [[nodiscard]] const std::vector<CompletionCandidate>& items() const noexcept { return items_; }
    [[nodiscard]] std::size_t selectedIndex() const noexcept { return selectedIndex_; }
    [[nodiscard]] const CompletionCandidate* selectedItem() const noexcept;

private:
    std::vector<CompletionCandidate> items_;
    std::size_t selectedIndex_ = 0;
};

} // namespace intellilune
