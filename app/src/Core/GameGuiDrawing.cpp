#include "include/Core/GameGuiDrawing.hpp"
#include "include/Core/ScreenGuiLayout.hpp"
#include "include/Core/SystemState.hpp"
#include "include/Instances/BaseCube.hpp"
#include "include/Instances/BillboardGui.hpp"
#include "include/Instances/GuiButton.hpp"
#include "include/Instances/ProximityPrompt.hpp"
#include "include/Instances/ScreenGuiObject.hpp"
#include "include/Instances/Tool.hpp"
#include "include/Instances/Workspace.hpp"
#include "include/Instances/FontFile.hpp"
#include "include/Core/User.hpp"
#include "include/Util/AssetPath.hpp"
#include "include/Util/AssetGuard.hpp"
#include "include/Util/FrameProfiler.hpp"
#include "include/imgui/imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <functional>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

static Instance* sceneRoot(Instance* node) {
    if (!node) return nullptr;
    while (auto parent = node->Parent.lock()) node = parent.get();
    return node;
}

static FontFile* findFontFile(Instance* node, const std::string& reference) {
    if (!node) return nullptr;
    const std::string normalized = AssetPath::normalize(reference);
    for (auto& [name, child] : node->getChildren()) {
        (void)name;
        if (child->getClassName() == "FontFile") {
            auto* file = static_cast<FontFile*>(child.get());
            if (AssetPath::normalize(file->getWorkspaceRelativePath()) == normalized ||
                AssetPath::normalize(file->getFullPath()) == normalized ||
                file->Name == reference) {
                return file;
            }
        }
        if (auto* result = findFontFile(child.get(), reference)) return result;
    }
    return nullptr;
}

static std::filesystem::path resolveStoredFontPath(const std::string& storedPath) {
    return AssetPath::resolveAgainst(
        storedPath, AssetPath::sceneAssetBaseDirectory()).lexically_normal();
}
static void drawGuiText(ImDrawList* dl, ScreenGuiObject* sgo, const TextContent& content,
                        float px, float py, float sw, float sh,
                        ImU32 col, const GameGuiDrawing::Resources& resources,
                        float textScaleY = 1.0f, bool fitToBounds = false)
{
    if (sw <= 0.0f || sh <= 0.0f) return;

    ImFont* font = resources.font ? resources.font(sgo) : ImGui::GetFont();

    const char* text = content.Text.c_str();
    float size = ((sgo->FontSize > 0.f && !content.TextScaled)
        ? sgo->FontSize : ImGui::GetFontSize()) * textScaleY;
    if (size <= 0.0f) return;

    // 左右の余白はImGui論理ピクセル。極端に小さいWorldパネルでも負の描画領域にしない。
    const float paddingX = (std::min)(4.0f, sw * 0.5f);
    const float availableWidth = (std::max)(0.0f, sw - paddingX * 2.0f);
    ImVec2 textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);

    if ((content.TextScaled || fitToBounds) && textSize.x > 0.0f && textSize.y > 0.0f) {
        float fitScale = (std::min)(availableWidth / textSize.x, sh / textSize.y);
        if (!content.TextScaled) fitScale = (std::min)(1.0f, fitScale);  // fitToBoundsは縮小のみ
        size *= (std::max)(0.0f, fitScale);
        if (size <= 0.0f) return;
        textSize = font->CalcTextSizeA(size, FLT_MAX, 0.0f, text);
    }

    float textY = py + (std::max)(0.0f, (sh - textSize.y) * 0.5f);
    if (content.YAlignment == TextYAlignment::Top) textY = py;
    else if (content.YAlignment == TextYAlignment::Bottom) textY = py + sh - textSize.y;

    // ImGuiのAddTextは複数行を左にしか揃えないため、行ごとに幅を測って横位置を決める
    const ImVec4 textClipRect(px, py, px + sw, py + sh);
    const char* lineBegin = text;
    const char* textEnd = text + content.Text.size();
    float lineY = textY;
    while (lineBegin <= textEnd) {
        const char* lineEnd = std::find(lineBegin, textEnd, '\n');
        const float lineWidth = font->CalcTextSizeA(size, FLT_MAX, 0.0f, lineBegin, lineEnd).x;
        float lineX = px + paddingX;
        if (content.XAlignment == TextXAlignment::Center) lineX = px + (sw - lineWidth) * 0.5f;
        else if (content.XAlignment == TextXAlignment::Right) lineX = px + sw - paddingX - lineWidth;
        if (lineEnd > lineBegin)
            dl->AddText(font, size, ImVec2(lineX, lineY), col, lineBegin, lineEnd, 0.0f, &textClipRect);
        lineY += size;
        if (lineEnd == textEnd) break;
        lineBegin = lineEnd + 1;
    }
}

