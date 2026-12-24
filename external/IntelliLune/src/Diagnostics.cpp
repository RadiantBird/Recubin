#include "intellilune/Diagnostics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <string_view>

namespace intellilune {

namespace {

[[nodiscard]] bool isPositionInRange(
    std::size_t line,
    std::size_t character,
    const DiagnosticItem& item) noexcept {
    if (line < item.startLine || line > item.endLine) {
        return false;
    }
    if (item.startLine == item.endLine) {
        const std::size_t effectiveEnd = std::max(item.endChar, item.startChar + 1);
        return character >= item.startChar && character < effectiveEnd;
    }
    if (line == item.startLine) {
        return character >= item.startChar;
    }
    if (line == item.endLine) {
        return character <= item.endChar;
    }
    return true;
}

} // namespace

void Diagnostics::update(const ILanguageService& service, std::string_view source) {
    const nlohmann::json req{
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "textDocument/diagnostic"},
        {"params", {{"textDocument", {{"text", source}}}}},
    };
    const std::string res = service.handleJsonRpc(req.dump());
    updateFromJsonResponse(res);
}

void Diagnostics::updateFromJsonResponse(std::string_view responseJson) {
    items_.clear();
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

    for (const nlohmann::json& entry : result["items"]) {
        if (!entry.is_object() || !entry.contains("message") || !entry["message"].is_string()) {
            continue;
        }
        DiagnosticItem item;
        item.message = entry["message"].get<std::string>();
        item.severity =
            (entry.contains("severity") && entry["severity"].is_number_integer())
                ? static_cast<DiagnosticSeverity>(entry["severity"].get<int>())
                : DiagnosticSeverity::Error;
        item.source =
            (entry.contains("source") && entry["source"].is_string())
                ? entry["source"].get<std::string>()
                : std::string{};

        if (entry.contains("range") && entry["range"].is_object()) {
            const nlohmann::json& range = entry["range"];
            if (range.contains("start") && range["start"].is_object()) {
                const nlohmann::json& start = range["start"];
                if (start.contains("line") && start["line"].is_number_unsigned()) {
                    item.startLine = start["line"].get<std::size_t>();
                }
                if (start.contains("character") && start["character"].is_number_unsigned()) {
                    item.startChar = start["character"].get<std::size_t>();
                }
            }
            if (range.contains("end") && range["end"].is_object()) {
                const nlohmann::json& end = range["end"];
                if (end.contains("line") && end["line"].is_number_unsigned()) {
                    item.endLine = end["line"].get<std::size_t>();
                }
                if (end.contains("character") && end["character"].is_number_unsigned()) {
                    item.endChar = end["character"].get<std::size_t>();
                }
            }
        }

        items_.push_back(std::move(item));
    }
}

const DiagnosticItem* Diagnostics::itemAt(
    std::size_t line,
    std::size_t character) const noexcept {
    for (const DiagnosticItem& item : items_) {
        if (isPositionInRange(line, character, item)) {
            return &item;
        }
    }
    return nullptr;
}

bool Diagnostics::hasErrorOnLine(std::size_t line) const noexcept {
    for (const DiagnosticItem& item : items_) {
        if (item.severity == DiagnosticSeverity::Error &&
            line >= item.startLine && line <= item.endLine) {
            return true;
        }
    }
    return false;
}

bool Diagnostics::hasWarningOnLine(std::size_t line) const noexcept {
    for (const DiagnosticItem& item : items_) {
        if (item.severity == DiagnosticSeverity::Warning &&
            line >= item.startLine && line <= item.endLine) {
            return true;
        }
    }
    return false;
}

ImU32 Diagnostics::colorForSeverity(DiagnosticSeverity severity) noexcept {
    switch (severity) {
    case DiagnosticSeverity::Error:
        return IM_COL32(244, 71, 71, 255); // red
    case DiagnosticSeverity::Warning:
        return IM_COL32(229, 192, 123, 255); // yellow
    case DiagnosticSeverity::Information:
        return IM_COL32(97, 175, 239, 255); // blue
    case DiagnosticSeverity::Hint:
    default:
        return IM_COL32(152, 160, 176, 255); // muted gray
    }
}

} // namespace intellilune
