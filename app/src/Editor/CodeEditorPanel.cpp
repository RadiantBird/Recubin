#include <Editor/CodeEditorPanel.hpp>

#include <Core/FileLoader.hpp>
#include <Core/LuauEngine.hpp>
#include <Core/PropertyRegistry.hpp>
#include <Editor/Localization.hpp>
#include <Editor/RecubinLuauDefinitions.hpp>
#include <Editor/UiHelpers.hpp>
#include <Instances/Instance.hpp>
#include <Instances/Script.hpp>
#include <Instances/Workspace.hpp>
#include <Instances/Process.hpp>
#include <Instances/TextFile.hpp>
#include <Util/AssetPath.hpp>
#include <Util/AssetGuard.hpp>
#include <Util/Logger.hpp>
#include <Util/RuntimeFileSystem.hpp>
#include <Util/Platform.hpp>
#include <Util/IPlatform.hpp>
#include <include/imgui/imgui.h>
#include <include/imgui/imgui_internal.h>
#include <intellilune/IntelliLune.hpp>
#include <intellilune/LanguageService.hpp>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <filesystem>
#include <iostream>
#include <string_view>

namespace {
enum class LexState { Normal, BlockComment, LongString };

// Keep the text overlay aligned with the padding used by InputTextMultiline.
// The overlay is drawn after the temporary ImGui style push is popped, so it
// must not derive its origin from the current global FramePadding.
constexpr float CODE_EDITOR_GUTTER_WIDTH = 48.0f;
constexpr float CODE_EDITOR_FRAME_LEFT_PADDING = 8.0f;
constexpr float CODE_EDITOR_FRAME_TOP_PADDING = 6.0f;
constexpr float CODE_EDITOR_DEFAULT_FONT_SIZE = 17.0f;
constexpr float CODE_EDITOR_MIN_FONT_SIZE = 10.0f;
constexpr float CODE_EDITOR_MAX_FONT_SIZE = 34.0f;
constexpr float CODE_EDITOR_FONT_SIZE_STEP = 1.0f;

ImVec4 colorForToken(int kind) {
    switch (kind) {
    case 1: return ImVec4(0.40f, 0.72f, 1.00f, 1.0f); // keyword
    case 2: return ImVec4(0.98f, 0.76f, 0.38f, 1.0f); // number
    case 3: return ImVec4(0.73f, 0.92f, 0.56f, 1.0f); // string
    case 4: return ImVec4(0.42f, 0.67f, 0.54f, 1.0f); // comment
    case 5: return ImVec4(0.74f, 0.57f, 0.96f, 1.0f); // type
    case 6: return ImVec4(0.82f, 0.86f, 0.92f, 1.0f); // operator
    case 7: return ImVec4(0.54f, 0.86f, 0.88f, 1.0f); // literal
    default: return ImVec4(0.82f, 0.84f, 0.88f, 1.0f);
    }
}

bool isIdentifierStart(unsigned char c) { return std::isalpha(c) || c == '_'; }
bool isIdentifierChar(unsigned char c) { return std::isalnum(c) || c == '_'; }

bool isKeyword(std::string_view word) {
    static constexpr std::string_view words[] = {
        "and", "break", "do", "else", "elseif", "end", "false", "for", "function",
        "if", "in", "local", "nil", "not", "or", "repeat", "return", "then", "true",
        "until", "while", "continue", "export", "global", "type"
    };
    return std::find(std::begin(words), std::end(words), word) != std::end(words);
}

// Luar専用の予約語・文脈キーワード(正は luar-rs/src/lexer.rs と luar.tmLanguage.json)
bool isLuarKeyword(std::string_view word) {
    static constexpr std::string_view words[] = {
        "class", "is", "public", "private", "static", "abstract", "override", "final",
        "super", "operator", "import", "declare", "self", "goto", "friend",
        "const", "using", "template"
    };
    return std::find(std::begin(words), std::end(words), word) != std::end(words);
}

bool isLiteral(std::string_view word) {
    return word == "true" || word == "false" || word == "nil";
}

bool isTypeName(std::string_view word) {
    static constexpr std::string_view words[] = {
        "any", "boolean", "number", "string", "thread", "table", "userdata", "vector",
        "Cube", "Vector2", "Vector3", "CFrame", "Color4", "Instance", "Model", "Part"
    };
    return std::find(std::begin(words), std::end(words), word) != std::end(words);
}

void addSpan(std::vector<CodeEditorPanel::HighlightSpan>& spans, int begin, int end,
             ImU32 color) {
    if (end > begin) spans.push_back({begin, end, color});
}

bool isLuauIdentifier(std::string_view name) {
    if (name.empty()) return false;
    if (!isIdentifierStart(static_cast<unsigned char>(name.front()))) return false;
    for (const char ch : name) {
        if (!isIdentifierChar(static_cast<unsigned char>(ch))) return false;
    }
    return true;
}

bool isDeclaredInstanceClass(std::string_view className) {
    if (className == "Instance" || className == "LocalScript" ||
        className == "ModuleScript") {
        return true;
    }
    for (const std::string_view registered : PropertyRegistry::registeredClassNames()) {
        if (registered == className) return true;
    }
    for (const std::string_view dispatched : LuauEngine::dispatchClassNames()) {
        if (dispatched == className) return true;
    }
    return false;
}

void appendSceneChildren(Instance* instance, intellilune::SceneNode& node,
                         std::uint64_t& revision) {
    if (!instance) return;
    revision += instance->getChildrenRevision();
    for (const auto& [name, child] : instance->getChildren()) {
        if (!child) {
            RCBN_ERROR("CodeEditorPanel: workspace child pointer is null under "
                       << instance->getFullPath() << " (name=" << name << ")");
            continue;
        }
        intellilune::SceneNode childNode;
        childNode.name = child->Name;
        const std::string className = child->getClassName();
        if (isLuauIdentifier(className) && isDeclaredInstanceClass(className)) {
            childNode.typeName = className;
        } else {
            childNode.typeName = "Instance";
        }
        appendSceneChildren(child.get(), childNode, revision);
        node.children.push_back(std::move(childNode));
    }
}
}

