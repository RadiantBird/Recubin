#pragma once

#include "intellilune/LanguageService.hpp"

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

struct DiagnosticItem {
    std::size_t startLine = 0;
    std::size_t startChar = 0;
    std::size_t endLine = 0;
    std::size_t endChar = 0;
    DiagnosticSeverity severity = DiagnosticSeverity::Error;
    std::string message;
    std::string source;
};

/// Requests and decodes LSP "textDocument/diagnostic" JSON-RPC responses
/// for syntax and static analysis errors.
class Diagnostics {
public:
    /// Sends a JSON-RPC textDocument/diagnostic request to service and updates items.
    void update(const ILanguageService& service, std::string_view source);

    /// Decodes a raw LSP diagnostic JSON-RPC response directly.
    void updateFromJsonResponse(std::string_view responseJson);

    void clear() noexcept { items_.clear(); }

    [[nodiscard]] const std::vector<DiagnosticItem>& items() const noexcept { return items_; }
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }

    /// Returns the first diagnostic covering (line, character), or nullptr if none.
    [[nodiscard]] const DiagnosticItem* itemAt(
        std::size_t line,
        std::size_t character) const noexcept;

    [[nodiscard]] bool hasErrorOnLine(std::size_t line) const noexcept;
    [[nodiscard]] bool hasWarningOnLine(std::size_t line) const noexcept;

    [[nodiscard]] static ImU32 colorForSeverity(DiagnosticSeverity severity) noexcept;

private:
    std::vector<DiagnosticItem> items_;
};

} // namespace intellilune
