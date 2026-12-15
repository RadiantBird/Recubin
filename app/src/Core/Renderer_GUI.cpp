#include "include/Core/Renderer.hpp"
#include "include/Core/GameGuiDrawing.hpp"
#include "include/Core/SurfaceGuiDrawing.hpp"
#include "include/Core/SystemState.hpp"
#include "include/Core/ScreenGuiLayout.hpp"
#include "include/Instances/Workspace.hpp"
#include "include/Instances/ScreenGuiObject.hpp"
#include "include/Instances/FontFile.hpp"
#include "include/Instances/GuiButton.hpp"
#include "include/Instances/WorldGuiObject.hpp"
#include "include/Instances/SurfaceGui.hpp"
#include "include/Instances/BillboardGui.hpp"
#include "include/Instances/ProximityPrompt.hpp"
#include "include/Instances/BaseCube.hpp"
#include "include/Instances/System.hpp"
#include "include/Instances/ChatService.hpp"
#include "include/imgui/imgui.h"
#include "include/imgui/imgui_impl_opengl3.h"
#include "include/Util/AssetPath.hpp"
#include "include/Util/FrameProfiler.hpp"
#include "include/Util/Logger.hpp"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>

static std::string pathToUtf8(const std::filesystem::path& path) {
    const std::u8string value = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(value.data()), value.size());
}

ImFont* Renderer::loadGuiFont(ScreenGuiObject* sgo) {
    if (!sgo) return ImGui::GetFont();

    const auto fontPath = sgo->UseFontFile ? GameGuiDrawing::customFontPath(*sgo)
                                          : std::filesystem::path{};
    if (fontPath.empty()) {
        RCBN_WARN("FontFile reference could not be resolved: " << sgo->FontFile);
        return ImGui::GetFont();
    }

    std::error_code ec;
    if (!std::filesystem::exists(fontPath, ec) || ec) {
        RCBN_WARN("FontFile TTF/OTF not found: " << pathToUtf8(fontPath));
        return ImGui::GetFont();
    }

    const std::wstring cacheKey = fontPath.lexically_normal().wstring();
    auto cached = m_guiFontCache.find(cacheKey);
    if (cached != m_guiFontCache.end()) {
        return cached->second ? cached->second : ImGui::GetFont();
    }

    ImFont* loaded = GameGuiDrawing::addCustomFont(fontPath);
    m_guiFontCache[cacheKey] = loaded;
    if (!loaded) {
        RCBN_WARN("Failed to load FontFile: " << pathToUtf8(fontPath));
        return ImGui::GetFont();
    }
    return loaded;
}

void Renderer::prepareGuiFonts(Workspace& workspace) {
    FrameProfiler::Scope treeGuiFonts("treeGuiFonts");
    for (ScreenGuiObject* guiObject : workspace.getRenderScreenGuiObjects()) {
        FrameProfiler::get().addCount("treeGuiNodes", 1);
        if (guiObject->UseFontFile)
            loadGuiFont(guiObject);
    }
}

ImFont* Renderer::resolveGuiFont(ScreenGuiObject* sgo) {
    if (!sgo) return ImGui::GetFont();

    if (!sgo->UseFontFile) {
        switch (sgo->Font) {
            case SystemFont::DotGothic16:
                return m_dotGothicGuiFont ? m_dotGothicGuiFont : ImGui::GetFont();
            case SystemFont::Default:
            default:
                if (m_mplusGuiFont) return m_mplusGuiFont;
                return m_systemDefaultGuiFont ? m_systemDefaultGuiFont : ImGui::GetFont();
        }
    }

    const auto fontPath = GameGuiDrawing::customFontPath(*sgo);
    if (fontPath.empty()) return ImGui::GetFont();
    const std::wstring cacheKey = fontPath.lexically_normal().wstring();
    const auto cached = m_guiFontCache.find(cacheKey);
    return cached != m_guiFontCache.end() && cached->second
        ? cached->second
        : ImGui::GetFont();
}

void Renderer::renderRuntimeChat(float vpX, float vpY, float vpW, float vpH) {
    if (auto service = m_chatService.lock()) m_chatOverlay.render(*service, vpX, vpY, vpW, vpH);
}

// ===================================================
//  ScreenGui 1 要素の描画
// ===================================================
// テキストを要素矩形内へ TextXAlignment/TextYAlignment に従って描画する。
// FontSize>0 なら指定サイズ、0 なら既定サイズを使う。
// TextScaled なら FontSize を無視し、矩形いっぱいに収まる最大サイズへ拡大・縮小する。
// BillboardGuiの子ではfitToBoundsを有効にし、指定サイズを上限として文字列全体を収める。