static ImU32 toImCol(const Color4& c) {
    return IM_COL32((int)(c.r*255), (int)(c.g*255), (int)(c.b*255), (int)(c.a*255));
}

static void drawGuiContent(ImDrawList* dl, ScreenGuiObject* sgo,
                           float px, float py, float sw, float sh,
                           const std::function<void(GuiButton*)>* onActivated,
                           const GameGuiDrawing::Resources& resources,
                           float textScaleY = 1.0f,
                           bool fitTextToBounds = false) {
    if (!sgo || !sgo->Visible) return;

    ImVec2 tl(px, py), br(px + sw, py + sh);
    if (sgo->BackgroundColor.a > 0.001f)
        dl->AddRectFilled(tl, br, toImCol(sgo->BackgroundColor));
    if (resources.image && sgo->imageContent()) {
        const ImTextureRef image = resources.image(sgo);
        if (image.GetTexID() != ImTextureID_Invalid) {
            const ImVec2 uv0 = resources.flipImageY ? ImVec2(0, 1) : ImVec2(0, 0);
            const ImVec2 uv1 = resources.flipImageY ? ImVec2(1, 0) : ImVec2(1, 1);
            dl->AddImage(image, tl, br, uv0, uv1);
        }
    }
    if (auto* txt = sgo->textContent(); txt && !txt->Text.empty() &&
        txt->TextColor.a > 0.001f)
        drawGuiText(dl, sgo, *txt, px, py, sw, sh, toImCol(txt->TextColor),
                    resources, textScaleY, fitTextToBounds);
    if (onActivated && *onActivated && sw > 0.0f && sh > 0.0f &&
        sgo->Active && sgo->IsA("GuiButton")) {
        // ID はインスタンスポインタ由来（同名インスタンスの ID 衝突防止）
        ImGui::SetCursorScreenPos(tl);
        std::string btnId = "##btn_" + std::to_string(reinterpret_cast<uintptr_t>(sgo));
        ImGui::InvisibleButton(btnId.c_str(), ImVec2(sw, sh));
        if (ImGui::IsItemClicked())
            (*onActivated)(static_cast<GuiButton*>(sgo));
    }
}

static void drawScreenGuiElement(ImDrawList* dl, ScreenGuiObject* sgo,
                                  float vpX, float vpY, float vpW, float vpH,
                                  const Vector2& scale,
    const std::function<void(GuiButton*)>& onActivated,
    const GameGuiDrawing::Resources& resources,
    bool inputEnabled) {
    if (!sgo->Visible) return;

    const ScreenGuiLayout::Rect rect = ScreenGuiLayout::computeRect(*sgo, vpX, vpY, vpW, vpH, scale);
    const float px = rect.x, py = rect.y, sw = rect.w, sh = rect.h;
    const float scaleY = scale.y;

    ImVec2 tl(px, py);
    ImVec2 br(px + sw, py + sh);

    // FontSizeは論理値として保持し、画面GUIの描画時だけ既存の
    // BaseResolution比率を適用する。文字の高さに対応するY倍率を使う。
    drawGuiContent(dl, sgo, px, py, sw, sh,
                   inputEnabled ? &onActivated : nullptr, resources, scaleY);

    // ホバー判定（TextLabel/TextButton 共通）: 入った瞬間に Hovered を発火
    if (inputEnabled && SystemState::get().isPlaying) {
        bool hovered = ImGui::IsMouseHoveringRect(tl, br);
        if (hovered && !sgo->m_wasHovered && sgo->Hovered)
            sgo->Hovered->fire();
        if (!hovered && sgo->m_wasHovered && sgo->IsA("GuiButton"))
            static_cast<GuiButton*>(sgo)->HoverEnded->fire();
        sgo->m_wasHovered = hovered;
    }
}

