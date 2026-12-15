#include <include/Instances/MaterialPresets.hpp>
#include <include/Instances/MaterialInstance.hpp>
#include <Editor/SceneHierarchyPanel.hpp>
#include "include/Editor/IconsDef.hpp"
#include <Editor/SpawnUtil.hpp>
#include <Editor/CommandHistory.hpp>
#include <Editor/SceneHierarchyGrouping.hpp>
#include <Editor/SceneHierarchySelection.hpp>
#include <Editor/PropertiesPanel.hpp>  // PickerState の定義
#include <Editor/Localization.hpp>
#include <Editor/AssetDialogs.hpp>
#include <Editor/GuiAutomation.hpp>
#include <Instances/BaseCube.hpp>
#include <algorithm>
#include <initializer_list>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <Instances/Cube.hpp>
#include <Instances/Cylinder.hpp>
#include <Instances/TriangularPrism.hpp>
#include <Instances/Wedge.hpp>
#include <Instances/Truss.hpp>
#include <Instances/Seat.hpp>
#include <Instances/Sphere.hpp>
#include <Instances/MeshCube.hpp>
#include <Instances/LiquidCube.hpp>
#include <Instances/SpawnLocation.hpp>
#include <Instances/Script.hpp>
#include <Instances/LocalScript.hpp>
#include <Instances/ModuleScript.hpp>
#include <Instances/Sound.hpp>
#include <Instances/Decal.hpp>
#include <Instances/SurfaceMark.hpp>
#include <Instances/Texture.hpp>
#include <Instances/Canvas.hpp>
#include <Instances/Highlight.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/PointLight.hpp>
#include <Instances/SpotLight.hpp>
#include <Instances/PostEffect.hpp>
#include <Core/Terrain.hpp>
#include <Instances/Weld.hpp>
#include <Instances/Motor.hpp>
#include <Instances/Rod.hpp>
#include <Instances/BallSocket.hpp>
#include <Instances/NoCollision.hpp>
#include <Instances/Rope.hpp>
#include <Instances/Spring.hpp>
#include <Instances/PrismaticConstraint.hpp>
#include <Instances/Attachment.hpp>
#include <Instances/Force.hpp>
#include <Instances/Model.hpp>
#include <Instances/Folder.hpp>
#include <Instances/FileRef.hpp>
#include <Instances/FontFile.hpp>
#include <Instances/TextFile.hpp>
#include <Instances/Tool.hpp>
#include <Instances/AppImage.hpp>
#include <Instances/Sun.hpp>
#include <Instances/Moon.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/Animation.hpp>
#include <Instances/SignalEvent.hpp>
#include <Instances/StarterCharacter.hpp>
#include <Instances/TextLabel.hpp>
#include <Instances/TextButton.hpp>
#include <Instances/SurfaceGui.hpp>
#include <Instances/BillboardGui.hpp>
#include <Instances/ProximityPrompt.hpp>
#include <Instances/ImageLabel.hpp>
#include <Instances/ImageButton.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/Weather.hpp>
#include <Instances/IntValue.hpp>
#include <Instances/BoolValue.hpp>
#include <Instances/StringValue.hpp>
#include <Instances/NumberValue.hpp>
#include <Instances/Vector3Value.hpp>
#include <Instances/Color4Value.hpp>
#include <Instances/CFrameValue.hpp>
#include <Instances/QuaternionValue.hpp>
#include <Instances/ObjectValue.hpp>
#include <Core/AudioService.hpp>
#include <Core/PhysicalFileInstanceRegistry.hpp>
#include <Util/Platform.hpp>
#include <Util/IPlatform.hpp>
#include <Util/Logger.hpp>
#include <Util/AssetPath.hpp>
#include <include/imgui/imgui.h>
#include <fstream>
#include <filesystem>

static bool hierarchyContainsInstance(Instance* root, Instance* target) {
    if (!root || !target) return false;
    if (root == target) return true;
    for (auto& [name, child] : root->children) {
        if (hierarchyContainsInstance(child.get(), target)) return true;
    }
    return false;
}

static std::string pickFile() {
    return getPlatform().openFileDialog({
        {"Luau Script (*.luau)", "*.luau"},
        {"Lua Script (*.lua)", "*.lua"},
        {"Luar Script (*.luar)", "*.luar"},
    });
}

static std::string pickFolder() {
    return getPlatform().openFolderDialog();
}

static std::string textFileProjectRelative(const std::string& path) {
    std::error_code ec;
    const auto absolute = std::filesystem::absolute(path, ec);
    const auto project = std::filesystem::current_path(ec);
    if (ec) return AssetPath::toStored(std::filesystem::path(path));
    const auto relative = std::filesystem::relative(absolute, project, ec);
    if (ec || relative.empty()) return AssetPath::toStored(absolute);
    const auto stored = AssetPath::toStored(relative);
    if (stored == ".." || stored.rfind("../", 0) == 0) return AssetPath::toStored(absolute);
    return stored;
}

static bool isValidNewScriptName(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    if (name.find('/') != std::string::npos || name.find('\\') != std::string::npos) return false;
    return std::any_of(name.begin(), name.end(), [](unsigned char ch) {
        return !std::isspace(ch);
    });
}

static constexpr const char* SCRIPT_NAME_ERROR =
    "Enter a name that is not blank, '.', '..', or a path.";
static constexpr const char* SCRIPT_EXISTS_ERROR =
    "A script with that name already exists in the selected folder.";
static constexpr const char* SCRIPT_PATH_ERROR =
    "The selected folder path could not be resolved.";
static constexpr const char* SCRIPT_WRITE_ERROR =
    "The script file could not be written.";

// ===================================================
//  SceneHierarchyPanel 実装
// ===================================================

SceneHierarchyPanel::SceneHierarchyPanel()
    : EditorPanel("Explorer") {} // "Scene Hierarchy" を "Explorer" に改名

void SceneHierarchyPanel::onRender() {
    ImGui::SetNextWindowSize(ImVec2(250, 400), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(title.c_str(), &isOpen)) {
        ImGui::End();
        return;
    }

    if (!workspace) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::NoWorkspace));
        ImGui::End();
        return;
    }

    Instance* root = systemRoot ? systemRoot : static_cast<Instance*>(workspace);
    if (m_childrenCacheRoot != root) {
        m_childrenCache.clear();
        m_childrenCacheRoot = root;
    }
    m_childrenCache.purgeExpired();
    selectedInstances.erase(std::remove_if(selectedInstances.begin(), selectedInstances.end(),
        [root](Instance* inst) { return !hierarchyContainsInstance(root, inst); }),
        selectedInstances.end());
    if (!hierarchyContainsInstance(root, selectedInstance)) {
        selectedInstance = selectedInstances.empty() ? nullptr : selectedInstances.back();
    }
    if (m_selectionAnchor && !hierarchyContainsInstance(root, m_selectionAnchor))
        m_selectionAnchor = nullptr;

    m_visibleNodes.clear();
    m_instancesWithAssetRepairInSubtree.clear();
    const auto collectAssetRepairSubtree = [&](const auto& self, Instance* node) -> bool {
        if (!node) return false;

        bool hasAssetRepair = node->needsAssetRepair();
        for (const auto& [_, child] : node->children) {
            if (child && self(self, child.get())) {
                hasAssetRepair = true;
            }
        }

        if (hasAssetRepair) {
            m_instancesWithAssetRepairInSubtree.insert(node);
        }
        return hasAssetRepair;
    };
    collectAssetRepairSubtree(collectAssetRepairSubtree, root);
    drawNode(root);
    renderAssetWarningsDialog();

    if (m_pendingRangeTarget) {
        const bool anchorVisible =
            std::find(m_visibleNodes.begin(), m_visibleNodes.end(), m_selectionAnchor)
                != m_visibleNodes.end();
        selectedInstances = SceneHierarchySelection::selectVisibleRange(
            m_visibleNodes, m_selectionAnchor, m_pendingRangeTarget,
            selectedInstances, m_pendingRangeAppend);
        selectedInstance = m_pendingRangeTarget;
        if (!anchorVisible) m_selectionAnchor = m_pendingRangeTarget;
        m_pendingRangeTarget = nullptr;
        m_pendingRangeAppend = false;
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) m_shiftClickTarget = nullptr;

    // ドラッグ＆ドロップで積まれた親変更を、走査完了後にまとめて実行する
    // （走査中の children マップ変更による iterator 無効化＝表示崩れを回避）
    if (!readOnly && !m_pendingReparents.empty() && m_history) {
        auto group = std::make_unique<CompositeCommand>();
        for (auto& pr : m_pendingReparents) {
            if (pr.oldParent && pr.newParent && pr.child &&
                pr.oldParent->children.find(pr.child->Name) != pr.oldParent->children.end())
                group->add(std::make_unique<MoveInstanceCommand>(pr.oldParent, pr.newParent, pr.child));
        }
        if (!group->empty()) {
            m_history->execute(std::move(group));
            if (m_pendingSelect) selectedInstance = m_pendingSelect;
        }
    }
    m_pendingReparents.clear();
    m_pendingSelect = nullptr;

    // 選択中インスタンスへの右クリックメニュー（ウィンドウ内の空白エリアでも表示）
    if (!readOnly && selectedInstance &&
        ImGui::BeginPopupContextWindow("##hier_wnd_ctx",
            ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
        renderContextMenu(selectedInstance);
        ImGui::EndPopup();
    }

    if (!readOnly) {
        renderNewScriptDialog();
        renderNewTerrainDialog();
        renderTextFileDialog();
    }

    ImGui::End();
}