static GameGuiDrawing::Resources legacyGuiResources() {
    GameGuiDrawing::Resources resources;
    resources.flipImageY = true;
    resources.font = [](ScreenGuiObject* element) {
        return Renderer::instance ? Renderer::instance->resolveGuiFont(element)
                                   : ImGui::GetFont();
    };
    resources.image = [](ScreenGuiObject* element) {
        auto* image = element ? element->imageContent() : nullptr;
        if (!image || !image->textureID) return ImTextureRef();
        return ImTextureRef((ImTextureID)(uintptr_t)image->textureID.glName());
    };
    return resources;
}

// 背景+画像+文字+（任意）ボタン当たり判定の共通描画。
// Screen直描画 / SurfaceGuiベイク / BillboardGuiパネル の3系統で共用する。
// onActivated が null のときは非対話（ベイク用: InvisibleButton を発行しない）




// ===================================================
//  SurfaceGui → FBO テクスチャへのベイク
//  ImGui フレーム内（NewFrame〜EndFrame）で呼ぶこと
// ===================================================
void Renderer::bakeSurfaceGui(SurfaceGui* sg) {
    if (!sg || !sg->Visible) return;

    const bool drawSurfaceBackground = sg->hasRenderableOwnContent();
    if (!drawSurfaceBackground && !sg->hasRenderableDirectChild()) return;

    SurfaceGuiLayout L;
    if (!computeSurfaceGuiLayout(*sg, L)) return;
    float cW = L.cW, cH = L.cH;
    int   w  = L.w,  h  = L.h;
    float scale = L.scale, offX = L.offX, offY = L.offY;

    const std::uint64_t contentSignature =
        sg->computeRenderContentSignature(ImGui::GetFontSize());
    const bool canReuse =
        sg->m_fboID != 0 &&
        sg->m_texID &&
        sg->m_texW == w &&
        sg->m_texH == h &&
        sg->m_hasBakedContentSignature &&
        sg->m_bakedContentSignature == contentSignature;
    if (canReuse) {
        FrameProfiler::get().addCount("surfaceGuiReused", 1);
        return;
    }

    FrameProfiler::Scope bakeProfile("surfaceGuiBakes");

    // GL状態はFBO/テクスチャの作成より前に保存する。初回ベイクでも
    // 呼び出し元のFramebuffer/Texture bindingを破壊しない。
    GLint prevFBO = 0;
    GLint prevTexture = 0;
    GLint vp[4] = {};
    GLfloat prevClearColor[4] = {};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetFloatv(GL_COLOR_CLEAR_VALUE, prevClearColor);

    // FBO / テクスチャの作成・リサイズ
    if (sg->m_fboID == 0 || !sg->m_texID ||
        sg->m_texW != w || sg->m_texH != h) {
        if (sg->m_fboID) { glDeleteFramebuffers(1, &sg->m_fboID); sg->m_fboID = 0; }
        GfxTextures::destroy(sg->m_texID);
        sg->m_hasBakedContentSignature = false;

        // 色は sokol の描画先テクスチャ。FBO は段階 3b まで生 GL のまま、その GL 名を付ける。
        GfxTextures::Desc bakeDesc;
        bakeDesc.width = w;
        bakeDesc.height = h;
        bakeDesc.renderTarget = true;
        bakeDesc.filter = GfxTextures::Filter::Linear;
        bakeDesc.label = "SurfaceGui bake";
        sg->m_texID = GfxTextures::create(bakeDesc);

        glGenFramebuffers(1, &sg->m_fboID);
        glBindFramebuffer(GL_FRAMEBUFFER, sg->m_fboID);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                               GL_TEXTURE_2D, sg->m_texID.glName(), 0);

        sg->m_texW = w; sg->m_texH = h;
    }

    glBindFramebuffer(GL_FRAMEBUFFER, sg->m_fboID);
    const GLenum framebufferStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (framebufferStatus != GL_FRAMEBUFFER_COMPLETE) {
        RCBN_WARN("SurfaceGui FBO is incomplete: path=" << sg->getFullPath()
                  << " status=" << static_cast<unsigned int>(framebufferStatus)
                  << " size=" << w << "x" << h);
        sg->m_hasBakedContentSignature = false;
        glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
        glBindTexture(GL_TEXTURE_2D, prevTexture);
        glViewport(vp[0], vp[1], vp[2], vp[3]);
        glClearColor(
            prevClearColor[0], prevClearColor[1],
            prevClearColor[2], prevClearColor[3]);
        return;
    }

    glViewport(0, 0, w, h);
    const Color4 clearColor = drawSurfaceBackground
        ? sg->BackgroundColor
        : Color4(0.0f, 0.0f, 0.0f, 0.0f);
    glClearColor(clearColor.r, clearColor.g, clearColor.b, clearColor.a);
    glClear(GL_COLOR_BUFFER_BIT);

    // スクリーンパイプラインに乗らない独立リスト（GetDrawListSharedDataを渡せばアクセス違反なし）
    ImDrawList _ownDl(ImGui::GetDrawListSharedData());
    _ownDl._ResetForNewFrame();
    ImDrawList* dl = &_ownDl;
    dl->PushClipRect(ImVec2(0.f, 0.f), ImVec2((float)w, (float)h), false);
    // ImGui 1.92+ may replace/grow the font-atlas texture while CalcTextSizeA()
    // or AddText() requests a previously unused size/glyph. Keep the atlas
    // reference (not a snapshot of its current GL id) on this external draw
    // list so ImGui can retarget commands created before that growth.
    dl->PushTexture(ImGui::GetIO().Fonts->TexRef);

    for (auto& [name, child] : sg->getChildren()) {
        (void)name;
        FrameProfiler::get().addCount("surfaceGuiChildrenVisited", 1);
        if (!SurfaceGui::isRenderableDirectChild(child.get())) continue;
        auto* sgo = static_cast<ScreenGuiObject*>(child.get());

        // キャンバス座標 → FBO 座標（均一スケール + オフセット）
        float cx = (sgo->NormType == Norm::Scale) ? sgo->Position.x * cW : sgo->Position.x;
        float cy = (sgo->NormType == Norm::Scale) ? sgo->Position.y * cH : sgo->Position.y;
        float csw = (sgo->NormType == Norm::Scale) ? sgo->Size.x * cW : sgo->Size.x;
        float csh = (sgo->NormType == Norm::Scale) ? sgo->Size.y * cH : sgo->Size.y;

        float px = offX + cx  * scale;
        float py = offY + cy  * scale;
        float sw = csw * scale;
        float sh = csh * scale;

        GameGuiDrawing::Resources resources = legacyGuiResources();
        GameGuiDrawing::drawContent(dl, sgo, px, py, sw, sh, resources);
    }

    dl->PopTexture();
    dl->PopClipRect();

    bool bakeSucceeded = true;

    // 頂点がある場合のみ FBO にレンダリング
    if (dl->VtxBuffer.Size > 0) {
        ImDrawData dd{};
        dd.Valid            = true;
        dd.DisplayPos       = ImVec2(0.f, 0.f);
        dd.DisplaySize      = ImVec2((float)w, (float)h);
        dd.FramebufferScale = ImVec2(1.f, 1.f);
        // This draw data is rendered before the normal end-of-frame ImGui
        // draw data. UpdateTexturesEndFrame() has not rebuilt PlatformIO.Textures
        // yet, so include the current font-atlas entries explicitly. Otherwise
        // a newly grown atlas is left with an invalid TexID for this bake.
        ImVector<ImTextureData*> bakeTextures;
        collectImGuiAtlasTextures(bakeTextures);
        dd.Textures = &bakeTextures;
        dd.AddDrawList(dl);
        ImGui_ImplOpenGL3_RenderDrawData(&dd);

        for (const ImDrawCmd& command : dl->CmdBuffer) {
            if (command.ElemCount == 0) continue;
            if (command.GetTexID() != ImTextureID_Invalid) continue;

            RCBN_WARN("SurfaceGui bake retained an invalid ImGui texture: path="
                      << sg->getFullPath() << " size=" << w << "x" << h);
            bakeSucceeded = false;
            break;
        }
    }

    // GL 状態を復元
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glBindTexture(GL_TEXTURE_2D, prevTexture);
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    glClearColor(prevClearColor[0], prevClearColor[1], prevClearColor[2], prevClearColor[3]);

    if (bakeSucceeded) {
        sg->m_bakedContentSignature = contentSignature;
        sg->m_hasBakedContentSignature = true;
        FrameProfiler::get().addCount("surfaceGuiBaked", 1);
    } else {
        // Retry next frame instead of permanently reusing an incomplete FBO.
        sg->m_hasBakedContentSignature = false;
    }
}

