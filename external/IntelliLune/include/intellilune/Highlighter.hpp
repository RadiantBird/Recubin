#pragma once

#include "intellilune/LanguageService.hpp"

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

#include <cstddef>
#include <string_view>
#include <vector>

namespace intellilune {

/// Absolute line/column token decoded from an LSP semanticTokens/full response,
/// with its display color already resolved by Highlighter.
struct SemanticToken {
    std::size_t line = 0;
    std::size_t column = 0;
    std::size_t length = 0;
    SemanticTokenType tokenType = SemanticTokenType::Variable;
    ImU32 color = IM_COL32(220, 224, 232, 255);
};

/// Requests and decodes LSP "textDocument/semanticTokens/full" JSON-RPC responses
/// into renderable color spans.
class Highlighter {
public:
    static constexpr ImU32 kDefaultTextColor = IM_COL32(220, 224, 232, 255);

    /// Sends a JSON-RPC semanticTokens/full request to service and updates decoded tokens.
    void update(const ILanguageService& service, std::string_view source);

    /// Decodes a raw LSP semanticTokens/full JSON-RPC response directly.
    /// Useful for asynchronous or external LSP transports.
    void updateFromJsonResponse(std::string_view responseJson);

    void clear() noexcept { tokens_.clear(); }

    [[nodiscard]] const std::vector<SemanticToken>& tokens() const noexcept { return tokens_; }
    [[nodiscard]] bool empty() const noexcept { return tokens_.empty(); }

    [[nodiscard]] static ImU32 colorForTokenType(SemanticTokenType tokenType) noexcept;

private:
    std::vector<SemanticToken> tokens_;
};

} // namespace intellilune
