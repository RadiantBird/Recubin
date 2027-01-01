#include <Editor/GizmoDrawing.hpp>

#include <Editor/GizmoMath.hpp>
#include <Editor/ViewportGeometry.hpp>
#include <Util/Logger.hpp>
#include <include/imgui/imgui.h>
#include <include/imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace GizmoDrawing {

namespace {

constexpr int CONE_SEGMENTS = 20;
constexpr int RING_SEGMENTS = 72;
constexpr float SECTOR_DEGREES_PER_SEGMENT = 4.0f;

// 画面左上から当たる光。x は右、y は下、z は手前。
const Vector3 LIGHT_DIRECTION = Vector3(-0.45f, -0.55f, 0.70f).normalize();

struct ScreenPoint {
    bool visible = false;
    Vector2 position;
    float depth = 0.0f;
};

ScreenPoint project(const GizmoView& view, const Vector3& world) {
    ScreenPoint result;
    if (!GizmoMath::isFinite(world)) {
        return result;
    }
    const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
        view.viewProjection, world, view.viewportOrigin, view.viewportSize);
    result.visible = projected.visible && GizmoMath::isFinite(projected.position);
    result.position = projected.position;
    result.depth = projected.depth;
    return result;
}

ImVec2 toImVec2(const Vector2& point) {
    return ImVec2(point.x, point.y);
}

void pushViewportClip(ImDrawList& drawList, const GizmoView& view) {
    drawList.PushClipRect(
        toImVec2(view.viewportOrigin),
        ImVec2(view.viewportOrigin.x + view.viewportSize.x,
               view.viewportOrigin.y + view.viewportSize.y),
        true);
}

int channel(std::uint32_t color, int shift) {
    return static_cast<int>((color >> shift) & 0xFFu);
}

std::uint32_t shaded(std::uint32_t color, float factor, int alpha) {
    const auto scale = [factor](int value) {
        return static_cast<int>(std::clamp(static_cast<float>(value) * factor, 0.0f, 255.0f));
    };
    return IM_COL32(
        scale(channel(color, IM_COL32_R_SHIFT)),
        scale(channel(color, IM_COL32_G_SHIFT)),
        scale(channel(color, IM_COL32_B_SHIFT)),
        std::clamp(alpha, 0, 255));
}

// 拡散光と環境光。factor は 0.42〜1.0。
float diffuse(const Vector3& normal) {
    const float lambert = std::max(0.0f, Vector3::Dot(normal, LIGHT_DIRECTION));
    return 0.42f + 0.58f * lambert;
}

// カメラから見て奥側か。リングの中心を基準にする。
bool isFarSide(const GizmoView& view, const Vector3& center, const Vector3& point) {
    const ScreenPoint centerScreen = project(view, center);
    const ScreenPoint pointScreen = project(view, point);
    if (!centerScreen.visible || !pointScreen.visible) {
        return false;
    }
    return pointScreen.depth > centerScreen.depth;
}

float displayValue(float value, float zeroThreshold) {
    if (std::abs(value) < zeroThreshold) {
        return 0.0f;
    }
    return value;
}

} // namespace

std::uint32_t axisColor(int axis, bool active) {
    if (active) {
        return IM_COL32(255, 140, 20, 255);
    }
    if (axis == 0) {
        return IM_COL32(226, 54, 54, 255);
    }
    if (axis == 1) {
        return IM_COL32(72, 200, 72, 255);
    }
    if (axis == 2) {
        return IM_COL32(64, 118, 255, 255);
    }
    RCBN_WARN("GizmoDrawing::axisColor: axis must be 0, 1, or 2, got " << axis);
    return IM_COL32(200, 200, 200, 255);
}

std::uint32_t withAlpha(std::uint32_t color, int alpha) {
    const std::uint32_t clamped = static_cast<std::uint32_t>(std::clamp(alpha, 0, 255));
    return (color & ~(0xFFu << IM_COL32_A_SHIFT)) | (clamped << IM_COL32_A_SHIFT);
}

