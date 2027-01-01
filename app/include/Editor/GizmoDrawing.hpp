#pragma once

#include <Editor/GizmoTypes.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>

#include <cstdint>
#include <string>

struct ImDrawList;

// 移動・回転・リサイズのギズモが共有する配色と描画。
// すべて ImDrawList の頂点カラーで描き、常にシーンの手前に表示する。
namespace GizmoDrawing {

// ---- 配色（3 ギズモ共通）----
// 軸色は X 赤、Y 緑、Z 青。active はホバー中とドラッグ中のオレンジ。
std::uint32_t axisColor(int axis, bool active);
std::uint32_t withAlpha(std::uint32_t color, int alpha);
std::uint32_t screenRingColor(bool active);

// ---- 立体ハンドル ----
// 陰影とハイライト付きの半透明の球。
void drawSphere(
    ImDrawList& drawList,
    const Vector2& center,
    float radiusPixels,
    std::uint32_t color,
    const GizmoView& view);

// base から tip へ伸びる円錐。画面上で表を向く側面だけを陰影付きで塗る。
void drawCone(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& base,
    const Vector3& tip,
    float radius,
    std::uint32_t color);

// ---- 線と面 ----
void drawSegment(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& from,
    const Vector3& to,
    std::uint32_t color,
    float thickness);

void drawQuad(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3 corners[4],
    std::uint32_t fillColor,
    std::uint32_t lineColor);

// 軸 axis に垂直な円。カメラから見て奥側の弧は薄く描く。
void drawRing(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& center,
    const Vector3& axis,
    float radius,
    std::uint32_t color,
    float thickness);

// startDirection から軸の右手回りに sweepDegrees だけ塗る扇形。
void drawSector(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& center,
    const Vector3& axis,
    const Vector3& startDirection,
    float sweepDegrees,
    float radius,
    std::uint32_t fillColor,
    std::uint32_t lineColor);

// ドラッグ開始位置の印と、現在位置までの線。
void drawDragGuide(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& start,
    const Vector3& current,
    std::uint32_t color);

// ---- 数値ラベル ----
// anchor の右下に置き、ビューポートの内側に収める。
void drawLabel(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector2& anchor,
    const std::string& text);

// ---- 数値の書式化 ----
// 表示桁で 0 になる値は +0.000 / +0.0 とし、-0 を出さない。
std::string formatAxisTranslate(const char* axisName, float studs);
std::string formatPlaneTranslate(
    const char* firstAxisName,
    float firstStuds,
    const char* secondAxisName,
    float secondStuds);
std::string formatRotate(const char* axisName, float degrees);
std::string formatResize(
    const char* axisName,
    float deltaStuds,
    const char* sizeLabel,
    float sizeStuds);

} // namespace GizmoDrawing
