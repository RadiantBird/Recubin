#pragma once

#include "intellilune/Completion.hpp"
#include "intellilune/Diagnostics.hpp"
#include "intellilune/EditorConfig.hpp"
#include "intellilune/EditorTheme.hpp"
#include "intellilune/Highlighter.hpp"

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

class ILanguageService;

class TextField {
public:
    TextField() = default;
    explicit TextField(std::string initialSource);

    /// Sets a callback invoked when the user presses Ctrl+S while focused.
    void setSaveCallback(std::function<void()> callback);

    /// Sets the LSP-compatible language service used for highlighting and completion.
    /// Passing nullptr disables highlighting and completion.
    void setLanguageService(const ILanguageService* service);

    /// Applies editor options (auto-close, auto-indent, quotes, completion, zoom).
    void setConfig(const EditorConfig& config);
    [[nodiscard]] const EditorConfig& config() const noexcept { return config_; }

    /// Uses `font` for editor text. Pass nullptr to keep the current ImGui font.
    /// The host owns the font and must keep it alive while the editor renders.
    void setFont(ImFont* font) noexcept { font_ = font; }
    [[nodiscard]] ImFont* font() const noexcept { return font_; }

    void setTheme(const EditorTheme& theme) noexcept { theme_ = theme; }
    [[nodiscard]] const EditorTheme& theme() const noexcept { return theme_; }

    /// Reads keyboard and character input from the active ImGui context.
    void receiveInput();

    /// Handles a single key press (editing, navigation, shortcuts, or character via KeyMap).
    /// Returns true if the key was consumed.
    bool handleKey(ImGuiKey key, bool shift = false, bool ctrl = false);

    /// Inserts UTF-8 text at the current cursor position (replacing the active selection).
    void insertText(std::string_view text);

    /// Undoes the most recent edit command.
    void undo();

    /// Redoes the most recently undone edit command.
    void redo();

    /// Adjusts the editor font zoom scale (clamped to [0.5, 3.0]).
    void zoomIn() noexcept;
    void zoomOut() noexcept;
    void resetZoom() noexcept;
    void setFontScale(float scale) noexcept;
    [[nodiscard]] float fontScale() const noexcept { return fontScale_; }

    /// Requests completion candidates at the current cursor position.
    void triggerCompletion();
    [[nodiscard]] bool isCompletionOpen() const noexcept { return completion_.isOpen(); }
    [[nodiscard]] const Diagnostics& diagnostics() const noexcept { return diagnostics_; }

    /// Opens the find bar. When `withReplace` is true, also shows the replace field.
    void openFind(bool withReplace = false);
    void closeFind();
    [[nodiscard]] bool isFindOpen() const noexcept { return findOpen_; }
    void setFindQuery(std::string query);
    [[nodiscard]] const std::string& findQuery() const noexcept { return findQuery_; }
    void setReplaceText(std::string text) { replaceText_ = std::move(text); }
    void setFindCaseSensitive(bool enabled);
    [[nodiscard]] bool findCaseSensitive() const noexcept { return findCaseSensitive_; }
    void findNext();
    void findPrevious();
    void replaceCurrent();
    void replaceAll();
    [[nodiscard]] std::size_t findMatchCount() const noexcept { return findMatches_.size(); }

    /// Renders the custom text box filling the available region when size is (0, 0).
    void render(const char* id = "##TextField", const ImVec2& size = ImVec2(0.0f, 0.0f));

    void setSource(std::string source);
    [[nodiscard]] const std::string& getSource() const noexcept { return sourceCode_; }
    [[nodiscard]] bool isDirty() const noexcept { return dirty_; }
    void clearDirty() noexcept { dirty_ = false; }
    [[nodiscard]] std::size_t cursorPos() const noexcept { return cursorPos_; }

    [[nodiscard]] bool hasSelection() const noexcept;
    [[nodiscard]] bool canUndo() const noexcept;
    [[nodiscard]] bool canRedo() const noexcept;
    [[nodiscard]] std::size_t selectionStart() const noexcept;
    [[nodiscard]] std::size_t selectionEnd() const noexcept;
    [[nodiscard]] std::string_view selectedText() const noexcept;

private:
    struct EditCommand {
        std::size_t pos = 0;
        std::string removed;
        std::string inserted;
        std::size_t cursorBefore = 0;
        std::size_t anchorBefore = 0;
        std::size_t cursorAfter = 0;
        std::size_t anchorAfter = 0;
    };

    void pushCommand(EditCommand cmd);
    void applyUndo(const EditCommand& cmd);
    void applyRedo(const EditCommand& cmd);
    void refreshHighlightIfNeeded();

