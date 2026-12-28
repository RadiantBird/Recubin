#include "intellilune/TextField.hpp"
#include "intellilune/KeyMap.hpp"

#include <luau/Ast.h>
#include <luau/Lexer.h>
#include <nlohmann/json.hpp>

#if __has_include("include/imgui/imgui_internal.h")
#include "include/imgui/imgui_internal.h"
#else
#include <imgui_internal.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace intellilune {

namespace {

[[nodiscard]] bool isInsertableCodepoint(ImWchar wc) noexcept {
    return wc >= 32 && wc != 127;
}

[[nodiscard]] std::size_t utf8SequenceLength(unsigned char lead) noexcept {
    if (lead < 0x80) {
        return 1;
    }
    if ((lead & 0xE0) == 0xC0) {
        return 2;
    }
    if ((lead & 0xF0) == 0xE0) {
        return 3;
    }
    if ((lead & 0xF8) == 0xF0) {
        return 4;
    }
    return 1;
}

[[nodiscard]] std::size_t nextUtf8Pos(std::string_view text, std::size_t pos) noexcept {
    if (pos >= text.size()) {
        return text.size();
    }
    const std::size_t length = utf8SequenceLength(static_cast<unsigned char>(text[pos]));
    if (pos + length > text.size()) {
        return pos + 1;
    }
    for (std::size_t i = 1; i < length; ++i) {
        if ((static_cast<unsigned char>(text[pos + i]) & 0xC0) != 0x80) {
            return pos + 1;
        }
    }
    return pos + length;
}

[[nodiscard]] std::size_t prevUtf8Pos(std::string_view text, std::size_t pos) noexcept {
    if (pos == 0) {
        return 0;
    }
    std::size_t i = pos - 1;
    while (i > 0 && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) {
        --i;
    }
    return i;
}

[[nodiscard]] std::size_t snapUtf8Pos(std::string_view text, std::size_t pos) noexcept {
    pos = std::min(pos, text.size());
    while (pos > 0 && pos < text.size() &&
           (static_cast<unsigned char>(text[pos]) & 0xC0) == 0x80) {
        --pos;
    }
    return pos;
}

[[nodiscard]] std::string utf8FromCodepoint(ImWchar wc) {
    const unsigned int cp = static_cast<unsigned int>(wc);
    std::string out;
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

[[nodiscard]] char asciiLower(char c) noexcept {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

[[nodiscard]] bool findMatchAt(
    std::string_view haystack,
    std::size_t pos,
    std::string_view needle,
    bool caseSensitive) noexcept {
    if (needle.empty() || pos + needle.size() > haystack.size()) {
        return false;
    }
    for (std::size_t i = 0; i < needle.size(); ++i) {
        const char a = haystack[pos + i];
        const char b = needle[i];
        if (caseSensitive) {
            if (a != b) {
                return false;
            }
        } else if (asciiLower(a) != asciiLower(b)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::size_t countLines(std::string_view text) noexcept {
    return static_cast<std::size_t>(std::count(text.begin(), text.end(), '\n')) + 1;
}

[[nodiscard]] std::size_t digitCount(std::size_t value) noexcept {
    std::size_t digits = 1;
    while (value >= 10) {
        value /= 10;
        ++digits;
    }
    return digits;
}

[[nodiscard]] bool isWordChar(char c) noexcept {
    const unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_' || uc >= 0x80;
}

[[nodiscard]] std::size_t lineColToOffsetForLexer(
    std::string_view source,
    unsigned line,
    unsigned column) noexcept {
    std::size_t currentLine = 0;
    std::size_t i = 0;
    while (i < source.size() && currentLine < line) {
        if (source[i] == '\n') {
            ++currentLine;
        }
        ++i;
    }
    return std::min(i + column, source.size());
}

[[nodiscard]] bool isChildStringCompletionContext(
    std::string_view source,
    std::size_t cursor) noexcept {
    std::size_t pos = std::min(cursor, source.size());
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    if (pos > 0 && (source[pos - 1] == '"' || source[pos - 1] == '\'')) {
        --pos;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != '(') {
        return false;
    }
    --pos;
    const std::size_t methodEnd = pos;
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    const std::string_view method = source.substr(pos, methodEnd - pos);
    if (method != "FindChild" && method != "WaitChild") {
        return false;
    }
    return pos > 0 && (source[pos - 1] == ':' || source[pos - 1] == '.');
}

[[nodiscard]] bool isTypeAnnotationContext(std::string_view source, std::size_t cursor) noexcept {
    std::size_t pos = std::min(cursor, source.size());
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != ':') {
        return false;
    }
    --pos;
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos > 0 && source[pos - 1] == ')') {
        return true;
    }

    const std::size_t nameEnd = pos;
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    if (pos == nameEnd) {
        return false;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos > 0 && (source[pos - 1] == '(' || source[pos - 1] == ',')) {
        return true;
    }

    const std::size_t wordEnd = pos;
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    const std::string_view previous = source.substr(pos, wordEnd - pos);
    return previous == "local" || previous == "for";
}

[[nodiscard]] bool isRequireCompletionContext(
    std::string_view source,
    std::size_t cursor) noexcept {
    std::size_t pos = std::min(cursor, source.size());
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != '(') {
        return false;
    }
    --pos;
    const std::size_t nameEnd = pos;
    while (pos > 0 && isWordChar(source[pos - 1])) {
        --pos;
    }
    return source.substr(pos, nameEnd - pos) == "require";
}

[[nodiscard]] bool isInsideStringOrComment(std::string_view source, std::size_t cursor) {
    if (source.empty()) {
        return false;
    }
    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::Lexer lexer(source.data(), source.size(), names);
    lexer.setSkipComments(false);
    const std::size_t target = std::min(cursor, source.size());
    while (true) {
        const Luau::Lexeme lexeme = lexer.next();
        if (lexeme.type == Luau::Lexeme::Eof) {
            return false;
        }
        const std::size_t begin = lineColToOffsetForLexer(source, lexeme.location.begin.line, lexeme.location.begin.column);
        const std::size_t end = lineColToOffsetForLexer(source, lexeme.location.end.line, lexeme.location.end.column);
        if (target > begin && target <= end) {
            return lexeme.type == Luau::Lexeme::QuotedString ||
                   lexeme.type == Luau::Lexeme::RawString ||
                   lexeme.type == Luau::Lexeme::InterpStringSimple ||
                   lexeme.type == Luau::Lexeme::InterpStringBegin ||
                   lexeme.type == Luau::Lexeme::InterpStringMid ||
                   lexeme.type == Luau::Lexeme::InterpStringEnd ||
                   lexeme.type == Luau::Lexeme::Comment ||
                   lexeme.type == Luau::Lexeme::BlockComment ||
                   lexeme.type == Luau::Lexeme::BrokenString ||
                   lexeme.type == Luau::Lexeme::BrokenComment;
        }
        if (begin >= target) {
            return false;
        }
    }
}

[[nodiscard]] std::optional<std::pair<std::size_t, std::size_t>> findMatchingBrackets(
    std::string_view source,
    std::size_t cursor) {
    if (source.empty()) {
        return std::nullopt;
    }

    std::size_t probe = cursor;
    if (probe < source.size() &&
        (source[probe] == '(' || source[probe] == ')' || source[probe] == '{' ||
         source[probe] == '}' || source[probe] == '[' || source[probe] == ']')) {
        // use cursor
    } else if (probe > 0 &&
               (source[probe - 1] == '(' || source[probe - 1] == ')' || source[probe - 1] == '{' ||
                source[probe - 1] == '}' || source[probe - 1] == '[' || source[probe - 1] == ']')) {
        probe -= 1;
    } else {
        return std::nullopt;
    }

    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    Luau::Lexer lexer(source.data(), source.size(), names);
    lexer.setSkipComments(true);

    struct Bracket {
        char ch = 0;
        std::size_t pos = 0;
    };
    std::vector<Bracket> stack;
    std::optional<std::pair<std::size_t, std::size_t>> match;

    while (true) {
        const Luau::Lexeme lexeme = lexer.next();
        if (lexeme.type == Luau::Lexeme::Eof) {
            break;
        }
        if (lexeme.type != '(' && lexeme.type != ')' && lexeme.type != '{' &&
            lexeme.type != '}' && lexeme.type != '[' && lexeme.type != ']') {
            continue;
        }
        const std::size_t pos =
            lineColToOffsetForLexer(source, lexeme.location.begin.line, lexeme.location.begin.column);
        const char ch = static_cast<char>(lexeme.type);
        if (ch == '(' || ch == '{' || ch == '[') {
            stack.push_back(Bracket{ch, pos});
            continue;
        }
        if (stack.empty()) {
            continue;
        }
        const Bracket open = stack.back();
        const bool paired =
            (open.ch == '(' && ch == ')') || (open.ch == '{' && ch == '}') ||
            (open.ch == '[' && ch == ']');
        if (!paired) {
            stack.pop_back();
            continue;
        }
        stack.pop_back();
        if (open.pos == probe || pos == probe) {
            match = std::pair<std::size_t, std::size_t>{open.pos, pos};
        }
    }
    return match;
}

[[nodiscard]] const char* completionKindLabel(int kind) noexcept {
    switch (kind) {
    case 2:
        return "method";
    case 3:
        return "function";
    case 5:
        return "member";
    case 6:
        return "variable";
    case 7:
        return "type";
    case 9:
        return "module";
    case 14:
        return "keyword";
    default:
        return "item";
    }
}

constexpr double kInfoPopupShowDelaySec = 0.5;
constexpr double kInfoPopupHideGraceSec = 0.2;
constexpr float kInfoPopupMaxWidth = 720.0f;
constexpr float kInfoPopupMaxHeight = 320.0f;
constexpr float kInfoPopupMouseMovePx = 2.0f;

[[nodiscard]] bool isInfoPopupIdentChar(char c) noexcept {
    const unsigned char uc = static_cast<unsigned char>(c);
    return std::isalnum(uc) != 0 || c == '_';
}

void infoPopupIdentSpan(
    std::string_view source,
    std::size_t pos,
    std::size_t& start,
    std::size_t& end) noexcept {
    start = pos;
    end = pos;
    if (source.empty()) {
        return;
    }
    if (pos > source.size()) {
        pos = source.size();
    }
    if (pos < source.size() && isInfoPopupIdentChar(source[pos])) {
        start = pos;
        end = pos + 1;
    } else if (pos > 0 && isInfoPopupIdentChar(source[pos - 1])) {
        start = pos - 1;
        end = pos;
    } else {
        return;
    }
    while (start > 0 && isInfoPopupIdentChar(source[start - 1])) {
        --start;
    }
    while (end < source.size() && isInfoPopupIdentChar(source[end])) {
        ++end;
    }
}

[[nodiscard]] bool isCtrlPressed(const ImGuiIO& io) noexcept {
    return io.KeyCtrl;
}

constexpr float kMinFontScale = 0.5f;
constexpr float kMaxFontScale = 3.0f;
constexpr float kFontScaleStep = 0.1f;

[[nodiscard]] bool isShiftPressed(const ImGuiIO& io) noexcept {
    return io.KeyShift;
}

[[nodiscard]] bool isZoomWheelTriggered(const ImGuiIO& io) noexcept {
    return ImGui::IsWindowHovered() && isCtrlPressed(io) && io.MouseWheel != 0.0f;
}

[[nodiscard]] float snapPixel(float value) noexcept {
    return std::floor(value + 0.5f);
}

[[nodiscard]] ImVec2 snapPixel(const ImVec2& value) noexcept {
    return ImVec2(snapPixel(value.x), snapPixel(value.y));
}

[[nodiscard]] bool isPointBeforeCharMidpoint(
    float localX,
    float charStartX,
    float charEndX) noexcept {
    return localX < (charStartX + charEndX) * 0.5f;
}

[[nodiscard]] bool doesSelectionOverlapLine(
    std::size_t selStart,
    std::size_t selEnd,
    std::size_t lineStart,
    std::size_t lineEnd) noexcept {
    return selEnd > lineStart && selStart <= lineEnd;
}

[[nodiscard]] bool isClickedInsideWindow() noexcept {
    return ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
}

[[nodiscard]] bool isClickedOutsideWindow() noexcept {
    return ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
           !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
}

[[nodiscard]] bool isLeftMouseHeld() noexcept {
    return ImGui::IsMouseDown(ImGuiMouseButton_Left);
}

[[nodiscard]] std::string normalizeLineEndings(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
            result.push_back('\n');
        } else {
            result.push_back(text[i]);
        }
    }
    return result;
}

[[nodiscard]] bool isQuoteChar(char c) noexcept {
    return c == '"' || c == '\'' || c == '`';
}

[[nodiscard]] std::string_view stripLineComment(std::string_view line) noexcept {
    bool inSingle = false;
    bool inDouble = false;
    bool inBacktick = false;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '\\' && (inSingle || inDouble || inBacktick)) {
            ++i;
            continue;
        }
        if (c == '\'' && !inDouble && !inBacktick) {
            inSingle = !inSingle;
        } else if (c == '"' && !inSingle && !inBacktick) {
            inDouble = !inDouble;
        } else if (c == '`' && !inSingle && !inDouble) {
            inBacktick = !inBacktick;
        } else if (!inSingle && !inDouble && !inBacktick &&
                   c == '-' && i + 1 < line.size() && line[i + 1] == '-') {
            return line.substr(0, i);
        }
    }
    return line;
}

