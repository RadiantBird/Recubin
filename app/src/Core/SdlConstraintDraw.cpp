#include <Core/SdlConstraintDraw.hpp>

#include <Instances/Attachment.hpp>
#include <Instances/BallSocket.hpp>
#include <Instances/Force.hpp>
#include <Instances/NoCollision.hpp>
#include <Instances/PhysicsConstraint.hpp>
#include <Instances/Motor.hpp>
#include <Instances/Rod.hpp>
#include <Instances/Rope.hpp>
#include <Instances/Spring.hpp>
#include <Instances/Spatial.hpp>
#include <Instances/Weld.hpp>
#include <Instances/Workspace.hpp>
#include <Util/SpringHelix.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace {
void appendSegment(SdlConstraintDraw& draw, const Vector3& a, const Vector3& b) {
    draw.points.insert(draw.points.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
}

void appendCross(SdlConstraintDraw& draw, const Vector3& center, float radius) {
    appendSegment(draw, center - Vector3(radius, 0, 0), center + Vector3(radius, 0, 0));
    appendSegment(draw, center - Vector3(0, radius, 0), center + Vector3(0, radius, 0));
    appendSegment(draw, center - Vector3(0, 0, radius), center + Vector3(0, 0, radius));
}

void appendCircle(SdlConstraintDraw& draw, const Vector3& center, const Vector3& axis,
                  float radius) {
    const Vector3 normal = axis.normalize();
    const Vector3 helper = std::abs(normal.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
    const Vector3 u = Vector3::Cross(normal, helper).normalize();
    const Vector3 v = Vector3::Cross(normal, u);
    constexpr int SEGMENTS = 24;
    Vector3 previous = center + u * radius;
    for (int index = 1; index <= SEGMENTS; ++index) {
        const float angle = static_cast<float>(index) * 2.0f * 3.14159265f / SEGMENTS;
        const Vector3 current = center + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        appendSegment(draw, previous, current);
        previous = current;
    }
}

void appendArrow(SdlConstraintDraw& draw, const Vector3& origin, const Vector3& direction,
                 float length) {
    const Vector3 axis = direction.normalize();
    if (axis.length() < 0.0001f) return;
    const Vector3 helper = std::abs(axis.y) < 0.9f ? Vector3(0, 1, 0) : Vector3(1, 0, 0);
    const Vector3 u = Vector3::Cross(axis, helper).normalize();
    const Vector3 v = Vector3::Cross(axis, u);
    const Vector3 tip = origin + axis * length;
    const float head = length * 0.15f;
    appendSegment(draw, origin, tip);
    appendSegment(draw, tip, tip - axis * head + u * (head * 0.6f));
    appendSegment(draw, tip, tip - axis * head - u * (head * 0.6f));
    appendSegment(draw, tip, tip - axis * head + v * (head * 0.6f));
    appendSegment(draw, tip, tip - axis * head - v * (head * 0.6f));
}

std::shared_ptr<Attachment> referencedAttachment(Instance* instance, std::string_view suffix) {
    std::vector<Instance::InstanceReference> references;
    instance->collectInstanceReferences(references);
    for (const auto& reference : references) {
        if (reference.ownerLabel.ends_with(suffix)) {
            return std::dynamic_pointer_cast<Attachment>(reference.target);
        }
    }
    return nullptr;
}

bool endpointPair(Instance* instance, Vector3& first, Vector3& second) {
    auto* constraint = dynamic_cast<PhysicsConstraint*>(instance);
    if (!constraint) return false;
    const auto cube0 = constraint->getCube0();
    const auto cube1 = constraint->getCube1();
    if (!cube0 || !cube1) return false;
    const auto attachment0 = referencedAttachment(instance, "Attachment0");
    const auto attachment1 = referencedAttachment(instance, "Attachment1");
    first = (attachment0 ? attachment0->getWorldCFrame() : cube0->getWorldCFrame()).Position;
    second = (attachment1 ? attachment1->getWorldCFrame() : cube1->getWorldCFrame()).Position;
    return true;
}
}

void collectSdlConstraintDraws(Workspace& workspace,
                               std::vector<SdlConstraintDraw>& output) {
    for (Instance* instance : workspace.getRenderConstraints()) {
        if (!instance) continue;

        if (auto* rope = dynamic_cast<Rope*>(instance)) {
            if (!rope->Enabled) continue;
            Vector3 first;
            Vector3 second;
            if (!endpointPair(rope, first, second)) continue;
            const float distance = (second - first).length();
            const float sag = rope->MaxDistance > distance
                ? (rope->MaxDistance - distance) * 0.4f
                : 0.0f;
            const Vector3 control = (first + second) * 0.5f + Vector3(0, -sag, 0);
            SdlConstraintDraw draw;
            draw.color = rope->Color;
            draw.width = rope->LineWidth;
            constexpr int SEGMENTS = 24;
            draw.points.reserve((SEGMENTS + 1) * 3);
            for (int index = 0; index <= SEGMENTS; ++index) {
                const float t = static_cast<float>(index) / SEGMENTS;
                const float inverse = 1.0f - t;
                const Vector3 point = first * (inverse * inverse) +
                    control * (2.0f * inverse * t) + second * (t * t);
                draw.points.insert(draw.points.end(), {point.x, point.y, point.z});
            }
            output.push_back(std::move(draw));
            continue;
        }

        if (auto* spring = dynamic_cast<Spring*>(instance)) {
            if (!spring->Enabled || !spring->Visible) continue;
            Vector3 first;
            Vector3 second;
            if (!endpointPair(spring, first, second)) continue;
            SdlConstraintDraw draw;
            draw.color = spring->Color;
            draw.width = spring->Thickness;
            SpringHelix::build(first, second, spring->Radius, spring->Coils, 12, draw.points);
            output.push_back(std::move(draw));
            continue;
        }

        if (auto* rod = dynamic_cast<Rod*>(instance)) {
            if (!rod->Enabled) continue;
            Vector3 first;
            Vector3 second;
            if (!endpointPair(rod, first, second)) continue;
            SdlConstraintDraw draw;
            draw.color = rod->Color;
            draw.width = rod->LineWidth;
            appendSegment(draw, first, second);
            output.push_back(std::move(draw));
        }
    }
}

void collectSdlPhysicsDebugDraws(Workspace& workspace,
                                 std::vector<SdlConstraintDraw>& output) {
    const Color4 WELD_COLOR{0.25f, 1.0f, 0.4f, 1.0f};
    const Color4 BALL_SOCKET_COLOR{0.45f, 0.6f, 1.0f, 1.0f};
    const Color4 NO_COLLISION_COLOR{1.0f, 0.35f, 0.35f, 1.0f};
    for (Instance* instance : workspace.getRenderConstraints()) {
        Vector3 first;
        Vector3 second;
        if (!endpointPair(instance, first, second)) continue;
        SdlConstraintDraw draw;
        draw.independentSegments = true;
        if (dynamic_cast<Weld*>(instance)) {
            draw.color = WELD_COLOR;
            appendSegment(draw, first, second);
            appendCross(draw, (first + second) * 0.5f, 0.2f);
        } else if (dynamic_cast<BallSocket*>(instance)) {
            draw.color = BALL_SOCKET_COLOR;
            const Vector3 pivot = (first + second) * 0.5f;
            appendCircle(draw, pivot, {1, 0, 0}, 0.3f);
            appendCircle(draw, pivot, {0, 1, 0}, 0.3f);
            appendCircle(draw, pivot, {0, 0, 1}, 0.3f);
            appendSegment(draw, first, pivot);
            appendSegment(draw, second, pivot);
        } else if (dynamic_cast<NoCollision*>(instance)) {
            draw.color = NO_COLLISION_COLOR;
            appendSegment(draw, first, second);
            const Vector3 midpoint = (first + second) * 0.5f;
            appendCircle(draw, midpoint, {0, 1, 0}, 0.35f);
            appendSegment(draw, midpoint + Vector3(-0.25f, 0, -0.25f),
                          midpoint + Vector3(0.25f, 0, 0.25f));
        } else if (auto* motor = dynamic_cast<Motor*>(instance)) {
            draw.color = {1.0f, 0.85f, 0.2f, 1.0f};
            const Vector3 pivot = (first + second) * 0.5f;
            const Vector3 axis = motor->Axis.normalize();
            appendSegment(draw, pivot - axis * 1.5f, pivot + axis * 1.5f);
            appendCross(draw, pivot, 0.12f);
            appendCircle(draw, pivot, axis, 0.75f);
            output.push_back(std::move(draw));
            continue;
        } else {
            continue;
        }
        draw.width = 0.05f;
        output.push_back(std::move(draw));
    }

    for (Attachment* attachment : workspace.getRenderAttachments()) {
        if (!attachment) continue;
        const CFrame frame = attachment->getWorldCFrame();
        const Vector3 origin = frame.Position;
        const Vector3 directions[] = {
            frame.Rotation.getRight() * 0.45f,
            frame.Rotation.getUp() * 0.18f,
            frame.Rotation.getForward() * 0.18f
        };
        for (const Vector3& direction : directions) {
            SdlConstraintDraw draw;
            draw.independentSegments = true;
            draw.color = {1.0f, 0.55f, 0.15f, 1.0f};
            appendSegment(draw, origin, origin + direction);
            output.push_back(std::move(draw));
        }
    }

    for (Force* force : workspace.getRenderForces()) {
        if (!force || !force->Enabled || force->Value.length() <= 0.0001f) continue;
        auto parent = force->Parent.lock();
        if (!parent || !parent->IsA("BaseCube")) continue;
        SdlConstraintDraw draw;
        draw.independentSegments = true;
        draw.color = {1.0f, 0.3f, 0.25f, 1.0f};
        const Vector3 origin = static_cast<Spatial*>(parent.get())->getWorldCFrame().Position;
        const Vector3 direction = force->Value.normalize();
        const float length = (std::min)((std::max)(force->Value.length() * 0.01f, 1.0f), 4.0f);
        appendArrow(draw, origin, direction, length);
        output.push_back(std::move(draw));
    }
}