namespace {
struct ClassIconEntry {
    const char* icon;
    std::initializer_list<std::string_view> classNames;
};

// クラス名 → アイコンの定義表。InstanceCatalog の全クラスとサービス類を網羅する。
// 新しいクラスを足すときはここへ1行追加する（未登録は ICON_INSTANCE にフォールバック）。
const ClassIconEntry kClassIcons[] = {
    // コンテナ / 環境
    {ICON_WORKSPACE,        {"Workspace"}},
    {ICON_TERRAIN,          {"Terrain"}},
    {ICON_LIGHT,            {"Lighting", "PointLight", "SpotLight"}},
    {ICON_SUN,              {"Sun"}},
    {ICON_MOON,             {"Moon"}},
    {ICON_SKYBOX,           {"Skybox"}},
    {ICON_WEATHER,          {"Weather"}},
    {ICON_MODEL,            {"Model"}},
    {ICON_FOLDER,           {"Folder"}},
    {ICON_TOOL,             {"Tool"}},
    {ICON_STARTERCHARACTER, {"StarterCharacter"}},
    // スクリプト / ファイル
    {ICON_SCRIPT,           {"Script", "LocalScript", "ModuleScript"}},
    {ICON_FILE,             {"FileRef"}},
    {ICON_TEXTFILE,         {"TextFile"}},
    {ICON_TEXT,             {"FontFile"}},
    {ICON_PROGRAM,          {"Program", "Process"}},
    {ICON_APPIMAGE,         {"AppImage"}},
    // パーツ
    {ICON_CUBE,             {"Cube"}},
    {ICON_SPHERE,           {"Sphere"}},
    {ICON_CYLINDER,         {"Cylinder"}},
    {ICON_TRIANGULARPRISM,  {"TriangularPrism"}},
    {ICON_WEDGE,            {"Wedge"}},
    {ICON_TRUSS,            {"Truss"}},
    {ICON_SEAT,             {"Seat"}},
    {ICON_MESHCUBE,         {"MeshCube"}},
    {ICON_LIQUIDCUBE,       {"LiquidCube"}},
    {ICON_SPAWNLOCATION,    {"SpawnLocation"}},
    // エフェクト
    {ICON_SOUND,            {"Sound"}},
    {ICON_DECAL,            {"Decal", "ImageLabel"}},
    {ICON_TEXTURE,          {"Texture"}},
    {ICON_SURFACEMARK,      {"SurfaceMark"}},
    {ICON_CANVAS,           {"Canvas"}},
    {ICON_POSTEFFECT,       {"PostEffect"}},
    {ICON_PARTICLEEMITTER,  {"ParticleEmitter"}},
    {ICON_HIGHLIGHT,        {"Highlight"}},
    {ICON_MATERIAL,         {"Material"}},
    {ICON_MATERIALSERVICE,  {"MaterialService"}},
    // GUI
    {ICON_TEXT,             {"TextLabel"}},
    {ICON_BUTTON,           {"TextButton", "GuiButton", "ImageButton"}},
    {ICON_SCREENGUI,        {"ScreenGui"}},
    {ICON_GUI,              {"SurfaceGui", "BillboardGui", "WorldGuiObject"}},
    {ICON_PROXIMITYPROMPT,  {"ProximityPrompt"}},
    // 物理制約
    {ICON_WELD,             {"Weld"}},
    {ICON_MOTOR,            {"Motor"}},
    {ICON_MOTOR6D,          {"Motor6D"}},
    {ICON_GYRO,             {"Gyro"}},
    {ICON_ROD,              {"Rod"}},
    {ICON_ROPE,             {"Rope"}},
    {ICON_SPRING,           {"Spring"}},
    {ICON_PRISMATIC,        {"PrismaticConstraint"}},
    {ICON_BALLSOCKET,       {"BallSocket"}},
    {ICON_NOCOLLISION,      {"NoCollision"}},
    {ICON_ATTACHMENT,       {"Attachment"}},
    {ICON_FORCE,            {"Force"}},
    // 値
    {ICON_VALUE,            {"IntValue"}},
    {ICON_NUMBERVALUE,      {"NumberValue"}},
    {ICON_BOOLVALUE,        {"BoolValue"}},
    {ICON_STRINGVALUE,      {"StringValue"}},
    {ICON_VECTOR3VALUE,     {"Vector3Value"}},
    {ICON_COLORVALUE,       {"Color4Value"}},
    {ICON_CFRAMEVALUE,      {"CFrameValue"}},
    {ICON_QUATERNIONVALUE,  {"QuaternionValue"}},
    {ICON_OBJECTVALUE,      {"ObjectValue"}},
    // その他 / サービス
    {ICON_HUMANOID,         {"Humanoid"}},
    {ICON_ANIMATION,        {"Animation"}},
    {ICON_EVENT,            {"SignalEvent", "Event"}},
    {ICON_USERINPUT,        {"UserInput"}},
    {ICON_USER,             {"User"}},
    {ICON_USERS,            {"Users"}},
    {ICON_SYSTEM,           {"System"}},
    {ICON_CHATSERVICE,      {"ChatService"}},
    {ICON_PATHFINDINGSERVICE, {"PathfindingService"}},
};

std::unordered_map<std::string_view, const char*> buildClassIconMap() {
    std::unordered_map<std::string_view, const char*> map;
    for (const auto& entry : kClassIcons)
        for (std::string_view name : entry.classNames)
            map.emplace(name, entry.icon);
    return map;
}
} // namespace

static const char* getClassIcon(const std::string& cn) {
    static const auto s_iconMap = buildClassIconMap();
    const auto it = s_iconMap.find(cn);
    return it != s_iconMap.end() ? it->second : ICON_INSTANCE;
}

void SceneHierarchyPanel::requestReveal(Instance* inst) {
    m_revealRequest = inst;
}

void SceneHierarchyPanel::drawNode(
    Instance* inst,
    bool registerVisible,
    bool renderChildren) {
    if (!inst) return;

    if (registerVisible) m_visibleNodes.push_back(inst);

    ImGuiTreeNodeFlags flags =
        ImGuiTreeNodeFlags_OpenOnArrow |
        ImGuiTreeNodeFlags_SpanAvailWidth;
    // The system root is the stable entry point for the editor hierarchy. Keep
    // only this root expanded by default so automation can discover Workspace;
    // users can still collapse it normally afterwards.
    if (inst == systemRoot || inst->IsA("Workspace"))
        flags |= ImGuiTreeNodeFlags_DefaultOpen;

    bool inSelection = std::find(selectedInstances.begin(), selectedInstances.end(), inst)
                       != selectedInstances.end();
    if (selectedInstance == inst || inSelection) {
        flags |= ImGuiTreeNodeFlags_Selected;
    }

    bool isLeaf = inst->getChildren().empty();
    if (isLeaf) {
        flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    }

    // Ctrl+F リビール: 対象の祖先ノードを自動展開する
    if (m_revealRequest && m_revealRequest != inst) {
        for (auto p = m_revealRequest->Parent.lock(); p; p = p->Parent.lock()) {
            if (p.get() == inst) { ImGui::SetNextItemOpen(true); break; }
        }
    }

    if (inst == renamingInstance && inst->isRuntimeNameLocked()) {
        renamingInstance = nullptr;
        renameFocusPending = false;
    }
    bool renaming = !readOnly && !inst->isRuntimeNameLocked() && (inst == renamingInstance);
    const bool needsAssetRepair = inst->needsAssetRepair();
    const bool hasAssetRepairInSubtree =
        m_instancesWithAssetRepairInSubtree.contains(inst);
    bool hasAssetRepairDescendant = false;
    if (hasAssetRepairInSubtree) {
        for (const auto& [_, child] : inst->children) {
            if (child && m_instancesWithAssetRepairInSubtree.contains(child.get())) {
                hasAssetRepairDescendant = true;
                break;
            }
        }
    }
    if (hasAssetRepairInSubtree) {
        flags |= ImGuiTreeNodeFlags_Framed;
        const float highlightAlpha = needsAssetRepair ? 0.24f : 0.12f;
        ImGui::PushStyleColor(ImGuiCol_Header,
                              ImVec4(0.78f, 0.64f, 0.18f, highlightAlpha));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                              ImVec4(0.84f, 0.69f, 0.20f, highlightAlpha + 0.10f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                              ImVec4(0.90f, 0.74f, 0.22f, highlightAlpha + 0.20f));
    }
    const char* warningPrefix = hasAssetRepairDescendant ? ICON_WARNING " " : "";
    bool open = renaming
        ? ImGui::TreeNodeEx(inst, flags, "%s%s",
                            warningPrefix, getClassIcon(inst->getClassName()))
        : ImGui::TreeNodeEx(inst, flags, "%s%s %s",
                            warningPrefix, getClassIcon(inst->getClassName()),
                            inst->Name.c_str());
    if (hasAssetRepairInSubtree) {
        ImGui::PopStyleColor(3);
    }
    GuiAutomation::registerLastItem(std::string("Explorer/Node/") + inst->getFullPath());
    if (hasAssetRepairInSubtree && ImGui::IsItemHovered()) {
        const float maxTooltipHeight = ImGui::GetIO().DisplaySize.y * 0.8f;
        ImGui::SetNextWindowSizeConstraints(
            ImVec2(320.0f, 0.0f),
            ImVec2(560.0f, maxTooltipHeight));
        ImGui::BeginTooltip();
        const std::vector<std::string> warnings = collectAssetWarningMessages(inst);
        std::size_t warningCharacterCount = 0;
        for (const std::string& warning : warnings)
            warningCharacterCount += warning.size();

        const bool warningIsLong = warnings.size() > 3 || warningCharacterCount > 240;
        if (warningIsLong) {
            ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::AssetWarningsDialogHint));
        } else {
            for (const std::string& warning : warnings)
                ImGui::TextWrapped("%s", warning.c_str());
        }
        ImGui::EndTooltip();
    }

    if (inst == m_revealRequest) {
        ImGui::SetScrollHereY(0.5f);
        m_revealRequest = nullptr;
    }

    if (renaming) {
        ImGui::SameLine();
        if (renameFocusPending) {
            strncpy(m_renameBuf, inst->Name.c_str(), sizeof(m_renameBuf) - 1);
            ImGui::SetKeyboardFocusHere();
            renameFocusPending = false;
        }
        bool commit = ImGui::InputText("##rename", m_renameBuf, sizeof(m_renameBuf),
                                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        bool cancel = ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (!cancel && (commit || ImGui::IsItemDeactivated())) {
            std::string before = inst->Name;
            std::string after  = m_renameBuf;
            if (!after.empty() && after != before) {
                inst->renameTo(after);
                if (m_history)
                    m_history->record(std::make_unique<RenameInstanceCommand>(
                        inst->shared_from_this(), before, inst->Name));
            }
        }
        if (cancel || commit || ImGui::IsItemDeactivated()) {
            renamingInstance = nullptr;
        }
    }

    if (!renaming && ImGui::IsItemClicked()) {
        // ---- ピッカーモード: Pick 中はクリックを Cube/Attachment 参照指定に横取り（選択は変更しない） ----
        if (m_picker && m_picker->active) {
            // 展開矢印のクリックはピックではない。Model/Folder配下の対象を選べるよう、
            // 矢印や対象外の行をクリックしてもPickを解除しない(解除はCancelボタン)。
            if (!ImGui::IsItemToggledOpen()) {
                const bool matches = !m_picker->pickClassName.empty()
                                    ? inst->IsA(m_picker->pickClassName)
                                    : m_picker->pickAnyInstance ? true
                                    : m_picker->pickAttachment  ? inst->IsA("Attachment")
                                                                 : inst->IsA("BaseCube");
                if (matches && inst != m_picker->constraint) {
                    if (m_picker->onPick) m_picker->onPick(inst->shared_from_this());
                    m_picker->active = false;
                }
            }
        } else
        if (ImGui::GetIO().KeyShift) {
            m_pendingRangeTarget = inst;
            m_pendingRangeAppend = ImGui::GetIO().KeyCtrl;
            m_shiftClickTarget = inst;
        } else if (ImGui::GetIO().KeyCtrl) {
            auto it = std::find(selectedInstances.begin(), selectedInstances.end(), inst);
            if (it != selectedInstances.end()) {
                selectedInstances.erase(it);
                if (selectedInstance == inst)
                    selectedInstance = selectedInstances.empty() ? nullptr : selectedInstances.back();
                m_selectionAnchor = selectedInstance;
            } else {
                selectedInstances.push_back(inst);
                selectedInstance = inst;
                m_selectionAnchor = inst;
            }
        } else if (!inSelection) {
            selectedInstance = inst;
            selectedInstances = { inst };
            m_selectionAnchor = inst;
        } else {
            // 既に複数選択に含まれる項目のプレーンクリックでは集合を潰さない
            // （まとめてドラッグできるように）。単一化はドラッグせず離したときに行う。
            selectedInstance = inst;
            m_selectionAnchor = inst;
        }
    }

    // Explorer's tree item is the single hit target for opening auxiliary
    // editors.  Selection still follows the normal click path above; a
    // double-click simply forwards the same live Instance ownership to the
    // EditorManager, which deduplicates already-open tabs.
    if (!renaming && ImGui::IsItemHovered()
        && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
        && onOpenEditor
        && (inst->IsA("Script") || inst->IsA("TextFile"))) {
        onOpenEditor(inst->shared_from_this());
    }

    // プレーンクリック（ドラッグせず離した）で複数選択を単一へ畳む
    if (!renaming && inSelection && selectedInstances.size() > 1
        && ImGui::IsItemHovered()
        && ImGui::IsMouseReleased(ImGuiMouseButton_Left)
        && !ImGui::GetIO().KeyCtrl
        && !ImGui::GetIO().KeyShift
        && m_shiftClickTarget != inst) {
        ImVec2 dd = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
        if (dd.x * dd.x + dd.y * dd.y < 25.0f) {  // ほぼ動いていない＝クリック（ドラッグでない）
            selectedInstance = inst;
            selectedInstances = { inst };
            m_selectionAnchor = inst;
        }
    }

    // ---- ドラッグソース ----
    if (!readOnly && ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
        ImGui::SetDragDropPayload("INSTANCE_PTR", &inst, sizeof(Instance*));
        ImGui::Text("%s", inst->Name.c_str());
        ImGui::EndDragDropSource();
    }

    // ---- ドロップターゲット ----
    if (!readOnly && ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("INSTANCE_PTR")) {
            Instance* dragged = *static_cast<Instance* const*>(payload->Data);
            auto newParent = inst->shared_from_this();

            // 移動対象: dragged が複数選択に含まれるなら選択全体、そうでなければ dragged のみ
            std::vector<Instance*> movers;
            bool draggedInSel = std::find(selectedInstances.begin(), selectedInstances.end(), dragged)
                                != selectedInstances.end();
            if (draggedInSel && selectedInstances.size() > 1) movers = selectedInstances;
            else                                              movers.push_back(dragged);

            // target が x 自身か x の子孫か（自分/子孫へのドロップ禁止）
            auto isSelfOrDescendantOf = [](Instance* target, Instance* x) {
                for (Instance* c = target; c; ) {
                    if (c == x) return true;
                    auto p = c->Parent.lock(); c = p ? p.get() : nullptr;
                }
                return false;
            };
            // 祖先も movers に含まれる子孫は除外（親と一緒に動くため二重移動しない）
            auto ancestorInMovers = [&](Instance* x) {
                for (auto p = x->Parent.lock(); p; p = p->Parent.lock())
                    if (std::find(movers.begin(), movers.end(), p.get()) != movers.end()) return true;
                return false;
            };

            if (m_history) {
                // 走査中に children マップを変更しないよう、移動はここでは積むだけにして
                // drawNode 完了後（onRender）にまとめて実行する。
                bool queuedAny = false;
                for (Instance* d : movers) {
                    if (!d) continue;
                    if (isSelfOrDescendantOf(inst, d)) continue;             // 自分/子孫へは不可
                    if (movers.size() > 1 && ancestorInMovers(d)) continue;  // 親が一緒に動くものは除外
                    auto oldParent = d->Parent.lock();
                    if (!oldParent || oldParent == newParent) continue;      // 既に同じ親なら不要
                    auto it = oldParent->children.find(d->Name);
                    if (it == oldParent->children.end()) continue;
                    m_pendingReparents.push_back({ oldParent, newParent, it->second });
                    queuedAny = true;
                }
                if (queuedAny) m_pendingSelect = dragged;
            }
        }
        ImGui::EndDragDropTarget();
    }

    // ---- 右クリックコンテキストメニュー ----
    std::string popupId = "ctx##" + std::to_string(reinterpret_cast<uintptr_t>(inst));
    if (!readOnly && ImGui::BeginPopupContextItem(popupId.c_str())) {
        renderContextMenu(inst);
        ImGui::EndPopup();
    }

    if (!isLeaf && open && !renderChildren) {
        // A clipped row may be opened by this frame's click. Its descendants
        // begin rendering next frame, after it has been separated from the
        // fixed-height clipped range.
        ImGui::TreePop();
    } else if (!isLeaf && open) {
        const auto& children = m_childrenCache.get(*inst);
        // 子の描画中(右クリックメニューやPickの確定など)にこの親の子が増減すると、
        // 以降のchildren[]は破棄済みInstanceを指しうる。変化を検知したら残りの行は
        // 次フレームに回す。
        const std::uint64_t childrenRevision = inst->getChildrenRevision();
        const auto childrenChanged = [&] {
            return inst->getChildrenRevision() != childrenRevision;
        };
        constexpr std::size_t CLIPPED_ROW_THRESHOLD = 64;
        auto isRevealAncestor = [&](Instance* candidate) {
            if (!candidate || !m_revealRequest) return false;
            for (Instance* current = m_revealRequest; current;) {
                if (current == candidate) return true;
                const auto parent = current->Parent.lock();
                current = parent.get();
            }
            return false;
        };
        auto isExpanded = [&](Instance* child) {
            if (!child || child->getChildren().empty()) return false;
            if (isRevealAncestor(child)) return true;
            const bool defaultOpen =
                child == systemRoot || child->IsA("Workspace");
            return ImGui::GetStateStorage()->GetBool(
                ImGui::GetID(child), defaultOpen);
        };
        auto drawCollapsedRange = [&](std::size_t begin, std::size_t end) {
            if (begin >= end) return;

            // Shift range selection uses the logical expanded order,
            // including rows outside the current scroll viewport. Only ImGui
            // item creation is clipped.
            m_visibleNodes.insert(
                m_visibleNodes.end(),
                children.begin() + static_cast<std::ptrdiff_t>(begin),
                children.begin() + static_cast<std::ptrdiff_t>(end));

            const std::size_t count = end - begin;
            if (count < CLIPPED_ROW_THRESHOLD) {
                for (std::size_t index = begin; index < end; ++index) {
                    if (childrenChanged()) return;
                    drawNode(children[index], false, false);
                }
                return;
            }

            ImGuiListClipper clipper;
            clipper.Begin(
                static_cast<int>(count),
                ImGui::GetTextLineHeightWithSpacing());
            for (std::size_t index = begin; index < end; ++index) {
                if (children[index] == m_revealRequest ||
                    children[index] == renamingInstance) {
                    clipper.IncludeItemByIndex(
                        static_cast<int>(index - begin));
                }
            }
            while (clipper.Step()) {
                for (int index = clipper.DisplayStart;
                     index < clipper.DisplayEnd;
                     ++index) {
                    if (childrenChanged()) continue;
                    drawNode(
                        children[begin + static_cast<std::size_t>(index)],
                        false,
                        false);
                }
            }
        };

        std::size_t collapsedBegin = 0;
        for (std::size_t index = 0; index < children.size(); ++index) {
            if (childrenChanged()) break;
            if (!isExpanded(children[index])) continue;
            drawCollapsedRange(collapsedBegin, index);
            if (childrenChanged()) break;
            drawNode(children[index]);
            collapsedBegin = index + 1;
        }
        if (!childrenChanged()) drawCollapsedRange(collapsedBegin, children.size());
        ImGui::TreePop();
    }
}