CodeEditorPanel::CodeEditorPanel(std::shared_ptr<Instance> target, ImGuiID dockspaceId,
                                 ImFont* codeFont, RuntimeFileSystem* runtimeFileSystem,
                                 Workspace* workspace)
    : EditorPanel("Code Editor"), m_target(std::move(target)), m_dockspaceId(dockspaceId),
      m_codeFont(codeFont),
      m_codeFontSize(codeFont != nullptr && codeFont->LegacySize > 0.0f
                         ? codeFont->LegacySize : CODE_EDITOR_DEFAULT_FONT_SIZE),
      m_runtimeFileSystem(runtimeFileSystem),
      m_workspace(workspace) {
    auto instance = m_target.lock();
    title = instance ? instance->Name : "Code Editor";
    isOpen = instance != nullptr;
    captureTargetIdentity();
    m_windowId = "###CodeEditor_" +
        std::to_string(reinterpret_cast<std::uintptr_t>(this));
    loadTarget();
}

CodeEditorPanel::~CodeEditorPanel() = default;

std::shared_ptr<Instance> CodeEditorPanel::target() const { return m_target.lock(); }
bool CodeEditorPanel::isDirty() const {
    syncScriptBuffer();
    return m_dirty;
}
bool CodeEditorPanel::isFocused() const { return m_focused; }
bool CodeEditorPanel::wantsClose() const { return m_closeRequested; }
void CodeEditorPanel::clearCloseRequest() { m_closeRequested = false; }
void CodeEditorPanel::setDockspaceId(ImGuiID dockspaceId) { m_dockspaceId = dockspaceId; }
void CodeEditorPanel::setOpen(bool open) { isOpen = open; }
const std::string& CodeEditorPanel::windowId() const { return m_windowId; }
const std::string& CodeEditorPanel::targetPath() const { return m_targetPath; }
const std::string& CodeEditorPanel::targetClassName() const { return m_targetClassName; }
const std::string& CodeEditorPanel::editorText() const {
    syncScriptBuffer();
    return m_text;
}

bool CodeEditorPanel::captureTargetIdentity() {
    auto instance = m_target.lock();
    if (!instance) return false;
    m_targetPath = instance->getFullPath();
    m_targetClassName = instance->getClassName();
    return true;
}

bool CodeEditorPanel::rebindTarget(const std::shared_ptr<Instance>& target) {
    if (!target || target->getFullPath() != m_targetPath ||
        target->getClassName() != m_targetClassName) {
        return false;
    }

    m_target = target;
    title = target->Name;
    return true;
}

void CodeEditorPanel::setRuntimeFileSystem(RuntimeFileSystem* runtimeFileSystem) {
    m_runtimeFileSystem = runtimeFileSystem;
}

void CodeEditorPanel::setWorkspace(Workspace* workspace) {
    m_workspace = workspace;
    m_sceneTreeApplied = false;
    m_fallbackDefinitionsApplied = false;
    syncScriptSceneTree();
}