static void drawScreenGuiShared(Workspace& ws, float vpX, float vpY, float vpW, float vpH,
                                bool uniformPixelScale,
                                const GameGuiDrawing::Resources& resources,
                                const std::function<void(GuiButton*)>& onButtonActivated,
                                bool inputEnabled) {
    FrameProfiler::get().addCount("treeGuiNodes", static_cast<long long>(ws.getRenderScreenGuiObjects().size()));
    // ZIndex 昇順（小 = 背面）
    const std::vector<ScreenGuiObject*> elements = ScreenGuiLayout::collectScreenElements(ws);
    if (elements.empty()) return;

    // Norm::Pixel 要素のスケール係数: System.BaseResolution に対する現在のビューポート比率
    // System が見つからない/BaseResolutionが不正な場合は 1.0（従来どおりピクセル等倍）にフォールバック
    const Vector2 scale = ScreenGuiLayout::pixelScale(ws, vpW, vpH, uniformPixelScale);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (auto* sgo : elements) {
        drawScreenGuiElement(dl, sgo, vpX, vpY, vpW, vpH, scale,
                             onButtonActivated, resources, inputEnabled);
    }
}

static bool worldToScreen(const Matrix4& view, const Matrix4& proj,
                           float wx, float wy, float wz,
                           float vpX, float vpY, float vpW, float vpH,
                           float& outX, float& outY) {
    // view * [wx,wy,wz,1]  (column-major)
    float vx = view.m[0]*wx + view.m[4]*wy + view.m[8]*wz  + view.m[12];
    float vy = view.m[1]*wx + view.m[5]*wy + view.m[9]*wz  + view.m[13];
    float vz = view.m[2]*wx + view.m[6]*wy + view.m[10]*wz + view.m[14];
    float vw = view.m[3]*wx + view.m[7]*wy + view.m[11]*wz + view.m[15];

    // proj * [vx,vy,vz,vw]
    float cx = proj.m[0]*vx + proj.m[4]*vy + proj.m[8]*vz  + proj.m[12]*vw;
    float cy = proj.m[1]*vx + proj.m[5]*vy + proj.m[9]*vz  + proj.m[13]*vw;
    float cw = proj.m[3]*vx + proj.m[7]*vy + proj.m[11]*vz + proj.m[15]*vw;

    if (cw <= 0.001f) return false;

    float ndcX =  cx / cw;
    float ndcY =  cy / cw;
    outX = (ndcX + 1.0f) * 0.5f * vpW + vpX;
    outY = (1.0f - ndcY) * 0.5f * vpH + vpY;
    return true;
}

struct BillboardLayout {
    float centerX = 0.0f;
    float centerY = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float scaleX = 1.0f;
    float scaleY = 1.0f;
};

static bool computeBillboardLayout(const Matrix4& view, const Matrix4& proj,
                                   const BillboardGui& billboard, const Vector3& center,
                                   float vpX, float vpY, float vpW, float vpH,
                                   BillboardLayout& out) {
    if (billboard.Size.x <= 0.0f || billboard.Size.y <= 0.0f) return false;

    if (!worldToScreen(view, proj, center.x, center.y, center.z,
                       vpX, vpY, vpW, vpH, out.centerX, out.centerY)) {
        return false;
    }

    // view行列の1行目/2行目はワールド座標をカメラright/upへ変換する係数。
    // 軸ベクトルを取り出して、カメラ平面上のワールド矩形を作る。
    Vector3 cameraRight(view.m[0], view.m[4], view.m[8]);
    Vector3 cameraUp(view.m[1], view.m[5], view.m[9]);
    cameraRight = cameraRight.normalize();
    cameraUp = cameraUp.normalize();

    float leftX, leftY, rightX, rightY;
    Vector3 left = center - cameraRight * (billboard.Size.x * 0.5f);
    Vector3 right = center + cameraRight * (billboard.Size.x * 0.5f);
    if (!worldToScreen(view, proj, left.x, left.y, left.z,
                       vpX, vpY, vpW, vpH, leftX, leftY)
        || !worldToScreen(view, proj, right.x, right.y, right.z,
                          vpX, vpY, vpW, vpH, rightX, rightY)) {
        return false;
    }

    float topX, topY, bottomX, bottomY;
    Vector3 top = center + cameraUp * (billboard.Size.y * 0.5f);
    Vector3 bottom = center - cameraUp * (billboard.Size.y * 0.5f);
    if (!worldToScreen(view, proj, top.x, top.y, top.z,
                       vpX, vpY, vpW, vpH, topX, topY)
        || !worldToScreen(view, proj, bottom.x, bottom.y, bottom.z,
                          vpX, vpY, vpW, vpH, bottomX, bottomY)) {
        return false;
    }

    out.width = std::abs(rightX - leftX);
    out.height = std::abs(bottomY - topY);
    if (out.width <= 0.0f || out.height <= 0.0f) return false;
    out.scaleX = out.width / billboard.Size.x;
    out.scaleY = out.height / billboard.Size.y;
    return true;
}