void SceneHierarchyPanel::requestNewScript(const std::shared_ptr<Instance>& parent) {
    if (!parent) return;
    m_pendingGroupTargets.clear();
    m_pendingScriptParent = parent;
    m_openScriptDialog     = true;
    m_pendingScriptClass   = ScriptInsertClass::Script;
    m_scriptDialogError.clear();
}

void SceneHierarchyPanel::requestNewTextFile(const std::shared_ptr<Instance>& parent) {
    if (!parent) return;
    m_pendingGroupTargets.clear();
    m_pendingTextFileParent = parent;
    m_openTextFileDialog = true;
    m_textFileDialogError.clear();
}

std::vector<std::string> SceneHierarchyPanel::collectAssetWarningMessages(
    Instance* root) const {
    std::vector<std::string> messages;
    const auto collect = [&](const auto& self, Instance* node) -> void {
        if (!node) return;

        if (node->needsAssetRepair()) {
            const std::string source = node->getClassName() + " \"" + node->Name
                + "\" (" + node->getFullPath() + ")";
            bool hasDetail = false;
            for (const std::string& warning : node->assetRepairWarnings()) {
                messages.push_back(source + ": " + warning);
                hasDetail = true;
            }
            for (const std::string& reference : node->missingAssetReferences()) {
                messages.push_back(source + ": " + reference);
                hasDetail = true;
            }
            if (!hasDetail) {
                messages.push_back(source + ": Asset repair required.");
            }
        }

        for (const auto& [_, child] : node->children) {
            if (child) self(self, child.get());
        }
    };

    collect(collect, root);
    return messages;
}

bool SceneHierarchyPanel::hasAssetRepairLabelInSubtree(Instance* root) const {
    if (!root) return false;
    if (root->isAssetRepairRequired()) return true;
    for (const auto& [_, child] : root->children) {
        if (child && hasAssetRepairLabelInSubtree(child.get())) return true;
    }
    return false;
}

bool SceneHierarchyPanel::hasMissingAssetReferenceInSubtree(Instance* root) const {
    if (!root) return false;
    if (root->hasMissingAssetReference()) return true;
    for (const auto& [_, child] : root->children) {
        if (child && hasMissingAssetReferenceInSubtree(child.get())) return true;
    }
    return false;
}

void SceneHierarchyPanel::acknowledgeAssetRepairLabelsInSubtree(Instance* root) {
    if (!root) return;
    root->clearAssetRepairWarnings();
    for (const auto& [_, child] : root->children) {
        if (child) acknowledgeAssetRepairLabelsInSubtree(child.get());
    }
}

void SceneHierarchyPanel::renderAssetWarningsDialog() {
    if (m_openAssetWarningsDialog) {
        ImGui::OpenPopup("###AssetWarningsDialog");
        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const float width = std::min(760.0f, displaySize.x * 0.82f);
        const float height = std::min(600.0f, displaySize.y * 0.78f);
        ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_Appearing);
        m_openAssetWarningsDialog = false;
    }

    const std::string title = std::string(Loc::t(Loc::LocKey::AssetWarningsDialogTitle))
        + "###AssetWarningsDialog";
    if (!ImGui::BeginPopupModal(title.c_str(), nullptr)) return;

    ImGui::Text(Loc::t(Loc::LocKey::AssetWarningsInstanceHeader),
                m_assetWarningsDialogInstance.c_str());
    ImGui::Separator();

    const float reservedHeight = ImGui::GetFrameHeightWithSpacing()
        + ImGui::GetStyle().ItemSpacing.y;
    const float messagesHeight = std::max(
        120.0f, ImGui::GetContentRegionAvail().y - reservedHeight);
    if (ImGui::BeginChild("##AssetWarningMessages", ImVec2(0.0f, messagesHeight), true)) {
        for (std::size_t index = 0; index < m_assetWarningsDialogMessages.size(); ++index) {
            if (index > 0) ImGui::Separator();
            ImGui::TextWrapped("%s", m_assetWarningsDialogMessages[index].c_str());
        }
    }
    ImGui::EndChild();

    if (ImGui::Button(Loc::t(Loc::LocKey::OK))) {
        m_assetWarningsDialogMessages.clear();
        m_assetWarningsDialogInstance.clear();
        ImGui::CloseCurrentPopup();
    }
    ImGui::SetItemDefaultFocus();
    GuiAutomation::registerLastItem("Explorer/Warnings/OK");
    ImGui::EndPopup();
}

void SceneHierarchyPanel::renderTextFileDialog() {
    if (m_openTextFileDialog) {
        ImGui::OpenPopup("###TextFile");
        m_openTextFileDialog = false;
    }
    const std::string title = std::string(Loc::t(Loc::LocKey::TextFileTitle)) + "###TextFile";
    if (ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static char name[128] = "NewTextFile";
        static int mode = 0;
        ImGui::RadioButton(Loc::t(Loc::LocKey::TextFileModeNew), &mode, 0);
        ImGui::SameLine();
        ImGui::RadioButton(Loc::t(Loc::LocKey::TextFileModeExisting), &mode, 1);
        ImGui::Separator();
        if (mode == 0) {
            ImGui::Text("%s", Loc::t(Loc::LocKey::TextFileNameLabel));
            ImGui::SetNextItemWidth(220.0f);
            ImGui::InputText("##textfilename", name, sizeof(name));
        } else ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::TextFilePickHint));
        if (!m_textFileDialogError.empty())
            ImGui::TextColored(ImVec4(1, .35f, .35f, 1), "%s", m_textFileDialogError.c_str());
        if (ImGui::Button(Loc::t(Loc::LocKey::OK), ImVec2(100, 0))) {
            std::string requested(name);
            if (mode == 0 && requested.size() >= 4 && requested.substr(requested.size() - 4) == ".txt")
                requested.resize(requested.size() - 4);
            bool invalidName = requested.empty() || requested == "." || requested == ".." ||
                               requested.find_first_of("/\\:*?\"<>|") != std::string::npos;
            if (mode == 0 && invalidName)
                m_textFileDialogError = Loc::t(Loc::LocKey::TextFileNameError);
            else {
                m_textFileName = requested;
                m_pickExistingTextFile = mode == 1;
                m_doPickTextFile = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(Loc::t(Loc::LocKey::Cancel), ImVec2(100, 0))) {
            m_pendingTextFileParent.reset();
            m_pendingGroupTargets.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!m_doPickTextFile) return;
    m_doPickTextFile = false;
    std::string path;
    bool retry = false;
    if (m_pickExistingTextFile) {
        path = getPlatform().openFileDialog({{"Text file (*.txt)", "*.txt"}});
    } else {
        const std::string folder = pickFolder();
        if (!folder.empty()) {
            std::filesystem::path target = std::filesystem::absolute(folder) / (m_textFileName + ".txt");
            std::ofstream out(target, std::ios::binary | std::ios::out | std::ios::noreplace);
            if (!out.is_open()) {
                m_textFileDialogError = Loc::t(Loc::LocKey::TextFileWriteError);
                m_openTextFileDialog = true;
                retry = true;
            } else {
                out.close();
                path = target.string();
            }
        }
    }
    if (!path.empty() && m_pendingTextFileParent && m_history) {
        auto file = std::make_shared<TextFile>();
        file->Path = textFileProjectRelative(path);
        std::filesystem::path selected(path);
        file->Name = uniqueName(m_pendingTextFileParent,
                                m_pickExistingTextFile ? selected.stem().string() : m_textFileName);
        getPlatform().revealInFileManager(path);
        if (!m_pendingGroupTargets.empty()) {
            m_history->execute(std::make_unique<GroupInstancesCommand>(
                m_pendingTextFileParent, file, m_pendingGroupTargets));
        } else {
            m_history->execute(std::make_unique<AddInstanceCommand>(m_pendingTextFileParent, file));
        }
        selectedInstance = file.get();
        selectedInstances = {file.get()};
    }
    if (!retry) {
        m_pendingTextFileParent.reset();
        m_pendingGroupTargets.clear();
        m_textFileDialogError.clear();
    }
}

