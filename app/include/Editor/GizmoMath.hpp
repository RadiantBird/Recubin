#pragma once

#include <Math/Vector2.hpp>
#include <Math/Vector3.hpp>

// ギズモ実装が共有する小さな数値ヘルパー。
namespace GizmoMath {

constexpr float PI = 3.14159265f;
constexpr float EPSILON = 1e-6f;

bool isFinite(float value);
bool isFinite(const Vector2& value);
bool isFinite(const Vector3& value);

// axis は 0, 1, 2。範囲外は警告して X 軸を返す。
Vector3 axisUnit(int axis);
float component(const Vector3& value, int axis);
void setComponent(Vector3& value, int axis, float component);

// direction に垂直な単位ベクトルを 2 本返す。direction が縮退していれば警告して false。
bool perpendicularBasis(const Vector3& direction, Vector3& first, Vector3& second);

// 画面上の点と線分の距離。
float distanceToSegment(const Vector2& point, const Vector2& a, const Vector2& b);

// 凸多角形の内側か。頂点は時計回りでも反時計回りでもよい。
bool convexPolygonContains(const Vector2* points, int count, const Vector2& point);

// 角度を (-180, 180] に畳む。
float wrapDegrees(float degrees);

// step が正の有限値なら最も近い倍数へ丸める。そうでなければ value を返す。
float snapToStep(float value, float step);

} // namespace GizmoMath