[[nodiscard]] std::string_view trimRight(std::string_view text) noexcept {
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) {
        text.remove_suffix(1);
    }
    return text;
}

[[nodiscard]] std::string_view trimLeft(std::string_view text) noexcept {
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) {
        text.remove_prefix(1);
    }
    return text;
}

[[nodiscard]] std::string_view extractLeadingIndent(std::string_view line) noexcept {
    std::size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) {
        ++i;
    }
    return line.substr(0, i);
}

[[nodiscard]] bool endsWithKeyword(std::string_view trimmedCode, std::string_view keyword) noexcept {
    if (trimmedCode.size() < keyword.size()) {
        return false;
    }
    const std::size_t start = trimmedCode.size() - keyword.size();
    if (trimmedCode.substr(start) != keyword) {
        return false;
    }
    if (start == 0) {
        return true;
    }
    return !isWordChar(trimmedCode[start - 1]);
}

[[nodiscard]] bool isFunctionHeader(std::string_view trimmedCode) noexcept {
    const std::size_t fnPos = trimmedCode.find("function");
    if (fnPos == std::string_view::npos) {
        return false;
    }
    const bool validBefore = (fnPos == 0) || !isWordChar(trimmedCode[fnPos - 1]);
    const bool validAfter =
        (fnPos + 8 < trimmedCode.size()) && !isWordChar(trimmedCode[fnPos + 8]);
    if (!validBefore || !validAfter) {
        return false;
    }
    return !trimmedCode.empty() && trimmedCode.back() == ')';
}

[[nodiscard]] bool needsAutoEnd(std::string_view lineBeforeCursor) noexcept {
    const std::string_view trimmed = trimRight(stripLineComment(lineBeforeCursor));
    return endsWithKeyword(trimmed, "then") ||
           endsWithKeyword(trimmed, "do") ||
           isFunctionHeader(trimmed);
}

[[nodiscard]] bool isBlockOpeningLine(std::string_view lineBeforeCursor) noexcept {
    const std::string_view trimmed = trimRight(stripLineComment(lineBeforeCursor));
    const std::string_view head = trimLeft(trimmed);
    return needsAutoEnd(lineBeforeCursor) ||
           endsWithKeyword(trimmed, "repeat") ||
           head == "else";
}

} // namespace

TextField::TextField(std::string initialSource)
    : sourceCode_(std::move(initialSource)),
      cursorPos_(sourceCode_.size()),
      selectionAnchor_(sourceCode_.size()) {}

void TextField::setSaveCallback(std::function<void()> callback) {
    onSave_ = std::move(callback);
}

void TextField::setLanguageService(const ILanguageService* service) {
    languageService_ = service;
    highlightDirty_ = true;
    closeCompletion();
    if (languageService_ == nullptr) {
        highlighter_.clear();
        diagnostics_.clear();
    }
}

void TextField::setConfig(const EditorConfig& config) {
    config_ = config;
    setFontScale(config_.fontScale);
    if (!config_.enableCompletion) {
        closeCompletion();
    }
}

void TextField::openFind(bool withReplace) {
    findOpen_ = true;
    replaceOpen_ = withReplace;
    findFocus_ = true;
    if (hasSelection()) {
        findQuery_ = std::string(selectedText());
        findDirty_ = true;
    }
    rebuildFindMatches();
}

void TextField::closeFind() {
    findOpen_ = false;
    replaceOpen_ = false;
    findFocus_ = false;
}

void TextField::setFindQuery(std::string query) {
    findQuery_ = std::move(query);
    findDirty_ = true;
    rebuildFindMatches();
}

void TextField::setFindCaseSensitive(bool enabled) {
    findCaseSensitive_ = enabled;
    findDirty_ = true;
    rebuildFindMatches();
}

void TextField::rebuildFindMatches() {
    findMatches_.clear();
    currentFindMatch_ = 0;
    findDirty_ = false;
    if (findQuery_.empty()) {
        return;
    }

    const std::string_view source(sourceCode_);
    const std::string_view needle(findQuery_);
    for (std::size_t pos = 0; pos + needle.size() <= source.size();) {
        if (findMatchAt(source, pos, needle, findCaseSensitive_)) {
            findMatches_.push_back(pos);
            pos += std::max<std::size_t>(1, needle.size());
        } else {
            ++pos;
        }
    }
}

void TextField::selectFindMatch(std::size_t index) {
    if (findMatches_.empty() || findQuery_.empty()) {
        return;
    }
    currentFindMatch_ = index % findMatches_.size();
    const std::size_t start = findMatches_[currentFindMatch_];
    selectionAnchor_ = start;
    cursorPos_ = start + findQuery_.size();
    requestCaretFollow();
}

void TextField::findNext() {
    rebuildFindMatches();
    if (findMatches_.empty()) {
        return;
    }
    const std::size_t from = hasSelection() ? selectionEnd() : cursorPos_;
    for (std::size_t i = 0; i < findMatches_.size(); ++i) {
        if (findMatches_[i] >= from) {
            selectFindMatch(i);
            return;
        }
    }
    selectFindMatch(0);
}

void TextField::findPrevious() {
    rebuildFindMatches();
    if (findMatches_.empty()) {
        return;
    }
    const std::size_t from = hasSelection() ? selectionStart() : cursorPos_;
    for (std::size_t i = findMatches_.size(); i > 0; --i) {
        const std::size_t start = findMatches_[i - 1];
        if (start + findQuery_.size() <= from && start < from) {
            selectFindMatch(i - 1);
            return;
        }
    }
    selectFindMatch(findMatches_.size() - 1);
}

void TextField::replaceCurrent() {
    rebuildFindMatches();
    if (findMatches_.empty() || findQuery_.empty()) {
        return;
    }

    const std::size_t start = selectionStart();
    const std::size_t end = selectionEnd();
    const bool selectionIsMatch =
        hasSelection() && end - start == findQuery_.size() &&
        findMatchAt(sourceCode_, start, findQuery_, findCaseSensitive_);
    if (!selectionIsMatch) {
        findNext();
        return;
    }

    insertText(replaceText_);
    findDirty_ = true;
    findNext();
}