// ===================================================
//  SurfaceGui クリックヒットテスト用のマウスレイ生成
//  ViewportPanel.cpp の makeRay と同じ数式（45°FOV固定、forward/right/up基底）
// ===================================================
static Vector3 makeGuiRay(const GameGuiRenderContext& context, float mx, float my) {
    const float vpW = context.viewportWidth;
    const float vpH = context.viewportHeight;
    float ndcX  = (vpW > 0.f) ? (mx / vpW) * 2.0f - 1.0f : 0.0f;
    float ndcY  = (vpH > 0.f) ? 1.0f - (my / vpH) * 2.0f : 0.0f;
    float aspect = context.projectionAspect > 0.0f ? context.projectionAspect : 1.0f;
    float tanH  = std::tan(45.0f * (3.14159265f / 180.0f) * 0.5f);
    return (context.cameraForward
          + context.cameraRight * (ndcX * aspect * tanH)
          + context.cameraUp    * (ndcY * tanH)).normalize();
}

// ===================================================
//  レイ vs SurfaceGui 面プレーンの交差判定 → キャンバス座標へ変換して子を当たり判定
//  cube の回転は考慮しない（renderWorldGui の既存の面ワールド座標計算と同じ前提）
// ===================================================
static bool hitTestSurfaceGui(SurfaceGui* sg, BaseCube* cube, const Vector3& rayOri, const Vector3& rayDir,
                               float& outT, ScreenGuiObject*& outChild) {
    float hx = cube->Size.x * 0.5f, hy = cube->Size.y * 0.5f, hz = cube->Size.z * 0.5f;
    CFrame worldCFrame = cube->getWorldCFrame();
    Quaternion inverseRotation = worldCFrame.Rotation.conjugate();
    Vector3 localRayOri = inverseRotation.rotate(rayOri - worldCFrame.Position);
    Vector3 localRayDir = inverseRotation.rotate(rayDir);
    Vector3 planePoint;
    Vector3 normal;
    switch (sg->face) {
        case Face::Front:  planePoint = Vector3(0, 0, hz);  normal = Vector3(0, 0, 1);  break;
        case Face::Back:   planePoint = Vector3(0, 0, -hz); normal = Vector3(0, 0, -1); break;
        case Face::Top:    planePoint = Vector3(0, hy, 0);  normal = Vector3(0, 1, 0);  break;
        case Face::Bottom: planePoint = Vector3(0, -hy, 0); normal = Vector3(0, -1, 0); break;
        case Face::Right:  planePoint = Vector3(hx, 0, 0);  normal = Vector3(1, 0, 0);  break;
        case Face::Left:   planePoint = Vector3(-hx, 0, 0); normal = Vector3(-1, 0, 0); break;
    }

    float denom = Vector3::Dot(localRayDir, normal);
    if (std::abs(denom) < 1e-6f) return false;
    float t = Vector3::Dot(planePoint - localRayOri, normal) / denom;
    if (t < 0.0f) return false;

    Vector3 hitLocal = localRayOri + localRayDir * t;
    if (cube->Size.x == 0.f || cube->Size.y == 0.f || cube->Size.z == 0.f) return false;
    Vector3 localUnit = hitLocal / cube->Size;

    Vector3 uAxis, vAxis;
    switch (sg->face) {
        case Face::Top:    uAxis = Vector3(-1, 0, 0); vAxis = Vector3(0, 0, 1);  break;
        case Face::Bottom: uAxis = Vector3(-1, 0, 0); vAxis = Vector3(0, 0, -1); break;
        case Face::Front:  uAxis = Vector3(-1, 0, 0); vAxis = Vector3(0, 1, 0);  break;
        case Face::Back:   uAxis = Vector3(1, 0, 0);  vAxis = Vector3(0, 1, 0);  break;
        case Face::Right:  uAxis = Vector3(0, 0, -1); vAxis = Vector3(0, 1, 0);  break;
        case Face::Left:   uAxis = Vector3(0, 0, 1);  vAxis = Vector3(0, 1, 0);  break;
    }
    float texU = Vector3::Dot(localUnit, uAxis) + 0.5f;
    float texV = Vector3::Dot(localUnit, vAxis) + 0.5f;
    if (texU < 0.0f || texU > 1.0f || texV < 0.0f || texV > 1.0f) return false;

    SurfaceGuiLayout L;
    if (!computeSurfaceGuiLayout(*sg, L)) return false;

    float fboX = texU * (float)L.w;
    // OpenGL の FBO 読み書き(glGetTexImage/テクスチャサンプリング)は行が下から0番になる規約のため、
    // ImGuiの上原点(canvasY=0が上端)の座標系に戻すには Y もミラーする必要がある
    float fboY = (1.0f - texV) * (float)L.h;
    float canvasX = (fboX - L.offX) / L.scale;
    float canvasY = (fboY - L.offY) / L.scale;

    for (auto& [name, child] : sg->getChildren()) {
        FrameProfiler::get().addCount("surfaceGuiChildrenVisited", 1);
        if (!child->IsA("ScreenGuiObject")) continue;
        auto* sgo = static_cast<ScreenGuiObject*>(child.get());
        if (!sgo->Visible || !sgo->Active) continue;
        if (!sgo->IsA("GuiButton")) continue;

        float cx  = (sgo->NormType == Norm::Scale) ? sgo->Position.x * L.cW : sgo->Position.x;
        float cy  = (sgo->NormType == Norm::Scale) ? sgo->Position.y * L.cH : sgo->Position.y;
        float csw = (sgo->NormType == Norm::Scale) ? sgo->Size.x * L.cW : sgo->Size.x;
        float csh = (sgo->NormType == Norm::Scale) ? sgo->Size.y * L.cH : sgo->Size.y;

        if (canvasX >= cx && canvasX <= cx + csw && canvasY >= cy && canvasY <= cy + csh) {
            outT = t;
            outChild = sgo;
            return true;
        }
    }
    return false;
}