void CodeEditorPanel::setOnEmbeddedSourceChanged(
    std::function<bool(const std::shared_ptr<Script>&, const std::string&,
                       std::string&)> callback) {
    m_onEmbeddedSourceChanged = std::move(callback);
}

void CodeEditorPanel::setAppearance(float fontSize, int indentSize, bool useSpaces) {
    if (!std::isfinite(fontSize)) {
        RCBN_WARN("CodeEditorPanel: ignored non-finite font size " << fontSize);
    }
    else {
        m_codeFontSize = std::clamp(fontSize, CODE_EDITOR_MIN_FONT_SIZE, CODE_EDITOR_MAX_FONT_SIZE);
    }
    if (indentSize < 1 || indentSize > 16) {
        RCBN_WARN("CodeEditorPanel: ignored out-of-range indent size " << indentSize);
    }
    else {
        m_indentSize = indentSize;
    }
    m_useSpaces = useSpaces;
    if (m_scriptEditor) {
        configureScriptEditor();
    }
}

void CodeEditorPanel::setFontSizeChangedCallback(std::function<void(float)> callback) {
    m_fontSizeChangedCallback = std::move(callback);
}

bool CodeEditorPanel::isScriptTarget() const {
    return std::dynamic_pointer_cast<Script>(m_target.lock()) != nullptr;
}

void CodeEditorPanel::ensureScriptEditor() {
    if (m_scriptEditor) return;
    m_scriptEditor = std::make_unique<intellilune::IntelliLune>(m_text);
    configureScriptEditor();
}

void CodeEditorPanel::configureScriptEditor() {
    if (!m_scriptEditor) return;

    intellilune::EditorConfig config = m_scriptEditor->config();
    config.enableCompletion = !isLuarTarget();
    config.indentSize = static_cast<std::size_t>(m_indentSize);
    config.useSpaces = m_useSpaces;
    config.fontScale = m_codeFontSize / CODE_EDITOR_DEFAULT_FONT_SIZE;
    m_scriptEditor->setConfig(config);
    m_scriptEditor->setFont(m_codeFont);
    m_scriptEditor->textField().setSaveCallback([this]() { (void)save(); });
    m_scriptEditorLuar = isLuarTarget();

    if (m_scriptEditorLuar) {
        // Luar is not Luau; keep the buffer editable without Luau diagnostics.
        m_scriptEditor->textField().setLanguageService(nullptr);
        m_scriptEditor->clearSceneTree();
        m_scriptEditor->clearCurrentScriptPath();
        m_sceneTreeApplied = false;
        m_fallbackDefinitionsApplied = false;
        return;
    }

    m_scriptEditor->setLanguageService(nullptr);
    m_scriptEditor->setBuiltinGlobalsEnabled(true);
    m_scriptEditor->removeDefinition("@recubin/stub");
    m_sceneTreeApplied = false;
    m_fallbackDefinitionsApplied = false;
    syncScriptSceneTree();
}

void CodeEditorPanel::syncScriptSceneTree() {
    if (!m_scriptEditor || m_scriptEditorLuar) return;

    auto syncCurrentScriptPath = [this]() {
        auto script = std::dynamic_pointer_cast<Script>(m_target.lock());
        if (!script) {
            RCBN_ERROR("CodeEditorPanel: scene tree sync requires a Script target");
            m_scriptEditor->clearCurrentScriptPath();
            return;
        }
        m_scriptEditor->setCurrentScriptPath(script->getWorkspaceRelativePath());
    };

    if (!m_workspace) {
        if (m_sceneTreeApplied) {
            m_scriptEditor->clearSceneTree();
            m_sceneTreeApplied = false;
        }
        m_scriptEditor->clearCurrentScriptPath();
        if (!m_fallbackDefinitionsApplied) {
            m_scriptEditor->setDefinition("@recubin/api", buildRecubinLuauDefinitions(true));
            m_fallbackDefinitionsApplied = true;
        }
        m_sceneTreeRevision = 0;
        return;
    }

    std::uint64_t revision = 0;
    intellilune::SceneNode root;
    root.name = "workspace";
    root.typeName = "Workspace";
    appendSceneChildren(m_workspace, root, revision);
    if (m_sceneTreeApplied && revision == m_sceneTreeRevision) {
        syncCurrentScriptPath();
        return;
    }

    m_scriptEditor->setDefinition("@recubin/api", buildRecubinLuauDefinitions(false));
    m_scriptEditor->setSceneTree(std::move(root));
    syncCurrentScriptPath();
    m_sceneTreeRevision = revision;
    m_sceneTreeApplied = true;
    m_fallbackDefinitionsApplied = false;
}