void TextField::replaceAll() {
    rebuildFindMatches();
    if (findMatches_.empty() || findQuery_.empty()) {
        return;
    }

    std::string rebuilt;
    rebuilt.reserve(sourceCode_.size());
    std::size_t cursor = 0;
    for (const std::size_t match : findMatches_) {
        rebuilt.append(sourceCode_, cursor, match - cursor);
        rebuilt += replaceText_;
        cursor = match + findQuery_.size();
    }
    rebuilt.append(sourceCode_, cursor, sourceCode_.size() - cursor);

    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    std::string removed = sourceCode_;
    sourceCode_ = std::move(rebuilt);
    cursorPos_ = std::min(cursorPos_, sourceCode_.size());
    clearSelection();
    pushCommand(EditCommand{
        .pos = 0,
        .removed = std::move(removed),
        .inserted = sourceCode_,
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
    findDirty_ = true;
    requestCaretFollow();
}

void TextField::refreshHighlightIfNeeded() {
    if (languageService_ == nullptr || !highlightDirty_) {
        return;
    }
    highlighter_.update(*languageService_, sourceCode_);
    diagnostics_.update(*languageService_, sourceCode_);
    hoverOffset_ = static_cast<std::size_t>(-1);
    hoverText_.clear();
    highlightDirty_ = false;
}

std::pair<std::size_t, std::size_t> TextField::cursorLineCol() const noexcept {
    std::size_t line = 0;
    std::size_t col = 0;
    const std::size_t limit = std::min(cursorPos_, sourceCode_.size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (sourceCode_[i] == '\n') {
            ++line;
            col = 0;
        } else {
            ++col;
        }
    }
    return {line, col};
}

void TextField::closeCompletion() noexcept {
    completion_.clear();
    completionManual_ = false;
}

bool TextField::isAutoCompletionContext() const noexcept {
    if (isChildStringCompletionContext(sourceCode_, cursorPos_)) {
        return true;
    }
    if (isRequireCompletionContext(sourceCode_, cursorPos_)) {
        return true;
    }
    if (isTypeAnnotationContext(sourceCode_, cursorPos_)) {
        return true;
    }

    std::size_t start = cursorPos_;
    while (start > 0 && isWordChar(sourceCode_[start - 1])) {
        --start;
    }
    if (start < cursorPos_) {
        return true;
    }
    return start > 0 && (sourceCode_[start - 1] == '.' || sourceCode_[start - 1] == ':');
}

void TextField::requestCompletion(bool manual) {
    if (languageService_ == nullptr || !config_.enableCompletion) {
        closeCompletion();
        return;
    }
    completionManual_ = manual;
    const auto [line, col] = cursorLineCol();
    completion_.request(*languageService_, sourceCode_, line, col);
    if (!completion_.isOpen()) {
        completionManual_ = false;
        return;
    }
    hideInfoPopup();
}

void TextField::triggerCompletion() {
    requestCompletion(true);
}

void TextField::refreshCompletionAfterEdit() {
    if (!completion_.isOpen()) {
        return;
    }
    if (completionManual_ || isAutoCompletionContext()) {
        requestCompletion(completionManual_);
        return;
    }
    closeCompletion();
}

void TextField::acceptCompletion() {
    const CompletionCandidate* item = completion_.selectedItem();
    if (item == nullptr) {
        closeCompletion();
        return;
    }

    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    std::size_t start = cursorPos_;
    while (start > 0 && isWordChar(sourceCode_[start - 1])) {
        --start;
    }
    std::string removed = sourceCode_.substr(start, cursorPos_ - start);
    sourceCode_.replace(start, cursorPos_ - start, item->insertText);
    cursorPos_ = start + item->insertText.size();
    clearSelection();
    pushCommand(EditCommand{
        .pos = start,
        .removed = std::move(removed),
        .inserted = item->insertText,
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
    closeCompletion();
}

void TextField::insertQuote(char quote) {
    if (hasSelection()) {
        const std::size_t cursorBefore = cursorPos_;
        const std::size_t anchorBefore = selectionAnchor_;
        const std::size_t start = selectionStart();
        const std::size_t end = selectionEnd();
        std::string removed = sourceCode_.substr(start, end - start);
        std::string wrapped;
        wrapped.reserve(removed.size() + 2);
        wrapped.push_back(quote);
        wrapped += removed;
        wrapped.push_back(quote);
        sourceCode_.replace(start, end - start, wrapped);
        cursorPos_ = start + wrapped.size() - 1;
        selectionAnchor_ = start + 1;
        pushCommand(EditCommand{
            .pos = start,
            .removed = std::move(removed),
            .inserted = std::move(wrapped),
            .cursorBefore = cursorBefore,
            .anchorBefore = anchorBefore,
            .cursorAfter = cursorPos_,
            .anchorAfter = selectionAnchor_,
        });
        dirty_ = true;
        return;
    }

    if (!isCursorAtEnd() && sourceCode_[cursorPos_] == quote) {
        ++cursorPos_;
        clearSelection();
        return;
    }

    const std::string pair(2, quote);
    insertText(pair);
    --cursorPos_;
    clearSelection();
    if (!undoStack_.empty()) {
        undoStack_.back().cursorAfter = cursorPos_;
        undoStack_.back().anchorAfter = selectionAnchor_;
    }
}

bool TextField::isCursorInsideStringOrComment() const {
    return isInsideStringOrComment(sourceCode_, cursorPos_);
}

bool TextField::skipClosingBracket(char close) {
    if (!isCursorAtEnd() && sourceCode_[cursorPos_] == close) {
        ++cursorPos_;
        clearSelection();
        return true;
    }
    return false;
}

void TextField::insertBracket(char open, char close) {
    if (hasSelection()) {
        const std::size_t cursorBefore = cursorPos_;
        const std::size_t anchorBefore = selectionAnchor_;
        const std::size_t start = selectionStart();
        const std::size_t end = selectionEnd();
        std::string removed = sourceCode_.substr(start, end - start);
        std::string wrapped;
        wrapped.reserve(removed.size() + 2);
        wrapped.push_back(open);
        wrapped += removed;
        wrapped.push_back(close);
        sourceCode_.replace(start, end - start, wrapped);
        cursorPos_ = start + wrapped.size() - 1;
        selectionAnchor_ = start + 1;
        pushCommand(EditCommand{
            .pos = start,
            .removed = std::move(removed),
            .inserted = std::move(wrapped),
            .cursorBefore = cursorBefore,
            .anchorBefore = anchorBefore,
            .cursorAfter = cursorPos_,
            .anchorAfter = selectionAnchor_,
        });
        dirty_ = true;
        return;
    }

    std::string pair;
    pair.push_back(open);
    pair.push_back(close);
    insertText(pair);
    --cursorPos_;
    clearSelection();
    if (!undoStack_.empty()) {
        undoStack_.back().cursorAfter = cursorPos_;
        undoStack_.back().anchorAfter = selectionAnchor_;
    }
}

void TextField::deleteBracketPairIfEmpty() {
    if (hasSelection() || isCursorAtStart() || isCursorAtEnd()) {
        return;
    }
    const char open = sourceCode_[cursorPos_ - 1];
    const char close = sourceCode_[cursorPos_];
    const bool paired =
        (open == '(' && close == ')') || (open == '{' && close == '}') ||
        (open == '[' && close == ']') || (open == '"' && close == '"') ||
        (open == '\'' && close == '\'') || (open == '`' && close == '`');
    if (!paired) {
        return;
    }
    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    const std::size_t pos = cursorPos_ - 1;
    std::string removed = sourceCode_.substr(pos, 2);
    sourceCode_.erase(pos, 2);
    cursorPos_ = pos;
    clearSelection();
    pushCommand(EditCommand{
        .pos = pos,
        .removed = std::move(removed),
        .inserted = {},
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
}

void TextField::insertTypedText(std::string_view text) {
    if (text.empty()) {
        return;
    }
    if (text.size() == 1 && config_.autoCloseQuotes && isQuoteChar(text[0])) {
        insertQuote(text[0]);
        if (config_.enableCompletion && languageService_ != nullptr) {
            requestCompletion(false);
        } else {
            closeCompletion();
        }
        refreshSignatureHelp();
        return;
    }

    if (text.size() == 1 && config_.autoCloseBrackets && !isCursorInsideStringOrComment()) {
        const char ch = text[0];
        if (ch == ')' || ch == '}' || ch == ']') {
            if (skipClosingBracket(ch)) {
                closeCompletion();
                refreshSignatureHelp();
                return;
            }
        }
        if (ch == '(' || ch == '{' || ch == '[') {
            const char close = (ch == '(') ? ')' : (ch == '{') ? '}' : ']';
            insertBracket(ch, close);
            if (ch == '(' && config_.enableCompletion && languageService_ != nullptr) {
                requestCompletion(false);
            } else {
                closeCompletion();
            }
            refreshSignatureHelp();
            return;
        }
    }

    insertText(text);
    const bool isTriggerChar =
        text.size() == 1 &&
        (isWordChar(text[0]) || text[0] == '.' || text[0] == ':' || text[0] == '(');
    const bool keepTypeCompletion =
        text.size() == 1 && (text[0] == ' ' || text[0] == '\t') && isAutoCompletionContext();
    if ((isTriggerChar || keepTypeCompletion) && config_.enableCompletion &&
        languageService_ != nullptr) {
        requestCompletion(false);
    } else {
        closeCompletion();
    }
    refreshSignatureHelp();
}

void TextField::insertNewlineWithAutoEdit() {
    if (!config_.autoIndent) {
        insertText("\n");
        closeCompletion();
        return;
    }

    const std::size_t lineStart = lineStartOf(cursorPos_);
    const std::string_view lineBeforeCursor(sourceCode_.data() + lineStart, cursorPos_ - lineStart);
    const std::string indent(extractLeadingIndent(lineBeforeCursor));
    const std::string indentUnit = config_.indentUnit();

    if (config_.autoCloseBlocks && needsAutoEnd(lineBeforeCursor)) {
        const std::string inserted = "\n" + indent + indentUnit + "\n" + indent + "end";
        const std::size_t caretOffsetFromInsert = 1 + indent.size() + indentUnit.size();
        const std::size_t insertPos = hasSelection() ? selectionStart() : cursorPos_;
        insertText(inserted);
        cursorPos_ = insertPos + caretOffsetFromInsert;
        clearSelection();
        if (!undoStack_.empty()) {
            undoStack_.back().cursorAfter = cursorPos_;
            undoStack_.back().anchorAfter = selectionAnchor_;
        }
    } else if (isBlockOpeningLine(lineBeforeCursor)) {
        insertText("\n" + indent + indentUnit);
    } else {
        insertText("\n" + indent);
    }
    closeCompletion();
    refreshSignatureHelp();
}

void TextField::toggleLineComment() {
    const std::size_t startPos = hasSelection() ? selectionStart() : cursorPos_;
    const std::size_t endPos = hasSelection() ? selectionEnd() : cursorPos_;
    const std::size_t firstLineStart = lineStartOf(startPos);
    std::size_t lastLineStart = lineStartOf(endPos);
    if (hasSelection() && endPos > startPos && endPos > 0 && sourceCode_[endPos - 1] == '\n') {
        lastLineStart = lineStartOf(endPos - 1);
    }

    std::vector<std::size_t> lineStarts;
    std::size_t lineStart = firstLineStart;
    while (true) {
        lineStarts.push_back(lineStart);
        if (lineStart >= lastLineStart) {
            break;
        }
        const std::size_t lineEnd = lineEndOf(lineStart);
        if (lineEnd >= sourceCode_.size()) {
            break;
        }
        lineStart = lineEnd + 1;
    }

    bool allCommented = true;
    for (const std::size_t start : lineStarts) {
        const std::size_t end = lineEndOf(start);
        std::size_t i = start;
        while (i < end && (sourceCode_[i] == ' ' || sourceCode_[i] == '\t')) {
            ++i;
        }
        if (i + 1 >= end || sourceCode_[i] != '-' || sourceCode_[i + 1] != '-') {
            if (i < end) {
                allCommented = false;
                break;
            }
        }
    }

    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    const std::size_t replaceEnd = lineEndOf(lastLineStart);
    std::string removed = sourceCode_.substr(firstLineStart, replaceEnd - firstLineStart);
    std::string inserted;
    inserted.reserve(removed.size() + lineStarts.size() * 3);

    for (std::size_t i = 0; i < lineStarts.size(); ++i) {
        const std::size_t start = lineStarts[i];
        const std::size_t end = lineEndOf(start);
        std::string_view line(sourceCode_.data() + start, end - start);
        std::size_t indent = 0;
        while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) {
            ++indent;
        }
        inserted.append(line.substr(0, indent));
        if (allCommented) {
            std::size_t rest = indent;
            if (rest + 1 < line.size() && line[rest] == '-' && line[rest + 1] == '-') {
                rest += 2;
                if (rest < line.size() && line[rest] == ' ') {
                    ++rest;
                }
            }
            inserted.append(line.substr(rest));
        } else {
            if (indent < line.size()) {
                inserted += "-- ";
            }
            inserted.append(line.substr(indent));
        }
        if (i + 1 < lineStarts.size()) {
            inserted.push_back('\n');
        }
    }

    sourceCode_.replace(firstLineStart, replaceEnd - firstLineStart, inserted);
    const std::ptrdiff_t delta =
        static_cast<std::ptrdiff_t>(inserted.size()) - static_cast<std::ptrdiff_t>(removed.size());
    auto shiftPos = [&](std::size_t pos) {
        if (pos < firstLineStart) {
            return pos;
        }
        if (pos >= replaceEnd) {
            return static_cast<std::size_t>(static_cast<std::ptrdiff_t>(pos) + delta);
        }
        return firstLineStart + std::min(pos - firstLineStart, inserted.size());
    };
    cursorPos_ = shiftPos(cursorBefore);
    selectionAnchor_ = shiftPos(anchorBefore);
    pushCommand(EditCommand{
        .pos = firstLineStart,
        .removed = std::move(removed),
        .inserted = std::move(inserted),
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
    closeCompletion();
}

void TextField::refreshHoverInfo(std::size_t hoverOffset) {
    if (languageService_ == nullptr) {
        hoverText_.clear();
        hoverOffset_ = static_cast<std::size_t>(-1);
        return;
    }
    if (hoverOffset_ == hoverOffset) {
        return;
    }
    hoverOffset_ = hoverOffset;
    hoverText_.clear();

    std::size_t line = 0;
    std::size_t lineStart = 0;
    for (std::size_t i = 0; i < hoverOffset && i < sourceCode_.size(); ++i) {
        if (sourceCode_[i] == '\n') {
            ++line;
            lineStart = i + 1;
        }
    }
    const nlohmann::json request{
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "textDocument/hover"},
        {"params",
         {
             {"textDocument", {{"text", sourceCode_}}},
             {"position", {{"line", line}, {"character", hoverOffset - lineStart}}},
         }},
    };
    const nlohmann::json res =
        nlohmann::json::parse(languageService_->handleJsonRpc(request.dump()), nullptr, false);
    if (res.is_discarded() || !res.contains("result") || res["result"].is_null()) {
        return;
    }
    const nlohmann::json& result = res["result"];
    if (result.contains("contents") && result["contents"].is_object() &&
        result["contents"].contains("value") && result["contents"]["value"].is_string()) {
        hoverText_ = result["contents"]["value"].get<std::string>();
    }
}

void TextField::refreshSignatureHelp() {
    signatureOpen_ = false;
    signatureLabel_.clear();
    signatureActiveParameter_ = 0;
    if (languageService_ == nullptr || !focused_) {
        return;
    }

    std::size_t depth = 0;
    std::size_t i = cursorPos_;
    bool found = false;
    while (i > 0) {
        --i;
        const char ch = sourceCode_[i];
        if (ch == ')') {
            ++depth;
        } else if (ch == '(') {
            if (depth == 0) {
                found = true;
                break;
            }
            --depth;
        }
    }
    if (!found) {
        return;
    }

    const auto [line, col] = cursorLineCol();
    const nlohmann::json request{
        {"jsonrpc", "2.0"},
        {"id", 4},
        {"method", "textDocument/signatureHelp"},
        {"params",
         {
             {"textDocument", {{"text", sourceCode_}}},
             {"position", {{"line", line}, {"character", col}}},
         }},
    };
    const nlohmann::json res =
        nlohmann::json::parse(languageService_->handleJsonRpc(request.dump()), nullptr, false);
    if (res.is_discarded() || !res.contains("result") || res["result"].is_null()) {
        return;
    }
    const nlohmann::json& result = res["result"];
    if (!result.contains("signatures") || !result["signatures"].is_array() ||
        result["signatures"].empty()) {
        return;
    }
    const nlohmann::json& signature = result["signatures"][0];
    if (!signature.contains("label") || !signature["label"].is_string()) {
        return;
    }
    signatureLabel_ = signature["label"].get<std::string>();
    if (result.contains("activeParameter") && result["activeParameter"].is_number_integer()) {
        signatureActiveParameter_ = result["activeParameter"].get<int>();
    }
    signatureOpen_ = !signatureLabel_.empty();
}

void TextField::updateInfoPopup(
    const ImVec2& caretPos,
    float lineHeight,
    const ImVec2& textOrigin,
    bool mouseOverText) {
    const double now = ImGui::GetTime();
    const ImGuiIO& io = ImGui::GetIO();

    if (infoPopupEditAt_ < 0.0) {
        infoPopupEditAt_ = now;
    }
    if (infoPopupMouseIdleAt_ < 0.0) {
        infoPopupMouseIdleAt_ = now;
        infoPopupLastMouse_ = io.MousePos;
    }

    const float mouseDx = io.MousePos.x - infoPopupLastMouse_.x;
    const float mouseDy = io.MousePos.y - infoPopupLastMouse_.y;
    const bool mouseMoved =
        (mouseDx * mouseDx + mouseDy * mouseDy) >= (kInfoPopupMouseMovePx * kInfoPopupMouseMovePx);
    if (mouseMoved) {
        infoPopupLastMouse_ = io.MousePos;
        infoPopupMouseIdleAt_ = now;
    }

    if (cursorPos_ != infoPopupCaret_) {
        infoPopupCaret_ = cursorPos_;
        refreshSignatureHelp();
        noteInfoPopupEdit();
    }

    if (completion_.isOpen()) {
        hideInfoPopup();
        return;
    }

    if (infoPopupLocked_) {
        infoPopupPhase_ = InfoPopupPhase::Inspecting;
        infoPopupReleaseAt_ = -1.0;
        infoPopupVisible_ = !infoPopupText_.empty();
        return;
    }

    const bool editIdle = now - infoPopupEditAt_ >= kInfoPopupShowDelaySec;
    const bool mouseIdle = now - infoPopupMouseIdleAt_ >= kInfoPopupShowDelaySec;

    std::string candidateKey;
    std::string candidateText;
    ImVec2 candidateAnchor = caretPos;
    bool candidateAbove = false;
    bool hoverPending = false;
    std::size_t hoverOffset = 0;
    bool mouseInspecting = false;

    if (mouseOverText) {
        hoverOffset = posFromScreenPos(io.MousePos, textOrigin, lineHeight);
        const std::size_t hoverLineStart = lineStartOf(hoverOffset);
        std::size_t hoverLine = 0;
        for (std::size_t i = 0; i < hoverLineStart; ++i) {
            if (sourceCode_[i] == '\n') {
                ++hoverLine;
            }
        }
        const std::size_t hoverCol = hoverOffset - hoverLineStart;
        const float lineY = textOrigin.y + static_cast<float>(hoverLine) * lineHeight;
        candidateAnchor = ImVec2(io.MousePos.x, lineY + lineHeight);
        candidateAbove = false;

        if (const DiagnosticItem* hovered = diagnostics_.itemAt(hoverLine, hoverCol)) {
            candidateKey = "diag:" + std::to_string(hoverLine) + ":" +
                hovered->source + ":" + hovered->message;
            candidateText = "[";
            candidateText += hovered->source.empty() ? "diag" : hovered->source;
            candidateText += "] ";
            candidateText += hovered->message;
            mouseInspecting = true;
        } else if (languageService_ != nullptr) {
            std::size_t identStart = hoverOffset;
            std::size_t identEnd = hoverOffset;
            infoPopupIdentSpan(sourceCode_, hoverOffset, identStart, identEnd);
            if (identEnd > identStart) {
                hoverOffset = identStart;
                candidateKey = "hover:" + std::to_string(identStart) + ":" + std::to_string(identEnd);
                hoverPending = true;
                mouseInspecting = true;
            }
        }
    }

    if (mouseInspecting && !mouseIdle) {
        candidateKey.clear();
        candidateText.clear();
        hoverPending = false;
    }

    if (candidateKey.empty() && focused_ && editIdle && !mouseInspecting) {
        if (signatureOpen_ && !signatureLabel_.empty()) {
            candidateKey = "sig:" + std::to_string(cursorPos_) + ":" + signatureLabel_;
            candidateText = signatureLabel_;
            candidateText += "\narg ";
            candidateText += std::to_string(signatureActiveParameter_ + 1);
            candidateAnchor = caretPos;
            candidateAbove = true;
        }
    }

    if (candidateKey.empty()) {
        if (infoPopupVisible_ && infoPopupKey_.rfind("sig:", 0) != 0) {
            if (infoPopupReleaseAt_ < 0.0) {
                infoPopupReleaseAt_ = now + kInfoPopupHideGraceSec;
            }
            if (now < infoPopupReleaseAt_) {
                return;
            }
        }
        hideInfoPopup();
        return;
    }

    if (!editIdle && candidateKey.rfind("sig:", 0) == 0) {
        hideInfoPopup();
        return;
    }

    if (candidateKey != infoPopupKey_) {
        if (infoPopupVisible_) {
            hideInfoPopup();
        }
        infoPopupKey_ = candidateKey;
        infoPopupArmedAt_ = now;
        infoPopupPhase_ = InfoPopupPhase::Armed;
    }

    const bool hoverLike = candidateKey.rfind("sig:", 0) != 0;
    const bool ready = hoverLike ? mouseIdle : editIdle;
    if (!ready) {
        infoPopupPhase_ = InfoPopupPhase::Armed;
        return;
    }

    if (hoverPending) {
        refreshHoverInfo(hoverOffset);
        candidateText = hoverText_;
    }
    if (candidateText.empty() && hoverPending && focused_ && editIdle &&
        signatureOpen_ && !signatureLabel_.empty()) {
        candidateKey = "sig:" + std::to_string(cursorPos_) + ":" + signatureLabel_;
        candidateText = signatureLabel_;
        candidateText += "\narg ";
        candidateText += std::to_string(signatureActiveParameter_ + 1);
        candidateAnchor = caretPos;
        candidateAbove = true;
    }
    if (candidateText.empty()) {
        hideInfoPopup();
        return;
    }

    showInfoPopup(
        candidateKey,
        candidateText,
        candidateAnchor,
        candidateAbove,
        lineHeight,
        caretPos.y);
}

void TextField::hideInfoPopup() noexcept {
    infoPopupVisible_ = false;
    infoPopupLocked_ = false;
    infoPopupRectValid_ = false;
    infoPopupPhase_ = InfoPopupPhase::Hidden;
    infoPopupKey_.clear();
    infoPopupText_.clear();
    infoPopupBuffer_.clear();
    infoPopupArmedAt_ = -1.0;
    infoPopupReleaseAt_ = -1.0;
}

void TextField::noteInfoPopupEdit() noexcept {
    if (ImGui::GetCurrentContext() != nullptr) {
        infoPopupEditAt_ = ImGui::GetTime();
    }
    hideInfoPopup();
}

void TextField::showInfoPopup(
    const std::string& key,
    const std::string& text,
    const ImVec2& anchor,
    bool above,
    float lineHeight,
    float caretLineY) {
    infoPopupKey_ = key;
    infoPopupText_ = text;
    infoPopupBuffer_ = text;
    infoPopupAnchor_ = anchor;
    infoPopupAbove_ = above;
    infoPopupLineHeight_ = lineHeight;
    infoPopupCaretLineY_ = caretLineY;
    infoPopupVisible_ = true;
    infoPopupPhase_ = InfoPopupPhase::Visible;
    infoPopupReleaseAt_ = -1.0;
}

void TextField::renderInfoPopup() {
    infoPopupLocked_ = false;
    if (!infoPopupVisible_ || infoPopupBuffer_.empty()) {
        return;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float maxWidth = std::min(kInfoPopupMaxWidth, std::max(160.0f, io.DisplaySize.x * 0.7f));
    const float padX = 16.0f + style.FramePadding.x * 2.0f + style.ScrollbarSize;
    const float padY = 16.0f + style.FramePadding.y * 2.0f;
    const ImVec2 unwrapped = ImGui::CalcTextSize(infoPopupBuffer_.c_str(), nullptr, false, -1.0f);
    float width = unwrapped.x + padX;
    if (width > maxWidth) {
        width = maxWidth;
    }
    if (width < 80.0f) {
        width = 80.0f;
    }
    const float wrapWidth = std::max(64.0f, width - padX);
    const ImVec2 wrapped = ImGui::CalcTextSize(infoPopupBuffer_.c_str(), nullptr, false, wrapWidth);
    const float minHeight = ImGui::GetTextLineHeight() + padY;
    const float height = std::clamp(wrapped.y + padY, minHeight, kInfoPopupMaxHeight);

    ImVec2 pos = infoPopupAnchor_;
    if (infoPopupAbove_) {
        pos.y = infoPopupCaretLineY_ - height - 4.0f;
        if (pos.y < 8.0f) {
            pos.y = infoPopupCaretLineY_ + infoPopupLineHeight_ + 4.0f;
        }
    } else {
        pos.y += 4.0f;
        const float caretTop = infoPopupCaretLineY_;
        const float caretBottom = caretTop + infoPopupLineHeight_;
        const bool overlapsCaret = pos.y < caretBottom && pos.y + height > caretTop;
        if (overlapsCaret) {
            pos.y = caretBottom + 4.0f;
        }
    }
    pos.x = std::clamp(pos.x, 8.0f, std::max(8.0f, io.DisplaySize.x - width - 8.0f));
    pos.y = std::clamp(pos.y, 8.0f, std::max(8.0f, io.DisplaySize.y - height - 8.0f));

    constexpr ImGuiWindowFlags kPopupFlags =
        ImGuiWindowFlags_NoTitleBar |
        ImGuiWindowFlags_NoResize |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoSavedSettings;

    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme_.completionBackground);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme_.completionBackground);
    ImGui::PushStyleColor(ImGuiCol_Text, theme_.completionText);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.0f, 6.0f));
    if (ImGui::Begin("##InfoPopup", nullptr, kPopupFlags)) {
        const ImGuiInputTextFlags flags =
            ImGuiInputTextFlags_ReadOnly |
            ImGuiInputTextFlags_WordWrap |
            ImGuiInputTextFlags_NoUndoRedo;
        ImGui::InputTextMultiline(
            "##InfoPopupText",
            infoPopupBuffer_.data(),
            infoPopupBuffer_.size() + 1,
            ImVec2(-1.0f, -1.0f),
            flags);
        const ImGuiID itemId = ImGui::GetItemID();
        bool hasSelection = false;
        if (ImGuiInputTextState* state = ImGui::GetInputTextState(itemId)) {
            hasSelection = state->HasSelection();
        }
        const bool hovered = ImGui::IsWindowHovered(
            ImGuiHoveredFlags_AllowWhenBlockedByActiveItem |
            ImGuiHoveredFlags_ChildWindows);
        const bool selecting =
            hasSelection || (ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left));
        infoPopupLocked_ = hovered || selecting;
        if (infoPopupLocked_) {
            infoPopupPhase_ = InfoPopupPhase::Inspecting;
        } else if (infoPopupVisible_) {
            infoPopupPhase_ = InfoPopupPhase::Visible;
        }
        infoPopupRectMin_ = ImGui::GetWindowPos();
        infoPopupRectMax_ = ImVec2(
            infoPopupRectMin_.x + ImGui::GetWindowSize().x,
            infoPopupRectMin_.y + ImGui::GetWindowSize().y);
        infoPopupRectValid_ = true;
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(3);
}

void TextField::renderCompletionPopup(const ImVec2& caretPos, float lineHeight) const {
    if (!focused_ || !completion_.isOpen()) {
        return;
    }

    const auto& items = completion_.items();
    const std::size_t maxVisible = std::min<std::size_t>(items.size(), 12);
    const std::size_t selected = completion_.selectedIndex();
    const std::size_t startIdx = selected >= maxVisible ? (selected - maxVisible + 1) : 0;
    const std::size_t endIdx = std::min(startIdx + maxVisible, items.size());

    float maxTextWidth = 0.0f;
    for (std::size_t i = startIdx; i < endIdx; ++i) {
        const CompletionCandidate& item = items[i];
        const std::string row = std::string("> ") + item.label + "  [" +
            completionKindLabel(item.kind) + "]  " + item.detail;
        maxTextWidth = std::max(maxTextWidth, ImGui::CalcTextSize(row.c_str()).x);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float popupWidth = maxTextWidth + style.WindowPadding.x * 2.0f + 8.0f;
    const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
    const float popupHeight =
        static_cast<float>(std::max<std::size_t>(endIdx - startIdx, 1)) * rowHeight +
        style.WindowPadding.y * 2.0f;

    const ImGuiViewport* viewport = ImGui::GetWindowViewport();
    const ImVec2 viewMin = viewport->WorkPos;
    const ImVec2 viewMax = ImVec2(viewport->WorkPos.x + viewport->WorkSize.x, viewport->WorkPos.y + viewport->WorkSize.y);
    ImVec2 pos(caretPos.x, caretPos.y + lineHeight + 12.0f);
    if (pos.x + popupWidth > viewMax.x - 8.0f) {
        pos.x = std::max(viewMin.x + 8.0f, viewMax.x - popupWidth - 8.0f);
    }
    if (pos.y + popupHeight > viewMax.y - 8.0f) {
        pos.y = std::max(viewMin.y + 8.0f, viewMax.y - popupHeight - 8.0f);
    }

    constexpr ImGuiWindowFlags kPopupFlags =
        ImGuiWindowFlags_NoDecoration |
        ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoDocking |
        ImGuiWindowFlags_NoSavedSettings;

    ImGuiWindowClass windowClass;
    windowClass.ParentViewportId = viewport->ID;
    windowClass.ViewportFlagsOverrideSet =
        ImGuiViewportFlags_NoDecoration |
        ImGuiViewportFlags_NoTaskBarIcon |
        ImGuiViewportFlags_NoFocusOnAppearing;
    ImGui::SetNextWindowClass(&windowClass);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(ImVec2(std::max(popupWidth, 48.0f), std::max(popupHeight, rowHeight)), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme_.completionBackground);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, theme_.completionBackground);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 4.0f);

    if (ImGui::Begin("##CompletionPopup", nullptr, kPopupFlags)) {
        for (std::size_t i = startIdx; i < endIdx; ++i) {
            const bool isSelected = (i == selected);
            const CompletionCandidate& item = items[i];
            if (isSelected) {
                ImGui::PushStyleColor(ImGuiCol_Text, theme_.completionSelectedText);
                ImGui::Text(
                    "> %s  [%s]  %s",
                    item.label.c_str(),
                    completionKindLabel(item.kind),
                    item.detail.c_str());
                ImGui::PopStyleColor();
            } else {
                ImGui::PushStyleColor(ImGuiCol_Text, theme_.completionText);
                ImGui::Text(
                    "  %s  [%s]  %s",
                    item.label.c_str(),
                    completionKindLabel(item.kind),
                    item.detail.c_str());
                ImGui::PopStyleColor();
            }
        }
    }
    ImGui::End();

    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

void TextField::setSource(std::string source) {
    sourceCode_ = std::move(source);
    cursorPos_ = sourceCode_.size();
    clearSelection();
    undoStack_.clear();
    redoStack_.clear();
    dirty_ = false;
    highlightDirty_ = true;
    selectingByMouse_ = false;
    findDirty_ = true;
    closeCompletion();
    requestCaretFollow();
}

void TextField::pushCommand(EditCommand cmd) {
    undoStack_.push_back(std::move(cmd));
    redoStack_.clear();
    highlightDirty_ = true;
    findDirty_ = true;
    requestCaretFollow();
}

void TextField::applyUndo(const EditCommand& cmd) {
    sourceCode_.replace(cmd.pos, cmd.inserted.size(), cmd.removed);
    cursorPos_ = cmd.cursorBefore;
    selectionAnchor_ = cmd.anchorBefore;
    dirty_ = true;
    highlightDirty_ = true;
    findDirty_ = true;
    requestCaretFollow();
}

void TextField::applyRedo(const EditCommand& cmd) {
    sourceCode_.replace(cmd.pos, cmd.removed.size(), cmd.inserted);
    cursorPos_ = cmd.cursorAfter;
    selectionAnchor_ = cmd.anchorAfter;
    dirty_ = true;
    highlightDirty_ = true;
    findDirty_ = true;
    requestCaretFollow();
}

bool TextField::canUndo() const noexcept {
    return !undoStack_.empty();
}

bool TextField::canRedo() const noexcept {
    return !redoStack_.empty();
}

void TextField::undo() {
    if (!canUndo()) {
        return;
    }
    EditCommand cmd = std::move(undoStack_.back());
    undoStack_.pop_back();
    applyUndo(cmd);
    redoStack_.push_back(std::move(cmd));
    closeCompletion();
    noteInfoPopupEdit();
}

void TextField::redo() {
    if (!canRedo()) {
        return;
    }
    EditCommand cmd = std::move(redoStack_.back());
    redoStack_.pop_back();
    applyRedo(cmd);
    undoStack_.push_back(std::move(cmd));
    closeCompletion();
    noteInfoPopupEdit();
}

void TextField::setFontScale(float scale) noexcept {
    fontScale_ = std::clamp(scale, kMinFontScale, kMaxFontScale);
}

void TextField::zoomIn() noexcept {
    setFontScale(fontScale_ + kFontScaleStep);
}

void TextField::zoomOut() noexcept {
    setFontScale(fontScale_ - kFontScaleStep);
}

void TextField::resetZoom() noexcept {
    fontScale_ = 1.0f;
}

void TextField::insertText(std::string_view text) {
    if (text.empty()) {
        return;
    }
    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    std::size_t pos = cursorPos_;
    std::string removed;

    if (hasSelection()) {
        pos = selectionStart();
        const std::size_t end = selectionEnd();
        removed = sourceCode_.substr(pos, end - pos);
        sourceCode_.erase(pos, end - pos);
    }

    sourceCode_.insert(pos, text);
    cursorPos_ = pos + text.size();
    clearSelection();
    noteInfoPopupEdit();
    pushCommand(EditCommand{
        .pos = pos,
        .removed = std::move(removed),
        .inserted = std::string(text),
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
}

bool TextField::hasSelection() const noexcept {
    return selectionAnchor_ != cursorPos_;
}

std::size_t TextField::selectionStart() const noexcept {
    return std::min(selectionAnchor_, cursorPos_);
}

std::size_t TextField::selectionEnd() const noexcept {
    return std::max(selectionAnchor_, cursorPos_);
}

std::string_view TextField::selectedText() const noexcept {
    if (!hasSelection()) {
        return {};
    }
    const std::size_t start = selectionStart();
    const std::size_t end = selectionEnd();
    return std::string_view(sourceCode_).substr(start, end - start);
}

void TextField::selectAll() noexcept {
    selectionAnchor_ = 0;
    cursorPos_ = sourceCode_.size();
    requestCaretFollow();
}

void TextField::clearSelection() noexcept {
    selectionAnchor_ = cursorPos_;
}

void TextField::finishCursorMove(bool extendSelection) noexcept {
    if (!extendSelection) {
        clearSelection();
    }
    closeCompletion();
    requestCaretFollow();
    noteInfoPopupEdit();
}

void TextField::deleteSelection() {
    if (!hasSelection()) {
        return;
    }
    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    const std::size_t start = selectionStart();
    const std::size_t end = selectionEnd();
    std::string removed = sourceCode_.substr(start, end - start);
    sourceCode_.erase(start, end - start);
    cursorPos_ = start;
    clearSelection();
    noteInfoPopupEdit();
    pushCommand(EditCommand{
        .pos = start,
        .removed = std::move(removed),
        .inserted = {},
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
}

void TextField::copySelection() const {
    if (!hasSelection() || ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    const std::string text(selectedText());
    ImGui::SetClipboardText(text.c_str());
}

void TextField::cutSelection() {
    if (!hasSelection() || ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    copySelection();
    deleteSelection();
}

void TextField::pasteClipboard() {
    if (ImGui::GetCurrentContext() == nullptr) {
        return;
    }
    const char* raw = ImGui::GetClipboardText();
    if (raw == nullptr || raw[0] == '\0') {
        return;
    }
    insertText(normalizeLineEndings(raw));
}

std::size_t TextField::posFromScreenPos(
    const ImVec2& screenPos,
    const ImVec2& textOrigin,
    float lineHeight) const noexcept {
    if (sourceCode_.empty() || lineHeight <= 0.0f) {
        return 0;
    }

    const float localY = screenPos.y - textOrigin.y;
    const std::size_t targetLine =
        localY < 0.0f ? 0 : static_cast<std::size_t>(localY / lineHeight);

    std::size_t lineStart = 0;
    std::size_t lineEnd = lineEndOf(0);
    for (std::size_t line = 0; line < targetLine; ++line) {
        if (lineEnd >= sourceCode_.size()) {
            break;
        }
        lineStart = lineEnd + 1;
        lineEnd = lineEndOf(lineStart);
    }

    const float localX = screenPos.x - textOrigin.x;
    if (localX <= 0.0f) {
        return lineStart;
    }

    const char* lineBeginPtr = sourceCode_.data() + lineStart;
    float prevWidth = 0.0f;
    std::size_t pos = lineStart;
    while (pos < lineEnd) {
        const std::size_t next = nextUtf8Pos(sourceCode_, pos);
        const float nextWidth =
            ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + next).x;
        if (isPointBeforeCharMidpoint(localX, prevWidth, nextWidth)) {
            return pos;
        }
        prevWidth = nextWidth;
        pos = next;
    }

    return lineEnd;
}

std::size_t TextField::lineStartOf(std::size_t pos) const noexcept {
    if (pos == 0) {
        return 0;
    }
    const std::size_t found = sourceCode_.rfind('\n', pos - 1);
    return found == std::string::npos ? 0 : found + 1;
}

std::size_t TextField::lineEndOf(std::size_t pos) const noexcept {
    const std::size_t found = sourceCode_.find('\n', pos);
    return found == std::string::npos ? sourceCode_.size() : found;
}

bool TextField::isCursorInLine(std::size_t lineStart, std::size_t lineEnd) const noexcept {
    return cursorPos_ >= lineStart && cursorPos_ <= lineEnd;
}

bool TextField::isCursorAtStart() const noexcept {
    return cursorPos_ == 0;
}

bool TextField::isCursorAtEnd() const noexcept {
    return cursorPos_ >= sourceCode_.size();
}

bool TextField::isCaretVisible() const noexcept {
    if (!focused_) {
        return false;
    }
    return std::fmod(ImGui::GetTime(), 1.0) < 0.5;
}

void TextField::moveCursorLeft(bool extendSelection) {
    if (!extendSelection && hasSelection()) {
        cursorPos_ = selectionStart();
        clearSelection();
        return;
    }
    if (!isCursorAtStart()) {
        cursorPos_ = prevUtf8Pos(sourceCode_, cursorPos_);
    }
    finishCursorMove(extendSelection);
}

void TextField::moveCursorRight(bool extendSelection) {
    if (!extendSelection && hasSelection()) {
        cursorPos_ = selectionEnd();
        clearSelection();
        return;
    }
    if (!isCursorAtEnd()) {
        cursorPos_ = nextUtf8Pos(sourceCode_, cursorPos_);
    }
    finishCursorMove(extendSelection);
}

void TextField::moveCursorWordLeft(bool extendSelection) {
    while (!isCursorAtStart() && !isWordChar(sourceCode_[cursorPos_ - 1])) {
        --cursorPos_;
    }
    while (!isCursorAtStart() && isWordChar(sourceCode_[cursorPos_ - 1])) {
        --cursorPos_;
    }
    finishCursorMove(extendSelection);
}

void TextField::moveCursorWordRight(bool extendSelection) {
    while (!isCursorAtEnd() && isWordChar(sourceCode_[cursorPos_])) {
        ++cursorPos_;
    }
    while (!isCursorAtEnd() && !isWordChar(sourceCode_[cursorPos_])) {
        ++cursorPos_;
    }
    finishCursorMove(extendSelection);
}

void TextField::moveCursorLineStart(bool extendSelection) {
    cursorPos_ = lineStartOf(cursorPos_);
    finishCursorMove(extendSelection);
}

void TextField::moveCursorLineEnd(bool extendSelection) {
    cursorPos_ = lineEndOf(cursorPos_);
    finishCursorMove(extendSelection);
}

void TextField::moveCursorUp(bool extendSelection) {
    const std::size_t curStart = lineStartOf(cursorPos_);
    if (curStart == 0) {
        cursorPos_ = 0;
        finishCursorMove(extendSelection);
        return;
    }
    const std::size_t col = cursorPos_ - curStart;
    const std::size_t prevEnd = curStart - 1;
    const std::size_t prevStart = lineStartOf(prevEnd);
    cursorPos_ = snapUtf8Pos(sourceCode_, std::min(prevStart + col, prevEnd));
    finishCursorMove(extendSelection);
}

void TextField::moveCursorDown(bool extendSelection) {
    const std::size_t curStart = lineStartOf(cursorPos_);
    const std::size_t curEnd = lineEndOf(cursorPos_);
    if (curEnd >= sourceCode_.size()) {
        cursorPos_ = sourceCode_.size();
        finishCursorMove(extendSelection);
        return;
    }
    const std::size_t col = cursorPos_ - curStart;
    const std::size_t nextStart = curEnd + 1;
    const std::size_t nextEnd = lineEndOf(nextStart);
    cursorPos_ = snapUtf8Pos(sourceCode_, std::min(nextStart + col, nextEnd));
    finishCursorMove(extendSelection);
}

void TextField::backspace() {
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    if (isCursorAtStart()) {
        return;
    }
    if ((config_.autoCloseBrackets || config_.autoCloseQuotes) && !isCursorAtEnd()) {
        const std::size_t sizeBefore = sourceCode_.size();
        deleteBracketPairIfEmpty();
        if (sourceCode_.size() != sizeBefore) {
            return;
        }
    }
    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    const std::size_t pos = prevUtf8Pos(sourceCode_, cursorPos_);
    std::string removed = sourceCode_.substr(pos, cursorPos_ - pos);
    sourceCode_.erase(pos, cursorPos_ - pos);
    cursorPos_ = pos;
    clearSelection();
    noteInfoPopupEdit();
    pushCommand(EditCommand{
        .pos = pos,
        .removed = std::move(removed),
        .inserted = {},
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
}

void TextField::deleteChar() {
    if (hasSelection()) {
        deleteSelection();
        return;
    }
    if (isCursorAtEnd()) {
        return;
    }
    const std::size_t cursorBefore = cursorPos_;
    const std::size_t anchorBefore = selectionAnchor_;
    const std::size_t pos = cursorPos_;
    const std::size_t next = nextUtf8Pos(sourceCode_, pos);
    std::string removed = sourceCode_.substr(pos, next - pos);
    sourceCode_.erase(pos, next - pos);
    clearSelection();
    noteInfoPopupEdit();
    pushCommand(EditCommand{
        .pos = pos,
        .removed = std::move(removed),
        .inserted = {},
        .cursorBefore = cursorBefore,
        .anchorBefore = anchorBefore,
        .cursorAfter = cursorPos_,
        .anchorAfter = selectionAnchor_,
    });
    dirty_ = true;
}

bool TextField::handleKey(ImGuiKey key, bool shift, bool ctrl) {
    if (ctrl) {
        switch (key) {
        case ImGuiKey_A:
            selectAll();
            return true;
        case ImGuiKey_C:
            copySelection();
            return true;
        case ImGuiKey_X:
            cutSelection();
            return true;
        case ImGuiKey_V:
            pasteClipboard();
            return true;
        case ImGuiKey_S:
            if (onSave_) {
                onSave_();
            }
            return true;
        case ImGuiKey_Slash:
            toggleLineComment();
            return true;
        case ImGuiKey_Z:
            if (shift) {
                redo();
            } else {
                undo();
            }
            return true;
        case ImGuiKey_LeftArrow:
            moveCursorWordLeft(shift);
            return true;
        case ImGuiKey_RightArrow:
            moveCursorWordRight(shift);
            return true;
        case ImGuiKey_UpArrow:
            moveCursorUp(shift);
            return true;
        case ImGuiKey_DownArrow:
            moveCursorDown(shift);
            return true;
        case ImGuiKey_Home:
            cursorPos_ = 0;
            finishCursorMove(shift);
            return true;
        case ImGuiKey_End:
            cursorPos_ = sourceCode_.size();
            finishCursorMove(shift);
            return true;
        case ImGuiKey_Equal:
        case ImGuiKey_KeypadAdd:
            zoomIn();
            return true;
        case ImGuiKey_Minus:
        case ImGuiKey_KeypadSubtract:
            zoomOut();
            return true;
        case ImGuiKey_0:
        case ImGuiKey_Keypad0:
            resetZoom();
            return true;
        case ImGuiKey_Space:
            triggerCompletion();
            return true;
        case ImGuiKey_F:
            openFind(false);
            return true;
        case ImGuiKey_H:
            openFind(true);
            return true;
        default:
            return false;
        }
    }

    if (key == ImGuiKey_F3) {
        if (shift) {
            findPrevious();
        } else {
            findNext();
        }
        return true;
    }

    if (findOpen_ && key == ImGuiKey_Escape) {
        closeFind();
        return true;
    }

    if (completion_.isOpen()) {
        if (key == ImGuiKey_Escape) {
            closeCompletion();
            return true;
        }
        if (key == ImGuiKey_UpArrow) {
            completion_.selectPrev();
            return true;
        }
        if (key == ImGuiKey_DownArrow) {
            completion_.selectNext();
            return true;
        }
        if (key == ImGuiKey_Enter || key == ImGuiKey_KeypadEnter || key == ImGuiKey_Tab) {
            acceptCompletion();
            return true;
        }
    }

    switch (key) {
    case ImGuiKey_LeftArrow:
        moveCursorLeft(shift);
        return true;
    case ImGuiKey_RightArrow:
        moveCursorRight(shift);
        return true;
    case ImGuiKey_UpArrow:
        moveCursorUp(shift);
        return true;
    case ImGuiKey_DownArrow:
        moveCursorDown(shift);
        return true;
    case ImGuiKey_Home:
        moveCursorLineStart(shift);
        return true;
    case ImGuiKey_End:
        moveCursorLineEnd(shift);
        return true;
    case ImGuiKey_Backspace:
        backspace();
        refreshCompletionAfterEdit();
        return true;
    case ImGuiKey_Delete:
        deleteChar();
        refreshCompletionAfterEdit();
        return true;
    case ImGuiKey_Enter:
    case ImGuiKey_KeypadEnter:
        insertNewlineWithAutoEdit();
        return true;
    case ImGuiKey_Tab:
        insertText(config_.indentUnit());
        return true;
    default:
        break;
    }

    if (const auto ch = keyToChar(key, shift); ch.has_value()) {
        insertTypedText(std::string_view(&(*ch), 1));
        return true;
    }

    return false;
}

void TextField::receiveInput() {
    if (!focused_ || ImGui::GetCurrentContext() == nullptr) {
        return;
    }

    ImGuiIO& io = ImGui::GetIO();
    const bool shift = isShiftPressed(io);
    const bool ctrl = isCtrlPressed(io);

    if (ctrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_A, false)) {
            handleKey(ImGuiKey_A, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_C, false)) {
            handleKey(ImGuiKey_C, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_X, false)) {
            handleKey(ImGuiKey_X, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_V, true)) {
            handleKey(ImGuiKey_V, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_S, false)) {
            handleKey(ImGuiKey_S, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Z, true)) {
            handleKey(ImGuiKey_Z, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true)) {
            handleKey(ImGuiKey_LeftArrow, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, true)) {
            handleKey(ImGuiKey_RightArrow, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) {
            handleKey(ImGuiKey_UpArrow, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) {
            handleKey(ImGuiKey_DownArrow, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Home, true)) {
            handleKey(ImGuiKey_Home, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_End, true)) {
            handleKey(ImGuiKey_End, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Equal, true)) {
            handleKey(ImGuiKey_Equal, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_KeypadAdd, true)) {
            handleKey(ImGuiKey_KeypadAdd, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Minus, true)) {
            handleKey(ImGuiKey_Minus, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract, true)) {
            handleKey(ImGuiKey_KeypadSubtract, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_0, false)) {
            handleKey(ImGuiKey_0, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad0, false)) {
            handleKey(ImGuiKey_Keypad0, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) {
            handleKey(ImGuiKey_Space, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
            handleKey(ImGuiKey_F, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_H, false)) {
            handleKey(ImGuiKey_H, shift, true);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Slash, false)) {
            handleKey(ImGuiKey_Slash, shift, true);
        }
        return;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_F3, true)) {
        handleKey(ImGuiKey_F3, shift, false);
    }

    // Navigation and editing keys (with key repeat enabled).
    constexpr ImGuiKey kControlKeys[] = {
        ImGuiKey_LeftArrow,
        ImGuiKey_RightArrow,
        ImGuiKey_UpArrow,
        ImGuiKey_DownArrow,
        ImGuiKey_Home,
        ImGuiKey_End,
        ImGuiKey_Backspace,
        ImGuiKey_Delete,
        ImGuiKey_Enter,
        ImGuiKey_KeypadEnter,
        ImGuiKey_Tab,
        ImGuiKey_Escape,
    };
    for (const ImGuiKey key : kControlKeys) {
        if (ImGui::IsKeyPressed(key, true)) {
            handleKey(key, shift, false);
        }
    }

    // Printable characters: prefer InputQueueCharacters so JIS/IME input works cleanly.
    if (io.InputQueueCharacters.Size > 0) {
        for (int i = 0; i < io.InputQueueCharacters.Size; ++i) {
            const ImWchar wc = io.InputQueueCharacters[i];
            if (isInsertableCodepoint(wc)) {
                const std::string utf8 = utf8FromCodepoint(wc);
                insertTypedText(utf8);
            }
        }
    } else {
        for (const auto& entry : kKeyCharTable) {
            if (ImGui::IsKeyPressed(entry.key, true)) {
                handleKey(entry.key, shift, false);
            }
        }
    }
}

void TextField::renderFindBar() {
    if (!findOpen_) {
        return;
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_.gutterBackground);
    if (ImGui::BeginChild("##FindBar", ImVec2(0.0f, replaceOpen_ ? 64.0f : 36.0f), ImGuiChildFlags_None)) {
        char queryBuf[256];
        std::snprintf(queryBuf, sizeof(queryBuf), "%s", findQuery_.c_str());
        ImGui::SetNextItemWidth(220.0f);
        if (findFocus_) {
            ImGui::SetKeyboardFocusHere();
            findFocus_ = false;
        }
        if (ImGui::InputText("Find", queryBuf, sizeof(queryBuf))) {
            setFindQuery(queryBuf);
        }
        if (ImGui::IsItemFocused() && ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
            if (isShiftPressed(ImGui::GetIO())) {
                findPrevious();
            } else {
                findNext();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Next")) {
            findNext();
        }
        ImGui::SameLine();
        if (ImGui::Button("Prev")) {
            findPrevious();
        }
        ImGui::SameLine();
        bool caseSensitive = findCaseSensitive_;
        if (ImGui::Checkbox("Aa", &caseSensitive)) {
            setFindCaseSensitive(caseSensitive);
        }
        ImGui::SameLine();
        ImGui::Text("%zu", findMatchCount());
        ImGui::SameLine();
        if (ImGui::Button("X") || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            closeFind();
        }

        if (replaceOpen_) {
            char replaceBuf[256];
            std::snprintf(replaceBuf, sizeof(replaceBuf), "%s", replaceText_.c_str());
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::InputText("Replace", replaceBuf, sizeof(replaceBuf))) {
                replaceText_ = replaceBuf;
            }
            ImGui::SameLine();
            if (ImGui::Button("Replace")) {
                replaceCurrent();
            }
            ImGui::SameLine();
            if (ImGui::Button("All")) {
                replaceAll();
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
}

void TextField::render(const char* id, const ImVec2& size) {
    if (ImGui::GetCurrentContext() == nullptr) {
        return;
    }

    ImVec2 renderSize = size;
    if (renderSize.x <= 0.0f || renderSize.y <= 0.0f) {
        const ImVec2 avail = ImGui::GetContentRegionAvail();
        if (renderSize.x <= 0.0f) {
            renderSize.x = std::max(avail.x, 100.0f);
        }
        if (renderSize.y <= 0.0f) {
            renderSize.y = std::max(avail.y, 100.0f);
        }
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, theme_.background);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 4.0f);

    if (ImGui::BeginChild(id, renderSize, ImGuiChildFlags_Borders, ImGuiWindowFlags_None)) {
        renderFindBar();

        ImGuiWindowFlags editorFlags = ImGuiWindowFlags_HorizontalScrollbar;
        const ImGuiIO& io = ImGui::GetIO();
        if (isCtrlPressed(io) || isShiftPressed(io)) {
            editorFlags |= ImGuiWindowFlags_NoScrollWithMouse;
        }

        ImFont* font = font_ != nullptr ? font_ : ImGui::GetFont();
        float baseSize = ImGui::GetStyle().FontSizeBase;
        if (font_ != nullptr && font_->LegacySize > 0.0f) {
            baseSize = font_->LegacySize;
        }
        const ImGuiStyle& style = ImGui::GetStyle();
        const float dpiScale = std::max(style.FontScaleMain * style.FontScaleDpi, 0.01f);
        const float pixelSize = std::max(1.0f, std::round(baseSize * fontScale_ * dpiScale));

        const ImVec2 editorSize(0.0f, 0.0f);
        bool canvasDrawn = false;
        if (ImGui::BeginChild("##EditorCanvas", editorSize, ImGuiChildFlags_None, editorFlags)) {
            canvasDrawn = true;
            if (isZoomWheelTriggered(io)) {
                if (io.MouseWheel > 0.0f) {
                    zoomIn();
                } else {
                    zoomOut();
                }
            }

            ImGui::PushFont(font, pixelSize / dpiScale);

            if (findDirty_) {
                rebuildFindMatches();
            }

            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const ImVec2 contentSize = ImGui::GetContentRegionAvail();
            const float scrollX = ImGui::GetScrollX();
            const float scrollY = ImGui::GetScrollY();
            const ImVec2 visibleOrigin(origin.x + scrollX, origin.y + scrollY);
            const float lineHeight = std::max(1.0f, snapPixel(ImGui::GetTextLineHeight()));
            const float paddingX = 8.0f * fontScale_;
            const float paddingY = 6.0f * fontScale_;
            const float gutterPaddingLeft = 8.0f * fontScale_;
            const float gutterPaddingRight = 10.0f * fontScale_;
            const float gutterGap = 10.0f * fontScale_;

            const std::size_t lineCount = countLines(sourceCode_);
            const std::size_t maxDigits = std::max<std::size_t>(2, digitCount(lineCount));
            const std::string maxNumberSample(maxDigits, '9');
            const float maxNumberWidth = ImGui::CalcTextSize(maxNumberSample.c_str()).x;
            const float gutterWidth = gutterPaddingLeft + maxNumberWidth + gutterPaddingRight;
            const ImVec2 textOrigin = snapPixel(
                ImVec2(origin.x + gutterWidth + gutterGap, origin.y + paddingY));

            if (ImGui::IsWindowHovered() && io.MouseWheelH != 0.0f) {
                ImGui::SetScrollX(scrollX - io.MouseWheelH * lineHeight * 4.0f);
            }
            if (ImGui::IsWindowHovered() && isShiftPressed(io) && io.MouseWheel != 0.0f) {
                ImGui::SetScrollX(ImGui::GetScrollX() - io.MouseWheel * lineHeight * 4.0f);
            }

            if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
                panning_ = true;
            }
            if (panning_) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Middle)) {
                    ImGui::SetScrollX(ImGui::GetScrollX() - io.MouseDelta.x);
                    ImGui::SetScrollY(ImGui::GetScrollY() - io.MouseDelta.y);
                } else {
                    panning_ = false;
                }
            }

            const bool findWantsKeyboard = findOpen_ && ImGui::IsAnyItemActive();
            if (!findWantsKeyboard && isClickedInsideWindow()) {
                focused_ = true;
                ImGui::SetWindowFocus();
                cursorPos_ = posFromScreenPos(io.MousePos, textOrigin, lineHeight);
                finishCursorMove(isShiftPressed(io));
                selectingByMouse_ = true;
            } else if (isClickedOutsideWindow() && !findOpen_) {
                focused_ = false;
                selectingByMouse_ = false;
            }

            if (selectingByMouse_) {
                if (isLeftMouseHeld()) {
                    cursorPos_ = posFromScreenPos(io.MousePos, textOrigin, lineHeight);
                    requestCaretFollow();
                } else {
                    selectingByMouse_ = false;
                }
            }

            if (focused_ && !findWantsKeyboard) {
                if (infoPopupLocked_) {
                    const bool resumeEdit =
                        io.InputQueueCharacters.Size > 0 ||
                        ImGui::IsKeyPressed(ImGuiKey_Backspace, true) ||
                        ImGui::IsKeyPressed(ImGuiKey_Delete, true) ||
                        ImGui::IsKeyPressed(ImGuiKey_Enter, false) ||
                        ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false) ||
                        ImGui::IsKeyPressed(ImGuiKey_Tab, false) ||
                        (isCtrlPressed(io) && ImGui::IsKeyPressed(ImGuiKey_V, true));
                    if (resumeEdit) {
                        hideInfoPopup();
                        receiveInput();
                    }
                } else {
                    receiveInput();
                }
            }

            ImDrawList* drawList = ImGui::GetWindowDrawList();
            const float totalHeight =
                std::max(static_cast<float>(lineCount) * lineHeight + paddingY * 2.0f, contentSize.y);

            refreshHighlightIfNeeded();
            const auto& tokens = highlighter_.tokens();
            std::size_t tokenIndex = 0;

            const bool selecting = hasSelection();
            const std::size_t selStart = selectionStart();
            const std::size_t selEnd = selectionEnd();

            float maxLineWidth = contentSize.x;
            float y = textOrigin.y;
            std::size_t lineStart = 0;
            std::size_t lineNumber = 1;

            ImVec2 caretPos(textOrigin.x, y);
            float caretContentX = gutterWidth + gutterGap;
            float caretContentY = paddingY;

            const ImVec2 clipMin(visibleOrigin.x + gutterWidth, visibleOrigin.y);
            const ImVec2 clipMax(visibleOrigin.x + contentSize.x, visibleOrigin.y + contentSize.y);
            drawList->PushClipRect(clipMin, clipMax, true);

            while (true) {
                const std::size_t newlinePos = sourceCode_.find('\n', lineStart);
                const std::size_t lineEnd =
                    newlinePos == std::string::npos ? sourceCode_.size() : newlinePos;
                const std::size_t lineIndex = lineNumber - 1;
                const std::size_t lineLen = lineEnd - lineStart;

                const char* lineBeginPtr = sourceCode_.data() + lineStart;
                const char* lineEndPtr = sourceCode_.data() + lineEnd;
                const bool cursorOnLine = isCursorInLine(lineStart, lineEnd);

                if (cursorOnLine) {
                    drawList->AddRectFilled(
                        ImVec2(textOrigin.x, y),
                        ImVec2(origin.x + std::max(contentSize.x, maxLineWidth), y + lineHeight),
                        theme_.currentLine);
                }

                if (diagnostics_.hasErrorOnLine(lineIndex)) {
                    drawList->AddRectFilled(
                        ImVec2(textOrigin.x, y),
                        ImVec2(origin.x + std::max(contentSize.x, maxLineWidth), y + lineHeight),
                        theme_.errorLine);
                } else if (diagnostics_.hasWarningOnLine(lineIndex)) {
                    drawList->AddRectFilled(
                        ImVec2(textOrigin.x, y),
                        ImVec2(origin.x + std::max(contentSize.x, maxLineWidth), y + lineHeight),
                        theme_.warningLine);
                }

                if (!findQuery_.empty()) {
                    for (std::size_t i = 0; i < findMatches_.size(); ++i) {
                        const std::size_t matchStart = findMatches_[i];
                        const std::size_t matchEnd = matchStart + findQuery_.size();
                        if (!doesSelectionOverlapLine(matchStart, matchEnd, lineStart, lineEnd)) {
                            continue;
                        }
                        const std::size_t hlStart = std::max(matchStart, lineStart);
                        const std::size_t hlEnd = std::min(matchEnd, lineEnd);
                        const float x0 =
                            textOrigin.x +
                            ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + hlStart).x;
                        const float x1 =
                            textOrigin.x +
                            ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + hlEnd).x;
                        drawList->AddRectFilled(
                            ImVec2(x0, y),
                            ImVec2(x1, y + lineHeight),
                            i == currentFindMatch_ ? theme_.currentFindMatch : theme_.findMatch);
                    }
                }

                if (selecting && doesSelectionOverlapLine(selStart, selEnd, lineStart, lineEnd)) {
                    const std::size_t hlStart = std::max(selStart, lineStart);
                    const std::size_t hlEnd = std::min(selEnd, lineEnd);
                    const float x0 =
                        textOrigin.x +
                        ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + hlStart).x;
                    float x1 =
                        textOrigin.x +
                        ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + hlEnd).x;
                    if (selEnd > lineEnd) {
                        x1 += 6.0f;
                    }
                    drawList->AddRectFilled(
                        ImVec2(x0, y),
                        ImVec2(x1, y + lineHeight),
                        theme_.selection);
                }

                if (languageService_ == nullptr || tokens.empty()) {
                    drawList->AddText(snapPixel(ImVec2(textOrigin.x, y)), theme_.text, lineBeginPtr, lineEndPtr);
                } else {
                    while (tokenIndex < tokens.size() && tokens[tokenIndex].line < lineIndex) {
                        ++tokenIndex;
                    }
                    std::size_t drawnCol = 0;
                    while (tokenIndex < tokens.size() && tokens[tokenIndex].line == lineIndex) {
                        const SemanticToken& token = tokens[tokenIndex];
                        const std::size_t tokStart = std::min(token.column, lineLen);
                        const std::size_t tokEnd = std::min(token.column + token.length, lineLen);

                        if (tokStart > drawnCol) {
                            const char* segBegin = lineBeginPtr + drawnCol;
                            const char* segEnd = lineBeginPtr + tokStart;
                            const float segX =
                                textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, segBegin).x;
                            drawList->AddText(snapPixel(ImVec2(segX, y)), theme_.text, segBegin, segEnd);
                            drawnCol = tokStart;
                        }

                        if (tokEnd > drawnCol) {
                            const char* segBegin = lineBeginPtr + drawnCol;
                            const char* segEnd = lineBeginPtr + tokEnd;
                            const float segX =
                                textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, segBegin).x;
                            drawList->AddText(
                                snapPixel(ImVec2(segX, y)),
                                theme_.colorForTokenType(token.tokenType),
                                segBegin,
                                segEnd);
                            drawnCol = tokEnd;
                        }
                        ++tokenIndex;
                    }

                    if (drawnCol < lineLen) {
                        const char* segBegin = lineBeginPtr + drawnCol;
                        const float segX =
                            textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, segBegin).x;
                        drawList->AddText(snapPixel(ImVec2(segX, y)), theme_.text, segBegin, lineEndPtr);
                    }
                }

                for (const DiagnosticItem& diag : diagnostics_.items()) {
                    if (lineIndex < diag.startLine || lineIndex > diag.endLine) {
                        continue;
                    }
                    const std::size_t colStart =
                        (lineIndex == diag.startLine) ? std::min(diag.startChar, lineLen) : 0;
                    const std::size_t colEnd =
                        (lineIndex == diag.endLine)
                            ? std::min(std::max(diag.endChar, colStart + 1), lineLen)
                            : lineLen;
                    const float x0 =
                        textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, lineBeginPtr + colStart).x;
                    float x1 =
                        textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, lineBeginPtr + colEnd).x;
                    if (x1 <= x0) {
                        x1 = x0 + 6.0f * fontScale_;
                    }
                    const float baseY = y + lineHeight - 1.0f;
                    const float step = 4.0f * fontScale_;
                    const float amp = 2.0f * fontScale_;
                    const ImU32 color = Diagnostics::colorForSeverity(diag.severity);
                    for (float sx = x0; sx < x1; sx += step) {
                        const float sxMid = std::min(sx + step * 0.5f, x1);
                        const float sxEnd = std::min(sx + step, x1);
                        drawList->AddLine(ImVec2(sx, baseY), ImVec2(sxMid, baseY + amp), color, 1.0f);
                        drawList->AddLine(ImVec2(sxMid, baseY + amp), ImVec2(sxEnd, baseY), color, 1.0f);
                    }
                }

                const float lineWidth = ImGui::CalcTextSize(lineBeginPtr, lineEndPtr).x;
                maxLineWidth = std::max(maxLineWidth, gutterWidth + gutterGap + lineWidth + paddingX);

                if (cursorOnLine) {
                    const float caretOffsetX =
                        ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + cursorPos_).x;
                    caretPos = ImVec2(textOrigin.x + caretOffsetX, y);
                    caretContentX = gutterWidth + gutterGap + caretOffsetX;
                    caretContentY = paddingY + static_cast<float>(lineIndex) * lineHeight;
                }

                if (newlinePos == std::string::npos) {
                    break;
                }
                lineStart = newlinePos + 1;
                ++lineNumber;
                y += lineHeight;
            }

            if (isCaretVisible()) {
                const ImVec2 snappedCaret = snapPixel(caretPos);
                drawList->AddLine(
                    snappedCaret,
                    ImVec2(snappedCaret.x, snappedCaret.y + lineHeight),
                    theme_.caret,
                    1.5f);
            }

            drawList->PopClipRect();

            const float gutterScreenX = visibleOrigin.x;
            drawList->AddRectFilled(
                ImVec2(gutterScreenX, origin.y),
                ImVec2(gutterScreenX + gutterWidth, origin.y + totalHeight),
                theme_.gutterBackground);
            drawList->AddLine(
                ImVec2(gutterScreenX + gutterWidth, origin.y),
                ImVec2(gutterScreenX + gutterWidth, origin.y + totalHeight),
                theme_.gutterBorder,
                1.0f);

            lineStart = 0;
            lineNumber = 1;
            y = textOrigin.y;
            while (true) {
                const std::size_t newlinePos = sourceCode_.find('\n', lineStart);
                const std::size_t lineEnd =
                    newlinePos == std::string::npos ? sourceCode_.size() : newlinePos;
                const bool cursorOnLine = isCursorInLine(lineStart, lineEnd);
                const std::string lineNumText = std::to_string(lineNumber);
                const float numWidth = ImGui::CalcTextSize(lineNumText.c_str()).x;
                const float numX = gutterScreenX + gutterWidth - gutterPaddingRight - numWidth;
                drawList->AddText(
                    snapPixel(ImVec2(numX, y)),
                    cursorOnLine ? theme_.activeLineNumber : theme_.lineNumber,
                    lineNumText.c_str());
                if (newlinePos == std::string::npos) {
                    break;
                }
                lineStart = newlinePos + 1;
                ++lineNumber;
                y += lineHeight;
            }

            if (const auto brackets = findMatchingBrackets(sourceCode_, cursorPos_)) {
                auto drawBracket = [&](std::size_t pos) {
                    const std::size_t start = lineStartOf(pos);
                    const std::size_t end = std::min(pos + 1, sourceCode_.size());
                    std::size_t lineIndex = 0;
                    for (std::size_t i = 0; i < start; ++i) {
                        if (sourceCode_[i] == '\n') {
                            ++lineIndex;
                        }
                    }
                    const float yBracket = textOrigin.y + static_cast<float>(lineIndex) * lineHeight;
                    const char* lineBeginPtr = sourceCode_.data() + start;
                    const float x0 =
                        textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + pos).x;
                    const float x1 =
                        textOrigin.x + ImGui::CalcTextSize(lineBeginPtr, sourceCode_.data() + end).x;
                    drawList->AddRectFilled(
                        ImVec2(x0, yBracket),
                        ImVec2(std::max(x1, x0 + 4.0f), yBracket + lineHeight),
                        theme_.matchingBracket);
                };
                drawBracket(brackets->first);
                drawBracket(brackets->second);
            }

            const bool mouseOverText =
                ImGui::IsWindowHovered() && io.MousePos.x >= textOrigin.x;
            updateInfoPopup(caretPos, lineHeight, textOrigin, mouseOverText);

            if (followCaret_ && !panning_) {
                const float marginX = 12.0f * fontScale_;
                const float viewWidth = contentSize.x;
                const float viewHeight = contentSize.y;
                float nextScrollX = ImGui::GetScrollX();
                float nextScrollY = ImGui::GetScrollY();
                const float textVisibleLeft = nextScrollX + gutterWidth + marginX;
                const float textVisibleRight = nextScrollX + viewWidth - marginX;
                if (caretContentX < textVisibleLeft) {
                    nextScrollX = std::max(0.0f, caretContentX - gutterWidth - marginX);
                } else if (caretContentX > textVisibleRight) {
                    nextScrollX = caretContentX - viewWidth + marginX;
                }
                if (caretContentY < nextScrollY + marginX) {
                    nextScrollY = std::max(0.0f, caretContentY - marginX);
                } else if (caretContentY + lineHeight > nextScrollY + viewHeight - marginX) {
                    nextScrollY = caretContentY + lineHeight - viewHeight + marginX;
                }
                ImGui::SetScrollX(nextScrollX);
                ImGui::SetScrollY(std::max(0.0f, nextScrollY));
                followCaret_ = false;
            }

            ImGui::Dummy(ImVec2(maxLineWidth, totalHeight));
            completionCaretPos_ = caretPos;
            completionCaretLineHeight_ = lineHeight;
            renderInfoPopup();
            ImGui::PopFont();
        }
        ImGui::EndChild();
        if (canvasDrawn) {
            ImGui::PushFont(font, pixelSize / dpiScale);
            renderCompletionPopup(completionCaretPos_, completionCaretLineHeight_);
            ImGui::PopFont();
        }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

} // namespace intellilune