static void drawWorldGuiChildren(ImDrawList* dl, WorldGuiObject* wgo,
                                  float panelX, float panelY, float panelW, float panelH,
                                  const std::function<void(GuiButton*)>& onActivated,
                                  const GameGuiDrawing::Resources& resources,
                                  bool inputEnabled,
                                  float pixelScaleX = 1.0f, float pixelScaleY = 1.0f,
                                  bool worldMode = false) {
    // 子GUIが親パネルより大きい場合も、BillboardGuiのキャンバス外へ描画しない。
    dl->PushClipRect(ImVec2(panelX, panelY), ImVec2(panelX + panelW, panelY + panelH), true);
    for (auto& [name, child] : wgo->getChildren()) {
        if (!child->IsA("ScreenGuiObject")) continue;
        auto* sgo = static_cast<ScreenGuiObject*>(child.get());
        if (!sgo->Visible) continue;
        if (!sgo->hasRenderableContent() && !sgo->IsA("GuiButton")) continue;
        // Norm は WorldGui パネル内の相対座標として扱う
        float origNormX = sgo->Position.x, origNormY = sgo->Position.y;
        float origSizeX = sgo->Size.x,     origSizeY = sgo->Size.y;
        Norm origNorm = sgo->NormType;

        // パネル座標にオーバーライドして描画
        float px = (origNorm == Norm::Scale)
            ? origNormX * panelW + panelX
            : origNormX * pixelScaleX + panelX;
        float py = (origNorm == Norm::Scale)
            ? origNormY * panelH + panelY
            : origNormY * pixelScaleY + panelY;
        float sw = (origNorm == Norm::Scale) ? origSizeX * panelW : origSizeX * pixelScaleX;
        float sh = (origNorm == Norm::Scale) ? origSizeY * panelH : origSizeY * pixelScaleY;

        drawGuiContent(dl, sgo, px, py, sw, sh,
                       inputEnabled ? &onActivated : nullptr, resources,
                       worldMode ? pixelScaleY : 1.0f,
                       /*fitTextToBounds=*/true);
    }
    dl->PopClipRect();
}

