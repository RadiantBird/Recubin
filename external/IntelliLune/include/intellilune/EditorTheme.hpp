#pragma once

#include "intellilune/LanguageService.hpp"

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

namespace intellilune {

/// Colors used by TextField rendering. Defaults match the built-in dark theme.
struct EditorTheme {
    ImU32 background = IM_COL32(24, 26, 31, 255);
    ImU32 text = IM_COL32(220, 224, 232, 255);
    ImU32 caret = IM_COL32(220, 224, 232, 255);
    ImU32 selection = IM_COL32(62, 102, 163, 140);
    ImU32 gutterBackground = IM_COL32(29, 32, 38, 255);
    ImU32 gutterBorder = IM_COL32(55, 60, 70, 255);
    ImU32 lineNumber = IM_COL32(110, 118, 132, 255);
    ImU32 activeLineNumber = IM_COL32(205, 212, 224, 255);
    ImU32 errorLine = IM_COL32(244, 71, 71, 28);
    ImU32 warningLine = IM_COL32(229, 192, 123, 24);
    ImU32 findMatch = IM_COL32(120, 100, 40, 120);
    ImU32 currentFindMatch = IM_COL32(180, 140, 40, 170);
    ImU32 currentLine = IM_COL32(255, 255, 255, 12);
    ImU32 matchingBracket = IM_COL32(80, 120, 180, 90);
    ImU32 completionBackground = IM_COL32(34, 38, 46, 245);
    ImU32 completionText = IM_COL32(190, 198, 212, 255);
    ImU32 completionSelectedText = IM_COL32(255, 255, 255, 255);

    ImU32 keyword = IM_COL32(198, 120, 221, 255);
    ImU32 variable = IM_COL32(224, 230, 240, 255);
    ImU32 string = IM_COL32(152, 195, 121, 255);
    ImU32 number = IM_COL32(209, 154, 102, 255);
    ImU32 comment = IM_COL32(106, 115, 125, 255);
    ImU32 op = IM_COL32(86, 182, 194, 255);
    ImU32 punctuation = IM_COL32(171, 178, 191, 255);
    ImU32 global = IM_COL32(97, 175, 239, 255);
    ImU32 literal = IM_COL32(209, 154, 102, 255);
    ImU32 type = IM_COL32(229, 192, 123, 255);
    ImU32 function = IM_COL32(97, 175, 239, 255);
    ImU32 property = IM_COL32(224, 108, 117, 255);

    [[nodiscard]] ImU32 colorForTokenType(SemanticTokenType tokenType) const noexcept {
        switch (tokenType) {
        case SemanticTokenType::Keyword:
            return keyword;
        case SemanticTokenType::Variable:
            return variable;
        case SemanticTokenType::String:
            return string;
        case SemanticTokenType::Number:
            return number;
        case SemanticTokenType::Comment:
            return comment;
        case SemanticTokenType::Operator:
            return op;
        case SemanticTokenType::Punctuation:
            return punctuation;
        case SemanticTokenType::Global:
            return global;
        case SemanticTokenType::Literal:
            return literal;
        case SemanticTokenType::Type:
            return type;
        case SemanticTokenType::Function:
            return function;
        case SemanticTokenType::Property:
            return property;
        default:
            return text;
        }
    }
};

} // namespace intellilune