std::uint32_t screenRingColor(bool active) {
    if (active) {
        return axisColor(0, true);
    }
    return IM_COL32(225, 225, 225, 255);
}

void drawSphere(
    ImDrawList& drawList,
    const Vector2& center,
    float radiusPixels,
    std::uint32_t color,
    const GizmoView& view) {
    if (!GizmoMath::isFinite(center) || !GizmoMath::isFinite(radiusPixels) || radiusPixels <= 0.0f) {
        RCBN_WARN("GizmoDrawing::drawSphere: center or radius is invalid");
        return;
    }
    if (!drawList._Data) {
        RCBN_WARN("GizmoDrawing::drawSphere: draw list has no shared data");
        return;
    }

    constexpr int RINGS = 12;
    constexpr int SEGMENTS = 24;
    constexpr int BODY_ALPHA = 215;
    const ImVec2 uv = drawList._Data->TexUvWhitePixel;

    pushViewportClip(drawList, view);
    drawList.PrimReserve(RINGS * SEGMENTS * 6, (RINGS + 1) * (SEGMENTS + 1));
    const unsigned int firstVertex = drawList._VtxCurrentIdx;

    for (int ring = 0; ring <= RINGS; ++ring) {
        const float polar = GizmoMath::PI * static_cast<float>(ring) / static_cast<float>(RINGS);
        const float sinPolar = std::sin(polar);
        const float cosPolar = std::cos(polar);
        for (int segment = 0; segment <= SEGMENTS; ++segment) {
            const float azimuth = 2.0f * GizmoMath::PI * static_cast<float>(segment) /
                static_cast<float>(SEGMENTS);
            // 画面座標: x 右、y 下、z 手前。
            const Vector3 normal(
                sinPolar * std::cos(azimuth),
                -cosPolar,
                sinPolar * std::sin(azimuth));
            const ImVec2 position(
                center.x + normal.x * radiusPixels,
                center.y + normal.y * radiusPixels);
            drawList.PrimWriteVtx(position, uv, shaded(color, diffuse(normal), BODY_ALPHA));
        }
    }

    for (int ring = 0; ring < RINGS; ++ring) {
        for (int segment = 0; segment < SEGMENTS; ++segment) {
            const unsigned int topLeft = firstVertex +
                static_cast<unsigned int>(ring * (SEGMENTS + 1) + segment);
            const unsigned int bottomLeft = topLeft + static_cast<unsigned int>(SEGMENTS + 1);
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(topLeft));
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(topLeft + 1));
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(bottomLeft + 1));
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(topLeft));
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(bottomLeft + 1));
            drawList.PrimWriteIdx(static_cast<ImDrawIdx>(bottomLeft));
        }
    }

    // 縁のアンチエイリアスと、左上の小さなハイライト。
    drawList.AddCircle(toImVec2(center), radiusPixels, withAlpha(color, 235), 0, 1.0f);
    const Vector2 highlight(
        center.x - radiusPixels * 0.36f,
        center.y - radiusPixels * 0.40f);
    drawList.AddCircleFilled(toImVec2(highlight), radiusPixels * 0.20f, IM_COL32(255, 255, 255, 150), 12);
    drawList.PopClipRect();
}