void SceneHierarchyPanel::renderNewScriptDialog() {
    if (m_openScriptDialog) {
        ImGui::OpenPopup("###NewScript");
        m_openScriptDialog = false;
    }

    std::string popupTitle = std::string(Loc::t(Loc::LocKey::NewScriptTitle)) + "###NewScript";
    if (ImGui::BeginPopupModal(popupTitle.c_str(), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        static char s_name[128] = "NewScript";
        static int  s_mode = 0; // 0=新規作成, 1=既存ファイル
        static int  s_extension = static_cast<int>(ScriptExtension::Luau);
        static int  s_storage = 1; // 0=embedded, 1=external

        if (ImGui::RadioButton(Loc::t(Loc::LocKey::ScriptModeNew), &s_mode, 0)) {
            m_scriptDialogError.clear();
        }
        ImGui::SameLine();
        if (ImGui::RadioButton(Loc::t(Loc::LocKey::ScriptModeExisting), &s_mode, 1)) {
            m_scriptDialogError.clear();
        }
        ImGui::Separator();

        ImGui::Text("%s", Loc::t(Loc::LocKey::ScriptStorageLabel));
        ImGui::RadioButton(Loc::t(Loc::LocKey::ScriptStorageEmbedded), &s_storage, 0);
        ImGui::SameLine();
        ImGui::RadioButton(Loc::t(Loc::LocKey::ScriptStorageExternal), &s_storage, 1);
        if (s_mode == 1 && s_storage == 0) {
            ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::ScriptImportHint));
        }

        if (s_mode == 0) {
            ImGui::Text("%s", Loc::t(Loc::LocKey::ScriptNameLabel));
            ImGui::SetNextItemWidth(220.0f);
            if (ImGui::InputText("##sname", s_name, sizeof(s_name))) {
                m_scriptDialogError.clear();
            }
            ImGui::Text("%s", Loc::t(Loc::LocKey::ScriptExtensionLabel));
            ImGui::SetNextItemWidth(220.0f);
            ImGui::Combo("##sext", &s_extension, "Luau (.luau)\0Luar (.luar)\0");
        } else {
            ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::ScriptPickHint));
        }

        if (!m_scriptDialogError.empty()) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.35f, 1.0f), "%s", m_scriptDialogError.c_str());
        }

        if (ImGui::Button(Loc::t(Loc::LocKey::OK), ImVec2(100, 0))) {
            std::string requestedName(s_name);
            if (s_mode == 0 && !isValidNewScriptName(requestedName)) {
                m_scriptDialogError = SCRIPT_NAME_ERROR;
            } else {
                m_scriptDialogError.clear();
                m_pickName     = requestedName;
                m_pickExtension = static_cast<ScriptExtension>(s_extension);
                m_pickParent   = m_pendingScriptParent;
                m_pickExisting = (s_mode == 1);
                m_pickEmbedded = (s_storage == 0);
                m_doPick       = true;
                m_pendingScriptParent.reset();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button(Loc::t(Loc::LocKey::Cancel), ImVec2(100, 0))) {
            m_pendingScriptParent.reset();
            m_pendingGroupTargets.clear();
            m_scriptDialogError.clear();
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }

    // ポップアップが閉じた後にフォルダ/ファイル選択を実行
    if (m_doPick) {
        m_doPick = false;
        std::string filePath;
        bool reopenDialog = false;

        auto reopenWithError = [this, &reopenDialog](const char* message) {
            m_scriptDialogError = message;
            m_pendingScriptParent = m_pickParent;
            m_openScriptDialog = true;
            reopenDialog = true;
        };

        if (m_pickExisting) {
            filePath = pickFile();
            if (!filePath.empty()) {
                std::error_code ec;
                std::filesystem::path absolutePath =
                    std::filesystem::absolute(std::filesystem::path(filePath), ec);
                if (!ec) filePath = absolutePath.string();
            }
        } else if (!m_pickEmbedded) {
            std::string folder = pickFolder();
            if (!folder.empty()) {
                std::error_code ec;
                std::filesystem::path folderPath =
                    std::filesystem::absolute(std::filesystem::path(folder), ec);
                if (ec) {
                    reopenWithError(SCRIPT_PATH_ERROR);
                } else {
                    std::filesystem::path scriptPath = folderPath / (m_pickName + scriptExtensionSuffix(m_pickExtension));
                    bool scriptExists = std::filesystem::exists(scriptPath, ec);
                    if (ec) {
                        reopenWithError(SCRIPT_PATH_ERROR);
                    } else if (scriptExists) {
                        reopenWithError(SCRIPT_EXISTS_ERROR);
                    } else {
                        std::ofstream stream(scriptPath, std::ios::out | std::ios::noreplace);
                        bool fileCreated = stream.is_open();
                        bool writeSucceeded = fileCreated;
                        if (writeSucceeded) {
                            if (m_pendingScriptClass == ScriptInsertClass::ModuleScript) {
                                // requireは返り値を要求するため、モジュールの雛形を書いておく
                                stream << "-- " << m_pickName << "\nlocal M = {}\n\nreturn M\n";
                            } else {
                                stream << "-- " << m_pickName << "\n";
                            }
                            writeSucceeded = stream.good();
                            stream.close();
                            writeSucceeded = writeSucceeded && !stream.fail();
                        }

                        if (!writeSucceeded) {
                            if (fileCreated) {
                                std::error_code removeError;
                                std::filesystem::remove(scriptPath, removeError);
                            }
                            reopenWithError(SCRIPT_WRITE_ERROR);
                        } else {
                            filePath = scriptPath.string();
                        }
                    }
                }
            }
        }

        std::string importedSource;
        if (m_pickEmbedded && m_pickExisting && !filePath.empty()) {
            std::ifstream input(filePath, std::ios::binary);
            if (!input.is_open()) {
                filePath.clear();
                reopenWithError("Unable to read the selected script file.");
            } else {
                importedSource.assign(std::istreambuf_iterator<char>(input),
                                      std::istreambuf_iterator<char>());
                if (input.bad()) {
                    filePath.clear();
                    reopenWithError("Unable to read the selected script file.");
                }
            }
        }

        const bool hasSource =
            m_pickEmbedded ? (!m_pickExisting || !filePath.empty()) : !filePath.empty();
        if (hasSource && m_pickParent && m_history) {
            if (!m_pickEmbedded) getPlatform().revealInFileManager(filePath);

            // 既存選択時はファイル名をスクリプト名にする
            if (m_pickExisting) {
                std::filesystem::path selectedPath(filePath);
                std::string fileName = selectedPath.filename().string();
                bool isLuar = selectedPath.extension() == ".luar";
                m_pickName = (selectedPath.extension().empty() || isLuar)
                    ? fileName
                    : selectedPath.stem().string();
            }

            std::shared_ptr<Script> script;
            switch (m_pendingScriptClass) {
                case ScriptInsertClass::LocalScript:  script = std::make_shared<LocalScript>(filePath);  break;
                case ScriptInsertClass::ModuleScript: script = std::make_shared<ModuleScript>(filePath); break;
                default:                              script = std::make_shared<Script>(filePath);       break;
            }
            script->Name = m_pickName;
            // 新規作成は選択した拡張子、既存ファイルはコンストラクタがPathの拡張子から決めた値を使う
            if (!m_pickExisting) script->ScriptExt = m_pickExtension;
            if (m_pickEmbedded) {
                if (!m_pickExisting) {
                    if (m_pendingScriptClass == ScriptInsertClass::ModuleScript) {
                        script->Source = "-- " + m_pickName +
                            "\nlocal M = {}\n\nreturn M\n";
                    } else {
                        script->Source = "-- " + m_pickName + "\n";
                    }
                } else {
                    script->Source = std::move(importedSource);
                }
                script->IsEmbedded = true;
                script->Path.clear();
                std::string error;
                if (!onCreateEmbeddedScript ||
                    !onCreateEmbeddedScript(script, error)) {
                    m_scriptDialogError = error.empty()
                        ? "Unable to create the embedded script working file."
                        : error;
                    m_pendingScriptParent = m_pickParent;
                    m_openScriptDialog = true;
                    m_pickParent.reset();
                    return;
                }
            }
            if (!m_pendingGroupTargets.empty()) {
                auto groupParent = m_pendingGroupTargets.front()->Parent.lock();
                if (groupParent) {
                    m_history->execute(std::make_unique<GroupInstancesCommand>(
                        groupParent, script, m_pendingGroupTargets));
                    selectedInstances = { script.get() };
                    selectedInstance = script.get();
                }
                m_pendingGroupTargets.clear();
            } else {
                m_history->execute(std::make_unique<AddInstanceCommand>(m_pickParent, script));
            }
        }
        m_pickParent.reset();
        if (filePath.empty() && !reopenDialog) m_pendingGroupTargets.clear();
        if (!reopenDialog) m_scriptDialogError.clear();
    }
}

