#include <Editor/GizmoMath.hpp>

#include <Util/Logger.hpp>

#include <algorithm>
#include <cmath>

namespace GizmoMath {

bool isFinite(float value) {
    return std::isfinite(value);
}

bool isFinite(const Vector2& value) {
    return std::isfinite(value.x) && std::isfinite(value.y);
}

bool isFinite(const Vector3& value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

Vector3 axisUnit(int axis) {
    if (axis == 0) {
        return Vector3(1.0f, 0.0f, 0.0f);
    }
    if (axis == 1) {
        return Vector3(0.0f, 1.0f, 0.0f);
    }
    if (axis == 2) {
        return Vector3(0.0f, 0.0f, 1.0f);
    }
    RCBN_WARN("GizmoMath::axisUnit: axis must be 0, 1, or 2, got " << axis);
    return Vector3(1.0f, 0.0f, 0.0f);
}

float component(const Vector3& value, int axis) {
    if (axis == 0) {
        return value.x;
    }
    if (axis == 1) {
        return value.y;
    }
    if (axis == 2) {
        return value.z;
    }
    RCBN_WARN("GizmoMath::component: axis must be 0, 1, or 2, got " << axis);
    return 0.0f;
}

void setComponent(Vector3& value, int axis, float newComponent) {
    if (axis == 0) {
        value.x = newComponent;
        return;
    }
    if (axis == 1) {
        value.y = newComponent;
        return;
    }
    if (axis == 2) {
        value.z = newComponent;
        return;
    }
    RCBN_WARN("GizmoMath::setComponent: axis must be 0, 1, or 2, got " << axis);
}

bool perpendicularBasis(const Vector3& direction, Vector3& first, Vector3& second) {
    if (!isFinite(direction)) {
        RCBN_WARN("GizmoMath::perpendicularBasis: direction is non-finite");
        return false;
    }
    const float length = direction.length();
    if (length < EPSILON) {
        RCBN_WARN("GizmoMath::perpendicularBasis: direction is degenerate");
        return false;
    }
    const Vector3 unit = direction / length;
    // 最も平行でない座標軸との外積なら、どの向きでも安定して求まる。
    const Vector3 helper = (std::abs(unit.x) < 0.8f)
        ? Vector3(1.0f, 0.0f, 0.0f)
        : Vector3(0.0f, 1.0f, 0.0f);
    first = Vector3::Cross(unit, helper).normalize();
    second = Vector3::Cross(unit, first).normalize();
    return true;
}

float distanceToSegment(const Vector2& point, const Vector2& a, const Vector2& b) {
    const Vector2 segment = b - a;
    const float lengthSquared = segment.x * segment.x + segment.y * segment.y;
    float t = 0.0f;
    if (lengthSquared > 1e-12f) {
        t = ((point.x - a.x) * segment.x + (point.y - a.y) * segment.y) / lengthSquared;
        t = std::clamp(t, 0.0f, 1.0f);
    }
    const Vector2 closest = a + segment * t;
    const Vector2 offset = point - closest;
    return std::sqrt(offset.x * offset.x + offset.y * offset.y);
}

bool convexPolygonContains(const Vector2* points, int count, const Vector2& point) {
    if (!points || count < 3) {
        return false;
    }
    bool hasPositive = false;
    bool hasNegative = false;
    for (int index = 0; index < count; ++index) {
        const Vector2& a = points[index];
        const Vector2& b = points[(index + 1) % count];
        const float cross = (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
        if (cross > 0.0f) {
            hasPositive = true;
        } else if (cross < 0.0f) {
            hasNegative = true;
        }
        if (hasPositive && hasNegative) {
            return false;
        }
    }
    return true;
}

float wrapDegrees(float degrees) {
    float wrapped = std::fmod(degrees, 360.0f);
    if (wrapped > 180.0f) {
        wrapped -= 360.0f;
    } else if (wrapped <= -180.0f) {
        wrapped += 360.0f;
    }
    return wrapped;
}

float snapToStep(float value, float step) {
    if (!std::isfinite(step) || step <= 0.0f) {
        return value;
    }
    return std::round(value / step) * step;
}

} // namespace GizmoMath