// ===================================================
//  renderWorldGui
// ===================================================
static void drawLegacySurfaceGuis(Renderer& renderer, Workspace& ws, User* user,
                                  const GameGuiRenderContext& context) {
    const float vpX = context.viewportX;
    const float vpY = context.viewportY;
    const float vpW = context.viewportWidth;
    const float vpH = context.viewportHeight;
    // SurfaceGui を FBO テクスチャにベイク（次フレームの 3D 描画で使用）
    for (SurfaceGui* sg : ws.getRenderSurfaceGuis()) {
        auto parent = sg ? sg->Parent.lock() : nullptr;
        if (!parent || !parent->IsA("BaseCube")) continue;
        FrameProfiler::get().addCount("surfaceGuiChildrenVisited", 1);
        renderer.bakeSurfaceGui(sg);
    }

    // SurfaceGui クリック判定: 全キューブの全 SurfaceGui からレイと最も近く交差したボタンを探して発火する
    if (user && ImGui::IsMouseClicked(0)) {
        ImVec2 mousePos = ImGui::GetMousePos();
        const float localMouseX = mousePos.x - vpX;
        const float localMouseY = mousePos.y - vpY;
        const bool mouseInsideViewport = localMouseX >= 0.0f && localMouseY >= 0.0f
            && localMouseX <= vpW && localMouseY <= vpH;
        if (mouseInsideViewport) {
            Vector3 rayOri = context.cameraPosition;
            Vector3 rayDir = makeGuiRay(context, localMouseX, localMouseY);

            float bestT = 1e30f;
            GuiButton* bestBtn = nullptr;
            for (SurfaceGui* sg : ws.getRenderSurfaceGuis()) {
                auto parent = sg ? sg->Parent.lock() : nullptr;
                if (!parent || !parent->IsA("BaseCube")) continue;
                FrameProfiler::get().addCount("surfaceGuiChildrenVisited", 1);
                auto* cube = static_cast<BaseCube*>(parent.get());
                if (!sg->Visible) continue;

                float t; ScreenGuiObject* hitChild = nullptr;
                if (hitTestSurfaceGui(sg, cube, rayOri, rayDir, t, hitChild) && t < bestT) {
                    bestT   = t;
                    bestBtn = static_cast<GuiButton*>(hitChild);
                }
            }
            if (bestBtn && renderer.m_onButtonActivated) renderer.m_onButtonActivated(bestBtn);
        }
    }
}



