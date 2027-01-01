#pragma once

#include <Editor/EditorPanel.hpp>

#include <cstdint>
#include <memory>
#include <functional>
#include <string>
#include <vector>

class Instance;
class Script;
class RuntimeFileSystem;
class Workspace;
struct ImFont;
struct ImGuiInputTextCallbackData;
using ImGuiID = unsigned int;

namespace intellilune {
class IntelliLune;
}

// A small dockable source/text editor used by the editor's auxiliary panels.
class CodeEditorPanel final : public EditorPanel {
public:
    CodeEditorPanel(std::shared_ptr<Instance> target, ImGuiID dockspaceId, ImFont* codeFont,
                    RuntimeFileSystem* runtimeFileSystem = nullptr,
                    Workspace* workspace = nullptr);
    ~CodeEditorPanel() override;

    void onRender() override;

    std::shared_ptr<Instance> target() const;
    bool isDirty() const;
    bool isFocused() const;
    bool wantsClose() const;
    void clearCloseRequest();
    void setDockspaceId(ImGuiID dockspaceId);
    void setOpen(bool open);
    const std::string& windowId() const;
    const std::string& targetPath() const;
    const std::string& targetClassName() const;
    bool captureTargetIdentity();
    bool rebindTarget(const std::shared_ptr<Instance>& target);
    void setRuntimeFileSystem(RuntimeFileSystem* runtimeFileSystem);
    void setWorkspace(Workspace* workspace);
    bool save();
    void setOnEmbeddedSourceChanged(
        std::function<bool(const std::shared_ptr<Script>&, const std::string&,
                           std::string&)> callback);
    const std::string& editorText() const;
    void reloadEmbeddedSource();
    void setAppearance(float fontSize, int indentSize, bool useSpaces);
    void setFontSizeChangedCallback(std::function<void(float)> callback);

    struct HighlightSpan {
        int begin = 0;
        int end = 0;
        unsigned int color = 0;
    };

private:
    std::weak_ptr<Instance> m_target;
    std::string m_targetPath;
    std::string m_targetClassName;
    std::string m_windowId;
    ImGuiID m_dockspaceId = 0;
    ImFont* m_codeFont = nullptr;
    float m_codeFontSize = 17.0f;
    int m_indentSize = 4;
    bool m_useSpaces = true;
    std::function<void(float)> m_fontSizeChangedCallback;
    RuntimeFileSystem* m_runtimeFileSystem = nullptr;
    Workspace* m_workspace = nullptr;
    std::uint64_t m_sceneTreeRevision = 0;
    bool m_sceneTreeApplied = false;
    bool m_fallbackDefinitionsApplied = false;
    mutable std::string m_text;
    std::string m_loadedText;
    std::vector<HighlightSpan> m_spans;
    std::vector<int> m_lineStarts;
    mutable bool m_dirty = false;
    bool m_closeRequested = false;
    bool m_confirmClose = false;
    double m_confirmCloseOpenedAt = 0.0;
    bool m_focused = false;
    bool m_loaded = false;
    bool m_highlightLuar = false; // ハイライトキャッシュ構築時のScriptExtension==Luar
    bool m_scriptEditorLuar = false;
    std::unique_ptr<intellilune::IntelliLune> m_scriptEditor;
    std::function<bool(const std::shared_ptr<Script>&, const std::string&,
                       std::string&)> m_onEmbeddedSourceChanged;

    static int resizeInputCallback(ImGuiInputTextCallbackData* data);
    void loadTarget();
    bool isScriptTarget() const;
    bool isLuarTarget() const;
    void ensureScriptEditor();
    void configureScriptEditor();
    void syncScriptSceneTree();
    void syncScriptBuffer() const;
    void applyScriptEditorSource(const std::string& source, bool clearDirty);
    void requestScriptEditorTextInput() const;
    void rebuildHighlightCache();
    void drawHighlightedText(struct ImGuiWindow* parent, unsigned int inputId,
                             float gutterWidth);
    void drawLegacyEditor();
    void drawScriptEditor();
    void drawCloseConfirmation();
};