static ImGuiKey promptKey(const std::string& keyCode) {
    std::string key = keyCode;
    std::transform(key.begin(), key.end(), key.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (key.length() == 1 && key[0] >= 'A' && key[0] <= 'Z')
        return static_cast<ImGuiKey>(ImGuiKey_A + key[0] - 'A');
    if (key.length() == 1 && key[0] >= '0' && key[0] <= '9')
        return static_cast<ImGuiKey>(ImGuiKey_0 + key[0] - '0');
    if (key == "SPACE") return ImGuiKey_Space;
    if (key == "ENTER") return ImGuiKey_Enter;
    if (key == "SHIFT" || key == "LEFT_SHIFT") return ImGuiKey_LeftShift;
    if (key == "CTRL" || key == "LEFT_CONTROL" || key == "CONTROL") return ImGuiKey_LeftCtrl;
    if (key == "ALT" || key == "LEFT_ALT") return ImGuiKey_LeftAlt;
    return ImGuiKey_E;
}

static void drawWorldGuiShared(Workspace& ws, const GameGuiRenderContext& context,
                               const std::function<void(GuiButton*)>& onButtonActivated,
                               const GameGuiDrawing::Resources& resources,
                               bool inputEnabled) {
    const float vpX = context.viewportX;
    const float vpY = context.viewportY;
    const float vpW = context.viewportWidth;
    const float vpH = context.viewportHeight;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    bool anyPromptHeld = false;

    for (WorldGuiObject* wgo : ws.getRenderWorldGuiObjects()) {
        if (!wgo || wgo->getClassName() == "SurfaceGui") continue; // 3D フェイス描画に移行
        auto parent = wgo->Parent.lock();
        if (!parent || !parent->IsA("BaseCube")) continue;
        FrameProfiler::get().addCount("surfaceGuiChildrenVisited", 1);
        BaseCube* cube = static_cast<BaseCube*>(parent.get());
        if (!wgo->Visible) continue;

        CFrame cubeWorldCFrame = cube->getWorldCFrame();
        Vector3 guiCenterOffset(0.0f, 0.0f, 0.0f);

            // BillboardGui / ProximityPromptのOffsetは親BaseCubeのローカル座標。
            BillboardGui* billboard = nullptr;
            if (wgo->IsA("BillboardGui")) {
                billboard = static_cast<BillboardGui*>(wgo);
                guiCenterOffset += billboard->Offset;
            }

            Vector3 guiCenter = cubeWorldCFrame.pointToWorld(guiCenterOffset);

            bool isProximityPrompt = (wgo->getClassName() == "ProximityPrompt");
            ProximityPrompt* pp = isProximityPrompt ? static_cast<ProximityPrompt*>(wgo) : nullptr;

            if (pp) {
                if (!pp->Enabled) continue;
                if (!SystemState::get().isPlaying) continue;

                // 距離チェック
                User* localUser = User::getInstance();
                if (!localUser || !localUser->humanoid) continue;
                auto root = localUser->humanoid->getRootPart();
                if (!root) continue;

                Vector3 playerPos = root->getWorldPosition();
                Vector3 cubePos = guiCenter;
                float dist = (playerPos - cubePos).length();
                if (dist > pp->MaxActivationDistance) {
                    pp->m_elapsedTime = 0.0f;
                    pp->m_isHolding = false;
                    pp->m_hasTriggered = false;
                    continue;
                }

                // キー入力判定と状態更新
                const float dt = ImGui::GetIO().DeltaTime;

                const bool isKeyPressed = inputEnabled && SystemState::get().viewportFocused &&
                    ImGui::IsKeyDown(promptKey(pp->KeyboardKeyCode));

                if (isKeyPressed) {
                    pp->m_isHolding = true;
                    anyPromptHeld = true;
                    if (!pp->m_hasTriggered) {
                        pp->m_elapsedTime += dt;
                        if (pp->HoldDuration <= 0.0f) {
                            pp->m_elapsedTime = 0.0f;
                            pp->m_hasTriggered = true;
                            if (pp->Triggered) pp->Triggered->fire();
                        } else if (pp->m_elapsedTime >= pp->HoldDuration) {
                            pp->m_elapsedTime = pp->HoldDuration;
                            pp->m_hasTriggered = true;
                            if (pp->Triggered) pp->Triggered->fire();
                        }
                    }
                } else if (inputEnabled) {
                    pp->m_isHolding = false;
                    pp->m_hasTriggered = false;
                    pp->m_elapsedTime = 0.0f;
                }
            }

            BillboardLayout billboardLayout;
            float sx, sy;
            float pw = wgo->Size.x, ph = wgo->Size.y;
            float childScaleX = 1.0f, childScaleY = 1.0f;
            bool worldSizeMode = billboard && billboard->SizeMode == BillboardSizeMode::World;
            if (worldSizeMode) {
                if (!computeBillboardLayout(context.view, context.projection, *billboard, guiCenter,
                                             vpX, vpY, vpW, vpH, billboardLayout)) {
                    continue;
                }
                sx = billboardLayout.centerX;
                sy = billboardLayout.centerY;
                pw = billboardLayout.width;
                ph = billboardLayout.height;
                childScaleX = billboardLayout.scaleX;
                childScaleY = billboardLayout.scaleY;
            } else {
                if (!worldToScreen(context.view, context.projection, guiCenter.x, guiCenter.y, guiCenter.z,
                                   vpX, vpY, vpW, vpH, sx, sy)) continue;
            }

            // パネル描画: スクリーン座標 (sx,sy) を中心にサイズを配置
            float panelX = sx - pw * 0.5f;
            float panelY = sy - ph * 0.5f;

            if (pp) {
                float promptScale = worldSizeMode ? (std::min)(childScaleX, childScaleY) : 1.0f;
                ImFont* promptFont = resources.font
                    ? resources.font(pp) : ImGui::GetFont();
                if (!promptFont) promptFont = ImGui::GetFont();
                const Color4& bg = pp->BackgroundColor;
                ImU32 bgCol = IM_COL32((int)(bg.r*255),(int)(bg.g*255),(int)(bg.b*255),(int)(bg.a*255));
                dl->AddRectFilled(ImVec2(panelX, panelY), ImVec2(panelX+pw, panelY+ph), bgCol, 8.0f * promptScale);
                dl->AddRect(ImVec2(panelX, panelY), ImVec2(panelX+pw, panelY+ph), IM_COL32(255,255,255,80),
                            8.0f * promptScale, 0, 1.5f * promptScale);

                float textY = panelY + 8.0f * promptScale;
                const float promptFontSizeBase = pp->FontSize > 0.0f
                    ? pp->FontSize : ImGui::GetFontSize();
                const float promptFontSize = promptFontSizeBase * promptScale;
                if (!pp->ObjectText.empty()) {
                    ImVec2 baseTextSize = promptFont->CalcTextSizeA(
                        promptFontSizeBase, FLT_MAX, 0.0f, pp->ObjectText.c_str());
                    ImVec2 textSize(baseTextSize.x * promptScale, baseTextSize.y * promptScale);
                    dl->AddText(promptFont, promptFontSize,
                                ImVec2(panelX + (pw - textSize.x)*0.5f, textY),
                                IM_COL32(200,200,200,255), pp->ObjectText.c_str());
                    textY += textSize.y + 4.0f * promptScale;
                }

                std::string actionStr = "[" + pp->KeyboardKeyCode + "] " + pp->ActionText;
                ImVec2 baseActionSize = promptFont->CalcTextSizeA(
                    promptFontSizeBase, FLT_MAX, 0.0f, actionStr.c_str());
                ImVec2 actionSize(baseActionSize.x * promptScale, baseActionSize.y * promptScale);
                dl->AddText(promptFont, promptFontSize,
                            ImVec2(panelX + (pw - actionSize.x)*0.5f, textY),
                            IM_COL32(255,255,255,255), actionStr.c_str());

                if (pp->HoldDuration > 0.0f) {
                    float progress = pp->m_elapsedTime / pp->HoldDuration;
                    if (progress > 1.0f) progress = 1.0f;

                    float barMargin = 12.0f * promptScale;
                    float barY = panelY + ph - 12.0f * promptScale;
                    float barW = pw - barMargin * 2.0f;
                    float barH = 5.0f * promptScale;
                    dl->AddRectFilled(ImVec2(panelX + barMargin, barY), ImVec2(panelX + barMargin + barW, barY + barH), IM_COL32(50,50,50,255), 2.0f * promptScale);
                    if (progress > 0.0f) {
                        dl->AddRectFilled(ImVec2(panelX + barMargin, barY), ImVec2(panelX + barMargin + barW * progress, barY + barH), IM_COL32(100,255,100,255), 2.0f * promptScale);
                    }
                }

                drawWorldGuiChildren(dl, wgo, panelX, panelY, pw, ph, onButtonActivated,
                                     resources, inputEnabled,
                                     childScaleX, childScaleY, worldSizeMode);
                continue;
            }

            const Color4& bg = wgo->BackgroundColor;
            ImU32 bgCol = IM_COL32((int)(bg.r*255),(int)(bg.g*255),(int)(bg.b*255),(int)(bg.a*255));
            dl->AddRectFilled(ImVec2(panelX, panelY), ImVec2(panelX+pw, panelY+ph), bgCol);

            drawWorldGuiChildren(dl, wgo, panelX, panelY, pw, ph, onButtonActivated,
                                 resources, inputEnabled,
                                 childScaleX, childScaleY, worldSizeMode);
    }

    if (inputEnabled && SystemState::get().isPlaying) {
        SystemState::get().inputState = anyPromptHeld
            ? InputState::ProximityPrompt
            : InputState::Gameplay;
    }
}

static void drawToolHotbar(User& user, float vpX, float vpY, float vpW, float vpH) {
    if (!user.currentTool) return;

    struct SlotEntry { int index; Tool* tool; };
    std::vector<SlotEntry> visible;
    for (int i = 0; i < 10; i++) {
        if (user.Slots[i]) visible.push_back({ i, user.Slots[i].get() });
    }
    if (visible.empty()) return;

    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float boxW = 56.0f, boxH = 56.0f, spacing = 8.0f, bottomMargin = 20.0f;
    float totalW = visible.size() * boxW + (visible.size() - 1) * spacing;
    float startX = vpX + (vpW - totalW) * 0.5f;
    float boxY   = vpY + vpH - boxH - bottomMargin;

    for (size_t n = 0; n < visible.size(); n++) {
        const SlotEntry& entry = visible[n];
        float boxX = startX + n * (boxW + spacing);
        bool isEquipped = (entry.index == user.currentSlotIndex);

        ImU32 bgCol = isEquipped ? IM_COL32(60, 60, 30, 220) : IM_COL32(20, 20, 20, 180);
        dl->AddRectFilled(ImVec2(boxX, boxY), ImVec2(boxX + boxW, boxY + boxH), bgCol, 6.0f);

        ImU32 borderCol = isEquipped ? IM_COL32(255, 220, 80, 255) : IM_COL32(255, 255, 255, 80);
        float borderThickness = isEquipped ? 2.5f : 1.5f;
        dl->AddRect(ImVec2(boxX, boxY), ImVec2(boxX + boxW, boxY + boxH), borderCol, 6.0f, 0, borderThickness);

        std::string keyLabel = (entry.index == 9) ? "0" : std::to_string(entry.index + 1);
        ImVec2 keySize = ImGui::CalcTextSize(keyLabel.c_str());
        dl->AddText(ImVec2(boxX + (boxW - keySize.x) * 0.5f, boxY + 4.0f), IM_COL32(200, 200, 200, 255), keyLabel.c_str());

        const std::string& nameLabel = entry.tool->Name;
        ImVec2 nameSize = ImGui::CalcTextSize(nameLabel.c_str());
        dl->AddText(ImVec2(boxX + (boxW - nameSize.x) * 0.5f, boxY + boxH - nameSize.y - 4.0f), IM_COL32(255, 255, 255, 255), nameLabel.c_str());
    }
}

namespace GameGuiDrawing {

void draw(Workspace& workspace, User* user, const GameGuiRenderContext& context,
          const Resources& resources,
          const std::function<void(GuiButton*)>& onButtonActivated,
          bool inputEnabled) {
    FrameProfiler::Scope treeGui("treeGui");
    if (user && context.recordUserViewport && inputEnabled) {
        const ImVec2 origin = ImGui::GetWindowViewport()->Pos;
        user->setGameViewport(
            context.viewportX, context.viewportY,
            context.viewportWidth, context.viewportHeight, context.projectionAspect,
            context.cameraPosition, context.cameraForward, context.cameraRight, context.cameraUp,
            context.viewportX + context.viewportWidth * 0.5f - origin.x,
            context.viewportY + context.viewportHeight * 0.5f - origin.y,
            context.viewportWidth > 0.0f && context.viewportHeight > 0.0f);
    }
    const auto viewportActivation = [&](GuiButton* button) {
        const ImVec2 mouse = ImGui::GetMousePos();
        const ScreenGuiLayout::Rect area{context.viewportX, context.viewportY,
                                         context.viewportWidth, context.viewportHeight};
        if (onButtonActivated && area.contains(mouse.x, mouse.y)) {
            onButtonActivated(button);
        }
    };
    drawScreenGuiShared(workspace, context.viewportX, context.viewportY,
                        context.viewportWidth, context.viewportHeight,
                        context.uniformPixelScale, resources, viewportActivation,
                        inputEnabled);
    drawWorldGuiShared(workspace, context, viewportActivation, resources, inputEnabled);
    if (user) {
        drawToolHotbar(*user, context.viewportX, context.viewportY,
                       context.viewportWidth, context.viewportHeight);
    }
}

void drawContent(ImDrawList* drawList, ScreenGuiObject* element,
                 float x, float y, float width, float height,
                 const Resources& resources) {
    if (!drawList) {
        RCBN_ERROR("GameGuiDrawing::drawContent received a null ImDrawList");
        return;
    }
    drawGuiContent(drawList, element, x, y, width, height, nullptr, resources);
}

void drawNoSignal(const GameGuiRenderContext& context) {
    const ImVec2 origin(context.viewportX, context.viewportY);
    const ImVec2 end(origin.x + context.viewportWidth, origin.y + context.viewportHeight);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddRectFilled(origin, end, IM_COL32(30, 70, 170, 255));
    const char* label = "No Signal";
    const ImVec2 size = ImGui::CalcTextSize(label);
    draw->AddText(ImVec2((origin.x + end.x - size.x) * 0.5f,
                         (origin.y + end.y - size.y) * 0.5f), IM_COL32_WHITE, label);
}

void setDrawDataViewport(ImDrawData& drawData, float x, float y,
                         float width, float height) {
    drawData.DisplayPos = ImVec2(x, y);
    drawData.DisplaySize = ImVec2(width, height);
}

} // namespace GameGuiDrawing

namespace GameGuiDrawing {

GameGuiRenderContext makeContext(
    float viewportX, float viewportY, float viewportWidth, float viewportHeight,
    const Vector3& cameraPosition, const Vector3& cameraForward,
    const Vector3& cameraRight, const Vector3& cameraUp,
    float projectionAspect, bool recordUserViewport) {
    GameGuiRenderContext context;
    context.viewportX = viewportX;
    context.viewportY = viewportY;
    context.viewportWidth = viewportWidth;
    context.viewportHeight = viewportHeight;
    context.projectionAspect = projectionAspect > 0.0f
        ? projectionAspect
        : ((viewportWidth > 0.0f && viewportHeight > 0.0f)
            ? viewportWidth / viewportHeight : 1.0f);
    context.cameraPosition = cameraPosition;
    context.cameraForward = cameraForward;
    context.cameraRight = cameraRight;
    context.cameraUp = cameraUp;
    context.view = Matrix4::LookAt(
        cameraPosition, cameraPosition + cameraForward, cameraUp);
    context.projection = Matrix4::Perspective(
        45.0f, context.projectionAspect, 0.1f, 10000.0f);
    context.recordUserViewport = recordUserViewport;
    return context;
}

std::filesystem::path customFontPath(GuiObject& object) {
    if (object.FontFile.empty()) return {};
    auto* file = findFontFile(sceneRoot(&object), object.FontFile);
    if (!file || file->Path.empty()) return {};
    return resolveStoredFontPath(file->Path);
}

// ImGui's narrow fopen path cannot open Unicode FontFile paths on Windows.
ImFont* addCustomFont(const std::filesystem::path& fontPath) {
    const std::string storedPath = AssetPath::toStored(fontPath);
    if (!AssetGuard::allow(storedPath)) return nullptr;

    std::ifstream input(fontPath, std::ios::binary | std::ios::ate);
    if (!input) return nullptr;

    const std::streamsize size = input.tellg();
    if (size <= 100 || size > std::numeric_limits<int>::max()) return nullptr;

    void* data = IM_ALLOC(static_cast<size_t>(size));
    if (!data) return nullptr;

    input.seekg(0, std::ios::beg);
    if (!input.read(static_cast<char*>(data), size)) {
        IM_FREE(data);
        return nullptr;
    }

    ImFontConfig config;
    config.FontDataOwnedByAtlas = true;
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF(
        data, static_cast<int>(size), 22.0f, &config,
        ImGui::GetIO().Fonts->GetGlyphRangesJapanese());
}

} // namespace GameGuiDrawing
