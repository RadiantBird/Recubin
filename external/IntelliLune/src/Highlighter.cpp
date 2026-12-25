#include "intellilune/Highlighter.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

void Highlighter::update(const ILanguageService& service, std::string_view source) {
    const nlohmann::json request{
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "textDocument/semanticTokens/full"},
        {"params", {{"textDocument", {{"text", source}}}}},
    };
    // Default in-process backend: LuauLanguageService::handleJsonRpc (src/LanguageService.cpp)
    // routes "textDocument/semanticTokens/full" to makeSemanticTokensResponse() -> classifyTokenType(),
    // which decides each token's SemanticTokenType before returning the LSP JSON array.
    const std::string response = service.handleJsonRpc(request.dump());
    updateFromJsonResponse(response);
}

void Highlighter::updateFromJsonResponse(std::string_view responseJson) {
    tokens_.clear();
    const nlohmann::json res = nlohmann::json::parse(responseJson, nullptr, false);
    if (res.is_discarded() || !res.is_object()) {
        return;
    }
    if (!res.contains("result") || !res["result"].is_object()) {
        return;
    }
    const nlohmann::json& result = res["result"];
    if (!result.contains("data") || !result["data"].is_array()) {
        return;
    }

    const nlohmann::json& raw = result["data"];
    namespace layout = semantic_token_layout;
    tokens_.reserve(raw.size() / layout::Stride);

    std::size_t line = 0;
    std::size_t column = 0;
    for (std::size_t i = 0; i + layout::Stride <= raw.size(); i += layout::Stride) {
        if (!raw[i + layout::DeltaLine].is_number_integer() ||
            !raw[i + layout::DeltaStart].is_number_integer() ||
            !raw[i + layout::Length].is_number_integer() ||
            !raw[i + layout::TokenType].is_number_integer()) {
            continue;
        }
        const int deltaLine = raw[i + layout::DeltaLine].get<int>();
        const int deltaStart = raw[i + layout::DeltaStart].get<int>();
        const int length = raw[i + layout::Length].get<int>();
        const auto tokenType =
            static_cast<SemanticTokenType>(raw[i + layout::TokenType].get<int>());
        if (deltaLine < 0 || deltaStart < 0 || length <= 0) {
            continue;
        }

        line += static_cast<std::size_t>(deltaLine);
        column = (deltaLine == 0) ? (column + static_cast<std::size_t>(deltaStart))
                                  : static_cast<std::size_t>(deltaStart);

        tokens_.push_back(SemanticToken{
            .line = line,
            .column = column,
            .length = static_cast<std::size_t>(length),
            .tokenType = tokenType,
            .color = colorForTokenType(tokenType),
        });
    }
}

ImU32 Highlighter::colorForTokenType(SemanticTokenType tokenType) noexcept {
    switch (tokenType) {
    case SemanticTokenType::Keyword:
        return IM_COL32(198, 120, 221, 255); // purple
    case SemanticTokenType::Variable:
        return IM_COL32(224, 230, 240, 255); // light gray-white
    case SemanticTokenType::String:
        return IM_COL32(152, 195, 121, 255); // green
    case SemanticTokenType::Literal:
    case SemanticTokenType::Number:
        return IM_COL32(209, 154, 102, 255); // orange
    case SemanticTokenType::Comment:
        return IM_COL32(106, 115, 125, 255); // muted gray
    case SemanticTokenType::Operator:
        return IM_COL32(86, 182, 194, 255); // cyan
    case SemanticTokenType::Punctuation:
        return IM_COL32(171, 178, 191, 255); // soft gray
    case SemanticTokenType::Global:
        return IM_COL32(97, 175, 239, 255); // blue for globals / libraries
    case SemanticTokenType::Type:
        return IM_COL32(229, 192, 123, 255); // gold for type names
    case SemanticTokenType::Function:
        return IM_COL32(97, 175, 239, 255); // blue for functions / methods
    case SemanticTokenType::Property:
        return IM_COL32(224, 108, 117, 255); // red for properties / members
    default:
        return kDefaultTextColor;
    }
}

} // namespace intellilune
