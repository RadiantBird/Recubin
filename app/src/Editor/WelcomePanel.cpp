#include <Editor/WelcomePanel.hpp>
#include <Editor/Localization.hpp>
#include <Editor/UiHelpers.hpp>
#include <Util/Logger.hpp>
#include <Util/AssetPath.hpp>
#include <algorithm>
#include <filesystem>

// ===================================================
//  WelcomePanel 実装
// ===================================================

WelcomePanel::WelcomePanel() : EditorPanel("###Welcome") {}

WelcomePanel::~WelcomePanel() = default;

void WelcomePanel::setLogoImage(ImTextureRef image, int width, int height) {
    m_logoImage = image;
    m_logoWidth = width;
    m_logoHeight = height;
    m_logoLoadAttempted = true;
}

void WelcomePanel::onRender() {
    if (dockspaceId != 0) ImGui::SetNextWindowDockID(dockspaceId, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(480, 320), ImGuiCond_FirstUseEver);
    // 開いた直後(起動時・メニューから再表示)は前面のタブとして表示する。
    // 前フレームに描画されていなければ「開いた直後」とみなす。
    // 起動直後はドックのタブバーが再生成され、保存済みの選択タブ(ビューポート)で
    // フォーカス結果が上書きされるため、1回の要求では前面にならない。
    // タブバーが安定するまで数フレーム連続で要求する。
    constexpr int FOCUS_REQUEST_FRAMES = 10;
    const int frame = ImGui::GetFrameCount();
    if (m_lastRenderFrame < 0 || frame - m_lastRenderFrame > 1) m_focusRequestFramesLeft = FOCUS_REQUEST_FRAMES;
    m_lastRenderFrame = frame;
    // ポップアップ(クラッシュ復旧のモーダルなど)が開いている間は要求しない。ImGuiは
    // ウィンドウへフォーカスすると、その上のポップアップを閉じてしまう。要求は残し、
    // ポップアップが閉じてから前面にする。
    const bool popupOpen = ImGui::IsPopupOpen(
        nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
    if (m_focusRequestFramesLeft > 0 && !popupOpen) {
        ImGui::SetNextWindowFocus();
        --m_focusRequestFramesLeft;
    }
    if (!ImGui::Begin(title.c_str(), &isOpen)) {
        ImGui::End();
        return;
    }

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const bool nativeLogo = m_logoImage.GetTexID() != ImTextureID_Invalid;
    const bool hasLogo = nativeLogo;
    const float logoWidth = hasLogo
        ? std::min(500.0f, std::max(0.0f, available.x)) : 0.0f;
    const float logoHeight = logoWidth * static_cast<float>(m_logoHeight) /
        static_cast<float>(m_logoWidth == 0 ? 1 : m_logoWidth);
    constexpr float buttonWidth = 240.0f;
    constexpr float preferredCardWidth = 272.0f;
    const float cardWidth = std::max(buttonWidth, std::min(preferredCardWidth, available.x));
    const float groupWidth = std::max(cardWidth, logoWidth);
    const ImVec2 framePadding = ImGui::GetStyle().FramePadding;
    const ImVec2 messageSize = ImGui::CalcTextSize(Loc::t(Loc::LocKey::WelcomeMessage),
        nullptr, false, std::max(0.0f, cardWidth - framePadding.x * 2.0f));
    const float itemSpacing = ImGui::GetStyle().ItemSpacing.y;
    const float buttonHeight = ImGui::GetFrameHeight();
    const float cardHeight = framePadding.y * 2.0f + messageSize.y
        + buttonHeight * 3.0f + itemSpacing * 3.0f;
    const float groupHeight = (logoHeight > 0.0f ? logoHeight + itemSpacing : 0.0f)
        + cardHeight;
    ImGui::SetCursorPos(ImVec2(
        ImGui::GetCursorPosX() + std::max(0.0f, (available.x - groupWidth) * 0.5f),
        ImGui::GetCursorPosY() + std::max(0.0f, (available.y - groupHeight) * 0.5f)));

    ImGui::BeginGroup();
    if (hasLogo) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (groupWidth - logoWidth) * 0.5f);
        ImGui::Image(m_logoImage, ImVec2(logoWidth, logoHeight));
    }
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (groupWidth - cardWidth) * 0.5f);
    const bool lightSurface = EditorUi::glassPalette().lightSurface;
    ImGui::PushStyleColor(ImGuiCol_FrameBg, lightSurface
        ? ImVec4(0.93f, 0.98f, 1.0f, 1.0f) : ImVec4(0.10f, 0.16f, 0.30f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Border, lightSurface
        ? ImVec4(0.55f, 0.74f, 0.90f, 1.0f) : ImVec4(0.24f, 0.34f, 0.55f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
    if (ImGui::BeginChild("##WelcomeActions", ImVec2(cardWidth, cardHeight),
        ImGuiChildFlags_FrameStyle, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::SetCursorPosX(std::max(framePadding.x, (cardWidth - messageSize.x) * 0.5f));
        ImGui::TextWrapped("%s", Loc::t(Loc::LocKey::WelcomeMessage));
        const float buttonStartX = std::max(framePadding.x, (cardWidth - buttonWidth) * 0.5f);
        ImGui::SetCursorPosX(buttonStartX);

        if (ImGui::Button(Loc::t(Loc::LocKey::WelcomeBtnNew), ImVec2(buttonWidth, 0))) {
            if (onNewScene) onNewScene();
            isOpen = false;
        }

        bool canContinue = !lastScenePath.empty() && std::filesystem::exists(AssetPath::fromStored(lastScenePath));
        ImGui::SetCursorPosX(buttonStartX);
        if (!canContinue) ImGui::BeginDisabled();
        if (ImGui::Button(Loc::t(Loc::LocKey::WelcomeBtnContinue), ImVec2(buttonWidth, 0))) {
            if (onLoadLast) onLoadLast();
            isOpen = false;
        }
        if (!canContinue) ImGui::EndDisabled();
        if (canContinue) ImGui::SetItemTooltip("%s", lastScenePath.c_str());

        ImGui::SetCursorPosX(buttonStartX);
        if (ImGui::Button(Loc::t(Loc::LocKey::WelcomeBtnOpen), ImVec2(buttonWidth, 0))) {
            if (onOpenScene && onOpenScene()) isOpen = false;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);

    ImGui::EndGroup();
    ImGui::End();
}