void CodeEditorPanel::syncScriptBuffer() const {
    if (!m_scriptEditor) return;
    m_text = m_scriptEditor->source();
    m_dirty = m_text != m_loadedText;
}

void CodeEditorPanel::applyScriptEditorSource(const std::string& source, bool clearDirty) {
    m_text = source;
    if (!m_scriptEditor) {
        ensureScriptEditor();
    } else {
        m_scriptEditor->setSource(source);
    }
    if (clearDirty && m_scriptEditor) {
        m_scriptEditor->clearDirty();
    }
}

void CodeEditorPanel::requestScriptEditorTextInput() const {
    if (!m_focused || GImGui == nullptr) return;

    ImGuiContext& context = *GImGui;
    ImGuiViewport* viewport = ImGui::GetWindowViewport();
    context.PlatformImeData.WantVisible = true;
    context.PlatformImeData.WantTextInput = true;
    context.PlatformImeData.InputPos = ImGui::GetCursorScreenPos();
    context.PlatformImeData.InputLineHeight = ImGui::GetTextLineHeight();
    if (viewport != nullptr) {
        context.PlatformImeData.ViewportId = viewport->ID;
    }
    ImGui::SetNextFrameWantCaptureKeyboard(true);
}

void CodeEditorPanel::reloadEmbeddedSource() {
    auto script = std::dynamic_pointer_cast<Script>(m_target.lock());
    if (!script || !script->IsEmbedded) return;
    m_loadedText = script->Source;
    m_dirty = false;
    if (isScriptTarget()) {
        applyScriptEditorSource(script->Source, true);
        return;
    }
    m_text = script->Source;
    rebuildHighlightCache();
}

void CodeEditorPanel::loadTarget() {
    auto instance = m_target.lock();
    if (!instance) return;

    if (auto script = std::dynamic_pointer_cast<Script>(instance)) {
        m_text = script->Source;
    } else if (auto process = std::dynamic_pointer_cast<Process>(instance)) {
        if (process->Path.empty()) {
            m_text.clear();
        } else {
            const auto path = AssetPath::resolveAgainst(
                process->Path, AssetPath::sceneAssetBaseDirectory());
            m_text = FileLoader::readText(AssetPath::toStored(path));
            if (m_text.empty() && !std::filesystem::is_regular_file(path)) {
                RCBN_ERROR("CodeEditorPanel: failed to read Process source "
                           << process->getFullPath() << " (path=" << process->Path << ")");
            }
        }
    } else if (auto textFile = std::dynamic_pointer_cast<TextFile>(instance)) {
        if (m_runtimeFileSystem != nullptr) {
            const RuntimeFileResult result = m_runtimeFileSystem->readTextFile(textFile->Path, textFile->StorageId);
            if (result.success) {
                m_text = result.value;
            } else {
                RCBN_ERROR("CodeEditorPanel: failed to read TextFile " << textFile->getFullPath()
                           << " (path=" << textFile->Path << "): " << result.error);
            }
        } else {
            m_text = textFile->Path.empty() ? std::string{} : FileLoader::readText(textFile->Path);
        }
    } else {
        std::cerr << "[CodeEditorPanel] Unsupported editor target: " << instance->Name << '\n';
        isOpen = false;
        return;
    }

    m_loadedText = m_text;
    m_loaded = true;
    m_dirty = false;
    if (std::dynamic_pointer_cast<Script>(instance)) {
        applyScriptEditorSource(m_text, true);
        return;
    }
    rebuildHighlightCache();
}