void SceneHierarchyPanel::renderNewTerrainDialog() {
    if (m_openTerrainDialog) {
        ImGui::OpenPopup("###NewTerrain");
        m_openTerrainDialog = false;
    }
    if (ImGui::BeginPopupModal(
            "Terrain Data###NewTerrain", nullptr,
            ImGuiWindowFlags_AlwaysAutoResize)) {
        static char terrainName[128] = "Terrain";
        static int mode = 0;
        ImGui::RadioButton("Create new", &mode, 0);
        ImGui::SameLine();
        ImGui::RadioButton("Use existing", &mode, 1);
        ImGui::Separator();
        if (mode == 0) {
            ImGui::TextUnformatted("Terrain name");
            ImGui::SetNextItemWidth(240.0f);
            ImGui::InputText("##terrainName", terrainName, sizeof(terrainName));
            ImGui::TextDisabled("A parent folder will be selected next.");
        } else {
            ImGui::TextDisabled("Select an existing Terrain region directory.");
        }
        if (ImGui::Button("OK", ImVec2(100, 0))) {
            m_pendingTerrainName = terrainName;
            m_pickExistingTerrain = mode == 1;
            m_doPickTerrain = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0))) {
            m_pendingTerrainParent.reset();
            m_pendingGroupTargets.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (!m_doPickTerrain) return;
    m_doPickTerrain = false;
    const std::string selected = pickFolder();
    if (selected.empty() || !m_pendingTerrainParent || !m_history) {
        m_pendingTerrainParent.reset();
        m_pendingGroupTargets.clear();
        return;
    }

    std::filesystem::path dataPath(selected);
    if (!m_pickExistingTerrain) {
        if (m_pendingTerrainName.empty()) {
            RCBN_WARN("Terrain creation requires a non-empty name");
            m_pendingTerrainParent.reset();
            m_pendingGroupTargets.clear();
            return;
        }
        dataPath /= m_pendingTerrainName;
        std::error_code error;
        if (std::filesystem::exists(dataPath, error) &&
            !std::filesystem::is_empty(dataPath, error)) {
            RCBN_WARN("Terrain directory is not empty; refusing to overwrite: "
                      << dataPath.string());
            m_pendingTerrainParent.reset();
            m_pendingGroupTargets.clear();
            return;
        }
        if (!std::filesystem::create_directories(dataPath, error) && error) {
            RCBN_WARN("Failed to create Terrain directory: " << error.message());
            m_pendingTerrainParent.reset();
            m_pendingGroupTargets.clear();
            return;
        }
    }

    auto terrain = std::make_shared<Terrain>();
    terrain->Name = uniqueName(
        m_pendingTerrainParent,
        m_pendingTerrainName.empty() ? "Terrain" : m_pendingTerrainName);
    terrain->setDataPath(dataPath.string());
    if (!m_pendingGroupTargets.empty()) {
        auto groupParent = m_pendingGroupTargets.front()->Parent.lock();
        if (groupParent) {
            m_history->execute(std::make_unique<GroupInstancesCommand>(
                groupParent, terrain, m_pendingGroupTargets));
            selectedInstances = { terrain.get() };
            selectedInstance = terrain.get();
        }
        m_pendingGroupTargets.clear();
    } else {
        m_history->execute(std::make_unique<AddInstanceCommand>(
            m_pendingTerrainParent, terrain));
    }
    m_pendingTerrainParent.reset();
}

void SceneHierarchyPanel::openClassPicker(ClassPickerMode mode, Instance* inst) {
    if (!inst) return;
    m_classPickerMode = mode;
    m_classPickerParent.reset();
    m_classPickerTarget.reset();
    m_classPickerTargets.clear();
    if (mode == ClassPickerMode::Replace) {
        if (inst == systemRoot || inst == workspace || !inst->Parent.lock()) return;
        m_classPickerTarget = inst->shared_from_this();
    } else if (mode == ClassPickerMode::Insert) {
        m_classPickerParent = inst->shared_from_this();
    } else {
        bool inSelection = std::find(selectedInstances.begin(), selectedInstances.end(), inst)
                            != selectedInstances.end();
        const auto raw = (inSelection && selectedInstances.size() > 1)
            ? selectedInstances : std::vector<Instance*>{inst};
        for (Instance* target : raw) {
            if (!target || target == systemRoot || target == workspace) continue;
            auto parent = target->Parent.lock();
            if (!parent) continue;
            bool nested = false;
            for (auto p = target->Parent.lock(); p; p = p->Parent.lock())
                if (std::find(raw.begin(), raw.end(), p.get()) != raw.end()) { nested = true; break; }
            if (!nested) m_classPickerTargets.push_back(target->shared_from_this());
        }
        if (m_classPickerTargets.empty()) return;
    }
    std::fill(std::begin(m_classPickerSearch), std::end(m_classPickerSearch), '\0');
    m_classPickerSelected.clear();
    m_classPickerConfirmClass.clear();
    m_classPickerOpen = true;
    m_classPickerPopupRequested = true;
}

void SceneHierarchyPanel::renderClassPicker() {
    // Keep the popup lifecycle entry point small.  Rendering and action
    // handling live in a dedicated routine so callers cannot accidentally
    // couple picker state management to the surrounding hierarchy UI.
    renderClassPickerPopup();
}

void SceneHierarchyPanel::renderClassPickerPopup() {
    if (!m_classPickerOpen) return;
    bool popupRequestedThisFrame = false;
    if (m_classPickerPopupRequested) {
        const ImVec2 parentPos = ImGui::GetWindowPos();
        const ImVec2 parentSize = ImGui::GetWindowSize();
        const ImGuiViewport* mainViewport = ImGui::GetMainViewport();
        const ImVec2 workPos = mainViewport->WorkPos;
        const ImVec2 workSize = mainViewport->WorkSize;
        constexpr float pickerWidth = 400.0f;
        constexpr float pickerHeight = 520.0f;
        float x = parentPos.x + parentSize.x + 6.0f;
        if (x + pickerWidth > workPos.x + workSize.x)
            x = parentPos.x - pickerWidth - 6.0f;
        x = std::max(workPos.x, std::min(x, workPos.x + workSize.x - pickerWidth));
        const float y = std::max(workPos.y, std::min(parentPos.y,
            workPos.y + workSize.y - pickerHeight));
        ImGui::SetNextWindowViewport(mainViewport->ID);
        ImGui::SetNextWindowPos(ImVec2(x, y), ImGuiCond_Appearing);
        ImGui::OpenPopup("###InstanceClassPicker");
        m_classPickerPopupRequested = false;
        popupRequestedThisFrame = true;
    }
    if (!ImGui::BeginPopup("###InstanceClassPicker", ImGuiWindowFlags_AlwaysAutoResize)) {
        // OpenPopup is queued by Dear ImGui and may only become visible on the
        // next frame. Keep the picker state alive during that transition; the
        // previous code cleared it immediately and made the child popup vanish
        // after the Insert/Group/Replace row was clicked.
        if (!popupRequestedThisFrame && !ImGui::IsPopupOpen("###InstanceClassPicker")) {
            m_classPickerOpen = false;
            m_classPickerConfirmClass.clear();
            m_classPickerSelected.clear();
        }
        return;
    }
    ImGui::Text("%s", Loc::t(Loc::LocKey::InstancePickerSearch));
    ImGui::SetNextItemWidth(360.0f);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputText("##class-search", m_classPickerSearch, sizeof(m_classPickerSearch));
    GuiAutomation::registerLastItem("Explorer/ClassPicker/Search");
    const auto matches = InstanceCatalog::search(m_classPickerSearch);
    bool activateSelection = renderClassPickerEntries(matches);
    const bool hasIncompatibleReferences = previewClassPickerSelection();
    renderClassPickerReplacementConfirmation(hasIncompatibleReferences, activateSelection);
    if (matches.empty()) ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::InstancePickerNoResults));
    ImGui::Separator();
    const bool canConfirm = !m_classPickerSelected.empty();
    if (activateSelection && canConfirm &&
        (!hasIncompatibleReferences || m_classPickerConfirmClass == m_classPickerSelected)) {
        executeClassPickerSelection(m_classPickerSelected);
        ImGui::CloseCurrentPopup(); m_classPickerOpen = false; m_classPickerCloseParent = true;
    }
    ImGui::EndPopup();
}

bool SceneHierarchyPanel::executeClassPickerSelection(const std::string& selected) {
    if (m_classPickerMode == ClassPickerMode::Insert && m_classPickerParent) {
        if (selected == "Script" || selected == "LocalScript" || selected == "ModuleScript") {
            m_pendingScriptParent = m_classPickerParent;
            m_pendingScriptClass = selected == "Script" ? ScriptInsertClass::Script
                : (selected == "LocalScript" ? ScriptInsertClass::LocalScript : ScriptInsertClass::ModuleScript);
            m_scriptDialogError.clear();
            m_openScriptDialog = true;
            return true;
        }
        if (selected == "TextFile") {
            requestNewTextFile(m_classPickerParent);
            return true;
        }
        if (selected == "Terrain") {
            m_pendingTerrainParent = m_classPickerParent;
            m_openTerrainDialog = true;
            return true;
        }
        if (!m_history) return false;
        auto obj = InstanceCatalog::create(selected);
        if (obj && selected == "Attachment") {
            // 親へ追加するとワールド姿勢が保たれるため、カメラ前のspawn位置ではなく
            // 親の位置・向きに作って local を単位にする
            obj = Attachment::createAtParent(*m_classPickerParent);
        } else if (obj && obj->IsA("Spatial")) {
            static_cast<Spatial*>(obj.get())->setPosition(computeSpawnPos(m_user, workspace));
        }
        auto insertParent = m_classPickerParent;
        if (selected == "SurfaceMark" && insertParent->IsA("BaseCube") && workspace)
            insertParent = workspace->shared_from_this();
        if (selected == "Sound" && !AudioService::instance) obj.reset();
        if (!obj) return false;
        obj->Name = uniqueName(insertParent, selected);
        m_history->execute(std::make_unique<AddInstanceCommand>(insertParent, obj));
        return true;
    }
    if (m_classPickerMode == ClassPickerMode::Group && m_history && !m_classPickerTargets.empty()) {
        auto parent = m_classPickerTargets.front()->Parent.lock();
        if (!parent) return false;
        if (selected == "Script" || selected == "LocalScript" || selected == "ModuleScript") {
            m_pendingGroupTargets = m_classPickerTargets;
            m_pendingScriptParent = parent;
            m_pendingScriptClass = selected == "Script" ? ScriptInsertClass::Script
                : (selected == "LocalScript" ? ScriptInsertClass::LocalScript : ScriptInsertClass::ModuleScript);
            m_scriptDialogError.clear();
            m_openScriptDialog = true;
        } else if (selected == "Terrain") {
            m_pendingGroupTargets = m_classPickerTargets;
            m_pendingTerrainParent = parent;
            m_pendingTerrainName = "Terrain";
            m_openTerrainDialog = true;
        } else if (selected == "TextFile") {
            m_pendingGroupTargets = m_classPickerTargets;
            m_pendingTextFileParent = parent;
            m_openTextFileDialog = true;
        } else {
            auto group = InstanceCatalog::create(selected);
            if (!group) return false;
            group->Name = uniqueName(parent, selected);
            m_history->execute(std::make_unique<GroupInstancesCommand>(parent, group, m_classPickerTargets));
            selectedInstance = group.get();
            selectedInstances = {group.get()};
        }
        return true;
    }
    if (m_classPickerMode == ClassPickerMode::Replace && m_history && m_classPickerTarget) {
        auto parent = m_classPickerTarget->Parent.lock();
        if (!parent || selected == m_classPickerTarget->getClassName()) return false;
        m_history->execute(std::make_unique<ReplaceInstanceCommand>(
            parent, m_classPickerTarget, selected,
            [this](Instance* replacement) { selectedInstance = replacement; selectedInstances = {replacement}; },
            systemRoot ? systemRoot->shared_from_this()
                       : (workspace ? workspace->shared_from_this() : nullptr)));
        return true;
    }
    return false;
}

bool SceneHierarchyPanel::renderClassPickerReplacementConfirmation(
    bool hasIncompatibleReferences, bool& activateSelection) {
    const bool acknowledged = !m_classPickerSelected.empty() &&
        m_classPickerConfirmClass == m_classPickerSelected;
    if (activateSelection && hasIncompatibleReferences && !acknowledged) {
        m_classPickerConfirmClass.clear();
        activateSelection = false;
    }
    if (hasIncompatibleReferences && !acknowledged) {
        const bool confirmClicked = ImGui::Button(
            Loc::t(Loc::LocKey::InstancePickerReplaceAndClear));
        GuiAutomation::registerLastItem("Explorer/ClassPicker/ConfirmReplace");
        if (confirmClicked) {
            m_classPickerConfirmClass = m_classPickerSelected;
            activateSelection = true;
        }
        ImGui::SameLine();
        const bool cancelClicked = ImGui::Button(Loc::t(Loc::LocKey::InstancePickerCancel));
        GuiAutomation::registerLastItem("Explorer/ClassPicker/CancelReplace");
        if (cancelClicked) {
            m_classPickerConfirmClass.clear();
            m_classPickerSelected.clear();
        }
    }
    // Re-read state so a confirmation click can complete replacement this
    // frame rather than waiting for another selection event.
    return !m_classPickerSelected.empty() &&
        m_classPickerConfirmClass == m_classPickerSelected;
}