void drawCone(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& base,
    const Vector3& tip,
    float radius,
    std::uint32_t color) {
    if (!GizmoMath::isFinite(base) || !GizmoMath::isFinite(tip) || !GizmoMath::isFinite(radius) ||
        radius <= 0.0f) {
        RCBN_WARN("GizmoDrawing::drawCone: base, tip, or radius is invalid");
        return;
    }
    const Vector3 axisVector = tip - base;
    const float height = axisVector.length();
    if (height < GizmoMath::EPSILON) {
        RCBN_WARN("GizmoDrawing::drawCone: cone height is degenerate");
        return;
    }
    const Vector3 axis = axisVector / height;
    Vector3 first;
    Vector3 second;
    if (!GizmoMath::perpendicularBasis(axis, first, second)) {
        return;
    }
    const ScreenPoint tipScreen = project(view, tip);
    if (!tipScreen.visible) {
        return;
    }

    ScreenPoint rim[CONE_SEGMENTS];
    for (int index = 0; index < CONE_SEGMENTS; ++index) {
        const float angle = 2.0f * GizmoMath::PI * static_cast<float>(index) /
            static_cast<float>(CONE_SEGMENTS);
        const Vector3 point = base + (first * std::cos(angle) + second * std::sin(angle)) * radius;
        rim[index] = project(view, point);
    }

    pushViewportClip(drawList, view);
    for (int index = 0; index < CONE_SEGMENTS; ++index) {
        const int next = (index + 1) % CONE_SEGMENTS;
        if (!rim[index].visible || !rim[next].visible) {
            continue;
        }
        // 画面上で時計回りに見える側面だけが表を向く（画面の y は下向き）。
        const Vector2& a = rim[index].position;
        const Vector2& b = rim[next].position;
        const Vector2& t = tipScreen.position;
        const float winding = (b.x - a.x) * (t.y - a.y) - (b.y - a.y) * (t.x - a.x);
        if (winding <= 0.0f) {
            continue;
        }
        const float middle = 2.0f * GizmoMath::PI * (static_cast<float>(index) + 0.5f) /
            static_cast<float>(CONE_SEGMENTS);
        const Vector3 radial = first * std::cos(middle) + second * std::sin(middle);
        const Vector3 normal = (radial * height + axis * radius).normalize();
        drawList.AddTriangleFilled(
            toImVec2(a), toImVec2(b), toImVec2(t), shaded(color, diffuse(normal), 255));
    }

    // 底面がカメラを向くときは底面も塗る。
    const ScreenPoint baseScreen = project(view, base);
    if (baseScreen.visible && baseScreen.depth < tipScreen.depth) {
        Vector2 rimPoints[CONE_SEGMENTS];
        bool allVisible = true;
        for (int index = 0; index < CONE_SEGMENTS; ++index) {
            if (!rim[index].visible) {
                allVisible = false;
                break;
            }
            rimPoints[index] = rim[index].position;
        }
        if (allVisible) {
            const float factor = diffuse(axis * -1.0f);
            for (int index = 0; index < CONE_SEGMENTS; ++index) {
                const int next = (index + 1) % CONE_SEGMENTS;
                drawList.AddTriangleFilled(
                    toImVec2(baseScreen.position),
                    toImVec2(rimPoints[index]),
                    toImVec2(rimPoints[next]),
                    shaded(color, factor, 255));
            }
        }
    }
    drawList.PopClipRect();
}

void drawSegment(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& from,
    const Vector3& to,
    std::uint32_t color,
    float thickness) {
    const ScreenPoint a = project(view, from);
    const ScreenPoint b = project(view, to);
    if (!a.visible || !b.visible) {
        return;
    }
    pushViewportClip(drawList, view);
    drawList.AddLine(toImVec2(a.position), toImVec2(b.position), color, thickness);
    drawList.PopClipRect();
}

void drawQuad(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3 corners[4],
    std::uint32_t fillColor,
    std::uint32_t lineColor) {
    ImVec2 points[4];
    for (int index = 0; index < 4; ++index) {
        const ScreenPoint point = project(view, corners[index]);
        if (!point.visible) {
            return;
        }
        points[index] = toImVec2(point.position);
    }
    pushViewportClip(drawList, view);
    drawList.AddQuadFilled(points[0], points[1], points[2], points[3], fillColor);
    drawList.AddQuad(points[0], points[1], points[2], points[3], lineColor, 1.5f);
    drawList.PopClipRect();
}

