#pragma once

#include <Math/Matrix4.hpp>
#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>

#include <optional>

// 移動・回転・リサイズのギズモが共有する型。

// editor_settings.yaml の GizmoOp に保存済みの整数値と同じ。
enum class GizmoOperation : int {
    Move = 7,
    Rotate = 120,
    Resize = 896
};

// editor_settings.yaml の GizmoMode に保存済みの整数値と同じ。
enum class GizmoSpace : int {
    Local = 0,
    World = 1
};

// 保存値からの変換。不正値は std::nullopt。
inline std::optional<GizmoOperation> gizmoOperationFromInt(int value) {
    switch (value) {
    case static_cast<int>(GizmoOperation::Move):
        return GizmoOperation::Move;
    case static_cast<int>(GizmoOperation::Rotate):
        return GizmoOperation::Rotate;
    case static_cast<int>(GizmoOperation::Resize):
        return GizmoOperation::Resize;
    default:
        return std::nullopt;
    }
}

inline std::optional<GizmoSpace> gizmoSpaceFromInt(int value) {
    switch (value) {
    case static_cast<int>(GizmoSpace::Local):
        return GizmoSpace::Local;
    case static_cast<int>(GizmoSpace::World):
        return GizmoSpace::World;
    default:
        return std::nullopt;
    }
}

// ギズモの投影と当たり判定に必要なカメラとビューポート。
// 45 度 FOV の透視投影で、Matrix4::Perspective / LookAt と同じ規約。
struct GizmoView {
    Matrix4 viewProjection;
    Vector3 cameraPosition;
    Vector3 cameraForward;
    Vector2 viewportOrigin;
    Vector2 viewportSize;
};