bool SceneHierarchyPanel::renderClassPickerEntries(
    const std::vector<InstanceCatalogEntry>& matches) {
    constexpr InstanceCategory categories[] = { InstanceCategory::Cubes, InstanceCategory::Effects,
        InstanceCategory::Environment, InstanceCategory::Gui, InstanceCategory::Physics,
        InstanceCategory::Values, InstanceCategory::Container, InstanceCategory::File,
        InstanceCategory::Script, InstanceCategory::Other };
    auto categoryName = [](InstanceCategory category) {
        switch (category) {
        case InstanceCategory::Cubes: return Loc::t(Loc::LocKey::CategoryCubes);
        case InstanceCategory::Effects: return Loc::t(Loc::LocKey::CategoryEffects);
        case InstanceCategory::Environment: return Loc::t(Loc::LocKey::CategoryEnvironment);
        case InstanceCategory::Gui: return Loc::t(Loc::LocKey::CategoryGui);
        case InstanceCategory::Physics: return Loc::t(Loc::LocKey::CategoryPhysicsConstraints);
        case InstanceCategory::Values: return Loc::t(Loc::LocKey::CategoryValue);
        case InstanceCategory::Container: return Loc::t(Loc::LocKey::CategoryContainer);
        case InstanceCategory::File: return Loc::t(Loc::LocKey::CategoryFile);
        case InstanceCategory::Script: return Loc::t(Loc::LocKey::CategoryScript);
        default: return Loc::t(Loc::LocKey::CategoryOther);
        }
    };
    auto categoryDescription = [](InstanceCategory category) {
        switch (category) {
        case InstanceCategory::Cubes: return Loc::t(Loc::LocKey::CategoryCubesDesc);
        case InstanceCategory::Effects: return Loc::t(Loc::LocKey::CategoryEffectsDesc);
        case InstanceCategory::Environment: return Loc::t(Loc::LocKey::CategoryEnvironmentDesc);
        case InstanceCategory::Gui: return Loc::t(Loc::LocKey::CategoryGuiDesc);
        case InstanceCategory::Physics: return Loc::t(Loc::LocKey::CategoryPhysicsConstraintsDesc);
        case InstanceCategory::Values: return Loc::t(Loc::LocKey::CategoryValueDesc);
        case InstanceCategory::Container: return Loc::t(Loc::LocKey::CategoryContainerDesc);
        case InstanceCategory::File: return Loc::t(Loc::LocKey::CategoryFileDesc);
        case InstanceCategory::Script: return Loc::t(Loc::LocKey::CategoryScriptDesc);
        default: return Loc::t(Loc::LocKey::CategoryOtherDesc);
        }
    };
    bool activate = false;
    for (const auto category : categories) {
        bool hasMatch = false;
        for (const auto& entry : matches)
            if (entry.category == category) { hasMatch = true; break; }
        if (!hasMatch) continue;
        const bool expanded = m_classPickerSearch[0] != '\0';
        ImGui::PushID(static_cast<int>(category));
        if (expanded) ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        const char* categoryKey = InstanceCatalog::categoryLabel(category);
        ImGui::PushID(categoryKey);
        const bool categoryOpen = ImGui::CollapsingHeader(
            categoryName(category), expanded ? ImGuiTreeNodeFlags_DefaultOpen : 0);
        GuiAutomation::registerLastItem(std::string("Explorer/ClassPicker/Category/") + categoryKey);
        if (categoryOpen) {
            ImGui::TextDisabled("%s", categoryDescription(category));
            ImGui::Separator();
            ImGui::PushID("ClassRows");
            for (const auto& entry : matches) {
                if (entry.category != category) continue;
                const bool sameReplace = m_classPickerMode == ClassPickerMode::Replace &&
                    m_classPickerTarget && entry.className == m_classPickerTarget->getClassName();
                if (ImGui::Selectable(entry.className.data(), m_classPickerSelected == entry.className,
                                      ImGuiSelectableFlags_NoAutoClosePopups |
                                          (sameReplace ? ImGuiSelectableFlags_Disabled : 0))) {
                    m_classPickerSelected = std::string(entry.className);
                    m_classPickerConfirmClass.clear();
                    activate = true;
                }
                GuiAutomation::registerLastItem(std::string("Explorer/ClassPicker/Class/") +
                                                std::string(entry.className));
            }
            ImGui::PopID();
        }
        ImGui::PopID();
        ImGui::PopID();
    }
    return activate;
}

bool SceneHierarchyPanel::previewClassPickerSelection() {
    if (m_classPickerMode != ClassPickerMode::Replace || !m_classPickerTarget ||
        m_classPickerSelected.empty()) return false;
    auto parent = m_classPickerTarget->Parent.lock();
    auto root = systemRoot ? systemRoot->shared_from_this()
                           : (workspace ? workspace->shared_from_this() : nullptr);
    auto previewReplacement = InstanceCatalog::create(m_classPickerSelected);
    ReplaceInstanceCommand preview(parent, m_classPickerTarget, m_classPickerSelected, {}, root);
    if (previewReplacement) preview.analyzeReferences(previewReplacement);
    if (preview.incompatibleReferenceOwners().empty()) return false;
    ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f),
                       Loc::t(Loc::LocKey::InstancePickerIncompatibleCount),
                       static_cast<int>(preview.incompatibleReferenceOwners().size()));
    for (const auto& owner : preview.incompatibleReferenceOwners())
        ImGui::BulletText("%s", owner.c_str());
    return true;
}

#if 0 // Legacy hierarchical insert menu retained only as historical reference.
void SceneHierarchyPanel::renderInsertMenu(Instance* inst) {
    auto parentSp = inst->shared_from_this();

    // ---- Cube系 ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryCubes))) {
        auto spawnPos = computeSpawnPos(m_user, workspace);

        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryCubesDesc));
        ImGui::Separator();
        tryInsertInstance<Cube>(m_history, "Cube", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<Cylinder>(m_history, "Cylinder", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<TriangularPrism>(m_history, "TriangularPrism", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<Wedge>(m_history, "Wedge", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<Truss>(m_history, "Truss", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<Seat>(m_history, "Seat", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<Sphere>(m_history, "Sphere", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<MeshCube>(m_history, "MeshCube", parentSp, spawnPos, Vector3(1, 1, 1));
        tryInsertInstance<LiquidCube>(m_history, "LiquidCube", parentSp, spawnPos, Vector3(4, 2, 4));
        tryInsertInstance<SpawnLocation>(m_history, "SpawnLocation", parentSp, spawnPos);

        ImGui::EndMenu();
    }

    // ---- 効果 ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryEffects))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryEffectsDesc));
        ImGui::Separator();
        if (ImGui::MenuItem("Sound", nullptr, false, AudioService::instance != nullptr) && m_history) {
            auto obj = std::make_shared<Sound>(*AudioService::instance);
            obj->Name = uniqueName(parentSp, "Sound");
            m_history->execute(std::make_unique<AddInstanceCommand>(parentSp, obj));
        }
        if (AudioService::instance == nullptr) {
            ImGui::SetItemTooltip("%s", Loc::t(Loc::LocKey::AudioServiceUnavailable));
        }
        tryInsertInstance<Decal>(m_history, "Decal", parentSp, 0, Face::Front);
        tryInsertInstance<Texture>(m_history, "Texture", parentSp, 0, Face::Front);
        if (ImGui::MenuItem("SurfaceMark") && m_history) {
            // SurfaceMark は BaseCube 所属ではなく、空間上の独立インスタンスとして配置する。
            auto surfaceParent = parentSp;
            if (surfaceParent->IsA("BaseCube") && workspace)
                surfaceParent = workspace->shared_from_this();
            auto mark = std::make_shared<SurfaceMark>(computeSpawnPos(m_user, workspace), Vector3(4, 4, 4));
            mark->Name = uniqueName(surfaceParent, "SurfaceMark");
            m_history->execute(std::make_unique<AddInstanceCommand>(surfaceParent, mark));
        }
        tryInsertInstance<PostEffect>(m_history, "PostEffect", parentSp);
        tryInsertInstance<ParticleEmitter>(m_history, "ParticleEmitter", parentSp);
        tryInsertInstance<Highlight>(m_history, "Highlight", parentSp);

        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryEnvironment))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryEnvironmentDesc));
        ImGui::Separator();

        tryInsertInstance<Workspace>(m_history, "Workspace", parentSp);
        tryInsertInstance<Weather>(m_history, "Weather", parentSp);
        if (ImGui::MenuItem("Terrain") && m_history) {
            m_pendingTerrainParent = parentSp;
            m_openTerrainDialog = true;
        }
        tryInsertInstance<Skybox>(m_history, "Skybox", parentSp);

        tryInsertInstance<Lighting>(m_history, "Lighting", parentSp);
        tryInsertInstance<PointLight>(m_history, "PointLight", parentSp);
        tryInsertInstance<SpotLight>(m_history, "SpotLight", parentSp);

        // Sun / Moon は空の円盤を描くだけの軽量Instance（位置はRendererがカメラ基準で決める）
        tryInsertInstance<Sun>(m_history, "Sun", parentSp);
        tryInsertInstance<Moon>(m_history, "Moon", parentSp);

        ImGui::EndMenu();
    }

    // ---- その他 ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryOther))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryOtherDesc));
        ImGui::Separator();

        // Script系はダイアログを開く特殊な挙動なのでそのまま
        if (ImGui::MenuItem("Script")) {
            m_pendingScriptParent = parentSp;
            m_openScriptDialog    = true;
            m_pendingScriptClass  = ScriptInsertClass::Script;
            m_scriptDialogError.clear();
        }
        if (ImGui::MenuItem("LocalScript")) {
            m_pendingScriptParent = parentSp;
            m_openScriptDialog    = true;
            m_pendingScriptClass  = ScriptInsertClass::LocalScript;
            m_scriptDialogError.clear();
        }
        if (ImGui::MenuItem("ModuleScript")) {
            m_pendingScriptParent = parentSp;
            m_openScriptDialog    = true;
            m_pendingScriptClass  = ScriptInsertClass::ModuleScript;
            m_scriptDialogError.clear();
        }
        
        tryInsertInstance<Folder>(m_history, "Folder", parentSp);
        if (ImGui::MenuItem("TextFile") && m_history)
            requestNewTextFile(parentSp);
        for (const auto& type : PhysicalFileInstanceRegistry::types()) {
            if (type.insertCategory != PhysicalFileInsertCategory::Other) continue;
            if (std::string(type.className) == "TextFile") continue;
            const std::string className(type.className);
            if (ImGui::MenuItem(className.c_str()) && m_history) {
                auto obj = PhysicalFileInstanceRegistry::create(type.className);
                if (!obj) continue;
                obj->Name = uniqueName(parentSp, className);
                m_history->execute(std::make_unique<AddInstanceCommand>(parentSp, obj));
            }
        }
        tryInsertInstance<Model>(m_history, "Model", parentSp, Vector3(0, 0, 0), Vector3(1, 1, 1));
        tryInsertInstance<Tool>(m_history, "Tool", parentSp, std::string("Tool"));



        tryInsertInstance<AppImage>(m_history, "AppImage", parentSp);
        tryInsertInstance<StarterCharacter>(m_history, "StarterCharacter", parentSp);
        tryInsertInstance<Humanoid>(m_history, "Humanoid", parentSp);
        tryInsertInstance<Animation>(m_history, "Animation", parentSp);
        tryInsertInstance<SignalEvent>(m_history, "SignalEvent", parentSp);

        ImGui::EndMenu();
    }

    // ---- GUI ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryGui))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryGuiDesc));
        ImGui::Separator();
        tryInsertInstance<TextLabel>(m_history, "TextLabel", parentSp);
        tryInsertInstance<TextButton>(m_history, "TextButton", parentSp);
        tryInsertInstance<SurfaceGui>(m_history, "SurfaceGui", parentSp);
        tryInsertInstance<Canvas>(m_history, "Canvas", parentSp);
        tryInsertInstance<BillboardGui>(m_history, "BillboardGui", parentSp);
        tryInsertInstance<ProximityPrompt>(m_history, "ProximityPrompt", parentSp);
        tryInsertInstance<ImageLabel>(m_history, "ImageLabel", parentSp);
        tryInsertInstance<ImageButton>(m_history, "ImageButton", parentSp);

        ImGui::EndMenu();
    }

    // ---- 物理制約 ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryPhysicsConstraints))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryPhysicsConstraintsDesc));
        ImGui::Separator();
        
        tryInsertInstance<Weld>(m_history, "Weld", parentSp);
        tryInsertInstance<Motor>(m_history, "Motor", parentSp);
        tryInsertInstance<Rod>(m_history, "Rod", parentSp);
        tryInsertInstance<BallSocket>(m_history, "BallSocket", parentSp);
        tryInsertInstance<NoCollision>(m_history, "NoCollision", parentSp);
        tryInsertInstance<Rope>(m_history, "Rope", parentSp);
        tryInsertInstance<Spring>(m_history, "Spring", parentSp);
        tryInsertInstance<PrismaticConstraint>(m_history, "PrismaticConstraint", parentSp);
        tryInsertInstance<Attachment>(m_history, "Attachment", parentSp);
        tryInsertInstance<Force>(m_history, "Force", parentSp);

        ImGui::EndMenu();
    }

    // ---- 値系インスタンス ----
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryValue))) {
        ImGui::TextDisabled("%s", Loc::t(Loc::LocKey::CategoryValueDesc));
        ImGui::Separator();

        tryInsertInstance<IntValue>(m_history, "IntValue", parentSp);
        tryInsertInstance<BoolValue>(m_history, "BoolValue", parentSp);
        tryInsertInstance<StringValue>(m_history, "StringValue", parentSp);
        tryInsertInstance<NumberValue>(m_history, "NumberValue", parentSp);
        tryInsertInstance<Vector3Value>(m_history, "Vector3Value", parentSp);
        tryInsertInstance<Color4Value>(m_history, "Color4Value", parentSp);
        tryInsertInstance<CFrameValue>(m_history, "CFrameValue", parentSp);
        tryInsertInstance<QuaternionValue>(m_history, "QuaternionValue", parentSp);
        tryInsertInstance<ObjectValue>(m_history, "ObjectValue", parentSp);

        ImGui::EndMenu();
    }
}