void drawRing(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& center,
    const Vector3& axis,
    float radius,
    std::uint32_t color,
    float thickness) {
    if (!GizmoMath::isFinite(radius) || radius <= 0.0f) {
        RCBN_WARN("GizmoDrawing::drawRing: radius is invalid");
        return;
    }
    Vector3 first;
    Vector3 second;
    if (!GizmoMath::perpendicularBasis(axis, first, second)) {
        return;
    }
    const Vector3 toCamera = view.cameraPosition - center;
    const bool faceOn = toCamera.length() > GizmoMath::EPSILON &&
        std::abs(Vector3::Dot(axis.normalize(), toCamera.normalize())) > 0.95f;

    pushViewportClip(drawList, view);
    ScreenPoint previous;
    for (int index = 0; index <= RING_SEGMENTS; ++index) {
        const float angle = 2.0f * GizmoMath::PI * static_cast<float>(index % RING_SEGMENTS) /
            static_cast<float>(RING_SEGMENTS);
        const Vector3 point = center + (first * std::cos(angle) + second * std::sin(angle)) * radius;
        const ScreenPoint current = project(view, point);
        if (index > 0 && previous.visible && current.visible) {
            const Vector3 middle = center +
                (first * std::cos(angle - GizmoMath::PI / RING_SEGMENTS) +
                 second * std::sin(angle - GizmoMath::PI / RING_SEGMENTS)) * radius;
            const bool farSide = !faceOn && isFarSide(view, center, middle);
            drawList.AddLine(
                toImVec2(previous.position),
                toImVec2(current.position),
                withAlpha(color, farSide ? 70 : 235),
                thickness);
        }
        previous = current;
    }
    drawList.PopClipRect();
}

void drawSector(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& center,
    const Vector3& axis,
    const Vector3& startDirection,
    float sweepDegrees,
    float radius,
    std::uint32_t fillColor,
    std::uint32_t lineColor) {
    if (!GizmoMath::isFinite(sweepDegrees) || !GizmoMath::isFinite(radius) || radius <= 0.0f) {
        RCBN_WARN("GizmoDrawing::drawSector: sweep or radius is invalid");
        return;
    }
    const float clampedSweep = std::clamp(sweepDegrees, -360.0f, 360.0f);
    if (std::abs(clampedSweep) < 0.05f || axis.length() < GizmoMath::EPSILON) {
        return;
    }
    const Vector3 unitAxis = axis.normalize();
    Vector3 start = startDirection - unitAxis * Vector3::Dot(startDirection, unitAxis);
    if (start.length() < GizmoMath::EPSILON) {
        RCBN_WARN("GizmoDrawing::drawSector: start direction is parallel to the axis");
        return;
    }
    start = start.normalize();
    const Vector3 side = Vector3::Cross(unitAxis, start);

    const int segments = std::max(
        1, static_cast<int>(std::ceil(std::abs(clampedSweep) / SECTOR_DEGREES_PER_SEGMENT)));
    const ScreenPoint centerScreen = project(view, center);
    if (!centerScreen.visible) {
        return;
    }

    pushViewportClip(drawList, view);
    ScreenPoint previous;
    ScreenPoint firstPoint;
    for (int index = 0; index <= segments; ++index) {
        const float angle = clampedSweep * static_cast<float>(index) / static_cast<float>(segments) *
            GizmoMath::PI / 180.0f;
        const Vector3 point = center + (start * std::cos(angle) + side * std::sin(angle)) * radius;
        const ScreenPoint current = project(view, point);
        if (index == 0) {
            firstPoint = current;
        }
        if (index > 0 && previous.visible && current.visible) {
            drawList.AddTriangleFilled(
                toImVec2(centerScreen.position),
                toImVec2(previous.position),
                toImVec2(current.position),
                fillColor);
            drawList.AddLine(toImVec2(previous.position), toImVec2(current.position), lineColor, 1.5f);
        }
        previous = current;
    }
    if (firstPoint.visible) {
        drawList.AddLine(toImVec2(centerScreen.position), toImVec2(firstPoint.position), lineColor, 1.5f);
    }
    if (previous.visible) {
        drawList.AddLine(toImVec2(centerScreen.position), toImVec2(previous.position), lineColor, 1.5f);
    }
    drawList.PopClipRect();
}