int CodeEditorPanel::resizeInputCallback(ImGuiInputTextCallbackData* data) {
    if (data == nullptr || data->UserData == nullptr) return 0;
    auto* text = static_cast<std::string*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        text->resize(static_cast<size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

bool CodeEditorPanel::isLuarTarget() const {
    auto script = std::dynamic_pointer_cast<Script>(m_target.lock());
    return script && script->ScriptExt == ScriptExtension::Luar;
}

void CodeEditorPanel::rebuildHighlightCache() {
    m_highlightLuar = isLuarTarget();
    m_spans.clear();
    m_lineStarts.clear();
    m_lineStarts.push_back(0);
    const ImU32 normal = ImGui::GetColorU32(colorForToken(0));
    const ImU32 keyword = ImGui::GetColorU32(colorForToken(1));
    const ImU32 number = ImGui::GetColorU32(colorForToken(2));
    const ImU32 string = ImGui::GetColorU32(colorForToken(3));
    const ImU32 comment = ImGui::GetColorU32(colorForToken(4));
    const ImU32 type = ImGui::GetColorU32(colorForToken(5));
    const ImU32 oper = ImGui::GetColorU32(colorForToken(6));
    const ImU32 literal = ImGui::GetColorU32(colorForToken(7));
    LexState state = LexState::Normal;

    auto recordLineBreaks = [&](size_t begin, size_t end) {
        for (size_t newline = m_text.find('\n', begin);
             newline < end && newline != std::string::npos;
             newline = m_text.find('\n', newline + 1)) {
            m_lineStarts.push_back(static_cast<int>(newline + 1));
        }
    };

    size_t i = 0;
    while (i < m_text.size()) {
        if (m_text[i] == '\n') { m_lineStarts.push_back(static_cast<int>(i + 1)); ++i; continue; }
        const int begin = static_cast<int>(i);
        if (state == LexState::BlockComment || state == LexState::LongString) {
            const std::string_view endMarker = "]]";
            const size_t end = m_text.find(endMarker, i);
            const size_t finish = end == std::string::npos ? m_text.size() : end + 2;
            addSpan(m_spans, begin, static_cast<int>(finish),
                    state == LexState::BlockComment ? comment : string);
            recordLineBreaks(i, finish);
            i = finish;
            if (end != std::string::npos) state = LexState::Normal;
            continue;
        }
        if (m_text.compare(i, 4, "--[[") == 0) {
            state = LexState::BlockComment;
            continue;
        }
        if (m_text.compare(i, 2, "[[") == 0) {
            state = LexState::LongString;
            continue;
        }
        if (m_text.compare(i, 2, "--") == 0) {
            const size_t end = m_text.find('\n', i);
            addSpan(m_spans, begin, static_cast<int>(end == std::string::npos ? m_text.size() : end), comment);
            i = end == std::string::npos ? m_text.size() : end;
            continue;
        }
        if (m_text[i] == '"' || m_text[i] == '\'') {
            const char quote = m_text[i++];
            bool escaped = false;
            while (i < m_text.size()) {
                if (!escaped && m_text[i] == quote) { ++i; break; }
                escaped = !escaped && m_text[i] == '\\';
                if (m_text[i] != '\\') escaped = false;
                ++i;
            }
            addSpan(m_spans, begin, static_cast<int>(i), string);
            recordLineBreaks(begin, i);
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(m_text[i]))) {
            ++i;
            while (i < m_text.size() && (std::isalnum(static_cast<unsigned char>(m_text[i])) || m_text[i] == '.' || m_text[i] == '_')) ++i;
            addSpan(m_spans, begin, static_cast<int>(i), number);
            continue;
        }
        if (isIdentifierStart(static_cast<unsigned char>(m_text[i]))) {
            ++i;
            while (i < m_text.size() && isIdentifierChar(static_cast<unsigned char>(m_text[i]))) ++i;
            const std::string_view word(m_text.data() + begin, i - static_cast<size_t>(begin));
            if (isLiteral(word)) addSpan(m_spans, begin, static_cast<int>(i), literal);
            else if (isKeyword(word) || (m_highlightLuar && isLuarKeyword(word))) addSpan(m_spans, begin, static_cast<int>(i), keyword);
            else if (isTypeName(word)) addSpan(m_spans, begin, static_cast<int>(i), type);
            continue;
        }
        if (std::string_view("+-*/%=<>~^:,.;(){}[]#|&").find(m_text[i]) != std::string_view::npos) {
            addSpan(m_spans, begin, begin + 1, oper);
        }
        ++i;
    }
    (void)normal;
}

void CodeEditorPanel::drawHighlightedText(ImGuiWindow* parent, unsigned int inputId,
                                           float gutterWidth) {
    ImGuiWindow* child = nullptr;
    for (int i = parent->DC.ChildWindows.Size - 1; i >= 0; --i) {
        ImGuiWindow* candidate = parent->DC.ChildWindows[i];
        if (candidate != nullptr && candidate->ChildId == inputId) { child = candidate; break; }
    }
    if (!child) return;
    const float bodyOriginX = child->DC.CursorStartPos.x + gutterWidth +
        CODE_EDITOR_FRAME_LEFT_PADDING;
    ImVec2 origin(bodyOriginX, child->DC.CursorStartPos.y + CODE_EDITOR_FRAME_TOP_PADDING);
    if (ImGuiInputTextState* state = ImGui::GetInputTextState(inputId); state != nullptr) {
        origin.x -= state->Scroll.x;
    }
    const float lineHeight = ImGui::GetFontSize();
    const ImRect clip = child->InnerClipRect;
    const ImVec4 clipRect = clip.ToVec4();
    child->DrawList->AddRectFilled(
        ImVec2(bodyOriginX - gutterWidth, clip.Min.y), ImVec2(bodyOriginX - 4.0f, clip.Max.y),
        ImGui::GetColorU32(ImVec4(0.035f, 0.055f, 0.095f, 1.0f)));
    const int lineCount = std::max(1, static_cast<int>(m_lineStarts.size()));
    const int firstLine = std::max(0, static_cast<int>(std::floor((clip.Min.y - origin.y) / lineHeight)));
    const int lastLine = std::min(lineCount, static_cast<int>(std::ceil((clip.Max.y - origin.y) / lineHeight)) + 1);
    for (int line = firstLine; line < lastLine; ++line) {
        const std::string number = std::to_string(line + 1);
        const float numberWidth = ImGui::CalcTextSize(number.c_str()).x;
        child->DrawList->AddText(m_codeFont ? m_codeFont : ImGui::GetFont(), ImGui::GetFontSize(),
            ImVec2(bodyOriginX - 8.0f - numberWidth, origin.y + line * lineHeight),
            ImGui::GetColorU32(ImVec4(0.38f, 0.48f, 0.61f, 1.0f)), number.c_str(), nullptr, 0.0f, &clipRect);
        const int lineStart = m_lineStarts[line];
        const int lineEnd = line + 1 < lineCount ? m_lineStarts[line + 1] : static_cast<int>(m_text.size());
        ImFont* font = m_codeFont ? m_codeFont : ImGui::GetFont();
        const float fontSize = ImGui::GetFontSize();
        const std::string_view lineText(m_text.data() + lineStart,
                                        static_cast<size_t>(std::max(lineStart, lineEnd) - lineStart));
        child->DrawList->AddText(font, fontSize,
            ImVec2(origin.x, origin.y + line * lineHeight),
            ImGui::GetColorU32(colorForToken(0)), lineText.data(), lineText.data() + lineText.size(),
            0.0f, &clipRect);
        for (const auto& span : m_spans) {
            const int begin = std::max(span.begin, lineStart);
            const int end = std::min(span.end, lineEnd);
            if (begin >= end) continue;
            const std::string_view part(m_text.data() + begin, static_cast<size_t>(end - begin));
            const std::string_view prefix(m_text.data() + lineStart,
                                          static_cast<size_t>(begin - lineStart));
            const float prefixWidth = font->CalcTextSizeA(
                fontSize, FLT_MAX, 0.0f, prefix.data(), prefix.data() + prefix.size()).x;
            const float x = origin.x + prefixWidth;
            child->DrawList->AddText(font, fontSize,
                ImVec2(x, origin.y + line * lineHeight), span.color,
                part.data(), part.data() + part.size(), 0.0f, &clipRect);
        }
    }
}

bool CodeEditorPanel::save() {
    auto instance = m_target.lock();
    if (!instance) return false;
    syncScriptBuffer();
    if (!m_dirty) return true;
    if (auto script = std::dynamic_pointer_cast<Script>(instance)) {
        if (script->IsEmbedded) {
            if (!m_onEmbeddedSourceChanged) {
                RCBN_ERROR("CodeEditorPanel: no embedded Script save handler is available for "
                           << script->getFullPath());
                return false;
            }
            std::string error;
            if (!m_onEmbeddedSourceChanged(script, m_text, error)) {
                RCBN_ERROR("CodeEditorPanel: failed to save embedded Script "
                           << script->getFullPath() << ": " << error);
                return false;
            }
        } else if (!script->Path.empty()) {
            if (script->isPrecompiled || script->Path.ends_with(".luauc")) {
                RCBN_ERROR("CodeEditorPanel: refusing to overwrite precompiled Script "
                           << script->getFullPath() << " (path=" << script->Path << ")");
                return false;
            }
            if (!AssetGuard::allow(script->Path)) {
                RCBN_ERROR("CodeEditorPanel: Script path is not allowed: " << script->Path);
                return false;
            }
            std::ofstream output(AssetPath::resolveAgainst(
                                     script->Path, AssetPath::sceneAssetBaseDirectory()),
                                 std::ios::binary | std::ios::trunc);
            if (!output.is_open()) {
                RCBN_ERROR("CodeEditorPanel: failed to write Script " << script->getFullPath()
                           << " (path=" << script->Path << ")");
                return false;
            }
            output.write(m_text.data(), static_cast<std::streamsize>(m_text.size()));
            if (!output.good()) {
                RCBN_ERROR("CodeEditorPanel: failed while writing Script " << script->getFullPath()
                           << " (path=" << script->Path << ")");
                return false;
            }
        }
        script->Source = m_text;
    } else if (auto process = std::dynamic_pointer_cast<Process>(instance)) {
        if (process->Path.empty()) {
            RCBN_ERROR("CodeEditorPanel: Process source path is empty for "
                       << process->getFullPath());
            return false;
        }
        if (!AssetGuard::allow(process->Path)) {
            RCBN_ERROR("CodeEditorPanel: Process source path is not allowed: "
                       << process->Path);
            return false;
        }
        std::ofstream output(AssetPath::resolveAgainst(
                                 process->Path, AssetPath::sceneAssetBaseDirectory()),
                             std::ios::binary | std::ios::trunc);
        if (!output.is_open()) {
            RCBN_ERROR("CodeEditorPanel: failed to write Process source "
                       << process->getFullPath() << " (path=" << process->Path << ")");
            return false;
        }
        output.write(m_text.data(), static_cast<std::streamsize>(m_text.size()));
        if (!output.good()) {
            RCBN_ERROR("CodeEditorPanel: failed while writing Process source "
                       << process->getFullPath() << " (path=" << process->Path << ")");
            return false;
        }
    } else if (auto textFile = std::dynamic_pointer_cast<TextFile>(instance)) {
        if (textFile->Path.empty()) return false;
        if (m_runtimeFileSystem != nullptr) {
            const RuntimeFileResult result = m_runtimeFileSystem->writeTextFile(textFile->StorageId, m_text);
            if (!result.success) {
                std::cerr << "[CodeEditorPanel] Failed to write TextFile " << textFile->Path
                          << ": " << result.error << '\n';
                return false;
            }
        } else {
            std::ofstream output(AssetPath::resolveAgainst(
                                     textFile->Path, AssetPath::sceneAssetBaseDirectory()),
                                 std::ios::binary | std::ios::trunc);
            if (!output.is_open()) {
                std::cerr << "[CodeEditorPanel] Failed to write TextFile: " << textFile->Path << '\n';
                return false;
            }
            output.write(m_text.data(), static_cast<std::streamsize>(m_text.size()));
            if (!output.good()) return false;
        }
    } else {
        return false;
    }
    m_loadedText = m_text;
    m_dirty = false;
    if (m_scriptEditor) {
        m_scriptEditor->clearDirty();
    }
    return true;
}

void CodeEditorPanel::drawCloseConfirmation() {
    if (!m_confirmClose) return;
    ImGui::OpenPopup("###CodeEditorUnsavedChanges");
    const std::string popupTitle = std::string(Loc::t(Loc::LocKey::UnsavedCodeTitle)) +
        "###CodeEditorUnsavedChanges";
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedCodeLine1));
        ImGui::Text("%s", Loc::t(Loc::LocKey::UnsavedCodeCloseLine));
        ImGui::Separator();
        if (EditorUi::dangerButton(Loc::t(Loc::LocKey::SaveButton),
                                   m_confirmCloseOpenedAt, 0.0f)) {
            if (save()) {
                m_confirmClose = false;
                m_closeRequested = true;
                isOpen = false;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (EditorUi::dangerButton(Loc::t(Loc::LocKey::CrashRecoveryDiscard),
                                   m_confirmCloseOpenedAt, 0.0f)) {
            m_confirmClose = false; m_closeRequested = true; isOpen = false; ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (EditorUi::safeButton(Loc::t(Loc::LocKey::Cancel))) {
            m_confirmClose = false;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void CodeEditorPanel::drawLegacyEditor() {
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        ImGui::GetIO().KeyCtrl) {
        const bool increase = ImGui::IsKeyPressed(ImGuiKey_Equal) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadAdd) ||
            (ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_Semicolon));
        const bool decrease = ImGui::IsKeyPressed(ImGuiKey_Minus) ||
            ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract);
        if (increase && !decrease) {
            const float nextSize = std::min(m_codeFontSize + CODE_EDITOR_FONT_SIZE_STEP,
                                            CODE_EDITOR_MAX_FONT_SIZE);
            if (m_fontSizeChangedCallback) {
                m_fontSizeChangedCallback(nextSize);
            }
            else {
                RCBN_WARN("CodeEditorPanel: font size changed without a shared editor callback");
                m_codeFontSize = nextSize;
            }
        }
        else if (decrease && !increase) {
            const float nextSize = std::max(m_codeFontSize - CODE_EDITOR_FONT_SIZE_STEP,
                                            CODE_EDITOR_MIN_FONT_SIZE);
            if (m_fontSizeChangedCallback) {
                m_fontSizeChangedCallback(nextSize);
            }
            else {
                RCBN_WARN("CodeEditorPanel: font size changed without a shared editor callback");
                m_codeFontSize = nextSize;
            }
        }
    }

    ImGui::PushFont(m_codeFont, m_codeFontSize);
    const std::string lastLineNumber =
        std::to_string(std::max(1, static_cast<int>(m_lineStarts.size())));
    const float gutterWidth = std::max(
        CODE_EDITOR_GUTTER_WIDTH, ImGui::CalcTextSize(lastLineNumber.c_str()).x + 16.0f);
    ImGuiWindow* parent = GImGui->CurrentWindow;
    const ImGuiID inputId = parent->GetID("##CodeInput");
    const std::string before = m_text;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(gutterWidth + CODE_EDITOR_FRAME_LEFT_PADDING,
                               CODE_EDITOR_FRAME_TOP_PADDING));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.025f, 0.040f, 0.075f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, ImVec4(0.45f, 0.85f, 1.0f, 1.0f));
    ImGui::InputTextMultiline("##CodeInput", m_text.data(), m_text.size() + 1,
        ImVec2(-FLT_MIN, -FLT_MIN), ImGuiInputTextFlags_AllowTabInput |
        ImGuiInputTextFlags_CallbackResize, &CodeEditorPanel::resizeInputCallback, &m_text);
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();
    if (m_text != before) {
        m_text.resize(std::strlen(m_text.c_str()));
        m_dirty = m_text != m_loadedText;
        rebuildHighlightCache();
    } else if (isLuarTarget() != m_highlightLuar) {
        rebuildHighlightCache(); // PropertiesでScriptExtensionが切り替わった
    }
    drawHighlightedText(parent, inputId, gutterWidth);
    ImGui::PopFont();
}