#endif

void SceneHierarchyPanel::renderContextMenu(Instance* inst) {
    if (!inst) return;

    if (inst->IsA("Camera")) {
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::MoveViewToCamera)) && onMoveViewToCamera) {
            onMoveViewToCamera(static_cast<Camera*>(inst));
        }
        ImGui::Separator();
    }

    if (m_instancesWithAssetRepairInSubtree.contains(inst)) {
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::AssetWarningsContextMenu))) {
            m_assetWarningsDialogInstance = inst->getFullPath();
            m_assetWarningsDialogMessages = collectAssetWarningMessages(inst);
            m_openAssetWarningsDialog = true;
        }
        GuiAutomation::registerLastItem("Explorer/Context/AssetWarnings");

        if (hasAssetRepairLabelInSubtree(inst) &&
            ImGui::MenuItem(Loc::t(Loc::LocKey::AssetWarningsAcknowledge))) {
            acknowledgeAssetRepairLabelsInSubtree(inst);
        }
        GuiAutomation::registerLastItem("Explorer/Context/AcknowledgeAssetWarnings");

        if (hasMissingAssetReferenceInSubtree(inst)) {
            ImGui::BeginDisabled();
            ImGui::MenuItem(Loc::t(Loc::LocKey::AssetWarningsFileReferenceHint));
            ImGui::EndDisabled();
        }
        ImGui::Separator();
    }

    // ---- Workspace 専用ボタン ----
    if (inst->IsA("Workspace")) {
        auto* ws = static_cast<Workspace*>(inst);
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::SwitchToWorkspace)) && onSwitchWorkspace) {
            onSwitchWorkspace(ws);
        }
        const bool openInNewViewportClicked =
            ImGui::MenuItem(Loc::t(Loc::LocKey::OpenInNewViewport));
        GuiAutomation::registerLastItem("Explorer/Context/OpenInNewViewport");
        if (openInNewViewportClicked && onOpenSecondaryViewport) {
            onOpenSecondaryViewport(ws);
        }
        ImGui::Separator();
    }

    const auto directChildren = SceneHierarchySelection::collectDirectChildren(*inst);
    const bool selectChildrenClicked = ImGui::MenuItem(
        Loc::t(Loc::LocKey::MenuSelectAllChildren), nullptr, false, !directChildren.empty());
    GuiAutomation::registerLastItem("Explorer/Context/SelectChildren");
    if (selectChildrenClicked) {
        selectedInstances = directChildren;
        selectedInstance = directChildren.back();
        m_selectionAnchor = selectedInstance;
    }

    ImGui::Separator();

    const bool insertClicked = ImGui::Selectable(Loc::t(Loc::LocKey::InsertObjectMenu), false, ImGuiSelectableFlags_DontClosePopups);
    GuiAutomation::registerLastItem("Explorer/Context/InsertObject");
    if (insertClicked)
        openClassPicker(ClassPickerMode::Insert, inst);

    // MaterialServiceには、画像マップと値を割り当て済みのMaterialプリセットを追加できる。
    if (inst->IsA("MaterialService") && m_history) {
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::MenuMaterialPresets))) {
            struct PresetEntry { MaterialPresets::Preset preset; Loc::LocKey label; const char* automationId; };
            static const PresetEntry ENTRIES[MaterialPresets::PRESET_COUNT] = {
                {MaterialPresets::Preset::RoughPlastic,   Loc::LocKey::PresetRoughPlastic,   "Explorer/Context/MaterialPreset/RoughPlastic"},
                {MaterialPresets::Preset::WoodPlanks,     Loc::LocKey::PresetWoodPlanks,     "Explorer/Context/MaterialPreset/WoodPlanks"},
                {MaterialPresets::Preset::ScratchedMetal, Loc::LocKey::PresetScratchedMetal, "Explorer/Context/MaterialPreset/ScratchedMetal"},
            };
            for (const PresetEntry& entry : ENTRIES) {
                const bool clicked = ImGui::MenuItem(Loc::t(entry.label));
                GuiAutomation::registerLastItem(entry.automationId);
                if (!clicked) continue;
                const auto parent = inst->shared_from_this();
                auto material = MaterialPresets::create(entry.preset);
                material->Name = uniqueName(parent, material->Name);
                m_history->execute(std::make_unique<AddInstanceCommand>(parent, material));
                selectedInstances = { material.get() };
                selectedInstance = material.get();
            }
            ImGui::EndMenu();
        }
    }

    const bool canReplace = inst != systemRoot && inst != workspace && inst->Parent.lock();
    if (!canReplace) ImGui::BeginDisabled();
    const bool replaceClicked = ImGui::Selectable(Loc::t(Loc::LocKey::InstancePickerTitleReplace), false,
                          ImGuiSelectableFlags_DontClosePopups);
    GuiAutomation::registerLastItem("Explorer/Context/ReplaceInstance");
    if (replaceClicked)
        openClassPicker(ClassPickerMode::Replace, inst);
    if (!canReplace) ImGui::EndDisabled();

    // Group selected nodes into a newly-created container.  A right-click on a
    // selected node applies to the whole selection; otherwise it applies only
    // to the clicked node (matching Delete/Copy behavior below).
    const bool groupClicked = ImGui::Selectable(Loc::t(Loc::LocKey::MenuGroup), false, ImGuiSelectableFlags_DontClosePopups);
    GuiAutomation::registerLastItem("Explorer/Context/Group");
    if (groupClicked && m_history)
        openClassPicker(ClassPickerMode::Group, inst);

    // Rebuild local coordinates from one immutable world-pose snapshot.  This
    // is deliberately a single command so the operation is fully undoable.
    std::vector<Instance*> coordinateRoots;
    for (Instance* target : selectedInstances) {
        if (!target) continue;
        bool covered = false;
        for (auto parent = target->Parent.lock(); parent; parent = parent->Parent.lock()) {
            if (std::find(selectedInstances.begin(), selectedInstances.end(), parent.get())
                    != selectedInstances.end()) {
                covered = true;
                break;
            }
        }
        if (!covered) coordinateRoots.push_back(target);
    }
    const bool canRecalculate = !readOnly && !coordinateRoots.empty() && m_history;
    const bool recalculateClicked = ImGui::MenuItem(
        Loc::t(Loc::LocKey::MenuRecalculateCoordinates), nullptr, false, canRecalculate);
    GuiAutomation::registerLastItem("Explorer/Context/RecalculateCoordinates");
    if (recalculateClicked) {
        std::vector<RecalculateSpatialCoordinatesCommand::Entry> entries;
        std::unordered_map<Spatial*, CFrame> worldSnapshot;
        std::function<void(Instance&)> collect = [&](Instance& node) {
            if (auto* spatial = dynamic_cast<Spatial*>(&node))
                worldSnapshot.emplace(spatial, spatial->getWorldCFrame());
            for (const auto& [_, child] : node.children)
                if (child) collect(*child);
        };
        for (Instance* root : coordinateRoots) if (root) collect(*root);

        for (const auto& [spatial, world] : worldSnapshot) {
            CFrame local = world;
            if (auto* parent = spatial->getCoordinateParent()) {
                auto it = worldSnapshot.find(parent);
                const CFrame parentWorld = it != worldSnapshot.end()
                    ? it->second : parent->getWorldCFrame();
                local = parentWorld.inverse() * world;
            }
            entries.push_back({
                std::static_pointer_cast<Spatial>(spatial->shared_from_this()),
                spatial->getCFrame(), local});
        }
        if (!entries.empty())
            m_history->execute(std::make_unique<RecalculateSpatialCoordinatesCommand>(
                std::move(entries)));
    }