void drawDragGuide(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector3& start,
    const Vector3& current,
    std::uint32_t color) {
    const ScreenPoint startScreen = project(view, start);
    const ScreenPoint currentScreen = project(view, current);
    pushViewportClip(drawList, view);
    if (startScreen.visible && currentScreen.visible) {
        drawList.AddLine(
            toImVec2(startScreen.position), toImVec2(currentScreen.position), withAlpha(color, 200), 1.5f);
    }
    if (startScreen.visible) {
        const ImVec2 p = toImVec2(startScreen.position);
        drawList.AddCircleFilled(p, 4.0f, IM_COL32(20, 20, 20, 200));
        drawList.AddCircleFilled(p, 2.5f, color);
    }
    drawList.PopClipRect();
}

void drawLabel(
    ImDrawList& drawList,
    const GizmoView& view,
    const Vector2& anchor,
    const std::string& text) {
    if (text.empty() || !GizmoMath::isFinite(anchor)) {
        return;
    }
    constexpr float PADDING_X = 6.0f;
    constexpr float PADDING_Y = 3.0f;
    constexpr float OFFSET = 14.0f;
    const ImVec2 textSize = ImGui::CalcTextSize(text.c_str());
    const float boxWidth = textSize.x + PADDING_X * 2.0f;
    const float boxHeight = textSize.y + PADDING_Y * 2.0f;

    float x = anchor.x + OFFSET;
    float y = anchor.y + OFFSET;
    const float minX = view.viewportOrigin.x;
    const float minY = view.viewportOrigin.y;
    const float maxX = view.viewportOrigin.x + view.viewportSize.x - boxWidth;
    const float maxY = view.viewportOrigin.y + view.viewportSize.y - boxHeight;
    x = std::clamp(x, minX, std::max(minX, maxX));
    y = std::clamp(y, minY, std::max(minY, maxY));

    pushViewportClip(drawList, view);
    drawList.AddRectFilled(
        ImVec2(x, y), ImVec2(x + boxWidth, y + boxHeight), IM_COL32(15, 15, 15, 190), 4.0f);
    drawList.AddText(ImVec2(x + PADDING_X + 1.0f, y + PADDING_Y + 1.0f), IM_COL32(0, 0, 0, 200), text.c_str());
    drawList.AddText(ImVec2(x + PADDING_X, y + PADDING_Y), IM_COL32(255, 255, 255, 255), text.c_str());
    drawList.PopClipRect();
}

std::string formatAxisTranslate(const char* axisName, float studs) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%s %+.3f studs", axisName, displayValue(studs, 0.0005f));
    return buffer;
}

std::string formatPlaneTranslate(
    const char* firstAxisName,
    float firstStuds,
    const char* secondAxisName,
    float secondStuds) {
    char buffer[96];
    std::snprintf(
        buffer,
        sizeof(buffer),
        "%s %+.3f  %s %+.3f studs",
        firstAxisName,
        displayValue(firstStuds, 0.0005f),
        secondAxisName,
        displayValue(secondStuds, 0.0005f));
    return buffer;
}

std::string formatRotate(const char* axisName, float degrees) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%s %+.1f\xC2\xB0", axisName, displayValue(degrees, 0.05f));
    return buffer;
}

std::string formatResize(
    const char* axisName,
    float deltaStuds,
    const char* sizeLabel,
    float sizeStuds) {
    char buffer[96];
    std::snprintf(
        buffer,
        sizeof(buffer),
        "%s %+.3f studs / %s %.3f",
        axisName,
        displayValue(deltaStuds, 0.0005f),
        sizeLabel,
        sizeStuds);
    return buffer;
}

} // namespace GizmoDrawing