// ===================================================
//  renderGameGui — ScreenGui + WorldGui + ToolHotbar の統合描画
// ===================================================
GameGuiRenderContext Renderer::makeGameGuiRenderContext(
    float vpX, float vpY, float vpW, float vpH,
    const Vector3& cameraPosition,
    const Vector3& cameraForward,
    const Vector3& cameraRight,
    const Vector3& cameraUp,
    float projectionAspect,
    bool recordUserViewport) {
    return GameGuiDrawing::makeContext(
        vpX, vpY, vpW, vpH, cameraPosition, cameraForward,
        cameraRight, cameraUp, projectionAspect, recordUserViewport);
}

void Renderer::renderGameGui(
    Workspace& ws, User* user, const GameGuiRenderContext& context) {
    FrameProfiler::Scope treeGui("treeGui");
    if (user && context.recordUserViewport) {
        // GLFWのカーソル座標はメインウィンドウclient座標。ImGui multi-viewport時の
        // contextはデスクトップ座標なので、main viewportの原点を引いて明示変換する。
        const ImVec2 mainViewportPos = ImGui::GetMainViewport()->Pos;
        const bool viewportsEnabled =
            (ImGui::GetIO().ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0;
        const double cursorCenterX = static_cast<double>(context.viewportX + context.viewportWidth * 0.5f
            - (viewportsEnabled ? mainViewportPos.x : 0.0f));
        const double cursorCenterY = static_cast<double>(context.viewportY + context.viewportHeight * 0.5f
            - (viewportsEnabled ? mainViewportPos.y : 0.0f));
        const bool cursorCenterValid = context.viewportWidth > 0.0f && context.viewportHeight > 0.0f;
        user->setGameViewport(
            context.viewportX, context.viewportY,
            context.viewportWidth, context.viewportHeight,
            context.projectionAspect,
            context.cameraPosition, context.cameraForward,
            context.cameraRight, context.cameraUp,
            cursorCenterX, cursorCenterY, cursorCenterValid);
    }
    drawLegacySurfaceGuis(*this, ws, user, context);
    GameGuiDrawing::draw(ws, user, context, legacyGuiResources(),
                         m_onButtonActivated, true);
}

// ===================================================
//  カメラ回転ドラッグ中の擬似カーソル
//
//  OSカーソルはRaw Mouse Motionのために非表示のままにする(setMouseCaptured/
//  GLFW_CURSOR_DISABLEDは変更しない)。代わりにアンカー位置(ドラッグ開始位置)へ
//  assets/image/cursor.svg の矢印形状をImGuiの図形描画でクローンして毎フレーム
//  固定表示することで、見た目上カーソルが消えたままにならないようにする。
// ===================================================
void Renderer::drawCameraRotationCursor(User& user, GLFWwindow* window) {
    if (!user.isRotatingCamera()) return;

    double ax = 0.0, ay = 0.0;
    user.getRotationAnchor(ax, ay);

    // getRotationAnchorはウィンドウクライアント座標。マルチビューポート有効時、
    // ImGuiのスクリーン座標はデスクトップ絶対座標になるためウィンドウ位置を加算する
    ImGuiIO& io = ImGui::GetIO();
    if (io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) {
        int wx = 0, wy = 0;
        glfwGetWindowPos(window, &wx, &wy);
        ax += wx;
        ay += wy;
    }

    // cursor.svg (矢印の先端をホットスポット(0,0)としたローカル座標に変換済み) の
    // 2つのパス: 本体の三角形と、右下の小さな尾の四角形
    const ImVec2 body[3] = {
        ImVec2(static_cast<float>(ax) + 0.0f,     static_cast<float>(ay) + 0.0f),
        ImVec2(static_cast<float>(ax) + 0.0f,     static_cast<float>(ay) + 17.108f),
        ImVec2(static_cast<float>(ax) + 11.762f,  static_cast<float>(ay) + 12.000f),
    };
    const ImVec2 tail[4] = {
        ImVec2(static_cast<float>(ax) + 4.039f,   static_cast<float>(ay) + 14.257f),
        ImVec2(static_cast<float>(ax) + 7.247f,   static_cast<float>(ay) + 13.188f),
        ImVec2(static_cast<float>(ax) + 10.455f,  static_cast<float>(ay) + 19.603f),
        ImVec2(static_cast<float>(ax) + 7.247f,   static_cast<float>(ay) + 21.029f),
    };

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImU32 fillColor   = IM_COL32(255, 255, 255, 255);
    const ImU32 strokeColor = IM_COL32(0, 0, 0, 255);

    dl->AddConvexPolyFilled(body, 3, fillColor);
    dl->AddConvexPolyFilled(tail, 4, fillColor);
    dl->AddPolyline(body, 3, strokeColor, ImDrawFlags_Closed, 2.0f);
    dl->AddPolyline(tail, 4, strokeColor, ImDrawFlags_Closed, 2.0f);
}