#if 0 // Legacy hierarchical grouping menu.
    if (ImGui::BeginMenu(Loc::t(Loc::LocKey::MenuGroup)) && m_history) {
        bool inSelection = std::find(selectedInstances.begin(), selectedInstances.end(), inst)
                           != selectedInstances.end();
        std::vector<Instance*> rawTargets =
            (inSelection && selectedInstances.size() > 1) ? selectedInstances
                                                           : std::vector<Instance*>{inst};
        std::vector<std::shared_ptr<Instance>> targets;
        for (Instance* target : rawTargets) {
            if (!target || target == systemRoot) continue;
            auto parent = target->Parent.lock();
            if (!parent) continue;
            // Never include a descendant when one of its ancestors is selected.
            bool ancestorSelected = false;
            for (auto p = target->Parent.lock(); p; p = p->Parent.lock()) {
                if (std::find(rawTargets.begin(), rawTargets.end(), p.get()) != rawTargets.end()) {
                    ancestorSelected = true; break;
                }
            }
            if (!ancestorSelected) targets.push_back(target->shared_from_this());
        }
        auto makeGroup = [&](const char* base, auto factory) {
            if (!ImGui::MenuItem(base) || targets.empty()) return;
            auto parent = targets.front()->Parent.lock();
            if (!parent) return;
            for (auto p = parent; p; p = p->Parent.lock()) {
                if (std::find_if(targets.begin(), targets.end(), [&](const auto& t) {
                        return t.get() == p.get(); }) != targets.end()) return;
            }
            auto group = factory();
            group->Name = uniqueName(parent, base);
            m_history->execute(std::make_unique<GroupInstancesCommand>(
                parent, group, targets));
            selectedInstances = { group.get() };
            selectedInstance = group.get();
        };
        makeGroup("Model", [&] { return std::make_shared<Model>(Vector3(0, 0, 0), Vector3(1, 1, 1)); });
        makeGroup("Folder", [&] { return std::make_shared<Folder>(); });
        makeGroup("Tool", [&] { return std::make_shared<Tool>(std::string("Tool")); });
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryOther))) {
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryCubes))) {
            makeGroup("Cube", [&] { return std::make_shared<Cube>(Vector3(), Vector3(1,1,1)); });
            makeGroup("Cylinder", [&] { return std::make_shared<Cylinder>(Vector3(), Vector3(1,1,1)); });
            makeGroup("TriangularPrism", [&] { return std::make_shared<TriangularPrism>(Vector3(), Vector3(1,1,1)); });
            makeGroup("Wedge", [&] { return std::make_shared<Wedge>(Vector3(), Vector3(1,1,1)); });
            makeGroup("Truss", [&] { return std::make_shared<Truss>(Vector3(), Vector3(1,1,1)); });
            makeGroup("Seat", [&] { return std::make_shared<Seat>(Vector3(), Vector3(1,1,1)); });
            makeGroup("Sphere", [&] { return std::make_shared<Sphere>(Vector3(), Vector3(1,1,1)); });
            makeGroup("MeshCube", [&] { return std::make_shared<MeshCube>(Vector3(), Vector3(1,1,1)); });
            makeGroup("LiquidCube", [&] { return std::make_shared<LiquidCube>(Vector3(), Vector3(4,2,4)); });
            makeGroup("SpawnLocation", [&] { return std::make_shared<SpawnLocation>(Vector3()); });
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryEffects))) {
            if (AudioService::instance) makeGroup("Sound", [&] { return std::make_shared<Sound>(*AudioService::instance); });
            makeGroup("Decal", [&] { return std::make_shared<Decal>(std::string{}, Face::Front); });
            makeGroup("Texture", [&] { return std::make_shared<Texture>(std::string{}, Face::Front); });
            makeGroup("SurfaceMark", [&] { return std::make_shared<SurfaceMark>(Vector3(), Vector3(4, 4, 4)); });
            makeGroup("PostEffect", [&] { return std::make_shared<PostEffect>(); });
            makeGroup("ParticleEmitter", [&] { return std::make_shared<ParticleEmitter>(); });
            makeGroup("Highlight", [&] { return std::make_shared<Highlight>(); });
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryEnvironment))) {
            makeGroup("Workspace", [&] { return std::make_shared<Workspace>(); });
            makeGroup("Weather", [&] { return std::make_shared<Weather>(); });
            if (ImGui::MenuItem("Terrain") && !targets.empty()) {
                m_pendingGroupTargets = targets;
                m_pendingTerrainParent = targets.front()->Parent.lock();
                m_pendingTerrainName = "Terrain";
                m_openTerrainDialog = true;
            }
            makeGroup("Skybox", [&] { return std::make_shared<Skybox>(); });
            makeGroup("Lighting", [&] { return std::make_shared<Lighting>(); });
            makeGroup("PointLight", [&] { return std::make_shared<PointLight>(); });
            makeGroup("SpotLight", [&] { return std::make_shared<SpotLight>(); });
            makeGroup("Sun", [&] { return std::make_shared<Sun>(); });
            makeGroup("Moon", [&] { return std::make_shared<Moon>(); });
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryGui))) {
            makeGroup("TextLabel", [&] { return std::make_shared<TextLabel>(); });
            makeGroup("TextButton", [&] { return std::make_shared<TextButton>(); });
            makeGroup("SurfaceGui", [&] { return std::make_shared<SurfaceGui>(); });
            makeGroup("Canvas", [&] { return std::make_shared<Canvas>(); });
            makeGroup("BillboardGui", [&] { return std::make_shared<BillboardGui>(); });
            makeGroup("ProximityPrompt", [&] { return std::make_shared<ProximityPrompt>(); });
            makeGroup("ImageLabel", [&] { return std::make_shared<ImageLabel>(); });
            makeGroup("ImageButton", [&] { return std::make_shared<ImageButton>(); });
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryPhysicsConstraints))) {
            makeGroup("Weld", [&] { return std::make_shared<Weld>(); });
            makeGroup("Motor", [&] { return std::make_shared<Motor>(); });
            makeGroup("Rod", [&] { return std::make_shared<Rod>(); });
            makeGroup("BallSocket", [&] { return std::make_shared<BallSocket>(); });
            makeGroup("NoCollision", [&] { return std::make_shared<NoCollision>(); });
            makeGroup("Rope", [&] { return std::make_shared<Rope>(); });
            makeGroup("Spring", [&] { return std::make_shared<Spring>(); });
            makeGroup("PrismaticConstraint", [&] { return std::make_shared<PrismaticConstraint>(); });
            makeGroup("Attachment", [&] { return std::make_shared<Attachment>(); });
            makeGroup("Force", [&] { return std::make_shared<Force>(); });
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu(Loc::t(Loc::LocKey::CategoryValue))) {
            makeGroup("IntValue", [&] { return std::make_shared<IntValue>(); });
            makeGroup("BoolValue", [&] { return std::make_shared<BoolValue>(); });
            makeGroup("StringValue", [&] { return std::make_shared<StringValue>(); });
            makeGroup("NumberValue", [&] { return std::make_shared<NumberValue>(); });
            makeGroup("Vector3Value", [&] { return std::make_shared<Vector3Value>(); });
            makeGroup("Color4Value", [&] { return std::make_shared<Color4Value>(); });
            makeGroup("CFrameValue", [&] { return std::make_shared<CFrameValue>(); });
            makeGroup("QuaternionValue", [&] { return std::make_shared<QuaternionValue>(); });
            makeGroup("ObjectValue", [&] { return std::make_shared<ObjectValue>(); });
            ImGui::EndMenu();
        }
            if (ImGui::MenuItem("Script") && !targets.empty()) {
                m_pendingGroupTargets = targets;
                m_pendingScriptParent = targets.front()->Parent.lock();
                m_pendingScriptClass = ScriptInsertClass::Script;
                m_scriptDialogError.clear();
                m_openScriptDialog = true;
            }
            if (ImGui::MenuItem("LocalScript") && !targets.empty()) {
                m_pendingGroupTargets = targets;
                m_pendingScriptParent = targets.front()->Parent.lock();
                m_pendingScriptClass = ScriptInsertClass::LocalScript;
                m_scriptDialogError.clear();
                m_openScriptDialog = true;
            }
            if (ImGui::MenuItem("ModuleScript") && !targets.empty()) {
                m_pendingGroupTargets = targets;
                m_pendingScriptParent = targets.front()->Parent.lock();
                m_pendingScriptClass = ScriptInsertClass::ModuleScript;
                m_scriptDialogError.clear();
                m_openScriptDialog = true;
            }
            for (const auto& type : PhysicalFileInstanceRegistry::types()) {
                if (type.insertCategory != PhysicalFileInsertCategory::Other) continue;
                if (std::string(type.className) == "TextFile") continue;
                const std::string className(type.className);
                makeGroup(className.c_str(), [&] {
                    return PhysicalFileInstanceRegistry::create(type.className);
                });
            }
            makeGroup("AppImage", [&] { return std::make_shared<AppImage>(); });
            makeGroup("StarterCharacter", [&] { return std::make_shared<StarterCharacter>(); });
            makeGroup("Humanoid", [&] { return std::make_shared<Humanoid>(); });
            makeGroup("Animation", [&] { return std::make_shared<Animation>(); });
            makeGroup("SignalEvent", [&] { return std::make_shared<SignalEvent>(); });
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
    }

#endif

    ImGui::Separator();

    // --- Delete ---（右クリック対象が複数選択に含まれていれば選択中すべてを削除）
    if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuDelete), "BackSpace") && m_history) {
        bool inSelection = std::find(selectedInstances.begin(), selectedInstances.end(), inst)
                           != selectedInstances.end();
        std::vector<Instance*> targets =
            (inSelection && selectedInstances.size() > 1) ? selectedInstances
                                                          : std::vector<Instance*>{ inst };
        // 祖先が削除集合に含まれる子孫は除外（二重削除防止）
        auto ancestorInTargets = [&targets](Instance* x) {
            for (auto p = x->Parent.lock(); p; p = p->Parent.lock())
                if (std::find(targets.begin(), targets.end(), p.get()) != targets.end()) return true;
            return false;
        };
        auto group = std::make_unique<CompositeCommand>();
        for (Instance* target : targets) {
            if (!target || ancestorInTargets(target)) continue;
            auto parent = target->Parent.lock();
            if (!parent) continue;
            auto it = parent->children.find(target->Name);
            if (it == parent->children.end()) continue;
            group->add(std::make_unique<RemoveInstanceCommand>(parent, target->Name, it->second));
        }
        if (!group->empty()) {
            m_history->execute(std::move(group));
            selectedInstances.clear();
            selectedInstance = nullptr;
        }
    }

    ImGui::Separator();

    // --- Copy（選択中すべて。祖先が選択済みの子孫は除外） ---
    if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuCopy), "Ctrl+C") && m_clipboard) {
        m_clipboard->clear();
        if (!selectedInstances.empty()) {
            std::vector<std::shared_ptr<Instance>> roots;
            auto ancestorSel = [&](Instance* x) {
                for (auto p = x->Parent.lock(); p; p = p->Parent.lock())
                    if (std::find(selectedInstances.begin(), selectedInstances.end(), p.get())
                        != selectedInstances.end()) return true;
                return false;
            };
            for (Instance* s : selectedInstances)
                if (s && !ancestorSel(s)) roots.push_back(s->shared_from_this());
            *m_clipboard = Instance::cloneForest(roots);
        } else {
            m_clipboard->push_back(inst->cloneTree());
        }
    }

    // clipboard 全要素を parent 配下へ追加する複合コマンドを実行（1 Undo）
    auto pasteAll = [&](std::shared_ptr<Instance> parent) {
        if (!parent || !m_history) return;
        auto group = std::make_unique<CompositeCommand>();
        std::unordered_set<std::string> taken;
        auto clones = Instance::cloneForest(*m_clipboard);
        for (auto& cloned : clones) {
            std::string name = SceneHierarchyPanel::uniqueName(parent, cloned->Name, &taken);
            cloned->Name = name;
            taken.insert(name);
            group->add(std::make_unique<AddInstanceCommand>(parent, cloned));
        }
        if (!group->empty()) m_history->execute(std::move(group));
    };

    bool canPaste = m_clipboard && !m_clipboard->empty();
    // --- Paste (sibling) ---
    if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuPaste), "Ctrl+V", false, canPaste) && m_history) {
        if (auto parent = inst->Parent.lock()) pasteAll(parent);
    }

    // --- Paste as Child ---
    if (ImGui::MenuItem(Loc::t(Loc::LocKey::MenuPasteAsChild), "Ctrl+Shift+V", false, canPaste) && m_history) {
        pasteAll(inst->shared_from_this());
    }

    // --- アセット(.rcaet)の書き出し・読み込み ---
    if (m_assetDialogs) {
        ImGui::Separator();
        // Delete/Copyと同じ規則: 右クリック対象が複数選択に含まれていれば選択中すべて
        const bool inSelection = std::find(selectedInstances.begin(), selectedInstances.end(), inst)
                                 != selectedInstances.end();
        const std::vector<Instance*> exportTargets =
            (inSelection && selectedInstances.size() > 1) ? selectedInstances
                                                          : std::vector<Instance*>{ inst };
        const bool canExport = AssetDialogs::canExport(exportTargets);
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::AssetMenuExport), nullptr, false, canExport)) {
            m_assetDialogs->requestExport(exportTargets);
        }
        GuiAutomation::registerLastItem("Explorer/Context/ExportAsset");
        if (ImGui::MenuItem(Loc::t(Loc::LocKey::AssetMenuImport))) {
            m_assetDialogs->requestImport(inst->shared_from_this());
        }
        GuiAutomation::registerLastItem("Explorer/Context/ImportAsset");
    }

    renderClassPicker();
    if (m_classPickerCloseParent) {
        ImGui::CloseCurrentPopup();
        m_classPickerCloseParent = false;
    }
}