    void insertTypedText(std::string_view text);
    void insertQuote(char quote);
    void insertBracket(char open, char close);
    void insertNewlineWithAutoEdit();
    void acceptCompletion();
    void requestCompletion(bool manual);
    void refreshCompletionAfterEdit();
    void closeCompletion() noexcept;
    [[nodiscard]] bool isAutoCompletionContext() const noexcept;
    void renderCompletionPopup(const ImVec2& caretPos, float lineHeight) const;
    void updateInfoPopup(
        const ImVec2& caretPos,
        float lineHeight,
        const ImVec2& textOrigin,
        bool mouseOverText);
    void renderInfoPopup();
    void hideInfoPopup() noexcept;
    void noteInfoPopupEdit() noexcept;
    void showInfoPopup(
        const std::string& key,
        const std::string& text,
        const ImVec2& anchor,
        bool above,
        float lineHeight,
        float caretLineY);
    void renderFindBar();
    void toggleLineComment();
    void refreshSignatureHelp();
    void refreshHoverInfo(std::size_t hoverOffset);
    [[nodiscard]] bool isCursorInsideStringOrComment() const;
    [[nodiscard]] bool skipClosingBracket(char close);
    void deleteBracketPairIfEmpty();
    void rebuildFindMatches();
    void selectFindMatch(std::size_t index);
    void requestCaretFollow() noexcept { followCaret_ = true; }

    void selectAll() noexcept;
    void clearSelection() noexcept;
    void finishCursorMove(bool extendSelection) noexcept;
    void deleteSelection();
    void copySelection() const;
    void cutSelection();
    void pasteClipboard();

    void moveCursorLeft(bool extendSelection = false);
    void moveCursorRight(bool extendSelection = false);
    void moveCursorWordLeft(bool extendSelection = false);
    void moveCursorWordRight(bool extendSelection = false);
    void moveCursorUp(bool extendSelection = false);
    void moveCursorDown(bool extendSelection = false);
    void moveCursorLineStart(bool extendSelection = false);
    void moveCursorLineEnd(bool extendSelection = false);
    void backspace();
    void deleteChar();

    [[nodiscard]] std::size_t posFromScreenPos(
        const ImVec2& screenPos,
        const ImVec2& textOrigin,
        float lineHeight) const noexcept;
    [[nodiscard]] std::size_t lineStartOf(std::size_t pos) const noexcept;
    [[nodiscard]] std::size_t lineEndOf(std::size_t pos) const noexcept;
    [[nodiscard]] std::pair<std::size_t, std::size_t> cursorLineCol() const noexcept;

    [[nodiscard]] bool isCursorInLine(std::size_t lineStart, std::size_t lineEnd) const noexcept;
    [[nodiscard]] bool isCursorAtStart() const noexcept;
    [[nodiscard]] bool isCursorAtEnd() const noexcept;
    [[nodiscard]] bool isCaretVisible() const noexcept;

    std::string sourceCode_;
    std::size_t cursorPos_ = 0;
    std::size_t selectionAnchor_ = 0;
    std::vector<EditCommand> undoStack_;
    std::vector<EditCommand> redoStack_;
    const ILanguageService* languageService_ = nullptr;
    EditorConfig config_;
    EditorTheme theme_;
    ImFont* font_ = nullptr;
    Highlighter highlighter_;
    Completion completion_;
    bool completionManual_ = false;
    Diagnostics diagnostics_;
    std::string hoverText_;
    std::size_t hoverOffset_ = static_cast<std::size_t>(-1);
    std::string signatureLabel_;
    int signatureActiveParameter_ = 0;
    bool signatureOpen_ = false;
    enum class InfoPopupPhase {
        Hidden,
        Armed,
        Visible,
        Inspecting,
    };

    std::string infoPopupKey_;
    std::string infoPopupText_;
    std::string infoPopupBuffer_;
    ImVec2 infoPopupAnchor_{0.0f, 0.0f};
    ImVec2 infoPopupRectMin_{0.0f, 0.0f};
    ImVec2 infoPopupRectMax_{0.0f, 0.0f};
    ImVec2 infoPopupLastMouse_{0.0f, 0.0f};
    bool infoPopupAbove_ = false;
    bool infoPopupVisible_ = false;
    bool infoPopupLocked_ = false;
    bool infoPopupRectValid_ = false;
    InfoPopupPhase infoPopupPhase_ = InfoPopupPhase::Hidden;
    double infoPopupArmedAt_ = -1.0;
    double infoPopupReleaseAt_ = -1.0;
    double infoPopupEditAt_ = -1.0;
    double infoPopupMouseIdleAt_ = -1.0;
    ImVec2 completionCaretPos_{0.0f, 0.0f};
    float completionCaretLineHeight_ = 16.0f;
    float infoPopupLineHeight_ = 16.0f;
    float infoPopupCaretLineY_ = 0.0f;
    std::size_t infoPopupCaret_ = static_cast<std::size_t>(-1);
    float fontScale_ = 1.0f;
    bool dirty_ = false;
    bool highlightDirty_ = true;
    bool focused_ = false;
    bool selectingByMouse_ = false;
    bool followCaret_ = true;
    bool panning_ = false;
    bool findOpen_ = false;
    bool replaceOpen_ = false;
    bool findFocus_ = false;
    bool findCaseSensitive_ = false;
    bool findDirty_ = true;
    std::string findQuery_;
    std::string replaceText_;
    std::vector<std::size_t> findMatches_;
    std::size_t currentFindMatch_ = 0;
    std::function<void()> onSave_;
};

} // namespace intellilune