void CodeEditorPanel::drawScriptEditor() {
    ensureScriptEditor();
    if (isLuarTarget() != m_scriptEditorLuar) {
        configureScriptEditor(); // PropertiesでScriptExtensionが切り替わった
    }
    m_scriptEditor->setFont(m_codeFont);
    syncScriptSceneTree();
    m_scriptEditor->render("##IntelliLune");
    const float renderedScale = m_scriptEditor->textField().fontScale();
    const float expectedScale = m_codeFontSize / CODE_EDITOR_DEFAULT_FONT_SIZE;
    if (std::abs(renderedScale - expectedScale) > 0.001f) {
        const float nextSize = std::clamp(
            renderedScale * CODE_EDITOR_DEFAULT_FONT_SIZE,
            CODE_EDITOR_MIN_FONT_SIZE,
            CODE_EDITOR_MAX_FONT_SIZE);
        if (m_fontSizeChangedCallback) {
            m_fontSizeChangedCallback(nextSize);
        }
        else {
            RCBN_WARN("CodeEditorPanel: IntelliLune zoom changed without a shared editor callback");
            m_codeFontSize = nextSize;
        }
    }
    syncScriptBuffer();
    requestScriptEditorTextInput();
}

void CodeEditorPanel::onRender() {
    auto instance = m_target.lock();
    if (!instance) { isOpen = false; m_closeRequested = true; return; }
    if (!m_loaded) loadTarget();
    syncScriptBuffer();
    const std::string windowTitle = instance->Name + (m_dirty ? "*" : "") + m_windowId;
    ImGui::SetNextWindowDockID(m_dockspaceId, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(720.0f, 460.0f), ImGuiCond_FirstUseEver);
    const bool wasOpen = isOpen;
    if (!ImGui::Begin(windowTitle.c_str(), &isOpen)) {
        m_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        ImGui::End();
    } else {
        m_focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        if (auto script = std::dynamic_pointer_cast<Script>(instance);
            script && script->IsEmbedded) {
            if (ImGui::Button(Loc::t(Loc::LocKey::CodeEditorOpenExternal))) {
                std::error_code ec;
                if (script->Path.empty() ||
                    !std::filesystem::is_regular_file(
                        AssetPath::fromStored(script->Path), ec) || ec) {
                    RCBN_ERROR("CodeEditorPanel: embedded Script working file is unavailable for "
                               << script->getFullPath() << " (path=" << script->Path << ")");
                } else {
                    getPlatform().revealInFileManager(script->Path);
                }
            }
            ImGui::SameLine();
            ImGui::TextDisabled("%s", script->Path.c_str());
        }
        if (isScriptTarget()) {
            drawScriptEditor();
        } else {
            drawLegacyEditor();
        }
        ImGui::End();
    }
    if (wasOpen && !isOpen) {
        syncScriptBuffer();
        if (m_dirty) {
            isOpen = true;
            if (!m_confirmClose) m_confirmCloseOpenedAt = ImGui::GetTime();
            m_confirmClose = true;
        }
        else m_closeRequested = true;
    }
    drawCloseConfirmation();
}
