#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runGizmoRegression() {
    int failures = 0;
    auto expect = [&failures](bool condition, const char* name) {
        std::cout << "[GizmoRegression] " << (condition ? "PASS: " : "FAIL: ") << name << '\n';
        if (!condition) {
            ++failures;
        }
    };

    expect(static_cast<int>(GizmoOperation::Move) == 7 &&
               static_cast<int>(GizmoOperation::Rotate) == 120 &&
               static_cast<int>(GizmoOperation::Resize) == 896 &&
               static_cast<int>(GizmoSpace::Local) == 0 &&
               static_cast<int>(GizmoSpace::World) == 1,
           "saved gizmo enum values stay unchanged");
    expect(gizmoOperationFromInt(7) == GizmoOperation::Move &&
               gizmoOperationFromInt(120) == GizmoOperation::Rotate &&
               gizmoOperationFromInt(896) == GizmoOperation::Resize &&
               !gizmoOperationFromInt(1).has_value(),
           "saved GizmoOp integers map to the current operations");
    expect(gizmoSpaceFromInt(0) == GizmoSpace::Local &&
               gizmoSpaceFromInt(1) == GizmoSpace::World &&
               !gizmoSpaceFromInt(2).has_value(),
           "saved GizmoMode integers map to the current spaces");

    const Vector3 cameraPosition(0.0f, 0.0f, 12.0f);
    const Vector3 cameraForward(0.0f, 0.0f, -1.0f);
    const Vector3 cameraRight(1.0f, 0.0f, 0.0f);
    const Vector3 cameraUp(0.0f, 1.0f, 0.0f);
    const Vector2 viewportOrigin(0.0f, 0.0f);
    const Vector2 viewportSize(800.0f, 600.0f);
    const Matrix4 viewProjection =
        Matrix4::Perspective(45.0f, viewportSize.x / viewportSize.y, 0.1f, 1000.0f) *
        Matrix4::LookAt(cameraPosition, Vector3(0.0f, 0.0f, 0.0f), cameraUp);

    GizmoView view;
    view.viewProjection = viewProjection;
    view.cameraPosition = cameraPosition;
    view.cameraForward = cameraForward;
    view.viewportOrigin = viewportOrigin;
    view.viewportSize = viewportSize;

    auto rayThrough = [&](const Vector3& world) {
        const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
            viewProjection, world, viewportOrigin, viewportSize);
        return ViewportGeometry::makeScreenRay(
            cameraPosition, cameraForward, cameraRight, cameraUp,
            projected.position, viewportSize);
    };
    auto screenOf = [&](const Vector3& world) {
        return ViewportGeometry::projectWorldToScreen(
            viewProjection, world, viewportOrigin, viewportSize).position;
    };

    const ViewportGeometry::PlaneDragDelta axisMove = ViewportGeometry::planeDragDelta(
        rayThrough(Vector3(0.0f, 0.0f, 0.0f)),
        rayThrough(Vector3(2.0f, 0.0f, 0.0f)),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f));
    expect(axisMove.valid && near(axisMove.delta.x, 2.0f) && near(axisMove.delta.y, 0.0f),
           "plane drag reports the axis movement");
    const ViewportGeometry::PlaneDragDelta planeMove = ViewportGeometry::planeDragDelta(
        rayThrough(Vector3(0.0f, 0.0f, 0.0f)),
        rayThrough(Vector3(1.5f, -0.5f, 0.0f)),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f));
    expect(planeMove.valid && near(planeMove.delta.x, 1.5f) && near(planeMove.delta.y, -0.5f),
           "plane drag reports both plane axes");
    const ViewportGeometry::PlaneDragDelta missedPlane = ViewportGeometry::planeDragDelta(
        rayThrough(Vector3(0.0f, 0.0f, 0.0f)),
        ViewportGeometry::Ray{cameraPosition, Vector3(1.0f, 0.0f, 0.0f)},
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f));
    expect(!missedPlane.valid, "a ray parallel to the drag plane is not a valid move");

    const ViewportGeometry::RingAngle positiveAngle = ViewportGeometry::ringSignedAngle(
        rayThrough(Vector3(0.0f, 1.0f, 0.0f)),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f),
        Vector3(1.0f, 0.0f, 0.0f));
    const ViewportGeometry::RingAngle negativeAngle = ViewportGeometry::ringSignedAngle(
        rayThrough(Vector3(0.0f, -1.0f, 0.0f)),
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, 1.0f),
        Vector3(1.0f, 0.0f, 0.0f));
    expect(positiveAngle.valid && near(positiveAngle.angleDegrees, 90.0f, 0.2f),
           "ring angle is positive in the right-hand direction");
    expect(negativeAngle.valid && near(negativeAngle.angleDegrees, -90.0f, 0.2f),
           "ring angle is negative in the opposite direction");
    expect(near(GizmoMath::wrapDegrees(190.0f), -170.0f) &&
               near(GizmoMath::wrapDegrees(-190.0f), 170.0f),
           "angle steps wrap across 180 degrees");

    MoveGizmo move;
    expect(move.configure(Vector3(0.0f, 0.0f, 0.0f), Quaternion(), 0.20f, view),
           "move gizmo configures in front of the camera");
    const ViewportGeometry::ProjectedPoint moveCenter = ViewportGeometry::projectWorldToScreen(
        viewProjection, Vector3(0.0f, 0.0f, 0.0f), viewportOrigin, viewportSize);
    const float moveLength = ViewportGeometry::gizmoWorldLength(0.20f, moveCenter.depth, viewportSize);
    const MoveGizmo::HitResult xHit = move.hitTest(screenOf(Vector3(moveLength * 0.6f, 0.0f, 0.0f)));
    expect(xHit.hit && xHit.kind == MoveGizmo::HandleKind::Axis && xHit.axis == 0,
           "move gizmo hits the visible X axis");
    const MoveGizmo::HitResult zHit = move.hitTest(screenOf(Vector3(0.0f, 0.0f, moveLength * 0.6f)));
    expect(!zHit.hit || zHit.axis != 2,
           "move gizmo ignores the axis parallel to the view");

    const Vector2 xHandle = screenOf(Vector3(moveLength * 0.6f, 0.0f, 0.0f));
    expect(move.beginDrag(xHandle, rayThrough(Vector3(moveLength * 0.6f, 0.0f, 0.0f)), true, 1.0f),
           "move gizmo starts an axis drag");
    const MoveGizmo::DragResult snappedMove = move.updateDrag(
        rayThrough(Vector3(moveLength * 0.6f + 1.4f, 0.0f, 0.0f)));
    expect(snappedMove.valid && near(snappedMove.delta.x, 1.0f) && near(snappedMove.delta.y, 0.0f),
           "world axis snap rounds the cumulative move");
    const MoveGizmo::DragResult heldMove = move.updateDrag(
        ViewportGeometry::Ray{cameraPosition, Vector3(1.0f, 0.0f, 0.0f)});
    expect(heldMove.valid && near(heldMove.delta.x, 1.0f),
           "move drag keeps the last value when the ray misses the plane");
    move.endDrag();

    const Quaternion localTurn = Quaternion::fromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), 90.0f);
    expect(move.configure(Vector3(0.0f, 0.0f, 0.0f), localTurn, 0.20f, view),
           "move gizmo configures local axes");
    const Vector3 localX = localTurn.rotate(Vector3(1.0f, 0.0f, 0.0f));
    const Vector2 localHandle = screenOf(localX * (moveLength * 0.6f));
    expect(move.beginDrag(localHandle, rayThrough(localX * (moveLength * 0.6f)), true, 1.0f),
           "move gizmo starts a local axis drag");
    const MoveGizmo::DragResult localSnap = move.updateDrag(
        rayThrough(localX * (moveLength * 0.6f + 1.4f)));
    const float localAmount = Vector3::Dot(localSnap.delta, localX);
    expect(localSnap.valid && near(localAmount, 1.0f) &&
               near(Vector3::Dot(localSnap.delta, localTurn.rotate(Vector3(0.0f, 1.0f, 0.0f))), 0.0f),
           "local axis snap rounds along the local axis");
    move.endDrag();

    const Vector3 rotateCamera(8.0f, 6.0f, 8.0f);
    const Vector3 rotateForward = (Vector3(0.0f, 0.0f, 0.0f) - rotateCamera).normalize();
    const Vector3 rotateRight = Vector3::Cross(rotateForward, Vector3(0.0f, 1.0f, 0.0f)).normalize();
    const Vector3 rotateUp = Vector3::Cross(rotateRight, rotateForward).normalize();
    const Matrix4 rotateViewProjection =
        Matrix4::Perspective(45.0f, viewportSize.x / viewportSize.y, 0.1f, 1000.0f) *
        Matrix4::LookAt(rotateCamera, Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f));
    GizmoView rotateView = view;
    rotateView.viewProjection = rotateViewProjection;
    rotateView.cameraPosition = rotateCamera;
    rotateView.cameraForward = rotateForward;
    auto rotateRay = [&](const Vector3& world) {
        const ViewportGeometry::ProjectedPoint projected = ViewportGeometry::projectWorldToScreen(
            rotateViewProjection, world, viewportOrigin, viewportSize);
        return ViewportGeometry::makeScreenRay(
            rotateCamera, rotateForward, rotateRight, rotateUp,
            projected.position, viewportSize);
    };
    auto rotateScreen = [&](const Vector3& world) {
        return ViewportGeometry::projectWorldToScreen(
            rotateViewProjection, world, viewportOrigin, viewportSize).position;
    };

    RotateGizmo rotate;
    expect(rotate.configure(Vector3(0.0f, 0.0f, 0.0f), Quaternion(), 0.20f, rotateView),
           "rotate gizmo configures in front of the camera");
    const ViewportGeometry::ProjectedPoint rotateCenter = ViewportGeometry::projectWorldToScreen(
        rotateViewProjection, Vector3(0.0f, 0.0f, 0.0f), viewportOrigin, viewportSize);
    const float ringRadius = ViewportGeometry::gizmoWorldLength(
        0.20f, rotateCenter.depth, viewportSize) * RotateGizmo::RING_RADIUS_FACTOR;
    Vector3 ringFirst;
    Vector3 ringSecond;
    expect(GizmoMath::perpendicularBasis(Vector3(0.0f, 1.0f, 0.0f), ringFirst, ringSecond),
           "rotate test builds a Y ring basis");
    Vector3 ringStart;
    bool foundFrontRing = false;
    for (int sample = 0; sample < 32; ++sample) {
        const float angle = 2.0f * GizmoMath::PI * static_cast<float>(sample) / 32.0f;
        const Vector3 point = (ringFirst * std::cos(angle) + ringSecond * std::sin(angle)) * ringRadius;
        if (Vector3::Dot(point, rotateCamera) < 0.0f) {
            continue;
        }
        if (rotate.hitTest(rotateScreen(point)) == 1) {
            ringStart = point;
            foundFrontRing = true;
            break;
        }
    }
    expect(foundFrontRing, "rotate gizmo hits the front of the Y ring");
    expect(foundFrontRing &&
               rotate.beginDrag(rotateScreen(ringStart), rotateRay(ringStart), false, 15.0f) &&
               rotate.dragResult().ring == 1,
           "rotate gizmo starts a ring drag");
    float accumulated = 0.0f;
    bool rotateStepsValid = true;
    for (int step = 1; step <= 8; ++step) {
        const float angle = 45.0f * static_cast<float>(step);
        const Quaternion turn = Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), angle);
        const Vector3 point = turn.rotate(ringStart);
        const RotateGizmo::DragResult drag = rotate.updateDrag(rotateRay(point));
        if (!drag.valid) {
            rotateStepsValid = false;
        }
        accumulated = drag.angleDegrees;
    }
    expect(rotateStepsValid && near(accumulated, 360.0f, 1.0f),
           "rotate drag accumulates past 180 degrees");
    const RotateGizmo::DragResult heldRotate = rotate.updateDrag(
        ViewportGeometry::Ray{rotateCamera, Vector3(1.0f, 0.0f, 0.0f)});
    expect(heldRotate.valid && near(heldRotate.angleDegrees, accumulated, 1.0f),
           "rotate drag keeps the last angle when the ray misses the plane");
    rotate.endDrag();

    expect(foundFrontRing &&
               rotate.beginDrag(rotateScreen(ringStart), rotateRay(ringStart), true, 15.0f),
           "rotate gizmo starts a snapped ring drag");
    const Quaternion snapTurn = Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 20.0f);
    const RotateGizmo::DragResult snappedRotate = rotate.updateDrag(rotateRay(snapTurn.rotate(ringStart)));
    expect(snappedRotate.valid && near(snappedRotate.angleDegrees, 15.0f, 0.2f),
           "rotate snap rounds the accumulated angle");
    rotate.endDrag();

    const Vector3 fixedCenter(1.0f, 2.0f, 3.0f);
    const Vector3 startPosition(3.0f, 2.0f, 3.0f);
    const Quaternion halfTurn = Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 180.0f);
    const Vector3 rotatedPosition = fixedCenter + halfTurn.rotate(startPosition - fixedCenter);
    expect(near(rotatedPosition.x, -1.0f) && near(rotatedPosition.y, 2.0f) && near(rotatedPosition.z, 3.0f),
           "rotation keeps the gizmo center fixed");

    ResizeGizmo resize;
    expect(resize.configureLocal(
               Vector3(0.0f, 0.0f, 0.0f), Quaternion(), Vector3(4.0f, 4.0f, 4.0f),
               Vector3(0.0f, 0.0f, 0.0f), viewProjection, viewportOrigin, viewportSize),
           "resize gizmo configures local face handles");
    const ResizeGizmo::Handle& plusX = resize.handle(0);
    expect(plusX.visible && resize.hitTest(plusX.screenPosition).hit,
           "resize gizmo hits a face handle");
    expect(resize.beginDrag(plusX.screenPosition, rayThrough(plusX.worldPosition)),
           "resize gizmo starts a face drag");
    const ResizeGizmo::DragResult resized = resize.updateDrag(
        rayThrough(plusX.worldPosition + Vector3(1.4f, 0.0f, 0.0f)));
    const Vector3 snappedSize = ViewportGeometry::additiveAxisResize(
        Vector3(4.0f, 4.0f, 4.0f), 0, resized.sizeDelta, true, 1.0f);
    expect(resized.valid && near(snappedSize.x, 5.0f),
           "resize snap uses the applied size");
    expect(GizmoDrawing::formatResize("X", snappedSize.x - 4.0f, "Size", snappedSize.x) ==
               "X +1.000 studs / Size 5.000",
           "resize label shows the snapped delta and size");
    const Vector3 minimumSize = ViewportGeometry::additiveAxisResize(
        Vector3(1.0f, 1.0f, 1.0f), 0, -4.0f, false, 1.0f);
    expect(near(minimumSize.x, 0.05f) &&
               GizmoDrawing::formatResize("X", minimumSize.x - 1.0f, "Size", minimumSize.x) ==
                   "X -0.950 studs / Size 0.050",
           "resize label shows the minimum size that was actually applied");
    const ResizeGizmo::DragResult heldResize = resize.updateDrag(
        ViewportGeometry::Ray{cameraPosition, Vector3(0.0f, 1.0f, 0.0f)});
    expect(heldResize.valid && near(heldResize.axisDelta, resized.axisDelta),
           "resize drag keeps the last value when the ray misses the plane");
    resize.endDrag();

    expect(GizmoDrawing::formatAxisTranslate("X", 3.0f) == "X +3.000 studs" &&
               GizmoDrawing::formatAxisTranslate("X", -0.0001f) == "X +0.000 studs",
           "move label formats the signed stud delta");
    expect(GizmoDrawing::formatRotate("Y", 45.0f) == "Y +45.0\xC2\xB0",
           "rotate label formats the signed angle");

    std::cout << "[GizmoRegression] " << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runViewportHelperRegression() {
    int failures = 0;
    auto expect = [&failures](bool condition, const char* name) {
        std::cout << "[ViewportHelperRegression] "
                  << (condition ? "PASS" : "FAIL") << ": " << name << '\n';
        if (!condition) ++failures;
    };

    const Quaternion identity;
    const CFrame identityBox(Vector3(0.0f, 0.0f, 0.0f), identity);

    const Vector2 contentOrigin(100.0f, 50.0f);
    const Vector2 contentSize(200.0f, 100.0f);
    expect(ViewportGeometry::containsScreenPoint(
               contentOrigin, contentSize, Vector2(100.0f, 50.0f)),
           "viewport content accepts its top-left edge");
    expect(ViewportGeometry::containsScreenPoint(
               contentOrigin, contentSize, Vector2(299.999f, 149.999f)),
           "viewport content accepts points before the far edge");
    expect(!ViewportGeometry::containsScreenPoint(
               contentOrigin, contentSize, Vector2(300.0f, 149.0f)) &&
               !ViewportGeometry::containsScreenPoint(
                   contentOrigin, contentSize, Vector2(299.0f, 150.0f)) &&
               !ViewportGeometry::containsScreenPoint(
                   contentOrigin, contentSize, Vector2(99.0f, 100.0f)),
           "viewport content rejects letterbox and half-open far edges");
    expect(!ViewportGeometry::containsScreenPoint(
               contentOrigin, Vector2(0.0f, 100.0f), Vector2(100.0f, 50.0f)),
           "viewport content rejects non-positive dimensions");
    const ViewportGeometry::ObbRayHit externalHit = ViewportGeometry::raycastObb(
        {Vector3(0.0f, 0.0f, 5.0f), Vector3(0.0f, 0.0f, -1.0f)},
        identityBox,
        Vector3(2.0f, 2.0f, 2.0f));
    expect(externalHit.hit && near(externalHit.distance, 4.0f)
               && externalHit.axis == 2 && near(externalHit.sign, 1.0f),
           "external OBB ray hit preserves distance, axis, and face sign");

    const ViewportGeometry::ObbRayHit insideHit = ViewportGeometry::raycastObb(
        {Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f)},
        identityBox,
        Vector3(2.0f, 2.0f, 2.0f));
    expect(insideHit.hit && near(insideHit.distance, 1.0f)
               && insideHit.axis == 0 && near(insideHit.sign, -1.0f),
           "inside OBB ray exits with the established axis/sign semantics");

    const Quaternion rotatedBoxRotation =
        Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 90.0f);
    const ViewportGeometry::ObbRayHit rotatedHit = ViewportGeometry::raycastObb(
        {Vector3(0.0f, 0.0f, 5.0f), Vector3(0.0f, 0.0f, -1.0f)},
        CFrame(Vector3(0.0f, 0.0f, 0.0f), rotatedBoxRotation),
        Vector3(2.0f, 2.0f, 4.0f));
    expect(rotatedHit.hit && near(rotatedHit.distance, 4.0f)
               && rotatedHit.axis == 0 && near(rotatedHit.sign, -1.0f),
           "rotated OBB ray hit reports the rotated local face");

    expect(!ViewportGeometry::obbIntersects(
               Vector3(0.0f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f),
               Vector3(2.01f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f)),
           "SAT rejects separated OBBs");
    expect(!ViewportGeometry::obbIntersects(
               Vector3(0.0f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f),
               Vector3(2.0f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f)),
           "SAT treats exact face contact as non-intersection");
    expect(ViewportGeometry::obbIntersects(
               Vector3(0.0f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f),
               Vector3(1.99f, 0.0f, 0.0f), identity, Vector3(2.0f, 2.0f, 2.0f)),
           "SAT accepts positive-volume overlap");

    const ViewportGeometry::Ray centerRay = ViewportGeometry::makeScreenRay(
        Vector3(3.0f, 4.0f, 5.0f),
        Vector3(0.0f, 0.0f, -1.0f),
        Vector3(1.0f, 0.0f, 0.0f),
        Vector3(0.0f, 1.0f, 0.0f),
        Vector2(640.0f, 360.0f),
        Vector2(1280.0f, 720.0f));
    expect(positionDistance(centerRay.origin, Vector3(3.0f, 4.0f, 5.0f)) <= 0.001f
               && positionDistance(centerRay.direction, Vector3(0.0f, 0.0f, -1.0f)) <= 0.001f,
           "screen-center ray uses the camera origin and forward direction");

    auto transformParent = std::make_shared<Model>(Vector3(10.0f, 2.0f, -4.0f));
    transformParent->setRotation(
        Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 90.0f));
    auto transformChild = std::make_shared<BaseCube>(
        Vector3(1.0f, 0.0f, 0.0f), Vector3(1.0f, 1.0f, 1.0f));
    transformChild->Name = "TransformChild";
    transformParent->addChild(transformChild);
    const Vector3 expectedLocalPosition(2.0f, -1.0f, 3.0f);
    const Vector3 worldPosition =
        transformParent->getWorldCFrame().pointToWorld(expectedLocalPosition);
    expect(positionDistance(
               ViewportGeometry::worldToLocalPosition(worldPosition, *transformChild),
               expectedLocalPosition) <= 0.001f,
           "world position converts through a rotated Spatial parent");

    const Quaternion expectedLocalRotation =
        Quaternion::fromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), 30.0f);
    const Quaternion worldRotation =
        transformParent->getWorldCFrame().Rotation * expectedLocalRotation;
    expect(quaternionDotMagnitude(
               ViewportGeometry::worldToLocalRotation(worldRotation, *transformChild),
               expectedLocalRotation) >= 0.9999f,
           "world rotation converts through a rotated Spatial parent");

    auto editorWorkspace = std::make_shared<Workspace>();
    auto editorModel = std::make_shared<Model>();
    auto editorChild = std::make_shared<BaseCube>(
        Vector3(), Vector3(1.0f, 1.0f, 1.0f));
    editorWorkspace->addChild(editorModel);
    editorModel->setPosition(Vector3(2.0f, 0.0f, 0.0f));
    editorModel->addChild(editorChild);
    editorChild->setPosition(Vector3(1.0f, 0.0f, 0.0f));
    const CFrame editorModelBefore = editorModel->getWorldCFrame();
    const CFrame editorChildBefore = editorChild->getWorldCFrame();
    const CFrame editorChildLocal = editorChild->getCFrame();
    const Vector3 editorDelta(3.0f, 4.0f, -2.0f);
    ViewportGeometry::applyEditorWorldCFrame(
        *editorModel,
        CFrame(editorModelBefore.Position + editorDelta, editorModelBefore.Rotation));
    expect(positionDistance(editorModel->getWorldPosition(),
                            editorModelBefore.Position + editorDelta) <= 0.001f
               && positionDistance(editorChild->getWorldPosition(),
                                   editorChildBefore.Position + editorDelta) <= 0.001f
               && positionDistance(editorChild->getPosition(), editorChildLocal.Position) <= 0.001f,
           "Editor Model translation moves descendants while preserving child local position");

    const Quaternion editorQuarterTurn =
        Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 90.0f);
    ViewportGeometry::applyEditorWorldCFrame(
        *editorModel, CFrame(editorModel->getWorldPosition(), editorQuarterTurn));
    const CFrame expectedRotatedChild = editorModel->getWorldCFrame() * editorChildLocal;
    expect(positionDistance(editorChild->getWorldPosition(), expectedRotatedChild.Position) <= 0.001f
               && quaternionDotMagnitude(editorChild->getWorldCFrame().Rotation,
                                         expectedRotatedChild.Rotation) >= 0.9999f,
           "Editor Model rotation carries descendants around the Model frame");

    ViewportGeometry::applyEditorWorldCFrame(*editorModel, editorModelBefore);
    CommandHistory editorHistory;
    const GizmoState editorBeforeState{
        editorModel->getPosition(), editorModel->Size, editorModel->getRotation()};
    const GizmoState editorAfterState{
        Vector3(7.0f, 1.0f, -3.0f), editorModel->Size, editorQuarterTurn};
    editorHistory.execute(std::make_unique<MultiGizmoCommand>(
        std::vector<MultiGizmoCommand::Entry>{{
            editorModel, editorBeforeState, editorAfterState}}));
    const CFrame commandChildAfter = editorModel->getWorldCFrame() * editorChildLocal;
    expect(positionDistance(editorChild->getWorldPosition(), commandChildAfter.Position) <= 0.001f,
           "MultiGizmoCommand execute carries Model descendants");
    editorHistory.undo();
    expect(positionDistance(editorModel->getWorldPosition(), editorModelBefore.Position) <= 0.001f
               && positionDistance(editorChild->getWorldPosition(), editorChildBefore.Position) <= 0.001f
               && positionDistance(editorChild->getPosition(), editorChildLocal.Position) <= 0.001f,
           "MultiGizmoCommand undo restores Model descendants and child local position");

    auto physicsEditorWorkspace = std::make_shared<Workspace>();
    physicsEditorWorkspace->Name = "PhysicsEditorWorkspace";
    physicsEditorWorkspace->Gravity = {};
    physicsEditorWorkspace->initPhysics();
    Physics* editorPhysics = physicsEditorWorkspace->getPhysicsEngine();
    auto physicsEditorModel = std::make_shared<Model>();
    physicsEditorModel->Name = "PhysicsEditorModel";
    auto physicsEditorChild = std::make_shared<Cube>(
        Vector3(), Vector3(2.0f, 2.0f, 2.0f));
    physicsEditorChild->Name = "PhysicsEditorChild";
    physicsEditorChild->Anchored = true;
    physicsEditorWorkspace->addChild(physicsEditorModel);
    physicsEditorModel->setCFrame(CFrame(
        Vector3(4.0f, 2.0f, -3.0f),
        Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 15.0f)));
    physicsEditorModel->addChild(physicsEditorChild);
    const CFrame physicsChildLocal(
        Vector3(2.0f, 1.0f, -1.0f),
        Quaternion::fromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), 20.0f));
    physicsEditorChild->setCFrame(physicsChildLocal);
    if (editorPhysics) editorPhysics->update(*physicsEditorWorkspace, 0.0f);
    expect(editorPhysics && editorPhysics->isAvailable()
               && editorPhysics->hasBody(*physicsEditorChild),
           "selected physics backend creates the Editor Model child body");

    const CFrame physicsModelTarget(
        Vector3(11.0f, 5.0f, 6.0f),
        Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 75.0f));
    ViewportGeometry::applyEditorWorldCFrame(*physicsEditorModel, physicsModelTarget);
    if (editorPhysics && editorPhysics->isAvailable()) {
        editorPhysics->update(*physicsEditorWorkspace, 1.0f / 60.0f);
        editorPhysics->syncCube(*physicsEditorChild);
        editorPhysics->update(*physicsEditorWorkspace, 1.0f / 60.0f);
    }
    const CFrame expectedPhysicsChildWorld = physicsModelTarget * physicsChildLocal;
    expect(positionDistance(physicsEditorModel->getWorldPosition(),
                            physicsModelTarget.Position) <= 0.001f
               && quaternionDotMagnitude(physicsEditorModel->getWorldCFrame().Rotation,
                                         physicsModelTarget.Rotation) >= 0.9999f
               && positionDistance(physicsEditorChild->getPosition(),
                                   physicsChildLocal.Position) <= 0.001f
               && quaternionDotMagnitude(physicsEditorChild->getRotation(),
                                         physicsChildLocal.Rotation) >= 0.9999f
               && positionDistance(physicsEditorChild->getWorldPosition(),
                                   expectedPhysicsChildWorld.Position) <= 0.001f
               && quaternionDotMagnitude(physicsEditorChild->getWorldCFrame().Rotation,
                                         expectedPhysicsChildWorld.Rotation) >= 0.9999f,
           "Editor Model transform survives physics update and sync with child local pose intact");

    const auto physicsEditorScenePath = std::filesystem::temp_directory_path() /
        ("recubin_viewport_model_physics_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) + ".rcbn");
    const bool physicsEditorSaved = SceneLoader::saveSceneResult(
        physicsEditorWorkspace.get(), physicsEditorScenePath.string());
    YAML::Node physicsEditorYaml;
    if (physicsEditorSaved)
        physicsEditorYaml = YAML::Load(FileLoader::readText(physicsEditorScenePath.string()));
    YAML::Node savedPhysicsModel;
    const YAML::Node savedRootChildren = physicsEditorYaml["Root"]["Children"];
    if (savedRootChildren && savedRootChildren.IsSequence()) {
        for (const YAML::Node& childNode : savedRootChildren) {
            if (childNode["Name"] && childNode["Name"].as<std::string>() == "PhysicsEditorModel") {
                savedPhysicsModel = childNode;
                break;
            }
        }
    }
    YAML::Node savedPhysicsChild;
    const YAML::Node savedModelChildren = savedPhysicsModel["Children"];
    if (savedModelChildren && savedModelChildren.IsSequence()) {
        for (const YAML::Node& childNode : savedModelChildren) {
            if (childNode["Name"] && childNode["Name"].as<std::string>() == "PhysicsEditorChild") {
                savedPhysicsChild = childNode;
                break;
            }
        }
    }
    const auto yamlVectorNear = [](const YAML::Node& node, const Vector3& expected) {
        return node && node.IsSequence() && node.size() == 3
            && near(node[0].as<float>(), expected.x)
            && near(node[1].as<float>(), expected.y)
            && near(node[2].as<float>(), expected.z);
    };
    const auto yamlQuaternionNear = [](const YAML::Node& node, const Quaternion& expected) {
        return node && node.IsSequence() && node.size() == 4
            && quaternionDotMagnitude(
                   Quaternion::fromNormalizedComponents(
                       node[3].as<float>(), node[0].as<float>(),
                       node[1].as<float>(), node[2].as<float>()),
                   expected) >= 0.9999f;
    };
    const YAML::Node savedModelProperties = savedPhysicsModel["Properties"];
    const YAML::Node savedChildProperties = savedPhysicsChild["Properties"];
    expect(physicsEditorSaved && savedPhysicsModel && savedPhysicsChild
               && yamlVectorNear(savedModelProperties["Position"],
                                 physicsEditorModel->getPosition())
               && yamlQuaternionNear(savedModelProperties["Rotation"],
                                     physicsEditorModel->getRotation())
               && yamlVectorNear(savedChildProperties["Position"], physicsChildLocal.Position),
           "scene save keeps the Editor Model and child local transform properties");

    const CFrame physicsModelLocalBeforeSave = physicsEditorModel->getCFrame();
    const SceneLoader::LoadResult loadedPhysicsEditorScene =
        SceneLoader::loadSceneResult(physicsEditorScenePath.string());
    Model* loadedPhysicsEditorModel = nullptr;
    BaseCube* loadedPhysicsEditorChild = nullptr;
    if (loadedPhysicsEditorScene && loadedPhysicsEditorScene.root) {
        Instance* modelInstance =
            loadedPhysicsEditorScene.root->getChild("PhysicsEditorModel");
        loadedPhysicsEditorModel = dynamic_cast<Model*>(modelInstance);
        if (loadedPhysicsEditorModel) {
            loadedPhysicsEditorChild = dynamic_cast<BaseCube*>(
                loadedPhysicsEditorModel->getChild("PhysicsEditorChild"));
        }
    }
    const CFrame expectedLoadedModelWorld = physicsModelLocalBeforeSave;
    const CFrame expectedLoadedChildWorld =
        expectedLoadedModelWorld * physicsChildLocal;
    expect(loadedPhysicsEditorModel && loadedPhysicsEditorChild
               && positionDistance(loadedPhysicsEditorModel->getPosition(),
                                   physicsModelLocalBeforeSave.Position) <= 0.001f
               && quaternionDotMagnitude(loadedPhysicsEditorModel->getRotation(),
                                         physicsModelLocalBeforeSave.Rotation) >= 0.9999f
               && positionDistance(loadedPhysicsEditorChild->getPosition(),
                                   physicsChildLocal.Position) <= 0.001f
               && quaternionDotMagnitude(loadedPhysicsEditorChild->getRotation(),
                                         physicsChildLocal.Rotation) >= 0.9999f
               && positionDistance(loadedPhysicsEditorModel->getWorldPosition(),
                                   expectedLoadedModelWorld.Position) <= 0.001f
               && quaternionDotMagnitude(
                      loadedPhysicsEditorModel->getWorldCFrame().Rotation,
                      expectedLoadedModelWorld.Rotation) >= 0.9999f
               && positionDistance(loadedPhysicsEditorChild->getWorldPosition(),
                                   expectedLoadedChildWorld.Position) <= 0.001f
               && quaternionDotMagnitude(
                      loadedPhysicsEditorChild->getWorldCFrame().Rotation,
                      expectedLoadedChildWorld.Rotation) >= 0.9999f,
           "scene load restores Model and child local transforms with composed world poses");
    std::error_code physicsEditorRemoveError;
    std::filesystem::remove(physicsEditorScenePath, physicsEditorRemoveError);

    const Matrix4 projection = Matrix4::Perspective(45.0f, 2.0f, 0.1f, 100.0f);
    const Matrix4 view = Matrix4::LookAt(
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, -1.0f),
        Vector3(0.0f, 1.0f, 0.0f));
    const ViewportGeometry::ProjectedPoint centerProjection =
        ViewportGeometry::projectWorldToScreen(
            projection * view,
            Vector3(0.0f, 0.0f, -5.0f),
            Vector2(10.0f, 20.0f),
            Vector2(200.0f, 100.0f));
    expect(centerProjection.visible && near(centerProjection.position.x, 110.0f)
               && near(centerProjection.position.y, 70.0f),
           "front-facing center point projects to the viewport center");
    const Vector2 detachedOrigin(-800.0f, 120.0f);
    const Vector2 detachedSize(200.0f, 100.0f);
    const Vector3 testPoint(1.0f, 0.5f, -5.0f);
    const auto projectedPoint = ViewportGeometry::projectWorldToScreen(
        projection * view, testPoint, detachedOrigin, detachedSize);
    const auto detachedRay = ViewportGeometry::makeScreenRay(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, -1.0f),
        Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f),
        Vector2(projectedPoint.position.x - detachedOrigin.x,
                projectedPoint.position.y - detachedOrigin.y), detachedSize);
    expect(projectedPoint.visible &&
               positionDistance(detachedRay.direction, testPoint.normalize()) <= 0.001f,
           "detached viewport projection and picking ray agree in logical coordinates");
    const auto scaledRay = ViewportGeometry::makeScreenRay(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, -1.0f),
        Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 1.0f, 0.0f),
        Vector2((projectedPoint.position.x - detachedOrigin.x) * 2.0f,
                (projectedPoint.position.y - detachedOrigin.y) * 2.0f),
        Vector2(detachedSize.x * 2.0f, detachedSize.y * 2.0f));
    expect(positionDistance(detachedRay.direction, scaledRay.direction) <= 0.001f,
           "picking ray is invariant under framebuffer density changes");
    expect(!ViewportGeometry::projectWorldToScreen(
                projection * view,
                Vector3(0.0f, 0.0f, 5.0f),
                Vector2(10.0f, 20.0f),
                Vector2(200.0f, 100.0f)).visible,
           "point behind the camera is not visible");

    // Retinaでも3D projectionはFramebufferのアスペクトを使うが、NDCの配置先は
    // ImGui論理座標のままにする。同じ16:9なら倍率1x/2xで表示位置は変わらない。
    const Vector3 guiCameraPosition(0.0f, 0.0f, 0.0f);
    const Vector3 guiCameraForward(0.0f, 0.0f, -1.0f);
    const Vector3 guiCameraRight(1.0f, 0.0f, 0.0f);
    const Vector3 guiCameraUp(0.0f, 1.0f, 0.0f);
    const GameGuiRenderContext normalDpiContext = GameGuiDrawing::makeContext(
        0.0f, 0.0f, 1280.0f, 720.0f,
        guiCameraPosition, guiCameraForward, guiCameraRight, guiCameraUp,
        1280.0f / 720.0f);
    const GameGuiRenderContext retinaContext = GameGuiDrawing::makeContext(
        0.0f, 0.0f, 1280.0f, 720.0f,
        guiCameraPosition, guiCameraForward, guiCameraRight, guiCameraUp,
        2560.0f / 1440.0f);
    const Vector3 billboardParentPosition(0.0f, 0.0f, -5.0f);
    const Vector3 billboardAnchor = CFrame(billboardParentPosition).pointToWorld(
        Vector3(0.0f, 1.25f, 0.0f));
    const auto normalDpiProjection = ViewportGeometry::projectWorldToScreen(
        normalDpiContext.projection * normalDpiContext.view,
        billboardAnchor,
        Vector2(normalDpiContext.viewportX, normalDpiContext.viewportY),
        Vector2(normalDpiContext.viewportWidth, normalDpiContext.viewportHeight));
    const auto retinaProjection = ViewportGeometry::projectWorldToScreen(
        retinaContext.projection * retinaContext.view,
        billboardAnchor,
        Vector2(retinaContext.viewportX, retinaContext.viewportY),
        Vector2(retinaContext.viewportWidth, retinaContext.viewportHeight));
    expect(normalDpiProjection.visible && retinaProjection.visible
               && positionDistance(
                      Vector3(normalDpiProjection.position.x, normalDpiProjection.position.y, 0.0f),
                      Vector3(retinaProjection.position.x, retinaProjection.position.y, 0.0f)) <= 0.001f,
           "Billboard projection is invariant between 1x and 2x framebuffer density");
    expect(near(normalDpiProjection.position.x, 640.0f)
               && normalDpiProjection.position.y < 360.0f,
           "positive local Y Billboard offset projects directly above its parent");

    const CFrame rotatedBillboardParent(
        Vector3(3.0f, 4.0f, -5.0f),
        Quaternion::fromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), 90.0f));
    const Vector3 rotatedAnchor = rotatedBillboardParent.pointToWorld(
        Vector3(0.0f, 1.25f, 0.0f));
    const Vector3 expectedRotatedAnchor = rotatedBillboardParent.Position
        + rotatedBillboardParent.Rotation.rotate(Vector3(0.0f, 1.25f, 0.0f));
    expect(positionDistance(rotatedAnchor, expectedRotatedAnchor) <= 0.001f,
           "Billboard offset follows the parent local rotation");

    auto workspace = std::make_shared<Workspace>();
    auto nestedModel = std::make_shared<Model>();
    nestedModel->Name = "NestedModel";
    auto innerModel = std::make_shared<Model>();
    innerModel->Name = "InnerModel";
    auto front = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, -3.0f), Vector3(1.0f, 1.0f, 1.0f));
    front->Name = "Front";
    auto lockedDescendant = std::make_shared<BaseCube>(
        Vector3(0.8f, 0.0f, 0.0f), Vector3(0.2f, 0.2f, 0.2f));
    lockedDescendant->Name = "LockedDescendant";
    auto behind = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, -6.0f), Vector3(1.0f, 1.0f, 1.0f));
    behind->Name = "Behind";
    workspace->addChild(nestedModel);
    nestedModel->addChild(innerModel);
    innerModel->addChild(front);
    front->addChild(lockedDescendant);
    workspace->addChild(behind);

    const ViewportGeometry::Ray sceneRay{
        Vector3(0.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, -1.0f)};
    const ViewportSceneQueries::BaseCubeRayHit nearest =
        ViewportSceneQueries::findNearestBaseCube(*workspace, sceneRay);
    expect(nearest.hit && nearest.cube == front.get(),
           "nearest BaseCube search traverses nested instances");
    const ViewportSceneQueries::SelectionRayHit promotedSelection =
        ViewportSceneQueries::findSelectionTarget(*workspace, sceneRay);
    expect(promotedSelection.hit && !promotedSelection.locked
               && promotedSelection.cube == front.get()
               && promotedSelection.target == nestedModel.get(),
           "selection promotes the nearest cube to its topmost Model");
    const ViewportSceneQueries::BaseCubeRayHit excluded =
        ViewportSceneQueries::findNearestBaseCube(*workspace, sceneRay, front.get());
    expect(excluded.hit && excluded.cube == behind.get(),
           "nearest BaseCube exclusion skips the target subtree");

    front->Locked = true;
    const ViewportSceneQueries::BaseCubeRayHit lockedNearest =
        ViewportSceneQueries::findNearestBaseCube(*workspace, sceneRay);
    expect(lockedNearest.hit && lockedNearest.cube == front.get()
               && ViewportSceneQueries::isLockedBaseCube(lockedNearest.cube),
           "front Locked cube remains the hit ahead of an unlocked cube");
    const ViewportSceneQueries::SelectionRayHit lockedSelection =
        ViewportSceneQueries::findSelectionTarget(*workspace, sceneRay);
    expect(lockedSelection.hit && lockedSelection.locked
               && lockedSelection.cube == front.get()
               && lockedSelection.target == front.get(),
           "Locked cube blocks selection without promoting to its Model");

    auto priorityWorkspace = std::make_shared<Workspace>();
    auto looseFront = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, -3.0f), Vector3(1.0f, 1.0f, 1.0f));
    looseFront->Name = "LooseFront";
    auto rearModel = std::make_shared<Model>();
    rearModel->Name = "RearModel";
    auto rearChild = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, -6.0f), Vector3(1.0f, 1.0f, 1.0f));
    rearChild->Name = "RearChild";
    priorityWorkspace->addChild(looseFront);
    priorityWorkspace->addChild(rearModel);
    rearModel->addChild(rearChild);
    const ViewportSceneQueries::SelectionRayHit depthPriority =
        ViewportSceneQueries::findSelectionTarget(*priorityWorkspace, sceneRay);
    expect(depthPriority.hit && depthPriority.target == looseFront.get(),
           "front loose cube remains ahead of a rear Model target");

    auto gapWorkspace = std::make_shared<Workspace>();
    auto gapModel = std::make_shared<Model>();
    gapModel->Name = "GapModel";
    auto gapLeft = std::make_shared<BaseCube>(
        Vector3(-2.0f, 0.0f, -4.0f), Vector3(1.0f, 1.0f, 1.0f));
    auto gapRight = std::make_shared<BaseCube>(
        Vector3(2.0f, 0.0f, -4.0f), Vector3(1.0f, 1.0f, 1.0f));
    gapLeft->Name = "GapLeft";
    gapRight->Name = "GapRight";
    gapWorkspace->addChild(gapModel);
    gapModel->addChild(gapLeft);
    gapModel->addChild(gapRight);
    expect(!ViewportSceneQueries::findSelectionTarget(*gapWorkspace, sceneRay).hit,
           "empty space inside a Model AABB is not selectable");

    {
        // 選択レイキャストの空間インデックス(BVH)は、旧来の線形走査(登録順で最初に最短を
        // 採る)と同じ結果を返さなければならない。回転したCube・入れ子のModel・巨大な床を含む。
        auto bvhWorkspace = std::make_shared<Workspace>();
        std::mt19937 rng(20261002);
        auto uniform = [&](float low, float high) {
            return std::uniform_real_distribution<float>(low, high)(rng);
        };
        auto bvhModel = std::make_shared<Model>();
        bvhModel->Name = "BvhModel";
        bvhWorkspace->addChild(bvhModel);
        std::vector<std::shared_ptr<BaseCube>> bvhCubes;
        for (int i = 0; i < 700; ++i) {
            auto cube = std::make_shared<BaseCube>(
                Vector3(uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f), uniform(-60.0f, 60.0f)),
                Vector3(uniform(0.5f, 6.0f), uniform(0.5f, 6.0f), uniform(0.5f, 6.0f)));
            cube->Name = "BvhCube" + std::to_string(i);
            cube->setRotation(Quaternion::fromAxisAngle(
                Vector3(uniform(-1.0f, 1.0f), uniform(-1.0f, 1.0f), 1.0f).normalize(),
                uniform(0.0f, 180.0f)));
            (i % 3 == 0 ? static_cast<Instance&>(*bvhModel) : static_cast<Instance&>(*bvhWorkspace))
                .addChild(cube);
            bvhCubes.push_back(cube);
        }
        auto bvhFloor = std::make_shared<BaseCube>(
            Vector3(0.0f, -70.0f, 0.0f), Vector3(2048.0f, 20.0f, 2048.0f));
        bvhFloor->Name = "BvhFloor";
        bvhWorkspace->addChild(bvhFloor);

        const auto referenceNearest = [&](const ViewportGeometry::Ray& ray, Instance* exclude) {
            ViewportSceneQueries::BaseCubeRayHit best;
            float bestDistance = 1e30f;
            for (BaseCube* cube : bvhWorkspace->getRenderBaseCubes()) {
                if (!cube) continue;
                if (exclude) {
                    bool excluded = false;
                    for (Instance* node = cube; node; ) {
                        if (node == exclude) { excluded = true; break; }
                        auto parent = node->Parent.lock();
                        node = parent.get();
                    }
                    if (excluded) continue;
                }
                const ViewportGeometry::ObbRayHit hit =
                    ViewportGeometry::raycastObb(ray, cube->getWorldCFrame(), cube->Size);
                if (hit.hit && hit.distance < bestDistance) {
                    bestDistance = hit.distance;
                    best.hit = true;
                    best.cube = cube;
                    best.obb = hit;
                }
            }
            return best;
        };
        const auto sameAsReference = [&](int rayCount, const char* label) {
            int mismatches = 0;
            for (int i = 0; i < rayCount; ++i) {
                const Vector3 origin(uniform(-80.0f, 80.0f), uniform(-50.0f, 80.0f), uniform(-80.0f, 80.0f));
                Vector3 direction(uniform(-1.0f, 1.0f), uniform(-1.0f, 1.0f), uniform(-1.0f, 1.0f));
                if (i % 7 == 0) direction.y = 0.0f;  // 軸に平行な成分を含む光線
                if (i % 11 == 0) direction.x = 0.0f;
                if (direction.length() < 1e-3f) direction = Vector3(0.0f, 0.0f, -1.0f);
                direction = direction.normalize();
                Instance* exclude = (i % 5 == 0) ? static_cast<Instance*>(bvhModel.get()) : nullptr;
                const ViewportGeometry::Ray ray{origin, direction};
                const auto expected = referenceNearest(ray, exclude);
                const auto actual =
                    ViewportSceneQueries::findNearestBaseCube(*bvhWorkspace, ray, exclude);
                if (expected.hit != actual.hit || expected.cube != actual.cube) ++mismatches;
            }
            expect(mismatches == 0, label);
        };

        // 1回目のprepare()は線形走査、2回続けて変化が無いとBVHを構築する。
        BaseCubeBvh& bvhRef = bvhWorkspace->getPickBvh();
        sameAsReference(50, "pick BVH: first queries (linear fallback) match the reference");
        expect(bvhRef.isBuilt(), "pick BVH builds once the scene is stable");
        sameAsReference(600, "pick BVH: random rays match the linear reference");

        // 姿勢の変更でBVHが無効になり、変更後も結果が一致する。
        const std::uint64_t epochBefore = Spatial::boundsEpoch();
        bvhCubes[10]->setPosition(bvhCubes[10]->getPosition() + Vector3(30.0f, 0.0f, 0.0f));
        expect(Spatial::boundsEpoch() != epochBefore, "moving a cube advances the bounds epoch");
        sameAsReference(100, "pick BVH: matches after a cube moves");
        sameAsReference(300, "pick BVH: matches after rebuild following a move");

        // Sizeの変更も検知される(AABBが古いと取りこぼす)。
        const std::uint64_t epochBeforeSize = Spatial::boundsEpoch();
        bvhCubes[20]->setSize(Vector3(40.0f, 40.0f, 40.0f));
        expect(Spatial::boundsEpoch() != epochBeforeSize, "resizing a cube advances the bounds epoch");
        sameAsReference(100, "pick BVH: matches after a cube is resized");
        sameAsReference(300, "pick BVH: matches after rebuild following a resize");

        // 付け替え・削除(ツリーの変更)も検知される。
        bvhWorkspace->removeChild(bvhCubes[30]->Name);
        bvhCubes[40]->setParent(nullptr);
        sameAsReference(100, "pick BVH: matches after cubes are removed");
        sameAsReference(300, "pick BVH: matches after rebuild following removals");
    }

    const ViewportSceneQueries::PickerRayHit cubePick =
        ViewportSceneQueries::findPickerTarget(
            *workspace, sceneRay, ViewportSceneQueries::PickerTargetType::BaseCube);
    expect(cubePick.hit && cubePick.target == front.get(),
           "BaseCube picker returns the nearest cube");

    auto attachment = std::make_shared<Attachment>(Vector3(3.0f, 0.0f, -2.0f));
    attachment->Name = "PickerAttachment";
    workspace->addChild(attachment);
    const ViewportSceneQueries::PickerRayHit attachmentPick =
        ViewportSceneQueries::findPickerTarget(
            *workspace,
            {Vector3(3.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, -1.0f)},
            ViewportSceneQueries::PickerTargetType::Attachment);
    expect(attachmentPick.hit && attachmentPick.target == attachment.get()
               && near(attachmentPick.distance, 1.75f),
           "Attachment picker uses the fixed helper hit volume");

    const std::vector<Instance*> boxSelection =
        ViewportSceneQueries::collectBoxSelectableCubes(
            *workspace,
            Matrix4(),
            Vector2(0.0f, 0.0f),
            Vector2(100.0f, 100.0f),
            Vector2(0.0f, 0.0f),
            Vector2(100.0f, 100.0f));
    expect(std::find(boxSelection.begin(), boxSelection.end(), behind.get())
               != boxSelection.end(),
           "box selection collects an unlocked cube");
    expect(std::find(boxSelection.begin(), boxSelection.end(), front.get())
                   == boxSelection.end()
               && std::find(boxSelection.begin(), boxSelection.end(), lockedDescendant.get())
                   == boxSelection.end(),
           "box selection excludes a Locked cube and its descendants");

    auto boundsRoot = std::make_shared<Model>(Vector3(10.0f, 0.0f, 0.0f));
    auto boundsLeft = std::make_shared<BaseCube>(
        Vector3(-2.0f, 1.0f, 0.0f), Vector3(2.0f, 2.0f, 2.0f));
    boundsLeft->Name = "BoundsLeft";
    auto boundsNested = std::make_shared<Model>(Vector3(3.0f, -1.0f, 2.0f));
    boundsNested->Name = "BoundsNested";
    auto boundsRight = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(4.0f, 2.0f, 2.0f));
    boundsRight->Name = "BoundsRight";
    boundsRoot->addChild(boundsLeft);
    boundsLeft->setPosition(Vector3(-2.0f, 1.0f, 0.0f));
    boundsRoot->addChild(boundsNested);
    boundsNested->setPosition(Vector3(3.0f, -1.0f, 2.0f));
    boundsNested->addChild(boundsRight);
    boundsRight->setPosition(Vector3(0.0f, 0.0f, 0.0f));
    const ViewportGeometry::WorldAabb bounds =
        ViewportSceneQueries::computeDescendantWorldAabb(*boundsRoot);
    expect(bounds.valid
               && positionDistance(bounds.minimum, Vector3(7.0f, -2.0f, -1.0f)) <= 0.001f
               && positionDistance(bounds.maximum, Vector3(15.0f, 2.0f, 3.0f)) <= 0.001f,
           "descendant world AABB includes nested BaseCubes");
    const ViewportSceneQueries::MovementBounds modelBounds =
        ViewportSceneQueries::computeMovementBounds(*boundsRoot);
    expect(modelBounds.valid
               && positionDistance(modelBounds.center, Vector3(11.0f, 0.0f, 1.0f)) <= 0.001f
               && positionDistance(modelBounds.size, Vector3(8.0f, 4.0f, 4.0f)) <= 0.001f,
           "Model movement bounds use the descendant world AABB");
    const ViewportSceneQueries::MovementBounds rotatedCubeBounds =
        ViewportSceneQueries::computeMovementBounds(*transformChild);
    expect(rotatedCubeBounds.valid
               && positionDistance(rotatedCubeBounds.size, transformChild->Size) <= 0.001f
               && quaternionDotMagnitude(
                      rotatedCubeBounds.rotation,
                      transformChild->getWorldCFrame().Rotation) >= 0.9999f,
           "BaseCube movement bounds preserve its rotated world OBB");
    expect(ViewportSceneQueries::collectHighlightBaseCubes(*boundsRoot).size() == 2,
           "Model highlight query returns descendant BaseCubes only once");

    auto fitWorkspace = std::make_shared<Workspace>();
    auto obstacle = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(2.0f, 2.0f, 2.0f));
    obstacle->Name = "Obstacle";
    fitWorkspace->addChild(obstacle);
    auto moving = std::make_shared<BaseCube>(
        Vector3(1.5f, 0.0f, 0.0f), Vector3(2.0f, 2.0f, 2.0f));
    const ViewportSceneQueries::MovementBounds movingBounds =
        ViewportSceneQueries::computeMovementBounds(*moving);
    expect(near(ViewportSceneQueries::fitOnAxis(
                    *fitWorkspace, movingBounds.center, movingBounds, *moving, 0),
                2.0f),
           "axis collision fit resolves overlap along the requested axis");
    expect(positionDistance(
               ViewportSceneQueries::fitCollision(
                   *fitWorkspace, movingBounds.center, movingBounds, *moving),
               Vector3(2.0f, 0.0f, 0.0f)) <= 0.001f,
           "minimum-overlap collision fit resolves a stable axis-aligned overlap");

    auto movingModel = std::make_shared<Model>(Vector3(1.5f, 0.0f, 0.0f));
    movingModel->Name = "MovingModel";
    auto movingChild = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(2.0f, 2.0f, 2.0f));
    movingChild->Name = "MovingChild";
    movingModel->addChild(movingChild);
    fitWorkspace->addChild(movingModel);
    const ViewportSceneQueries::MovementBounds movingModelBounds =
        ViewportSceneQueries::computeMovementBounds(*movingModel);
    expect(positionDistance(
               ViewportSceneQueries::fitCollision(
                   *fitWorkspace, movingModelBounds.center, movingModelBounds, *movingModel),
               Vector3(2.0f, 0.0f, 0.0f)) <= 0.001f,
           "Model collision fit uses its AABB and excludes its descendant subtree");

    const Vector3 smallResize = ViewportGeometry::additiveResize(
        Vector3(2.0f, 4.0f, 6.0f), Vector3(1.5f, 1.0f, 1.0f), false, 1.0f);
    const Vector3 largeResize = ViewportGeometry::additiveResize(
        Vector3(20.0f, 40.0f, 60.0f), Vector3(1.5f, 1.0f, 1.0f), false, 1.0f);
    expect(near(smallResize.x - 2.0f, 0.5f)
               && near(largeResize.x - 20.0f, 0.5f)
               && near(smallResize.y, 4.0f) && near(largeResize.y, 40.0f),
           "additive resize produces the same world delta for different initial sizes");
    const Vector3 snappedResize = ViewportGeometry::additiveResize(
        Vector3(2.2f, 2.0f, 0.1f), Vector3(1.4f, 1.0f, 0.0f), true, 1.0f);
    expect(near(snappedResize.x, 3.0f) && near(snappedResize.y, 2.0f)
               && near(snappedResize.z, 0.05f),
           "additive resize preserves unchanged axes, absolute snap, and minimum size");

    const Quaternion identityRotation;
    const Vector3 centeredOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        Vector3(1.0f, 2.0f, 3.0f), identityRotation,
        Vector3(2.0f, 4.0f, 6.0f), Vector3(3.0f, 4.0f, 6.0f),
        Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f));
    expect(near(centeredOrigin.x, 1.5f) && near(centeredOrigin.y, 2.0f)
               && near(centeredOrigin.z, 3.0f),
           "fixed-face resize preserves centered Spatial behavior");

    const Vector3 surfaceFarOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        Vector3(0.0f, 0.0f, 0.0f), identityRotation,
        Vector3(4.0f, 4.0f, 4.0f), Vector3(4.0f, 4.0f, 6.0f),
        Vector3(0.0f, 0.0f, -1.0f), Vector3(0.0f, 0.0f, -0.5f));
    const Vector3 surfaceNearOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        Vector3(0.0f, 0.0f, 0.0f), identityRotation,
        Vector3(4.0f, 4.0f, 4.0f), Vector3(4.0f, 4.0f, 6.0f),
        Vector3(0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, -0.5f));
    expect(near(surfaceFarOrigin.z, 0.0f) && near(surfaceNearOrigin.z, 2.0f),
           "SurfaceMark resize keeps the near origin or far face fixed");

    const Quaternion quarterTurn = Quaternion::fromEuler(Vector3(0.0f, 90.0f, 0.0f));
    const Vector3 rotatedSurfaceOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        Vector3(0.0f, 0.0f, 0.0f), quarterTurn,
        Vector3(4.0f, 4.0f, 4.0f), Vector3(4.0f, 4.0f, 6.0f),
        Vector3(0.0f, 0.0f, 1.0f), Vector3(0.0f, 0.0f, -0.5f));
    expect(near(rotatedSurfaceOrigin.x, 2.0f) && near(rotatedSurfaceOrigin.z, 0.0f),
           "SurfaceMark fixed-face resize follows world rotation");

    const std::vector<Vector3> groupSizes{
        Vector3(2.0f, 4.0f, 1.0f), Vector3(1.0f, 2.0f, 8.0f)};
    const Vector3 axisFactors = ViewportGeometry::effectiveGroupScaleFactors(
        groupSizes, Vector3(2.0f, 1.0f, 1.0f), false, 0.25f);
    const Vector3 axisScaled = ViewportGeometry::groupScaleSize(
        groupSizes[0], axisFactors, false, 0.25f);
    expect(axisFactors == Vector3(2.0f, 1.0f, 1.0f) &&
               axisScaled == Vector3(4.0f, 4.0f, 1.0f),
           "group scale applies an axis factor to every selected size");
    const Vector3 uniformFactors = ViewportGeometry::effectiveGroupScaleFactors(
        groupSizes, Vector3(0.1f, 0.1f, 0.1f), false, 0.25f, 0.5f);
    expect(uniformFactors == Vector3(0.5f, 0.5f, 0.5f) &&
               ViewportGeometry::groupScaleSize(groupSizes[1], uniformFactors, false, 0.25f)
                   == Vector3(0.5f, 1.0f, 4.0f),
           "uniform group scale clamps one common factor to every minimum size");
    expect(near(ViewportGeometry::snapScaleFactor(1.26f, true, 0.25f), 1.25f) &&
               near(ViewportGeometry::snapScaleFactor(0.63f, true, 0.25f), 0.75f),
           "group scale factor snap uses increments around one");
    const Vector3 clampedAxis = ViewportGeometry::effectiveGroupScaleFactors(
        groupSizes, Vector3(0.1f, 0.8f, 1.0f), false, 0.25f, 0.5f);
    expect(clampedAxis.x >= 0.5f && clampedAxis.y >= 0.5f && clampedAxis.z >= 0.5f,
           "axis group scale clamps every axis against all selected sizes");
    const Vector3 groupPivot(1.0f, 1.0f, 1.0f);
    const Vector3 groupFactors(2.0f, 0.5f, 3.0f);
    const Vector3 groupPosition = ViewportGeometry::groupScalePosition(
        Vector3(9.0f, 4.0f, -2.0f), groupPivot, groupFactors);
    const Vector3 pivotPosition = ViewportGeometry::groupScalePosition(
        groupPivot, groupPivot, groupFactors);
    expect(positionDistance(groupPosition, Vector3(17.0f, 2.5f, -8.0f)) <= 0.001f &&
               positionDistance(pivotPosition, groupPivot) <= 0.001f,
           "group scale applies world-axis position factors around a fixed pivot");
    const Vector3 rotatedOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        Vector3(3.0f, 0.0f, 0.0f), quarterTurn,
        Vector3(2.0f, 2.0f, 2.0f), Vector3(4.0f, 2.0f, 2.0f),
        Vector3(1.0f, 0.0f, 0.0f), Vector3(0.0f, 0.0f, 0.0f));
    expect(positionDistance(rotatedOrigin, Vector3(3.0f, 0.0f, -1.0f)) <= 0.001f,
           "individual resize keeps the grabbed face fixed after rotation");

    const Vector3 centeredFactor(0.0f, 0.0f, 0.0f);
    const Vector3 handleOrigin(1.0f, 2.0f, 3.0f);
    const Vector3 handleSize(2.0f, 4.0f, 6.0f);
    bool localFaceCentersMatch = true;
    const float faceSigns[2] = {1.0f, -1.0f};
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : faceSigns) {
            const ViewportGeometry::FaceHandlePosition handle =
                ViewportGeometry::localFaceHandlePosition(
                    handleOrigin, identityRotation, handleSize, axis, sign, centeredFactor);
            Vector3 expected = handleOrigin;
            if (axis == 0) expected.x += sign * handleSize.x * 0.5f;
            if (axis == 1) expected.y += sign * handleSize.y * 0.5f;
            if (axis == 2) expected.z += sign * handleSize.z * 0.5f;
            if (!handle.valid || positionDistance(handle.position, expected) > 0.001f) {
                localFaceCentersMatch = false;
            }
        }
    }
    expect(localFaceCentersMatch,
           "local face handles sit at the six unrotated volume face centers");

    const Vector3 surfaceFactor(0.0f, 0.0f, -0.5f);
    const ViewportGeometry::FaceHandlePosition surfaceNearHandle =
        ViewportGeometry::localFaceHandlePosition(
            Vector3(0.0f, 0.0f, 0.0f), identityRotation, Vector3(4.0f, 4.0f, 4.0f),
            2, 1.0f, surfaceFactor);
    const ViewportGeometry::FaceHandlePosition surfaceFarHandle =
        ViewportGeometry::localFaceHandlePosition(
            Vector3(0.0f, 0.0f, 0.0f), identityRotation, Vector3(4.0f, 4.0f, 4.0f),
            2, -1.0f, surfaceFactor);
    expect(surfaceNearHandle.valid && surfaceFarHandle.valid
               && near(surfaceNearHandle.position.z, 0.0f)
               && near(surfaceFarHandle.position.z, -4.0f),
           "SurfaceMark local face handles use the near-plane origin");

    const ViewportGeometry::FaceHandlePosition rotatedPlusXHandle =
        ViewportGeometry::localFaceHandlePosition(
            Vector3(3.0f, 0.0f, 0.0f), quarterTurn, Vector3(2.0f, 2.0f, 2.0f),
            0, 1.0f, centeredFactor);
    expect(rotatedPlusXHandle.valid
               && positionDistance(rotatedPlusXHandle.position, Vector3(3.0f, 0.0f, -1.0f)) <= 0.001f,
           "rotated local +X face handle follows world rotation");

    ViewportGeometry::WorldAabb unrotatedHandleAabb;
    ViewportGeometry::accumulateWorldAabb(
        unrotatedHandleAabb, CFrame(handleOrigin, identityRotation), handleSize);
    const ViewportGeometry::FaceHandlePosition unrotatedAabbPlusX =
        ViewportGeometry::worldAabbFaceHandlePosition(unrotatedHandleAabb, 0, 1.0f);
    const ViewportGeometry::FaceHandlePosition unrotatedLocalPlusX =
        ViewportGeometry::localFaceHandlePosition(
            handleOrigin, identityRotation, handleSize, 0, 1.0f, centeredFactor);
    expect(unrotatedAabbPlusX.valid && unrotatedLocalPlusX.valid
               && positionDistance(unrotatedAabbPlusX.position, unrotatedLocalPlusX.position) <= 0.001f,
           "unrotated WORLD AABB face handles match LOCAL face centers");

    ViewportGeometry::WorldAabb rotatedHandleAabb;
    ViewportGeometry::accumulateWorldAabb(
        rotatedHandleAabb, CFrame(Vector3(0.0f, 0.0f, 0.0f), quarterTurn),
        Vector3(2.0f, 4.0f, 6.0f));
    const ViewportGeometry::FaceHandlePosition rotatedAabbPlusZ =
        ViewportGeometry::worldAabbFaceHandlePosition(rotatedHandleAabb, 2, 1.0f);
    const ViewportGeometry::FaceHandlePosition rotatedAabbMinusZ =
        ViewportGeometry::worldAabbFaceHandlePosition(rotatedHandleAabb, 2, -1.0f);
    expect(rotatedAabbPlusZ.valid && rotatedAabbMinusZ.valid
               && near(rotatedAabbPlusZ.position.x, 0.0f)
               && near(rotatedAabbPlusZ.position.y, 0.0f)
               && near(rotatedAabbPlusZ.position.z, rotatedHandleAabb.maximum.z)
               && near(rotatedAabbMinusZ.position.z, rotatedHandleAabb.minimum.z),
           "WORLD AABB face handles sit on the world bounds");

    ViewportGeometry::Ray dragStartRay;
    dragStartRay.origin = Vector3(0.0f, 0.0f, 10.0f);
    dragStartRay.direction = Vector3(0.0f, 0.0f, -1.0f);
    ViewportGeometry::Ray dragCurrentRay = dragStartRay;
    dragCurrentRay.origin = Vector3(2.0f, 0.0f, 10.0f);
    const ViewportGeometry::AxisDragAmount axisDrag =
        ViewportGeometry::axisDragAmount(
            dragStartRay, dragCurrentRay, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f));
    expect(axisDrag.valid && near(axisDrag.amount, 2.0f),
           "axis drag amount reports studs along the grabbed axis");

    ViewportGeometry::Ray alongAxisRay;
    alongAxisRay.origin = Vector3(10.0f, 0.0f, 0.0f);
    alongAxisRay.direction = Vector3(-1.0f, 0.0f, 0.0f);
    const ViewportGeometry::AxisDragAmount degenerateDrag =
        ViewportGeometry::axisDragAmount(
            alongAxisRay, alongAxisRay, Vector3(0.0f, 0.0f, 0.0f), Vector3(1.0f, 0.0f, 0.0f));
    expect(!degenerateDrag.valid,
           "axis drag amount rejects a start ray that looks along the axis");

    const ViewportGeometry::LocalAxisMapping identityMapX =
        ViewportGeometry::mapWorldAxisToLocalAxis(identityRotation, 0);
    const ViewportGeometry::LocalAxisMapping identityMapY =
        ViewportGeometry::mapWorldAxisToLocalAxis(identityRotation, 1);
    const ViewportGeometry::LocalAxisMapping identityMapZ =
        ViewportGeometry::mapWorldAxisToLocalAxis(identityRotation, 2);
    expect(identityMapX.valid && identityMapX.localAxis == 0 && identityMapX.localSign == 1.0f
               && identityMapY.valid && identityMapY.localAxis == 1 && identityMapY.localSign == 1.0f
               && identityMapZ.valid && identityMapZ.localAxis == 2 && identityMapZ.localSign == 1.0f,
           "unrotated WORLD axes map to the matching local axes");

    const Vector3 yawLocalX = quarterTurn.rotate(Vector3(1.0f, 0.0f, 0.0f));
    const ViewportGeometry::LocalAxisMapping yawMapZ =
        ViewportGeometry::mapWorldAxisToLocalAxis(quarterTurn, 2);
    expect(yawMapZ.valid && yawMapZ.localAxis == 0
               && near(yawLocalX.z, -1.0f) && yawMapZ.localSign == -1.0f,
           "WORLD Z maps to local X with the opposite sign after a 90 degree yaw");

    const Quaternion yaw45 = Quaternion::fromEuler(Vector3(0.0f, 45.0f, 0.0f));
    const float yaw45ScoreX = std::abs(Vector3::Dot(
        yaw45.rotate(Vector3(1.0f, 0.0f, 0.0f)), Vector3(1.0f, 0.0f, 0.0f)));
    const float yaw45ScoreZ = std::abs(Vector3::Dot(
        yaw45.rotate(Vector3(0.0f, 0.0f, 1.0f)), Vector3(1.0f, 0.0f, 0.0f)));
    const ViewportGeometry::LocalAxisMapping yaw45MapX =
        ViewportGeometry::mapWorldAxisToLocalAxis(yaw45, 0);
    expect(near(yaw45ScoreX, yaw45ScoreZ) && yaw45MapX.valid && yaw45MapX.localAxis == 0,
           "WORLD axis mapping prefers X when local X and Z are equally parallel");

    const Quaternion pitch45 = Quaternion::fromEuler(Vector3(45.0f, 0.0f, 0.0f));
    const float pitch45ScoreY = std::abs(Vector3::Dot(
        pitch45.rotate(Vector3(0.0f, 1.0f, 0.0f)), Vector3(0.0f, 1.0f, 0.0f)));
    const float pitch45ScoreZ = std::abs(Vector3::Dot(
        pitch45.rotate(Vector3(0.0f, 0.0f, 1.0f)), Vector3(0.0f, 1.0f, 0.0f)));
    const ViewportGeometry::LocalAxisMapping pitch45MapY =
        ViewportGeometry::mapWorldAxisToLocalAxis(pitch45, 1);
    expect(near(pitch45ScoreY, pitch45ScoreZ) && pitch45MapY.valid && pitch45MapY.localAxis == 1,
           "WORLD axis mapping prefers Y over Z when those local axes are equally parallel");

    const Vector3 localResizeStartSize(2.0f, 2.0f, 2.0f);
    const Vector3 localResizeStartOrigin(0.0f, 0.0f, 0.0f);
    const ViewportGeometry::FaceHandlePosition localOppositeBefore =
        ViewportGeometry::localFaceHandlePosition(
            localResizeStartOrigin, identityRotation, localResizeStartSize,
            0, -1.0f, centeredFactor);
    const Vector3 localResizedSize = ViewportGeometry::additiveAxisResize(
        localResizeStartSize, 0, axisDrag.amount, false, 1.0f);
    const Vector3 localResizedOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        localResizeStartOrigin, identityRotation, localResizeStartSize, localResizedSize,
        Vector3(1.0f, 0.0f, 0.0f), centeredFactor);
    const ViewportGeometry::FaceHandlePosition localOppositeAfter =
        ViewportGeometry::localFaceHandlePosition(
            localResizedOrigin, identityRotation, localResizedSize,
            0, -1.0f, centeredFactor);
    expect(near(localResizedSize.x, 4.0f) && localOppositeBefore.valid && localOppositeAfter.valid
               && positionDistance(localOppositeBefore.position, localOppositeAfter.position) <= 0.001f,
           "LOCAL axis resize keeps the opposite face fixed through fixedFaceResizeOrigin");

    const Vector3 worldResizeStartSize(2.0f, 4.0f, 6.0f);
    const Vector3 worldResizeStartOrigin(0.0f, 0.0f, 0.0f);
    ViewportGeometry::Ray worldDragStart;
    worldDragStart.origin = Vector3(0.0f, 10.0f, rotatedHandleAabb.maximum.z);
    worldDragStart.direction = Vector3(0.0f, -1.0f, 0.0f);
    ViewportGeometry::Ray worldDragCurrent = worldDragStart;
    worldDragCurrent.origin = Vector3(0.0f, 10.0f, rotatedHandleAabb.maximum.z + 2.0f);
    const ViewportGeometry::AxisDragAmount worldAxisDrag =
        ViewportGeometry::axisDragAmount(
            worldDragStart,
            worldDragCurrent,
            Vector3(0.0f, 0.0f, rotatedHandleAabb.maximum.z),
            Vector3(0.0f, 0.0f, 1.0f));
    Vector3 worldGrabSigns;
    if (yawMapZ.localAxis == 0) worldGrabSigns.x = yawMapZ.localSign;
    if (yawMapZ.localAxis == 1) worldGrabSigns.y = yawMapZ.localSign;
    if (yawMapZ.localAxis == 2) worldGrabSigns.z = yawMapZ.localSign;
    const ViewportGeometry::FaceHandlePosition worldOppositeBefore =
        ViewportGeometry::localFaceHandlePosition(
            worldResizeStartOrigin, quarterTurn, worldResizeStartSize,
            yawMapZ.localAxis, -yawMapZ.localSign, centeredFactor);
    const Vector3 worldResizedSize = ViewportGeometry::additiveAxisResize(
        worldResizeStartSize, yawMapZ.localAxis, worldAxisDrag.amount, false, 1.0f);
    const Vector3 worldResizedOrigin = ViewportGeometry::fixedFaceResizeOrigin(
        worldResizeStartOrigin, quarterTurn, worldResizeStartSize, worldResizedSize,
        worldGrabSigns, centeredFactor);
    const ViewportGeometry::FaceHandlePosition worldOppositeAfter =
        ViewportGeometry::localFaceHandlePosition(
            worldResizedOrigin, quarterTurn, worldResizedSize,
            yawMapZ.localAxis, -yawMapZ.localSign, centeredFactor);
    float worldResizedAxis = worldResizedSize.z;
    if (yawMapZ.localAxis == 0) worldResizedAxis = worldResizedSize.x;
    if (yawMapZ.localAxis == 1) worldResizedAxis = worldResizedSize.y;
    expect(worldAxisDrag.valid && near(worldAxisDrag.amount, 2.0f)
               && near(worldResizedAxis, 4.0f)
               && worldOppositeBefore.valid && worldOppositeAfter.valid
               && positionDistance(worldOppositeBefore.position, worldOppositeAfter.position) <= 0.001f,
           "WORLD axis resize maps to the local axis and keeps the opposite local face fixed");

    const Vector3 minimumResized = ViewportGeometry::additiveAxisResize(
        Vector3(1.0f, 2.0f, 3.0f), 0, -10.0f, false, 1.0f);
    expect(near(minimumResized.x, 0.05f) && near(minimumResized.y, 2.0f)
               && near(minimumResized.z, 3.0f),
           "axis resize clamps the dragged axis to the minimum Size 0.05");

    const Vector3 snappedAxisResize = ViewportGeometry::additiveAxisResize(
        Vector3(2.2f, 2.0f, 0.1f), 0, 0.4f, true, 1.0f);
    const Vector3 snappedMinimumResize = ViewportGeometry::additiveAxisResize(
        Vector3(2.2f, 2.0f, 0.1f), 2, -1.0f, true, 1.0f);
    expect(near(snappedAxisResize.x, 3.0f) && near(snappedAxisResize.y, 2.0f)
               && near(snappedMinimumResize.z, 0.05f),
           "axis resize snaps the absolute Size and keeps the minimum Size");

    auto resizeFitWorkspace = std::make_shared<Workspace>();
    auto resizeFitObstacle = std::make_shared<BaseCube>(
        Vector3(0.0f, 0.0f, 0.0f), Vector3(2.0f, 2.0f, 2.0f));
    resizeFitObstacle->Name = "ResizeFitObstacle";
    resizeFitWorkspace->addChild(resizeFitObstacle);
    auto resizedCube = std::make_shared<BaseCube>(
        Vector3(2.2f, 0.0f, 0.0f), Vector3(4.0f, 2.0f, 2.0f));
    resizedCube->Name = "ResizedCube";
    resizeFitWorkspace->addChild(resizedCube);
    const ViewportSceneQueries::MovementBounds resizedBounds =
        ViewportSceneQueries::computeMovementBounds(*resizedCube);
    const Vector3 resizedFitted = ViewportSceneQueries::fitCollision(
        *resizeFitWorkspace, resizedBounds.center, resizedBounds, *resizedCube);
    expect(resizedBounds.valid && resizedFitted.x > resizedBounds.center.x + 0.1f,
           "collision fit after resize overlap moves the cube out of the obstacle");

    const Matrix4 resizeGizmoProjection = Matrix4::Perspective(45.0f, 2.0f, 0.1f, 100.0f);
    const Matrix4 resizeGizmoView = Matrix4::LookAt(
        Vector3(0.0f, 0.0f, 0.0f),
        Vector3(0.0f, 0.0f, -1.0f),
        Vector3(0.0f, 1.0f, 0.0f));
    ResizeGizmo hideHandleGizmo;
    const bool hideHandleConfigured = hideHandleGizmo.configureLocal(
        Vector3(0.0f, 0.0f, -5.0f),
        identity,
        Vector3(2.0f, 2.0f, 2.0f),
        Vector3(0.0f, 0.0f, 0.0f),
        resizeGizmoProjection * resizeGizmoView,
        Vector2(10.0f, 20.0f),
        Vector2(200.0f, 100.0f));
    bool anyHandleVisible = false;
    for (int index = 0; index < ResizeGizmo::HANDLE_COUNT; ++index) {
        if (hideHandleGizmo.handle(index).visible) {
            anyHandleVisible = true;
            break;
        }
    }
    hideHandleGizmo.hideHandles();
    bool hiddenHandlesStayHidden = true;
    for (int index = 0; index < ResizeGizmo::HANDLE_COUNT; ++index) {
        if (hideHandleGizmo.handle(index).visible) {
            hiddenHandlesStayHidden = false;
            break;
        }
    }
    expect(hideHandleConfigured && anyHandleVisible && hiddenHandlesStayHidden
               && hideHandleGizmo.isConfigured(),
           "hideHandles clears stale resize handles without dropping configured state");

    const bool reconfiguredForDrag = hideHandleGizmo.configureLocal(
        Vector3(0.0f, 0.0f, -5.0f),
        identity,
        Vector3(2.0f, 2.0f, 2.0f),
        Vector3(0.0f, 0.0f, 0.0f),
        resizeGizmoProjection * resizeGizmoView,
        Vector2(10.0f, 20.0f),
        Vector2(200.0f, 100.0f));
    ViewportGeometry::Ray hideHandleRay;
    hideHandleRay.origin = Vector3(0.0f, 0.0f, 0.0f);
    hideHandleRay.direction = Vector3(0.0f, 0.0f, -1.0f);
    const bool hideHandleDragStarted = reconfiguredForDrag
        && hideHandleGizmo.handle(4).visible
        && hideHandleGizmo.beginDrag(hideHandleGizmo.handle(4).screenPosition, hideHandleRay);
    const bool hiddenAfterFailedConfigure = hideHandleDragStarted
        && !hideHandleGizmo.configureLocal(
            Vector3(0.0f, 0.0f, 5.0f),
            identity,
            Vector3(2.0f, 2.0f, 2.0f),
            Vector3(0.0f, 0.0f, 0.0f),
            resizeGizmoProjection * resizeGizmoView,
            Vector2(10.0f, 20.0f),
            Vector2(200.0f, 100.0f));
    bool failedConfigureHidHandles = hiddenAfterFailedConfigure;
    for (int index = 0; index < ResizeGizmo::HANDLE_COUNT; ++index) {
        if (hideHandleGizmo.handle(index).visible) {
            failedConfigureHidHandles = false;
            break;
        }
    }
    expect(hideHandleDragStarted && hiddenAfterFailedConfigure
               && failedConfigureHidHandles && hideHandleGizmo.isDragging(),
           "failed configure during resize drag hides leftover handles and keeps the drag");
    hideHandleGizmo.endDrag();

    auto zoomBackend = std::make_unique<FrameRateTestInputBackend>();
    FrameRateTestInputBackend* zoomInput = zoomBackend.get();
    auto zoomUser = std::make_shared<User>(std::move(zoomBackend));
    zoomUser->setControlMode(User::ControlMode::Free);
    const Vector3 zoomStart = zoomUser->cpos;
    zoomInput->scrollDelta = 2.0;
    zoomUser->processInput(nullptr, 1.0f / 60.0f, true, false, false, false);
    expect(positionDistance(zoomUser->cpos, zoomStart) <= 0.001f
               && near(static_cast<float>(zoomInput->scrollDelta), 0.0f),
           "focused but non-hovered viewport consumes scroll without zooming");
    zoomInput->scrollDelta = 2.0;
    zoomUser->processInput(nullptr, 1.0f / 60.0f, true, true, false, false);
    expect(positionDistance(zoomUser->cpos, zoomStart) > 0.5f,
           "hovered viewport applies mouse-wheel zoom");
    zoomInput->pressedKeys.insert(KeyCode::I);
    const Vector3 beforeKeyboardZoom = zoomUser->cpos;
    zoomUser->processInput(nullptr, 1.0f / 60.0f, true, false, false, false);
    expect(positionDistance(zoomUser->cpos, beforeKeyboardZoom) > 0.01f,
           "focused viewport keeps keyboard zoom when the mouse is outside");

    std::cout << "[ViewportHelperRegression] "
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runAutosaveRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[Autosave] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    namespace fs = std::filesystem;
    const fs::path rootPath = fs::temp_directory_path() /
        ("recubin_autosave_regression_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(rootPath, ec);
    const fs::path originalCwd = fs::current_path(ec);
    const fs::path storageRoot = rootPath / "executable-directory";
    const fs::path launchCwd = rootPath / "launch-directory";
    const fs::path changedCwd = rootPath / "changed-launch-directory";
    fs::create_directories(storageRoot, ec);
    fs::create_directories(launchCwd, ec);
    fs::create_directories(changedCwd, ec);
    fs::current_path(launchCwd, ec);
    expect(!ec, "autosave regression starts from a CWD outside the storage root");
    AutosaveManager::Config config;
    config.recoveryDebounce = std::chrono::milliseconds(1000);
    config.snapshotInterval = std::chrono::seconds(300);
    config.retryBackoff = std::chrono::seconds(0);
    config.snapshotCount = 5;
    auto system = std::make_shared<System>();
    AutosaveManager manager(storageRoot, config);
    SceneLoader::SceneDocumentMetadata autosaveMetadata;
    autosaveMetadata.assetRoot = "assets";
    fs::create_directories(rootPath / "assets", ec);
    manager.setSceneMetadata(autosaveMetadata);
    expect(manager.beginSession(system.get(), rootPath / "Main.rcbn", autosaveMetadata),
           "named session creates its autosave lock");
    const fs::path namedDir = storageRoot / ".autosave" / "Main.rcbn";
    expect(fs::exists(namedDir / "session.lock") && manager.logicalScenePath().filename() == "Main.rcbn",
           "named session uses scene filename directory");
    expect(!fs::exists(launchCwd / ".autosave"),
           "explicit storage root does not create autosave data below the launch CWD");
    manager.markSceneChanged();
    auto now = std::chrono::steady_clock::now();
    expect(!manager.update(now), "recovery debounce delays immediate update");
    expect(!manager.update(now + std::chrono::milliseconds(900)),
           "recovery remains debounced before one second");
    manager.markSceneChanged();
    expect(!manager.update(now + std::chrono::seconds(1)),
           "repeated change postpones recovery debounce");
    expect(manager.update(now + std::chrono::seconds(2)), "debounce update writes recovery");
    expect(fs::exists(namedDir / "recovery.rcbn") && !manager.isRecoveryDirty(),
           "successful recovery clears only recovery dirty state");
    const auto recoveryResult = SceneLoader::loadSceneResult((namedDir / "recovery.rcbn").string());
    expect(recoveryResult &&
               AssetPath::sceneAssetBaseDirectory((namedDir / "recovery.rcbn").string(),
                                                   recoveryResult.metadata.assetRoot) ==
                   (rootPath / "assets").lexically_normal(),
           "autosave recovery preserves the logical scene asset base");
    fs::current_path(changedCwd, ec);
    AutosaveManager cwdObserver(storageRoot, config);
    expect(!ec && cwdObserver.findCrashRecoveryForScene((rootPath / "Main.rcbn").string()) != nullptr &&
               !fs::exists(changedCwd / ".autosave"),
           "recovery discovery remains bound to the storage root after CWD changes");
    for (int i = 0; i < 6; ++i) {
        manager.markSceneChanged();
        expect(manager.update(now + std::chrono::seconds(1) + std::chrono::seconds(300 * (i + 1))),
               "snapshot update writes changed scene");
    }
    int snapshots = 0;
    for (const auto& entry : fs::directory_iterator(namedDir))
        if (entry.path().filename().string().starts_with("snapshot_") && entry.path().extension() == ".rcbn") ++snapshots;
    expect(snapshots == 5, "snapshot rotation retains five generations");
    int readableSnapshots = 0;
    for (const auto& entry : fs::directory_iterator(namedDir)) {
        if (!entry.path().filename().string().starts_with("snapshot_") ||
            entry.path().extension() != ".rcbn") continue;
        if (SceneLoader::loadSceneResult(entry.path().string())) ++readableSnapshots;
    }
    expect(readableSnapshots == 5, "all rotated snapshots remain readable Scene YAML");
    bool snapshotsKeepAssetBase = true;
    for (const auto& entry : fs::directory_iterator(namedDir)) {
        if (!entry.path().filename().string().starts_with("snapshot_") ||
            entry.path().extension() != ".rcbn") continue;
        const auto snapshotResult = SceneLoader::loadSceneResult(entry.path().string());
        snapshotsKeepAssetBase = snapshotsKeepAssetBase && snapshotResult &&
            AssetPath::sceneAssetBaseDirectory(entry.path().string(),
                                               snapshotResult.metadata.assetRoot) ==
                (rootPath / "assets").lexically_normal();
    }
    expect(snapshotsKeepAssetBase, "autosave snapshots preserve the logical scene asset base");
    manager.endSessionNormally();
    expect(!fs::exists(namedDir / "session.lock") && !fs::exists(namedDir / "recovery.rcbn"),
           "normal session end removes lock and recovery");
    int snapshotsAfterEnd = 0;
    for (const auto& entry : fs::directory_iterator(namedDir))
        if (entry.path().filename().string().starts_with("snapshot_") && entry.path().extension() == ".rcbn") ++snapshotsAfterEnd;
    expect(snapshots == 5 && snapshotsAfterEnd == 5, "normal session end preserves snapshots");

    AutosaveManager::Config isolatedConfig = config;
    isolatedConfig.recoveryDebounce = std::chrono::hours(1);
    AutosaveManager isolated(storageRoot, isolatedConfig);
    auto isolatedRoot = std::make_shared<System>();
    expect(isolated.beginSession(isolatedRoot.get(), rootPath / "Isolated.rcbn"),
           "isolated snapshot session starts");
    const auto isolatedNow = std::chrono::steady_clock::now();
    expect(!isolated.update(isolatedNow + std::chrono::seconds(300)),
           "clean session skips snapshot after interval");
    isolated.markSceneChanged();
    expect(isolated.update(isolatedNow + std::chrono::seconds(300)),
           "snapshot writes independently of recovery debounce");
    expect(!isolated.isSnapshotDirty() && isolated.isRecoveryDirty(),
           "snapshot success clears snapshot dirty but preserves recovery dirty");
    const auto isolatedTarget = isolated.autosaveDirectory() / "recovery.rcbn";
    const std::string preservedRecovery = "existing-valid-recovery";
    std::ofstream(isolatedTarget, std::ios::binary) << preservedRecovery;
    const auto readBytes = [](const fs::path& path) {
        std::ifstream input(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    isolated.setRoot(nullptr);
    isolated.markSceneChanged();
    expect(!isolated.update(isolatedNow + std::chrono::seconds(301)) && isolated.isRecoveryDirty(),
           "failed serialization preserves dirty state");
    expect(!fs::exists(isolatedTarget.string() + ".tmp"),
           "failed serialization leaves no recovery temporary file");
    expect(fs::exists(isolatedTarget) && readBytes(isolatedTarget) == preservedRecovery,
           "failed serialization preserves existing recovery bytes");
    isolated.setRoot(isolatedRoot.get());
    fs::create_directory(isolatedTarget.string() + ".tmp", ec);
    const std::string beforeAtomicFailure = readBytes(isolatedTarget);
    isolated.markSceneChanged();
    expect(!isolated.update(isolatedNow + std::chrono::seconds(302)) &&
               readBytes(isolatedTarget) == beforeAtomicFailure,
           "atomic replace failure preserves existing recovery bytes");
    fs::remove_all(isolatedTarget.string() + ".tmp", ec);
    expect(!fs::exists(isolatedTarget.string() + ".tmp"),
           "failed atomic replace temporary path is cleaned by test teardown");
    isolated.endSessionNormally();

    AutosaveManager::Config ioConfig = config;
    ioConfig.recoveryDebounce = std::chrono::milliseconds(0);
    ioConfig.snapshotInterval = std::chrono::hours(1);
    AutosaveManager ioManager(storageRoot, ioConfig);
    auto ioRoot = std::make_shared<System>();
    expect(ioManager.beginSession(ioRoot.get(), rootPath / "IoFailure.rcbn"),
           "I/O notification session starts");
    std::vector<std::string> autosaveIoFailures;
    ioManager.setIoFailureCallback([&](const std::string& operation, const fs::path& path,
                                       const std::string& reason) {
        autosaveIoFailures.push_back(operation + "|" + path.string() + "|" + reason);
    });
    const auto ioTarget = ioManager.autosaveDirectory() / "recovery.rcbn";
    fs::create_directory(ioTarget.string() + ".tmp", ec);
    ioManager.markSceneChanged();
    const auto ioNow = std::chrono::steady_clock::now();
    expect(!ioManager.update(ioNow) && autosaveIoFailures.size() == 1,
           "first autosave I/O failure invokes the callback");
    expect(!ioManager.update(ioNow + std::chrono::seconds(1)) &&
               autosaveIoFailures.size() == 1,
           "repeated autosave I/O failure is reported only once per operation and path");
    fs::remove_all(ioTarget.string() + ".tmp", ec);
    expect(ioManager.update(ioNow + std::chrono::seconds(2)),
           "autosave succeeds after the I/O failure is removed");
    fs::create_directory(ioTarget.string() + ".tmp", ec);
    ioManager.markSceneChanged();
    expect(!ioManager.update(ioNow + std::chrono::seconds(3)) &&
               autosaveIoFailures.size() == 2,
           "a successful autosave re-arms the I/O failure notification");
    fs::remove_all(ioTarget.string() + ".tmp", ec);
    ioManager.endSessionNormally();

    AutosaveManager untitled(storageRoot, config);
    auto untitledRoot = std::make_shared<System>();
    expect(untitled.beginSession(untitledRoot.get(), fs::path{}), "untitled session starts");
    const fs::path untitledDir = storageRoot / ".autosave" / "Untitled.rcbn";
    expect(fs::exists(untitledDir / "session.lock"), "untitled session uses Untitled.rcbn");
    untitled.markSceneChanged();
    const auto untitledNow = std::chrono::steady_clock::now();
    expect(untitled.update(untitledNow + std::chrono::seconds(1)), "untitled recovery writes");
    expect(untitled.findCrashRecoveries().empty(),
           "active session excludes its flushed recovery from crash candidates");
    AutosaveManager observer(storageRoot, config);
    auto candidates = observer.findCrashRecoveries();
    expect(candidates.size() == 1 && candidates.front().untitled, "valid candidate is discoverable");
    expect(observer.findCrashRecoveryForScene("") != nullptr,
           "untitled candidate can be found without a formal scene path");
    AutosaveManager latestNamed(storageRoot, config);
    auto latestRoot = std::make_shared<System>();
    expect(latestNamed.beginSession(latestRoot.get(), rootPath / "Latest.rcbn"),
           "second crash candidate session starts");
    latestNamed.markSceneChanged();
    expect(latestNamed.update(std::chrono::steady_clock::now() + std::chrono::seconds(1)),
           "second crash candidate writes recovery");
    candidates = observer.findCrashRecoveries();
    if (candidates.size() == 2) {
        std::error_code timeEc;
        const auto untitledCandidate = std::find_if(candidates.begin(), candidates.end(),
            [](const auto& candidate) { return candidate.untitled; });
        const auto latestCandidate = std::find_if(candidates.begin(), candidates.end(),
            [](const auto& candidate) { return candidate.directory.filename() == "Latest.rcbn"; });
        if (untitledCandidate != candidates.end() && latestCandidate != candidates.end()) {
            fs::last_write_time(latestCandidate->recoveryPath,
                                fs::last_write_time(untitledCandidate->recoveryPath, timeEc) +
                                    std::chrono::seconds(1), timeEc);
        }
    }
    const auto latestRecovery = observer.findLatestCrashRecovery();
    expect(candidates.size() == 2 && latestRecovery != nullptr &&
               latestRecovery->directory.filename() == "Latest.rcbn" &&
               latestRecovery->logicalScenePath == fs::absolute(rootPath / "Latest.rcbn").generic_string(),
           "latest recovery selects the intended Latest directory and logical path");
    expect(observer.findCrashRecoveryForScene((rootPath / "Latest.rcbn").string()) != nullptr,
           "named candidate can be found by formal scene path");
    latestNamed.endSessionNormally();
    const auto remainingCandidates = observer.findCrashRecoveries();
    expect(remainingCandidates.size() == 1 &&
               observer.discardRecovery(remainingCandidates.front()),
           "discard removes selected recovery and lock");
    untitled.endSessionNormally();
    fs::create_directories(storageRoot / ".autosave" / "Missing.rcbn", ec);
    std::ofstream(storageRoot / ".autosave" / "Missing.rcbn" / "session.lock")
        << "ScenePath: missing.rcbn\nUntitled: false\n";
    expect(observer.findCrashRecoveries().empty(),
           "orphan lock without recovery is ignored as a non-candidate");
    fs::create_directories(storageRoot / ".autosave" / "Corrupt.rcbn", ec);
    std::ofstream(storageRoot / ".autosave" / "Corrupt.rcbn" / "session.lock")
        << "ScenePath: corrupt.rcbn\nUntitled: false\n";
    std::ofstream(storageRoot / ".autosave" / "Corrupt.rcbn" / "recovery.rcbn") << "not: valid scene\n";
    expect(observer.findCrashRecoveries().empty(), "corrupt recovery is rejected");
    expect(observer.findLatestCrashRecovery() == nullptr,
           "corrupt and missing recovery candidates are excluded");
    fs::current_path(originalCwd, ec);
    fs::remove_all(rootPath, ec);
    std::cout << "[Autosave] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runDefaultCameraModeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[DefaultCameraMode] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    const std::array<std::pair<System::CameraMode, const char*>, 3> modes = {{
        {System::CameraMode::Character, "Character"},
        {System::CameraMode::Free, "Free"},
        {System::CameraMode::Program, "Program"},
    }};
    for (const auto& [mode, name] : modes) {
        System system;
        system.DefaultCameraMode = mode;
        YAML::Emitter output;
        output << YAML::BeginMap;
        PropertyRegistry::saveProperties(output, &system, "System");
        output << YAML::EndMap;
        const std::string yaml = output.c_str();
        expect(yaml.find(std::string("DefaultCameraMode: ") + name) != std::string::npos,
               "System YAML stores each camera mode as a string");

        System loaded;
        loaded.setProperty("DefaultCameraMode", YAML::Node(name));
        expect(loaded.DefaultCameraMode == mode,
               "System setProperty reads each camera mode");

        User user(std::make_unique<NullInputBackend>());
        SceneRuntime::applyDefaultCameraMode(loaded, user);
        const auto expected = mode == System::CameraMode::Free
            ? User::ControlMode::Free
            : mode == System::CameraMode::Program
                ? User::ControlMode::Program : User::ControlMode::Character;
        expect(user.getControlMode() == expected,
               "default camera mode maps explicitly to User control mode");

        User savedUser(std::make_unique<NullInputBackend>());
        savedUser.setControlMode(
            mode == System::CameraMode::Free
                ? User::ControlMode::Free
                : mode == System::CameraMode::Program
                    ? User::ControlMode::Program : User::ControlMode::Character);
        YAML::Emitter userOutput;
        userOutput << YAML::BeginMap;
        PropertyRegistry::saveProperties(userOutput, &savedUser, "User");
        userOutput << YAML::EndMap;
        const YAML::Node savedUserProperties = YAML::Load(userOutput.c_str());
        expect(savedUserProperties["ControlMode"] &&
                   savedUserProperties["ControlMode"].as<std::string>() == name,
               "User YAML stores ControlMode as a string");

        User loadedUser(std::make_unique<NullInputBackend>());
        loadedUser.setProperty("ControlMode", savedUserProperties["ControlMode"]);
        expect(loadedUser.getControlMode() == savedUser.getControlMode(),
               "User YAML reads string ControlMode");
    }

    System unknown;
    unknown.DefaultCameraMode = System::CameraMode::Free;
    unknown.setProperty("DefaultCameraMode", YAML::Node("Unknown"));
    expect(unknown.DefaultCameraMode == System::CameraMode::Character,
           "unknown camera mode falls back to Character");

    System noCharacter;
    noCharacter.AutoSpawnPlayerCharacter = false;
    noCharacter.DefaultCameraMode = System::CameraMode::Program;
    YAML::Emitter noCharacterOutput;
    noCharacterOutput << YAML::BeginMap;
    PropertyRegistry::saveProperties(noCharacterOutput, &noCharacter, "System");
    noCharacterOutput << YAML::EndMap;
    const std::string noCharacterYaml = noCharacterOutput.c_str();
    expect(noCharacterYaml.find("AutoSpawnPlayerCharacter: false") != std::string::npos,
           "System YAML stores disabled automatic PlayerCharacter spawning");

    System loadedNoCharacter;
    loadedNoCharacter.setProperty("AutoSpawnPlayerCharacter", YAML::Node(false));
    loadedNoCharacter.DefaultCameraMode = System::CameraMode::Program;
    User noCharacterUser(std::make_unique<NullInputBackend>());
    SceneRuntime::applyDefaultCameraMode(loadedNoCharacter, noCharacterUser);
    expect(!loadedNoCharacter.AutoSpawnPlayerCharacter &&
               noCharacterUser.getControlMode() == User::ControlMode::Free,
           "disabling automatic PlayerCharacter spawning forces Free camera mode");

    std::cout << "[DefaultCameraMode] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runEngineFreeCameraInitRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[EngineFreeCameraInit] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };
    auto writeScene = [&](const std::filesystem::path& path,
                          const std::string& yaml) {
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        out << yaml;
        return static_cast<bool>(out);
    };
    auto samePose = [](const Camera& left, const Camera& right) {
        return left.getPosition() == right.getPosition() &&
               (left.getRotation().getForward() - right.getRotation().getForward())
                       .lengthSquared() < 0.0001f;
    };
    auto freeMatchesSceneCamera = [](const User& user) {
        return user.getCamera() && user.getFreeCamera() &&
               user.getFreeCamera()->getPosition() == user.getCamera()->getPosition() &&
               (user.getFreeCamera()->getRotation().getForward() -
                user.getCamera()->getRotation().getForward())
                       .lengthSquared() < 0.0001f;
    };

    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto freeScenePath = std::filesystem::temp_directory_path() /
        ("recubin_engine_free_camera_init_" + suffix + ".yaml");
    const auto noCharacterScenePath = std::filesystem::temp_directory_path() /
        ("recubin_engine_free_camera_init_nospawn_" + suffix + ".yaml");
    const Vector3 scenePosition(12.0f, 34.0f, 56.0f);
    const Vector3 defaultPosition(0.0f, -2.0f, 5.0f);

    const std::string freeSceneYaml =
        "Root:\n"
        "  ClassName: System\n"
        "  Properties:\n"
        "    DefaultCameraMode: Free\n"
        "    AutoSpawnPlayerCharacter: true\n"
        "  Children:\n"
        "    - ClassName: Users\n"
        "      Name: Users\n"
        "      Children:\n"
        "        - ClassName: User\n"
        "          Name: User\n"
        "          Children:\n"
        "            - ClassName: Camera\n"
        "              Name: Camera\n"
        "              Properties:\n"
        "                Position: [12, 34, 56]\n"
        "                Rotation: [0, 0.70710678, 0, 0.70710678]\n"
        "                Workspace: Workspace\n"
        "    - ClassName: Workspace\n"
        "      Name: Workspace\n";
    const std::string noCharacterSceneYaml =
        "Root:\n"
        "  ClassName: System\n"
        "  Properties:\n"
        "    DefaultCameraMode: Program\n"
        "    AutoSpawnPlayerCharacter: false\n"
        "  Children:\n"
        "    - ClassName: Users\n"
        "      Name: Users\n"
        "      Children:\n"
        "        - ClassName: User\n"
        "          Name: User\n"
        "          Children:\n"
        "            - ClassName: Camera\n"
        "              Name: Camera\n"
        "              Properties:\n"
        "                Position: [12, 34, 56]\n"
        "                Rotation: [0, 0.70710678, 0, 0.70710678]\n"
        "                Workspace: Workspace\n"
        "    - ClassName: Workspace\n"
        "      Name: Workspace\n";

    expect(writeScene(freeScenePath, freeSceneYaml),
           "Free-start scene fixture is written");
    expect(writeScene(noCharacterScenePath, noCharacterSceneYaml),
           "AutoSpawnPlayerCharacter false scene fixture is written");

    {
        auto system = std::make_shared<System>();
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        LuauEngine engine;
        const auto bound = SceneRuntime::loadAndBind(
            freeScenePath.string(), system, user, engine);
        expect(bound.loadStatus == SceneLoader::LoadStatus::Success &&
                   bound.workspace && user->getCamera() && user->getFreeCamera(),
               "Engine loadAndBind loads the Free-start scene");
        SceneRuntime::applyDefaultCameraMode(*system, *user);
        expect(system->DefaultCameraMode == System::CameraMode::Free &&
                   system->AutoSpawnPlayerCharacter,
               "Free-start scene keeps DefaultCameraMode Free");
        expect(user->getControlMode() == User::ControlMode::Free,
               "Engine Free start applies Free control mode");
        expect(user->getCamera() &&
                   user->getCamera()->getPosition() == scenePosition,
               "Engine Free start keeps the scene User.Camera CFrame");
        expect(freeMatchesSceneCamera(*user),
               "Engine Free start initializes FreeCamera from scene User.Camera including CFrame");
        expect(user->getFreeCamera() &&
                   !(user->getFreeCamera()->getPosition() == defaultPosition),
               "Engine Free start does not keep the Camera default pose on FreeCamera");
    }

    {
        auto system = std::make_shared<System>();
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        LuauEngine engine;
        const auto bound = SceneRuntime::loadAndBind(
            noCharacterScenePath.string(), system, user, engine);
        expect(bound.loadStatus == SceneLoader::LoadStatus::Success &&
                   bound.workspace && user->getCamera() && user->getFreeCamera(),
               "Engine loadAndBind loads the AutoSpawnPlayerCharacter false scene");
        SceneRuntime::applyDefaultCameraMode(*system, *user);
        expect(!system->AutoSpawnPlayerCharacter &&
                   user->getControlMode() == User::ControlMode::Free,
               "AutoSpawnPlayerCharacter false starts Free even when DefaultCameraMode is Program");
        expect(freeMatchesSceneCamera(*user),
               "Engine Free start from AutoSpawnPlayerCharacter false initializes FreeCamera from User.Camera");
    }

    {
        auto system = std::make_shared<System>();
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        auto staged = SceneRuntime::stageSceneLoad(
            freeScenePath.string(), system, user);
        expect(static_cast<bool>(staged), "Runtime Free-start scene stages");
        if (staged) {
            LuauEngine engine;
            const auto bound = SceneRuntime::commitAndBind(
                std::move(staged), system, user, engine);
            expect(bound.loadStatus == SceneLoader::LoadStatus::Success &&
                       bound.workspace && user->getCamera() && user->getFreeCamera(),
                   "Runtime commitAndBind loads the Free-start scene");
            SceneRuntime::applyDefaultCameraMode(*system, *user);
            expect(user->getControlMode() == User::ControlMode::Free,
                   "Runtime Free start applies Free control mode");
            expect(freeMatchesSceneCamera(*user),
                   "Runtime Free start initializes FreeCamera from scene User.Camera including CFrame");
        }
    }

    {
        auto system = std::make_shared<System>();
        auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
        const CFrame editorPose(Vector3(-20.0f, 18.0f, -68.0f), Quaternion());
        user->getFreeCamera()->setCFrame(editorPose);
        LuauEngine engine;
        const auto bound = SceneRuntime::loadAndBind(
            freeScenePath.string(), system, user, engine, false);
        expect(bound.loadStatus == SceneLoader::LoadStatus::Success &&
                   bound.workspace && user->getCamera() && user->getFreeCamera(),
               "Studio-style bind loads the same Free-start scene");
        expect(user->getCamera() &&
                   user->getCamera()->getPosition() == scenePosition,
               "Studio-style bind still loads the scene User.Camera CFrame");
        expect(user->getFreeCamera() &&
                   user->getFreeCamera()->getCFrame().Position == editorPose.Position,
               "Studio-style bind does not copy User.Camera CFrame onto FreeCamera");
        expect(user->getCamera() && user->getFreeCamera() &&
                   !samePose(*user->getFreeCamera(), *user->getCamera()),
               "Studio edit restore does not use the Engine Free-start User.Camera copy");
    }

    std::error_code removeError;
    std::filesystem::remove(freeScenePath, removeError);
    std::filesystem::remove(noCharacterScenePath, removeError);

    std::cout << "[EngineFreeCameraInit] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runAssetRepairHighlightRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[AssetRepairHighlight] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    const auto work = std::filesystem::temp_directory_path() /
        ("recubin_asset_repair_regression_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto assets = work / "assets";
    std::error_code ec;
    std::filesystem::create_directories(assets, ec);
    if (ec) {
        expect(false, "temporary asset directory can be created");
        return 1;
    }

    std::ofstream validAsset(assets / "valid.luau", std::ios::binary);
    validAsset << "-- valid";
    validAsset.close();
    const bool validAssetWritten = static_cast<bool>(validAsset);
    expect(validAssetWritten, "existing file fixture can be written");
    if (!validAssetWritten) {
        std::filesystem::remove_all(work, ec);
        return 1;
    }
    std::filesystem::create_directories(assets / "wrong-kind.luau", ec);
    if (ec) {
        expect(false, "invalid file-kind fixture can be created");
        std::filesystem::remove_all(work, ec);
        return 1;
    }

    const auto scenePath = work / "repair_scene.rcbn";
    std::ofstream scene(scenePath, std::ios::binary | std::ios::trunc);
    scene << "recubin:\n"
             "  type: scene\n"
             "  version: 0\n"
             "  assetRoot: assets\n"
             "Root:\n"
             "  ClassName: Folder\n"
             "  Name: Root\n"
             "  Children:\n"
             "    - ClassName: Script\n"
             "      Name: Missing\n"
             "      Properties:\n"
             "        ContentPath: missing.luau\n"
             "    - ClassName: Script\n"
             "      Name: WrongKind\n"
             "      Properties:\n"
             "        ContentPath: wrong-kind.luau\n"
             "    - ClassName: Script\n"
             "      Name: Valid\n"
             "      Properties:\n"
             "        ContentPath: valid.luau\n"
             "    - ClassName: Script\n"
             "      Name: Empty\n"
             "      Properties:\n"
             "        ContentPath: ''\n"
             "    - ClassName: Folder\n"
             "      Name: Explicit\n"
             "      AssetRepairRequired: true\n";
    scene.close();
    const bool sceneWritten = static_cast<bool>(scene);
    expect(sceneWritten, "scene fixture can be written");
    if (!sceneWritten) {
        std::filesystem::remove_all(work, ec);
        return 1;
    }

    std::vector<std::string> missingAssetWarnings;
    auto previousLogHook = std::move(g_logHook);
    g_logHook = [&](const std::string& message) {
        missingAssetWarnings.push_back(message);
    };
    const auto loaded = SceneLoader::loadSceneResult(scenePath.string());
    g_logHook = std::move(previousLogHook);
    expect(static_cast<bool>(loaded), "scene with file references loads");
    if (!loaded || !loaded.root) {
        std::filesystem::remove_all(work, ec);
        return 1;
    }

    const auto* missing = loaded.root->getChild("Missing");
    const auto* wrongKind = loaded.root->getChild("WrongKind");
    const auto* valid = loaded.root->getChild("Valid");
    const auto* empty = loaded.root->getChild("Empty");
    const auto* explicitLabel = loaded.root->getChild("Explicit");
    expect(missing && missing->hasMissingAssetReference() && missing->needsAssetRepair(),
           "missing file dependency is detected on its owning Instance");
    expect(missing && !missing->missingAssetReferences().empty() &&
               missing->missingAssetReferences().front().find("missing.luau") != std::string::npos,
           "missing file dependency detail is retained for the Explorer tooltip");
    expect(wrongKind && wrongKind->hasMissingAssetReference(),
           "a directory is invalid for a regular file dependency");
    expect(std::any_of(missingAssetWarnings.begin(), missingAssetWarnings.end(),
               [](const std::string& message) {
                   return message.find("Script \"Missing\"") != std::string::npos &&
                          message.find("missing.luau") != std::string::npos;
               }),
           "missing file dependency emits an instance-specific warning");
    expect(std::any_of(missingAssetWarnings.begin(), missingAssetWarnings.end(),
               [](const std::string& message) {
                   return message.find("Script \"WrongKind\"") != std::string::npos &&
                          message.find("wrong-kind.luau") != std::string::npos;
               }),
           "wrong-kind file dependency emits an instance-specific warning");
    expect(valid && !valid->hasMissingAssetReference() && !valid->needsAssetRepair(),
           "existing file dependency is not highlighted");
    expect(empty && !empty->hasMissingAssetReference(),
           "empty optional file reference is not highlighted");
    expect(explicitLabel && explicitLabel->isAssetRepairRequired() &&
               explicitLabel->needsAssetRepair(),
           "explicit YAML repair label is loaded");

    auto clone = loaded.root->cloneTree();
    const auto* clonedMissing = clone ? clone->getChild("Missing") : nullptr;
    const auto* clonedExplicit = clone ? clone->getChild("Explicit") : nullptr;
    expect(clonedMissing && clonedMissing->hasMissingAssetReference() &&
               clonedExplicit && clonedExplicit->isAssetRepairRequired(),
           "both repair states survive subtree cloning");

    SceneLoader::SceneDocumentMetadata metadata;
    metadata.assetRoot = "assets";
    const auto roundTripPath = work / "repair_round_trip.rcbn";
    const bool sceneSaved =
        SceneLoader::saveSceneResult(loaded.root.get(), roundTripPath.string(), metadata);
    expect(sceneSaved, "repair labels serialize with the scene");
    if (!sceneSaved) {
        std::filesystem::remove_all(work, ec);
        return 1;
    }
    const YAML::Node roundTripYaml = YAML::LoadFile(roundTripPath.string());
    const YAML::Node nodes = roundTripYaml["Root"]["Children"];
    bool missingLabelWasOmitted = false;
    bool explicitLabelWasSaved = false;
    for (const auto& node : nodes) {
        const std::string name = node["Name"].as<std::string>();
        if (name == "Missing")
            missingLabelWasOmitted = !node["AssetRepairRequired"];
        if (name == "Explicit")
            explicitLabelWasSaved =
                node["AssetRepairRequired"] && node["AssetRepairRequired"].as<bool>();
    }
    expect(missingLabelWasOmitted,
           "automatic missing-file state is not serialized as an explicit label");
    expect(explicitLabelWasSaved, "explicit repair label round-trips in node-level YAML");

    const auto reloaded = SceneLoader::loadSceneResult(roundTripPath.string());
    expect(reloaded && reloaded.root->getChild("Missing") &&
               reloaded.root->getChild("Missing")->hasMissingAssetReference() &&
               reloaded.root->getChild("Explicit") &&
               reloaded.root->getChild("Explicit")->isAssetRepairRequired(),
           "automatic detection and explicit label are restored independently");

    std::filesystem::remove_all(work, ec);
    return failures == 0 ? 0 : 1;
}

int runGuiAutomationRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* message) {
        if (!ok) { ++failures; std::cerr << "[GuiAutomation] FAIL: " << message << '\n'; }
    };
    const auto path = std::filesystem::temp_directory_path() / "recubin_gui_automation_test.png";
    std::vector<std::uint8_t> pixels = {255, 0, 0, 255, 0, 255, 0, 255,
                                        0, 0, 255, 255, 255, 255, 255, 255};
    const std::vector<std::uint8_t> expectedPngPixels = {
        0, 0, 255, 255, 255, 255, 255, 255,
        255, 0, 0, 255, 0, 255, 0, 255};
    std::string error;
    expect(PngWriter::writeRgba8(path.string(), 2, 2, pixels, &error), "small RGBA PNG is written");
    std::ifstream in(path, std::ios::binary);
    std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), {});
    expect(bytes.size() > 24 && bytes[0] == 137 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G',
           "PNG signature is valid");
    expect(bytes.size() > 24 && bytes[16] == 0 && bytes[17] == 0 && bytes[18] == 0 && bytes[19] == 2 &&
               bytes[20] == 0 && bytes[21] == 0 && bytes[22] == 0 && bytes[23] == 2,
           "PNG IHDR dimensions are 2x2");
    int decodedWidth = 0, decodedHeight = 0, decodedChannels = 0;
    unsigned char* decoded = stbi_load(path.string().c_str(), &decodedWidth,
                                       &decodedHeight, &decodedChannels, 4);
    bool decodedPixels = decoded && decodedWidth == 2 && decodedHeight == 2;
    if (decoded) {
        for (size_t index = 0; index < expectedPngPixels.size(); ++index)
            decodedPixels = decodedPixels && decoded[index] == expectedPngPixels[index];
        stbi_image_free(decoded);
    }
    expect(decodedPixels, "PNG decodes to the expected RGBA pixel content");
    expect(validateGuiAutomationCommand("click Picker") &&
               validateGuiAutomationCommand("right_click Picker") &&
               validateGuiAutomationCommand("capture output.png") &&
               validateGuiAutomationCommand("capture_window \"Scene Viewport\" \"output path.png\"") &&
               validateGuiAutomationCommand("key ctrl+shift+a") &&
               validateGuiAutomationCommand("state") &&
               validateGuiAutomationCommand("profile") &&
               validateGuiAutomationCommand("script_profile on") &&
               validateGuiAutomationCommand("script_profile dump") &&
               validateGuiAutomationCommand("wait_frames 30") &&
               validateGuiAutomationCommand("save_as \"out/scene.yaml\" copy") &&
               validateGuiAutomationCommand("save_as \"out/scene.yaml\" keep") &&
               validateGuiAutomationCommand("quit"),
           "valid GUI automation commands are accepted");
    expect(!validateGuiAutomationCommand("click Picker extra") &&
               !validateGuiAutomationCommand("capture_window Viewport") &&
               !validateGuiAutomationCommand("key Ctrl+") &&
               !validateGuiAutomationCommand("quit extra") &&
               !validateGuiAutomationCommand("state extra") &&
               !validateGuiAutomationCommand("profile extra") &&
               !validateGuiAutomationCommand("script_profile maybe") &&
               !validateGuiAutomationCommand("script_profile") &&
               !validateGuiAutomationCommand("wait_frames") &&
               !validateGuiAutomationCommand("wait_frames soon") &&
               !validateGuiAutomationCommand("wait Picker nope") &&
               !validateGuiAutomationCommand("mouse nope 1") &&
               !validateGuiAutomationCommand("mouse_down 3") &&
               !validateGuiAutomationCommand("save_as out/scene.yaml") &&
               !validateGuiAutomationCommand("save_as out/scene.yaml invalid"),
           "malformed GUI automation commands are rejected");
    expect(!PngWriter::writeRgba8(path.string(), 2, 2, {}, &error), "invalid RGBA buffer is rejected");
    std::error_code ec; std::filesystem::remove(path, ec);
    std::cout << "[GuiAutomation] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

// TextLabel/TextButton の揃え・TextScaled、画面GUIの矩形計算、ビューポートの吸着計算、
// 単一選択インスペクタへの Spatial.CFrame 表示を確認する。
int runGuiTextLayoutRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[GuiTextLayout] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto saveYaml = [](const Instance* instance) {
        YAML::Emitter out;
        out << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(out, instance);
        out << YAML::EndMap;
        return std::string(out.c_str());
    };

    {
        auto prompt = std::make_shared<ProximityPrompt>();
        YAML::Node font;
        font = "DotGothic16";
        prompt->setProperty("Font", font);
        prompt->FontSize = 28.0f;
        expect(prompt->Font == SystemFont::DotGothic16, "ProximityPrompt accepts system fonts");
        const YAML::Node saved = YAML::Load(saveYaml(prompt.get()));
        auto loaded = std::make_shared<ProximityPrompt>();
        for (const auto& entry : saved)
            PropertyRegistry::loadApplicableProperty(loaded.get(), entry.first.as<std::string>(), entry.second);
        expect(loaded->Font == SystemFont::DotGothic16 && loaded->FontSize == 28.0f,
               "ProximityPrompt font and size survive a YAML round trip");
        auto cloned = std::static_pointer_cast<ProximityPrompt>(prompt->clone());
        expect(cloned->Font == SystemFont::DotGothic16 && cloned->FontSize == 28.0f,
               "ProximityPrompt font and size are cloned");
        font = "PromptTestFont";
        prompt->setProperty("Font", font);
        expect(prompt->UseFontFile && prompt->FontFile == "PromptTestFont",
               "ProximityPrompt accepts legacy font references");
        auto legacy = std::make_shared<ProximityPrompt>();
        PropertyRegistry::loadApplicableProperty(legacy.get(), "Font", font);
        expect(legacy->UseFontFile && legacy->FontFile == "PromptTestFont",
               "ProximityPrompt loads legacy font references from scene properties");
    }

    // 既定値は従来の描画（左寄せ・縦中央）で、YAMLへ出力しない
    auto label = std::make_shared<TextLabel>();
    expect(label->m_text.XAlignment == TextXAlignment::Left &&
           label->m_text.YAlignment == TextYAlignment::Center && !label->m_text.TextScaled,
           "TextLabel defaults to Left/Center without TextScaled");
    const std::string defaultYaml = saveYaml(label.get());
    expect(defaultYaml.find("TextXAlignment") == std::string::npos &&
           defaultYaml.find("TextYAlignment") == std::string::npos &&
           defaultYaml.find("TextScaled") == std::string::npos,
           "default alignment and TextScaled are omitted from YAML");

    for (const char* className : {"TextLabel", "TextButton"}) {
        auto object = SceneLoader::createInstance(className);
        TextContent* content = object ? static_cast<GuiObject*>(object.get())->textContent() : nullptr;
        if (!content) {
            expect(false, "text GUI class can be created headless");
            continue;
        }
        content->XAlignment = TextXAlignment::Right;
        content->YAlignment = TextYAlignment::Bottom;
        content->TextScaled = true;
        const std::string yaml = saveYaml(object.get());
        expect(yaml.find("TextXAlignment: Right") != std::string::npos &&
               yaml.find("TextYAlignment: Bottom") != std::string::npos &&
               yaml.find("TextScaled: true") != std::string::npos,
               "non-default alignment and TextScaled are saved as enum names");

        auto loaded = SceneLoader::createInstance(className);
        const YAML::Node node = YAML::Load(yaml);
        for (const auto& entry : node)
            PropertyRegistry::loadApplicableProperty(loaded.get(), entry.first.as<std::string>(), entry.second);
        TextContent* loadedContent = static_cast<GuiObject*>(loaded.get())->textContent();
        expect(loadedContent->XAlignment == TextXAlignment::Right &&
               loadedContent->YAlignment == TextYAlignment::Bottom && loadedContent->TextScaled,
               "alignment and TextScaled survive a YAML round trip");

        auto cloned = object->clone();
        TextContent* clonedContent = static_cast<GuiObject*>(cloned.get())->textContent();
        expect(clonedContent->XAlignment == TextXAlignment::Right &&
               clonedContent->YAlignment == TextYAlignment::Bottom && clonedContent->TextScaled,
               "alignment and TextScaled are cloned");
    }

    // Luau からは文字列で読み書きする
    {
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        auto luaLabel = std::make_shared<TextLabel>();
        luaLabel->Name = "Label";
        workspace->addChild(luaLabel);
        auto script = std::make_shared<Script>();
        script->Name = "AlignScript";
        script->Source =
            "local l = script.Parent "
            "l.TextXAlignment = 'Center' "
            "l.TextYAlignment = 'Top' "
            "l.TextScaled = true "
            "print('[GuiTextLayoutLua] ' .. l.TextXAlignment .. ',' .. l.TextYAlignment .. ',' .. tostring(l.TextScaled))";
        luaLabel->addChild(script);

        LuauEngine engine;
        engine.setWorkspace(workspace);
        engine.setSystem(system.get());
        const auto oldLogHook = g_luauLogHook;
        std::string printed;
        g_luauLogHook = [&](const std::string& message) {
            if (message.find("[GuiTextLayoutLua]") != std::string::npos) printed = message;
        };
        const bool started = engine.execute(*script);
        g_luauLogHook = oldLogHook;
        expect(started, "Luau alignment script runs");
        expect(printed.find("Center,Top,true") != std::string::npos,
               "Luau reads alignment back as enum names");
        expect(luaLabel->m_text.XAlignment == TextXAlignment::Center &&
               luaLabel->m_text.YAlignment == TextYAlignment::Top && luaLabel->m_text.TextScaled,
               "Luau writes alignment and TextScaled");
    }

    // 画面GUIの矩形: Pixel は BaseResolution 比率、Scale はビューポート比率
    {
        auto system = std::make_shared<System>();
        system->BaseResolution = Vector2(1920.0f, 1080.0f);
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        const Vector2 scale = ScreenGuiLayout::pixelScale(*workspace, 960.0f, 540.0f);
        expect(std::fabs(scale.x - 0.5f) < 1e-5f && std::fabs(scale.y - 0.5f) < 1e-5f,
               "pixel scale follows System.BaseResolution");

        auto pixel = std::make_shared<TextLabel>();
        pixel->Position = Vector2(100.0f, 50.0f);
        pixel->Size = Vector2(200.0f, 40.0f);
        const ScreenGuiLayout::Rect pixelRect =
            ScreenGuiLayout::computeRect(*pixel, 10.0f, 20.0f, 960.0f, 540.0f, scale);
        expect(std::fabs(pixelRect.x - 60.0f) < 1e-4f && std::fabs(pixelRect.y - 45.0f) < 1e-4f &&
               std::fabs(pixelRect.w - 100.0f) < 1e-4f && std::fabs(pixelRect.h - 20.0f) < 1e-4f,
               "Pixel rect is scaled and offset by the viewport origin");

        auto normalized = std::make_shared<TextLabel>();
        normalized->NormType = Norm::Scale;
        normalized->Position = Vector2(0.5f, 0.25f);
        normalized->Size = Vector2(0.25f, 0.5f);
        const ScreenGuiLayout::Rect scaleRect =
            ScreenGuiLayout::computeRect(*normalized, 10.0f, 20.0f, 960.0f, 540.0f, scale);
        expect(std::fabs(scaleRect.x - 490.0f) < 1e-4f && std::fabs(scaleRect.y - 155.0f) < 1e-4f &&
               std::fabs(scaleRect.w - 240.0f) < 1e-4f && std::fabs(scaleRect.h - 270.0f) < 1e-4f,
               "Scale rect uses viewport fractions");
    }

    // 吸着: 左辺⇔右辺で隣接、中央線で揃う、閾値外は吸着しない
    {
        const std::vector<ScreenGuiLayout::Rect> targets{{100.0f, 100.0f, 50.0f, 50.0f}};
        const GuiSnap::Result adjacent = GuiSnap::snapRect({154.0f, 300.0f, 20.0f, 20.0f}, targets, 6.0f);
        expect(adjacent.x.snapped && std::fabs(adjacent.x.delta + 4.0f) < 1e-4f &&
               std::fabs(adjacent.x.guide - 150.0f) < 1e-4f && !adjacent.y.snapped,
               "left edge snaps to the right edge of a neighbour");
        const GuiSnap::Result centered = GuiSnap::snapRect({117.0f, 119.0f, 20.0f, 10.0f}, targets, 6.0f);
        expect(centered.x.snapped && std::fabs(centered.x.delta + 2.0f) < 1e-4f &&
               centered.y.snapped && std::fabs(centered.y.delta - 1.0f) < 1e-4f,
               "centres snap to the neighbour centre lines");
        const GuiSnap::Result distant = GuiSnap::snapRect({400.0f, 400.0f, 20.0f, 20.0f}, targets, 6.0f);
        expect(!distant.x.snapped && !distant.y.snapped, "rectangles beyond the threshold do not snap");
    }

    // CFrame の統合入力欄は単一選択のインスペクタにも出る（YAMLには出さない）
    {
        const PropertyDesc* cframe = nullptr;
        for (const auto& desc : PropertyRegistry::schemaFor("Spatial"))
            if (desc.name == "CFrame") cframe = &desc;
        expect(cframe && cframe->editable && cframe->multiEditable && !cframe->serialize,
               "Spatial.CFrame is editable in the single-selection inspector and stays out of YAML");
    }

    std::cout << "[GuiTextLayout] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

// ツールバーのGUIタブの操作（追加・揃え・全画面化・基準解像度）と、画面GUIのLockedを確認する。
int runGuiToolbarRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[GuiToolbar] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto near = [](const Vector2& a, const Vector2& b) {
        return std::fabs(a.x - b.x) < 1e-4f && std::fabs(a.y - b.y) < 1e-4f;
    };

    auto system = std::make_shared<System>();
    system->BaseResolution = Vector2(1000.0f, 500.0f);
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);
    CommandHistory history;

    // Locked: 既定false、trueのときだけYAMLへ出力し、往復する
    {
        auto label = std::make_shared<TextLabel>();
        YAML::Emitter out;
        out << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(out, label.get());
        out << YAML::EndMap;
        expect(std::string(out.c_str()).find("Locked") == std::string::npos,
               "unlocked GUI omits Locked from YAML");
        label->Locked = true;
        YAML::Emitter lockedOut;
        lockedOut << YAML::BeginMap;
        PropertyRegistry::saveApplicableProperties(lockedOut, label.get());
        lockedOut << YAML::EndMap;
        auto loaded = std::make_shared<TextLabel>();
        for (const auto& entry : YAML::Load(lockedOut.c_str()))
            PropertyRegistry::loadApplicableProperty(loaded.get(), entry.first.as<std::string>(), entry.second);
        expect(loaded->Locked, "Locked survives a YAML round trip");
        expect(label->clone() && static_cast<ScreenGuiObject*>(label->clone().get())->Locked,
               "Locked is cloned");
    }

    // クイック追加: Workspace直下・画面中央・Undoで消える
    auto added = GuiToolbarActions::addElement("TextLabel", *workspace, &history);
    expect(added && added->Parent.lock() == workspace, "addElement parents the GUI to the Workspace");
    expect(added && near(added->Position, Vector2(450.0f, 230.0f)),
           "addElement centres the element in the base resolution");
    expect(added && added->textContent() && added->textContent()->Text == "TextLabel",
           "addElement gives text elements visible text");
    history.undo();
    expect(added && !added->Parent.lock(), "undo removes the added GUI");
    expect(!GuiToolbarActions::addElement("Cube", *workspace, &history), "addElement rejects non-GUI classes");

    auto a = std::make_shared<TextLabel>();
    a->Name = "A";
    a->Position = Vector2(100.0f, 100.0f);
    a->Size = Vector2(100.0f, 40.0f);
    auto b = std::make_shared<TextLabel>();
    b->Name = "B";
    b->NormType = Norm::Scale;
    b->Position = Vector2(0.5f, 0.5f);
    b->Size = Vector2(0.2f, 0.2f);  // 基準空間で 200x100、(500,250)
    auto locked = std::make_shared<TextLabel>();
    locked->Name = "Locked";
    locked->Locked = true;
    workspace->addChild(a);
    workspace->addChild(b);
    workspace->addChild(locked);

    const std::vector<ScreenGuiObject*> editable = GuiToolbarActions::editableSelection(
        {a.get(), b.get(), locked.get()}, a.get());
    expect(editable.size() == 2, "editableSelection skips Locked GUI");

    // 1つなら画面へ揃える（Pixel/Scale それぞれの単位系へ戻す）
    GuiToolbarActions::align({a.get()}, *workspace, GuiToolbarActions::Align::Right, &history);
    expect(near(a->Position, Vector2(900.0f, 100.0f)), "single Pixel element aligns to the screen's right edge");
    GuiToolbarActions::align({b.get()}, *workspace, GuiToolbarActions::Align::CenterY, &history);
    expect(near(b->Position, Vector2(0.5f, 0.4f)), "single Scale element centres vertically in Scale units");
    history.undo();
    history.undo();
    expect(near(a->Position, Vector2(100.0f, 100.0f)) && near(b->Position, Vector2(0.5f, 0.5f)),
           "align is undone one step at a time");

    // 複数なら選択全体のAABBへ揃える
    GuiToolbarActions::align(editable, *workspace, GuiToolbarActions::Align::Left, &history);
    expect(near(a->Position, Vector2(100.0f, 100.0f)) && near(b->Position, Vector2(0.1f, 0.5f)),
           "multiple elements align to the left edge of their bounds");
    GuiToolbarActions::align(editable, *workspace, GuiToolbarActions::Align::Bottom, &history);
    expect(near(a->Position, Vector2(100.0f, 310.0f)) && near(b->Position, Vector2(0.1f, 0.5f)),
           "multiple elements align to the bottom edge of their bounds");
    const bool unchanged = !GuiToolbarActions::align(editable, *workspace, GuiToolbarActions::Align::Bottom, &history);
    expect(unchanged, "an alignment that changes nothing records no history");

    // 全画面化
    GuiToolbarActions::fitToScreen(editable, *workspace, &history);
    expect(near(a->Position, Vector2(0.0f, 0.0f)) && near(a->Size, Vector2(1000.0f, 500.0f)),
           "fitToScreen fills the base resolution for Pixel elements");
    expect(near(b->Position, Vector2(0.0f, 0.0f)) && near(b->Size, Vector2(1.0f, 1.0f)),
           "fitToScreen fills the screen for Scale elements");
    history.undo();
    expect(near(a->Size, Vector2(100.0f, 40.0f)) && near(b->Size, Vector2(0.2f, 0.2f)),
           "fitToScreen is undone in one step");

    // 基準解像度
    GuiToolbarActions::setBaseResolution(*system, Vector2(1024.0f, 768.0f), &history);
    expect(near(GuiToolbarActions::baseResolution(*workspace), Vector2(1024.0f, 768.0f)),
           "setBaseResolution updates System.BaseResolution");
    history.undo();
    expect(near(system->BaseResolution, Vector2(1000.0f, 500.0f)), "setBaseResolution is undoable");
    bool presetsValid = !GuiToolbarActions::resolutionPresets().empty();
    for (const auto& preset : GuiToolbarActions::resolutionPresets()) {
        const float aspect = preset.size.x / preset.size.y;
        presetsValid = presetsValid && (std::fabs(aspect - 16.0f / 9.0f) < 1e-3f ||
                                        std::fabs(aspect - 4.0f / 3.0f) < 1e-3f);
    }
    expect(presetsValid, "resolution presets are 16:9 or 4:3");

    std::cout << "[GuiToolbar] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

// ビューポートでのGUIリサイズ計算、非固定解像度の縦横同率拡大、System.UseFixedResolution、
// GUIタブ中のAltフリールック抑止を確認する。
int runGuiViewportEditRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[GuiViewportEdit] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };
    auto sameRect = [](const ScreenGuiLayout::Rect& r, float x, float y, float w, float h) {
        return std::fabs(r.x - x) < 1e-4f && std::fabs(r.y - y) < 1e-4f &&
               std::fabs(r.w - w) < 1e-4f && std::fabs(r.h - h) < 1e-4f;
    };

    // リサイズ: 動かす辺だけ動き、反対側は固定
    {
        const ScreenGuiLayout::Rect start{100.0f, 100.0f, 50.0f, 40.0f};
        GuiSnap::Result snap;
        const ScreenGuiLayout::Rect corner = GuiSnap::resizeRect(start, {1, 1}, 30.0f, 10.0f, {}, 0.0f, 1.0f, snap);
        expect(sameRect(corner, 100.0f, 100.0f, 80.0f, 50.0f), "bottom-right handle grows width and height");
        const ScreenGuiLayout::Rect left = GuiSnap::resizeRect(start, {-1, 0}, -20.0f, 99.0f, {}, 0.0f, 1.0f, snap);
        expect(sameRect(left, 80.0f, 100.0f, 70.0f, 40.0f), "left handle keeps the right edge fixed and ignores Y");
        const ScreenGuiLayout::Rect collapsed = GuiSnap::resizeRect(start, {1, -1}, -500.0f, 500.0f, {}, 0.0f, 1.0f, snap);
        expect(sameRect(collapsed, 100.0f, 139.0f, 1.0f, 1.0f), "resizing past the opposite edge clamps to the minimum size");

        const std::vector<ScreenGuiLayout::Rect> targets{{200.0f, 0.0f, 10.0f, 10.0f}};
        const ScreenGuiLayout::Rect snapped = GuiSnap::resizeRect(start, {1, 0}, 47.0f, 0.0f, targets, 6.0f, 1.0f, snap);
        expect(sameRect(snapped, 100.0f, 100.0f, 100.0f, 40.0f) && snap.x.snapped &&
               std::fabs(snap.x.guide - 200.0f) < 1e-4f && !snap.y.snapped,
               "the moved edge snaps to a neighbour line");
        const GuiSnap::AxisSnap line = GuiSnap::snapLine(103.0f, targets, false, 6.0f);
        expect(!line.snapped, "snapLine uses the requested axis only");
        expect(GuiSnap::resizeHandles().size() == 8, "eight resize handles are offered");
    }

    // 非固定解像度: Pixel単位のGUIは縦横同率で拡大する
    {
        auto system = std::make_shared<System>();
        system->BaseResolution = Vector2(1000.0f, 500.0f);
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        const Vector2 perAxis = ScreenGuiLayout::pixelScale(*workspace, 2000.0f, 500.0f);
        const Vector2 uniform = ScreenGuiLayout::pixelScale(*workspace, 2000.0f, 500.0f, true);
        expect(std::fabs(perAxis.x - 2.0f) < 1e-5f && std::fabs(perAxis.y - 1.0f) < 1e-5f,
               "fixed resolution keeps per-axis scaling");
        expect(std::fabs(uniform.x - 1.0f) < 1e-5f && std::fabs(uniform.y - 1.0f) < 1e-5f,
               "uniform scaling uses the smaller axis ratio for both axes");
    }

    // System.UseFixedResolution: 既定true、falseのときだけYAMLへ出力、Luauからは不可視
    {
        const PropertyDesc* desc = nullptr;
        for (const auto& property : PropertyRegistry::schemaFor("System"))
            if (property.name == "UseFixedResolution") desc = &property;
        auto system = std::make_shared<System>();
        expect(system->UseFixedResolution, "UseFixedResolution defaults to true");
        expect(desc && desc->editable && desc->noLuaRead && desc->noLuaWrite,
               "UseFixedResolution is editor-visible and hidden from Luau");
        expect(desc && desc->serializeWhen && !desc->serializeWhen(system.get()),
               "the default UseFixedResolution is omitted from YAML");
        system->UseFixedResolution = false;
        expect(desc && desc->serializeWhen && desc->serializeWhen(system.get()),
               "a disabled UseFixedResolution is saved");
    }

    // System.LockAspectRatio: ランタイムは BaseResolution の縦横比を黒帯で保つ
    {
        const ScreenGuiLayout::Rect pillar = ScreenGuiLayout::letterbox({0.0f, 0.0f, 960.0f, 540.0f}, Vector2(800.0f, 600.0f));
        expect(sameRect(pillar, 120.0f, 0.0f, 720.0f, 540.0f), "a 4:3 base in a 16:9 window gets side bars");
        const ScreenGuiLayout::Rect boxed = ScreenGuiLayout::letterbox({10.0f, 20.0f, 800.0f, 800.0f}, Vector2(1920.0f, 1080.0f));
        expect(sameRect(boxed, 10.0f, 195.0f, 800.0f, 450.0f), "a 16:9 base in a square window gets top and bottom bars");
        ImDrawData drawData{};
        drawData.FramebufferScale = ImVec2(2.f, 2.f);
        for (const auto& area : {pillar, boxed}) {
            GameGuiDrawing::setDrawDataViewport(drawData, area.x / 2.f, area.y / 2.f,
                                                 area.w / 2.f, area.h / 2.f);
            expect(drawData.DisplayPos.x * drawData.FramebufferScale.x == area.x &&
                   drawData.DisplayPos.y * drawData.FramebufferScale.y == area.y &&
                   drawData.DisplaySize.x * drawData.FramebufferScale.x == area.w &&
                   drawData.DisplaySize.y * drawData.FramebufferScale.y == area.h,
                   "ImGui maps the logical viewport to the letterboxed pixel target at 2x DPI");
        }

        auto system = std::make_shared<System>();
        system->BaseResolution = Vector2(800.0f, 600.0f);
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        ScreenGuiLayout::Rect locked;
        const ScreenGuiLayout::Rect window{0.0f, 0.0f, 960.0f, 540.0f};
        expect(!system->LockAspectRatio && !ScreenGuiLayout::lockedAspectArea(*workspace, window, locked),
               "LockAspectRatio defaults to false and keeps the full window");
        system->LockAspectRatio = true;
        expect(ScreenGuiLayout::lockedAspectArea(*workspace, window, locked) &&
                   sameRect(locked, 120.0f, 0.0f, 720.0f, 540.0f),
               "LockAspectRatio letterboxes the window to BaseResolution");

        const PropertyDesc* desc = nullptr;
        for (const auto& property : PropertyRegistry::schemaFor("System"))
            if (property.name == "LockAspectRatio") desc = &property;
        expect(desc && desc->editable && desc->noLuaWrite && !desc->noLuaRead && desc->serializeWhen &&
                   desc->serializeWhen(system.get()),
               "LockAspectRatio is editable, read-only from Luau and saved when enabled");
        system->LockAspectRatio = false;
        expect(desc && desc->serializeWhen && !desc->serializeWhen(system.get()),
               "the default LockAspectRatio is omitted from YAML");

        // ランタイムの L キー切り替え・Workspace 切り替えは既定で禁止
        expect(!system->AllowControlModeSwitch && !system->AllowWorkspaceSwitch,
               "runtime control-mode and workspace switching are disabled by default");
        for (const char* name : {"AllowControlModeSwitch", "AllowWorkspaceSwitch"}) {
            const PropertyDesc* switchDesc = nullptr;
            for (const auto& property : PropertyRegistry::schemaFor("System"))
                if (property.name == name) switchDesc = &property;
            expect(switchDesc && switchDesc->editable && switchDesc->noLuaWrite &&
                       switchDesc->serializeWhen && !switchDesc->serializeWhen(system.get()),
                   "runtime switch permission is editable, read-only from Luau and omitted when false");
        }
    }

    // GUIタブ中は Alt でフリールック（マウスロック）しない
    {
        auto backend = std::make_unique<FrameRateTestInputBackend>();
        auto* input = backend.get();
        auto user = std::make_shared<User>(std::move(backend));
        user->setAltLookAllowed(false);
        input->pressedKeys.insert(KeyCode::LeftAlt);
        user->processCameraRotation(true, 1.0f / 60.0f, true);
        expect(!input->mouseCaptured, "Alt does not capture the mouse while alt-look is disallowed");
        input->pressedKeys.clear();
        user->processCameraRotation(true, 1.0f / 60.0f, true);

        user->setAltLookAllowed(true);
        input->pressedKeys.insert(KeyCode::LeftAlt);
        user->processCameraRotation(true, 1.0f / 60.0f, true);
        expect(input->mouseCaptured, "Alt toggles free-look when allowed");
        input->pressedKeys.clear();
        user->setAltLookAllowed(false);
        user->processCameraRotation(true, 1.0f / 60.0f, true);
        expect(!input->mouseCaptured, "disallowing alt-look releases an active free-look");
    }

    std::cout << "[GuiViewportEdit] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runGuiVisibilityRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[GuiVisibility] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto label = std::make_shared<TextLabel>();
    label->BackgroundColor.a = 0.0f;
    label->m_text.TextColor.a = 0.0f;
    expect(!label->hasRenderableContent(),
           "TextLabel with zero background/text alpha has no renderable content");

    label->m_text.Text = "visible text";
    label->m_text.TextColor.a = 1.0f;
    expect(label->hasRenderableContent(),
           "TextLabel text remains renderable when only its background is transparent");

    label->Visible = false;
    expect(!label->hasRenderableContent(),
           "invisible TextLabel has no renderable content");

    auto surface = std::make_shared<SurfaceGui>();
    surface->BackgroundColor.a = 0.0f;
    expect(!surface->hasRenderableOwnContent(),
           "transparent SurfaceGui has no own background content");
    auto surfaceLabel = std::make_shared<TextLabel>();
    surfaceLabel->Visible = false;
    surfaceLabel->BackgroundColor.a = 0.0f;
    surfaceLabel->m_text.TextColor.a = 0.0f;
    surface->addChild(surfaceLabel);
    expect(!surface->hasRenderableContent(),
           "SurfaceGui with transparent background and hidden transparent child has no content");

    surfaceLabel->Visible = true;
    surfaceLabel->m_text.Text = "surface text";
    surfaceLabel->m_text.TextColor.a = 1.0f;
    expect(!surface->hasRenderableOwnContent() && surface->hasRenderableContent(),
           "SurfaceGui separates transparent own content from visible child content");
    expect(surface->hasRenderableContent(),
           "SurfaceGui preserves visible child text with transparent background");

    expect(surface->hasRenderableDirectChild(),
           "SurfaceGui detects its visible direct child without a render scratch allocation");
    expect(surface->contributesBakedVisualOverride(),
           "visible SurfaceGui content contributes a cube face override");
    surface->Visible = false;
    expect(!surface->contributesBakedVisualOverride(),
           "invisible baked SurfaceGui does not block primitive instancing");
    surface->Visible = true;
    const std::uint64_t originalSignature =
        surface->computeRenderContentSignature(16.0f);

    surfaceLabel->Position.x += 5.0f;
    const std::uint64_t movedSignature =
        surface->computeRenderContentSignature(16.0f);
    expect(movedSignature != originalSignature,
           "SurfaceGui signature changes when a rendered child moves");
    surfaceLabel->Position.x -= 5.0f;

    surfaceLabel->m_text.Text = "updated surface text";
    expect(surface->computeRenderContentSignature(16.0f) != originalSignature,
           "SurfaceGui signature changes when rendered text changes");
    surfaceLabel->m_text.Text = "surface text";

    surfaceLabel->Visible = false;
    expect(!surface->hasRenderableDirectChild(),
           "SurfaceGui direct-child visibility follows the rendered child state");
    expect(!surface->contributesBakedVisualOverride(),
           "transparent SurfaceGui with no visible child does not block instancing");
    surface->BackgroundColor.a = 1.0f;
    expect(surface->contributesBakedVisualOverride(),
           "baked SurfaceGui own background contributes a cube face override");
    surface->BackgroundColor.a = 0.0f;
    surfaceLabel->Visible = true;

    surfaceLabel->Active = !surfaceLabel->Active;
    const std::uint64_t inputOnlySignature =
        surface->computeRenderContentSignature(16.0f);
    expect(inputOnlySignature == originalSignature,
           "SurfaceGui signature ignores input-only child state");

    auto clonedSurface = std::static_pointer_cast<SurfaceGui>(surface->clone());
    expect(clonedSurface->hasRenderableDirectChild(),
           "SurfaceGui clone preserves visible child content");

    surfaceLabel->FontSize = 0.0f;
    const std::uint64_t defaultFontSignature =
        surface->computeRenderContentSignature(16.0f);
    expect(defaultFontSignature != surface->computeRenderContentSignature(18.0f),
           "SurfaceGui signature tracks the effective default font size");

    surface->Visible = false;
    expect(!surface->hasRenderableContent(),
           "invisible SurfaceGui has no renderable content");
    surface->Visible = true;
    expect(surface->computeRenderContentSignature(16.0f) == originalSignature,
           "re-enabled unchanged SurfaceGui can reuse its previous bake signature");

    std::cout << "[GuiVisibility] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runFrameProfilerRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[FrameProfiler] "
                  << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    FrameProfiler& profiler = FrameProfiler::get();
    expect(profiler.recordGpuSample("gpuTotal", 1.0f) &&
               profiler.recordGpuSample("gpuTotal", 3.0f) &&
               profiler.recordGpuSample("gpuTotal", 2.0f),
           "GPU samples are accepted without an OpenGL context");

    FrameProfiler::GpuSnapshot snapshot;
    expect(profiler.getGpuSnapshot("gpuTotal", snapshot) &&
               snapshot.count == 3 &&
               std::fabs(snapshot.latestMs - 2.0f) < 0.0001f &&
               std::fabs(snapshot.averageMs - 2.0f) < 0.0001f &&
               std::fabs(snapshot.peakMs - 3.0f) < 0.0001f,
           "GPU snapshot reports current, average, and peak values");

    profiler.endFrame();
    FrameProfiler::GpuSnapshot afterEndFrame;
    expect(profiler.getGpuSnapshot("gpuTotal", afterEndFrame) &&
               afterEndFrame.count == 3,
           "CPU endFrame does not inject unresolved GPU zero samples");
    expect(!profiler.recordGpuSample("unknownGpuMetric", 1.0f) &&
               !profiler.recordGpuSample("gpuTotal", -1.0f),
           "unknown or invalid GPU samples are rejected");

    for (std::size_t index = 1;
         index <= FrameProfiler::HISTORY_CAPACITY + 1;
         ++index) {
        profiler.recordGpuSample("gpuTotal", static_cast<float>(index));
    }
    FrameProfiler::GpuSnapshot wrapped;
    expect(profiler.getGpuSnapshot("gpuTotal", wrapped) &&
               wrapped.count == FrameProfiler::HISTORY_CAPACITY &&
               std::fabs(wrapped.samples[0] - 2.0f) < 0.0001f &&
               std::fabs(wrapped.latestMs - 241.0f) < 0.0001f &&
               std::fabs(wrapped.averageMs - 121.5f) < 0.0001f &&
               std::fabs(wrapped.peakMs - 241.0f) < 0.0001f,
           "GPU history wraps in chronological order at fixed capacity");

    std::cout << "[FrameProfiler] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runSceneHierarchyGroupingRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        if (!condition) { ++failures; std::cerr << "[Grouping] FAIL: " << message << '\n'; }
    };
    const auto& catalogEntries = InstanceCatalog::entries();
    std::unordered_set<std::string_view> catalogNames;
    bool catalogUnique = true;
    for (const auto& entry : catalogEntries)
        catalogUnique = catalogUnique && catalogNames.insert(entry.className).second;
    expect(catalogUnique, "catalog class names contain no duplicates");
    auto expectCategory = [&](std::string_view className, InstanceCategory category) {
        const auto it = std::find_if(catalogEntries.begin(), catalogEntries.end(),
            [&](const auto& entry) { return entry.className == className; });
        return it != catalogEntries.end() && it->category == category;
    };
    expect(expectCategory("Folder", InstanceCategory::Container) &&
               expectCategory("Model", InstanceCategory::Container) &&
               expectCategory("Tool", InstanceCategory::Container),
           "catalog classifies container instances");
    expect(expectCategory("TextFile", InstanceCategory::File) &&
               expectCategory("FileRef", InstanceCategory::File) &&
               expectCategory("FontFile", InstanceCategory::File),
           "catalog classifies file instances");
    expect(expectCategory("Script", InstanceCategory::Script) &&
               expectCategory("LocalScript", InstanceCategory::Script) &&
               expectCategory("ModuleScript", InstanceCategory::Script),
           "catalog classifies script instances");
    expect(std::none_of(catalogEntries.begin(), catalogEntries.end(), [](const auto& entry) {
               return entry.className == "System" || entry.className == "Users" || entry.className == "User";
           }), "catalog excludes system and user singleton classes");
    const auto scriptMatches = InstanceCatalog::search("script");
    expect(scriptMatches.size() == 3 && InstanceCatalog::search("SCRIPT").size() == 3,
           "catalog search is case-insensitive and finds all script classes");
    expect(InstanceCatalog::search("SYSTEM").empty(), "catalog excludes system classes");
    const auto processMatches = InstanceCatalog::search("process");
#if RCBN_ENABLE_PROCESS
    expect(processMatches.size() == 1 && processMatches.front().className == "Process" &&
               processMatches.front().category == InstanceCategory::Script,
           "catalog finds Process in the Script category");
    const auto catalogProcess = InstanceCatalog::create("Process");
    expect(catalogProcess && catalogProcess->getClassName() == "Process",
           "catalog creates Process");
#else
    expect(processMatches.empty(), "catalog hides Process while the feature gate is off");
    expect(!InstanceCatalog::create("Process"),
           "catalog cannot create Process while the feature gate is off");
    expect(!SceneLoader::createInstance("Process"),
           "SceneLoader cannot create Process while the feature gate is off");
#endif
    expect(InstanceCatalog::create("Workspace") != nullptr, "catalog creates Workspace");
    const auto stringValueEntry = std::find_if(catalogEntries.begin(), catalogEntries.end(),
        [](const auto& entry) { return entry.className == "StringValue"; });
    expect(stringValueEntry != catalogEntries.end() &&
               stringValueEntry->category == InstanceCategory::Values,
           "catalog includes StringValue in the Values category");
    auto catalogStringValue = InstanceCatalog::create("StringValue");
    expect(catalogStringValue && catalogStringValue->IsA("ValueBase") &&
               static_cast<StringValue*>(catalogStringValue.get())->Value.empty(),
           "catalog creates StringValue with an empty default value");

    // Explorer range selection is based only on the expanded rows supplied in
    // visible display order. Reverse selection returns the same stable order.
    auto selectionRoot = std::make_shared<Folder>();
    auto selectionA = std::make_shared<Folder>();
    auto selectionB = std::make_shared<Folder>();
    auto selectionC = std::make_shared<Folder>();
    auto collapsedGrandchild = std::make_shared<Folder>();
    selectionRoot->Name = "SelectionRoot";
    selectionA->Name = "SelectionA";
    selectionB->Name = "SelectionB";
    selectionC->Name = "SelectionC";
    collapsedGrandchild->Name = "CollapsedGrandchild";
    selectionB->addChild(collapsedGrandchild);
    selectionRoot->addChild(selectionA);
    selectionRoot->addChild(selectionB);
    selectionRoot->addChild(selectionC);
    const std::vector<Instance*> visibleSelectionRows = {
        selectionRoot.get(), selectionA.get(), selectionB.get(), selectionC.get()};
    const std::vector<Instance*> expectedVisibleRange = {
        selectionA.get(), selectionB.get(), selectionC.get()};
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, selectionA.get(), selectionC.get(), {}, false)
               == expectedVisibleRange,
           "Explorer Shift range includes both endpoints in forward visible order");
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, selectionC.get(), selectionA.get(), {}, false)
               == expectedVisibleRange,
           "Explorer Shift range supports reverse clicks with stable visible order");
    const auto collapsedRange = SceneHierarchySelection::selectVisibleRange(
        visibleSelectionRows, selectionA.get(), selectionC.get(), {}, false);
    expect(std::find(collapsedRange.begin(), collapsedRange.end(), collapsedGrandchild.get())
               == collapsedRange.end(),
           "Explorer Shift range excludes nodes omitted by collapsed branches");

    const std::vector<Instance*> priorSelection = {
        selectionRoot.get(), selectionB.get(), selectionB.get()};
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, selectionA.get(), selectionC.get(), priorSelection, false)
               == expectedVisibleRange,
           "plain Shift replaces the existing selection");
    const std::vector<Instance*> expectedAppendedRange = {
        selectionRoot.get(), selectionB.get(), selectionA.get(), selectionC.get()};
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, selectionA.get(), selectionC.get(), priorSelection, true)
               == expectedAppendedRange,
           "Ctrl+Shift preserves existing order and deduplicates the visible range");

    const std::vector<Instance*> expectedFallback = {selectionC.get()};
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, collapsedGrandchild.get(), selectionC.get(), priorSelection, false)
               == expectedFallback,
           "non-visible Explorer anchor falls back to the clicked target");
    const std::vector<Instance*> expectedAppendedFallback = {
        selectionRoot.get(), selectionB.get(), selectionC.get()};
    expect(SceneHierarchySelection::selectVisibleRange(
               visibleSelectionRows, nullptr, selectionC.get(), priorSelection, true)
               == expectedAppendedFallback,
           "invalid Explorer anchor appends only the clicked target for Ctrl+Shift");

    const auto directChildren = SceneHierarchySelection::collectDirectChildren(*selectionRoot);
    const std::vector<Instance*> expectedDirectChildren = {
        selectionA.get(), selectionB.get(), selectionC.get()};
    expect(directChildren == expectedDirectChildren &&
               std::find(directChildren.begin(), directChildren.end(), selectionRoot.get())
                   == directChildren.end() &&
               std::find(directChildren.begin(), directChildren.end(), collapsedGrandchild.get())
               == directChildren.end(),
           "select children returns direct children only in Explorer display order");
    Folder emptySelectionParent;
    expect(SceneHierarchySelection::collectDirectChildren(emptySelectionParent).empty(),
           "select children returns an empty selection for a leaf");

    auto orderingRoot = std::make_shared<Folder>();
    auto orderingCube10 = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto orderingCube2 = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto orderingCube1 = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto orderingScript = std::make_shared<Script>();
    auto orderingValue = std::make_shared<IntValue>();
    auto orderingFile = std::make_shared<TextFile>();
    orderingCube10->Name = "Cube10";
    orderingCube2->Name = "Cube2";
    orderingCube1->Name = "Cube1";
    orderingScript->Name = "Script";
    orderingValue->Name = "IntValue";
    orderingFile->Name = "TextFile";
    orderingRoot->addChild(orderingCube10);
    orderingRoot->addChild(orderingCube2);
    orderingRoot->addChild(orderingCube1);
    orderingRoot->addChild(orderingScript);
    orderingRoot->addChild(orderingValue);
    orderingRoot->addChild(orderingFile);
    const auto orderedChildren = SceneHierarchySelection::collectDirectChildren(*orderingRoot);
    const std::vector<Instance*> expectedOrderedChildren = {
        orderingScript.get(), orderingFile.get(), orderingValue.get(),
        orderingCube1.get(), orderingCube2.get(), orderingCube10.get()};
    expect(orderedChildren == expectedOrderedChildren,
           "Explorer groups priorities and compares numeric name suffixes naturally");

    auto renameOrderingCube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    renameOrderingCube->Name = "Cube3";
    orderingRoot->addChild(renameOrderingCube);
    renameOrderingCube->renameTo("Cube0");
    const auto reorderedAfterRename = SceneHierarchySelection::collectDirectChildren(*orderingRoot);
    const std::vector<Instance*> expectedAfterRename = {
        orderingScript.get(), orderingFile.get(), orderingValue.get(),
        renameOrderingCube.get(), orderingCube1.get(), orderingCube2.get(), orderingCube10.get()};
    expect(reorderedAfterRename == expectedAfterRename,
           "Explorer order is recalculated after a committed rename without replacing instances");

    SceneHierarchySelection::DirectChildrenCache directChildrenCache;
    const auto& cachedOrderedChildren = directChildrenCache.get(*orderingRoot);
    expect(cachedOrderedChildren == expectedAfterRename,
           "Explorer direct-child cache initially follows the sorted order");
    const auto& cachedOrderedChildrenAgain = directChildrenCache.get(*orderingRoot);
    expect(&cachedOrderedChildren == &cachedOrderedChildrenAgain,
           "Explorer direct-child cache reuses the same entry without hierarchy changes");

    auto cachedFolder = std::make_shared<Folder>();
    cachedFolder->Name = "CachedFolder";
    orderingRoot->addChild(cachedFolder);
    const auto& cachedAfterAdd = directChildrenCache.get(*orderingRoot);
    expect(std::find(cachedAfterAdd.begin(), cachedAfterAdd.end(), cachedFolder.get()) !=
               cachedAfterAdd.end(),
           "Explorer direct-child cache rebuilds after a child is added");
    renameOrderingCube->setParent(cachedFolder);
    const auto& cachedAfterReparent = directChildrenCache.get(*orderingRoot);
    const auto& cachedFolderChildren = directChildrenCache.get(*cachedFolder);
    expect(std::find(cachedAfterReparent.begin(), cachedAfterReparent.end(), renameOrderingCube.get()) ==
               cachedAfterReparent.end() &&
               std::find(cachedFolderChildren.begin(), cachedFolderChildren.end(), renameOrderingCube.get()) !=
               cachedFolderChildren.end(),
           "Explorer direct-child caches rebuild after a reparent");
    auto cachedFolderCube1 = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    cachedFolderCube1->Name = "Cube1";
    cachedFolder->addChild(cachedFolderCube1);
    const auto& cachedBeforeRename = directChildrenCache.get(*cachedFolder);
    expect(cachedBeforeRename.size() == 2 && cachedBeforeRename.front() == renameOrderingCube.get() &&
               cachedBeforeRename.back() == cachedFolderCube1.get(),
           "Explorer direct-child cache sorts newly populated parents");
    renameOrderingCube->renameTo("Cube9");
    const auto& cachedAfterRename = directChildrenCache.get(*cachedFolder);
    expect(cachedAfterRename.size() == 2 && cachedAfterRename.front() == cachedFolderCube1.get() &&
               cachedAfterRename.back() == renameOrderingCube.get(),
           "Explorer direct-child cache remains valid after a child rename");

    {
        // 破棄された親のエントリは捨てられ、新しい親へ古い子リストが引き継がれない
        auto doomed = std::make_shared<Folder>();
        doomed->Name = "Doomed";
        auto doomedChild = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
        doomed->addChild(doomedChild);
        directChildrenCache.get(*doomed);
        doomedChild->setParent(nullptr);
        doomed.reset();
        doomedChild.reset();
        directChildrenCache.purgeExpired();
        auto fresh = std::make_shared<Folder>();
        auto freshChild = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
        fresh->addChild(freshChild);
        const auto& freshChildren = directChildrenCache.get(*fresh);
        expect(freshChildren.size() == 1 && freshChildren.front() == freshChild.get(),
               "Explorer direct-child cache drops entries of destroyed parents");
    }

    auto workspace = std::make_shared<Workspace>();
    auto cube = std::make_shared<Cube>(Vector3(4, 2, -3), Vector3(1, 1, 1));
    auto folder = std::make_shared<Folder>();
    cube->Name = "Cube";
    folder->Name = "Folder";
    auto nested = std::make_shared<Cube>(Vector3(1, 2, 3), Vector3(1, 1, 1));
    folder->addChild(nested);
    workspace->addChild(cube);
    workspace->addChild(folder);
    const CFrame cubeWorld = cube->getWorldCFrame();
    const CFrame nestedWorld = nested->getWorldCFrame();
    auto model = std::make_shared<Model>();
    model->Name = "Model";
    CommandHistory history;
    history.execute(std::make_unique<GroupInstancesCommand>(
        workspace, model, std::vector<std::shared_ptr<Instance>>{cube, folder}));
    expect(model->getChild("Cube") == cube.get() && model->getChild("Folder") == folder.get(),
           "group moves selected roots");
    expect(cube->getWorldCFrame().Position == cubeWorld.Position &&
               nested->getWorldCFrame().Position == nestedWorld.Position,
           "group preserves descendant world positions");
    history.undo();
    expect(workspace->getChild("Cube") == cube.get() && workspace->getChild("Folder") == folder.get(),
           "undo restores original parents");
    history.redo();
    expect(model->getChild("Folder") == folder.get() &&
               nested->getWorldCFrame().Position == nestedWorld.Position,
               "redo restores group and descendant pose");

    // Multi-selection rename uses canonical names without disturbing an
    // unselected sibling, and runtime-locked instances are skipped.
    auto renameParent = std::make_shared<Folder>();
    auto renameA = std::make_shared<Cube>(Vector3(), Vector3(1, 1, 1));
    auto renameB = std::make_shared<Cube>(Vector3(), Vector3(1, 1, 1));
    auto occupied = std::make_shared<Cube>(Vector3(), Vector3(1, 1, 1));
    renameA->Name = "oldA"; renameB->Name = "oldB"; occupied->Name = "base";
    renameB->lockRuntimeName();
    renameParent->addChild(renameA); renameParent->addChild(renameB); renameParent->addChild(occupied);
    CommandHistory renameHistory;
    renameHistory.execute(std::make_unique<MultiRenameInstanceCommand>(
        std::vector<MultiRenameInstanceCommand::Entry>{
            {renameA, "oldA", "base1"}, {renameB, "oldB", "base2"}}));
    expect(renameParent->getChild("base1") == renameA.get() &&
               renameParent->getChild("base") == occupied.get() &&
               renameParent->getChild("oldB") == renameB.get(),
           "multi rename skips runtime lock and preserves unselected sibling keys");
    renameHistory.undo();
    expect(renameParent->getChild("oldA") == renameA.get() &&
               renameParent->getChild("oldB") == renameB.get() &&
               renameParent->getChild("base") == occupied.get(),
           "multi rename undo restores every children key");
    renameHistory.redo();
    expect(renameParent->getChild("base1") == renameA.get() &&
               renameParent->getChild("oldB") == renameB.get(),
           "multi rename redo restores canonical keys");

    // A single command applies world transforms to Spatial children with
    // different parents, while BaseCube physics setters receive local values.
    auto transformRoot = std::make_shared<Workspace>();
    auto parentA = std::make_shared<Model>(Vector3(10, 0, 0));
    auto parentB = std::make_shared<Model>(Vector3(-4, 2, 3));
    parentB->setRotation(Quaternion::fromAxisAngle(Vector3(0, 1, 0), 90.0f));
    auto transformA = std::make_shared<Cube>(Vector3(1, 0, 0), Vector3(1, 2, 3));
    auto transformB = std::make_shared<Cube>(Vector3(0, 1, 0), Vector3(2, 2, 2));
    parentA->addChild(transformA); parentB->addChild(transformB);
    transformRoot->addChild(parentA); transformRoot->addChild(parentB);
    const CFrame beforeA = transformA->getWorldCFrame();
    const CFrame beforeB = transformB->getWorldCFrame();
    const Vector3 beforeSizeA = transformA->Size;
    const Vector3 beforeSizeB = transformB->Size;
    const CFrame afterA(Vector3(3, 4, 5), Quaternion::fromEuler(Vector3(0, 20, 0)));
    const CFrame afterB(Vector3(-2, 6, 1), Quaternion::fromEuler(Vector3(10, 0, 30)));
    CommandHistory transformHistory;
    transformHistory.execute(std::make_unique<MultiSpatialTransformCommand>(
        std::vector<MultiSpatialTransformCommand::Entry>{
            {transformA, beforeA, afterA, beforeSizeA, Vector3(4, 5, 6)},
            {transformB, beforeB, afterB, beforeSizeB, Vector3(7, 8, 9)}}));
    expect(positionDistance(transformA->getWorldCFrame().Position, afterA.Position) <= 0.001f &&
               positionDistance(transformB->getWorldCFrame().Position, afterB.Position) <= 0.001f &&
               transformA->Size == Vector3(4, 5, 6) && transformB->Size == Vector3(7, 8, 9),
           "multi spatial transform applies world CFrame and size across different parents");
    transformHistory.undo();
    expect(positionDistance(transformA->getWorldCFrame().Position, beforeA.Position) <= 0.001f &&
               positionDistance(transformB->getWorldCFrame().Position, beforeB.Position) <= 0.001f &&
               transformA->Size == beforeSizeA && transformB->Size == beforeSizeB,
           "multi spatial transform undo restores world poses and sizes");
    transformHistory.redo();
    expect(positionDistance(transformA->getWorldCFrame().Position, afterA.Position) <= 0.001f &&
               positionDistance(transformB->getWorldCFrame().Position, afterB.Position) <= 0.001f,
           "multi spatial transform redo restores world poses");

    auto scriptParent = std::make_shared<Folder>();
    auto script = std::make_shared<Script>();
    script->Path = "old.luau";
    script->Name = "Logic"; script->Source = "return 1"; script->Enabled = false;
    auto child = std::make_shared<Folder>(); child->Name = "Child";
    script->addChild(child); scriptParent->addChild(script);
    CommandHistory replacementHistory;
    replacementHistory.execute(std::make_unique<ReplaceInstanceCommand>(
        scriptParent, script, "LocalScript"));
    auto local = scriptParent->getChild("Logic");
    expect(local && local->IsA("LocalScript") && static_cast<Script*>(local)->Path == "old.luau" &&
               static_cast<Script*>(local)->Source == "return 1" && local->getChild("Child") == child.get(),
           "replacement preserves script properties and child identity");
    replacementHistory.undo();
    expect(scriptParent->getChild("Logic") == script.get() && script->getChild("Child") == child.get(),
           "replacement undo restores original script and child");
    replacementHistory.redo();
    expect(scriptParent->getChild("Logic") == local && local->getChild("Child") == child.get(),
           "replacement redo restores replacement and child identity");

    // Replacement reference contract: generic ObjectValue references update
    // for every destination, while typed BaseCube references are cleared for
    // an incompatible Script destination and restored by undo.
    auto system = std::make_shared<System>();
    auto refWorkspace = std::make_shared<Workspace>();
    system->addChild(refWorkspace);
    auto target = std::make_shared<Cube>(Vector3(2, 3, 4), Vector3(5, 6, 7));
    target->Name = "Target";
    target->Anchored = true;
    target->Color = Color4(0.2f, 0.4f, 0.6f, 1.0f);
    auto targetChild = std::make_shared<Folder>();
    targetChild->Name = "Child";
    target->addChild(targetChild);
    auto other = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    other->Name = "Other";
    auto objectValue = std::make_shared<ObjectValue>();
    objectValue->Name = "TargetValue";
    objectValue->setTarget(target);
    auto weld = std::make_shared<Weld>();
    weld->Name = "TargetWeld";
    weld->setCubes(target, other);
    refWorkspace->addChild(target);
    refWorkspace->addChild(other);
    refWorkspace->addChild(objectValue);
    refWorkspace->addChild(weld);

    CommandHistory refHistory;
    refHistory.execute(std::make_unique<ReplaceInstanceCommand>(
        refWorkspace, target, "Sphere", std::function<void(Instance*)>{}, system));
    auto sphere = refWorkspace->getChild("Target");
    expect(sphere && sphere->IsA("Sphere") && sphere->IsA("BaseCube"),
           "Cube replacement creates the requested Sphere");
    expect(sphere && static_cast<Spatial*>(sphere)->Size == target->Size &&
               static_cast<BaseCube*>(sphere)->Anchored &&
               static_cast<BaseCube*>(sphere)->Color == target->Color,
           "Cube replacement preserves common properties");
    expect(sphere && sphere->getChild("Child") == targetChild.get() &&
               objectValue->getTarget().get() == sphere &&
               weld->getCube0().get() == sphere,
           "Cube replacement preserves child identity and compatible references");
    refHistory.undo();
    expect(refWorkspace->getChild("Target") == target.get() &&
               target->getChild("Child") == targetChild.get() &&
               objectValue->getTarget().get() == target.get() &&
               weld->getCube0().get() == target.get(),
           "Cube replacement undo restores exact node, child, and references");
    refHistory.redo();
    sphere = refWorkspace->getChild("Target");
    expect(sphere && objectValue->getTarget().get() == sphere &&
               weld->getCube0().get() == sphere && sphere->getChild("Child") == targetChild.get(),
           "Cube replacement redo reapplies references and child identity");

    auto scriptReplacement = std::make_unique<ReplaceInstanceCommand>(
        refWorkspace, sphere->shared_from_this(), "Script", std::function<void(Instance*)>{}, system);
    auto scriptPreview = InstanceCatalog::create("Script");
    scriptReplacement->analyzeReferences(scriptPreview);
    expect(std::find(scriptReplacement->incompatibleReferenceOwners().begin(),
                     scriptReplacement->incompatibleReferenceOwners().end(),
                     "Weld.Cube0") != scriptReplacement->incompatibleReferenceOwners().end(),
           "Cube to Script preview reports incompatible Weld reference");
    refHistory.execute(std::move(scriptReplacement));
    auto replacedScript = refWorkspace->getChild("Target");
    expect(replacedScript && replacedScript->IsA("Script") && !weld->getCube0() &&
               objectValue->getTarget().get() == replacedScript,
           "Cube to Script clears typed reference but updates ObjectValue");
    refHistory.undo();
    expect(weld->getCube0().get() == sphere && objectValue->getTarget().get() == sphere,
           "Cube to Script undo restores typed and generic references");

    {
        auto highlightSystem = std::make_shared<System>();
        auto highlightWorkspace = std::make_shared<Workspace>();
        auto highlight = std::make_shared<Highlight>();
        highlight->Name = "Highlight";
        highlightWorkspace->addChild(highlight);
        highlightSystem->addChild(highlightWorkspace);
        LuauEngine highlightEngine;
        highlightEngine.setWorkspace(highlightWorkspace);
        highlightEngine.setSystem(highlightSystem.get());
        highlightEngine.setGlobalInstance("workspace", highlightWorkspace);
        auto highlightScript = std::make_shared<Script>();
        highlightScript->Source =
            "local h = workspace:FindChild('Highlight') "
            "h.FillColor = Color4.new(1, 0, 0, 0.25) "
            "h.OutlineColor = Color4.new(0, 1, 0, 1) "
            "h.OutlineThickness = 99 "
            "if h.OutlineThickness == 10 then print('[HighlightPass]') end";
        highlightWorkspace->addChild(highlightScript);
        const bool executed = highlightEngine.execute(*highlightScript);
        expect(executed && highlight->FillColor == Color4(1, 0, 0, 0.25f) &&
                   highlight->OutlineColor == Color4(0, 1, 0, 1) &&
                   highlight->OutlineThickness == 10.0f,
               "Highlight Luau read/write and OutlineThickness clamp contract");
    }

    {
        auto fontSystem = std::make_shared<System>();
        auto fontWorkspace = std::make_shared<Workspace>();
        auto font = std::make_shared<FontFile>();
        auto label = std::make_shared<TextLabel>();
        font->Name = "FontFile";
        label->Name = "Label";
        label->FontFile = "Workspace\\FontFile";
        fontWorkspace->addChild(font);
        fontWorkspace->addChild(label);
        fontSystem->addChild(fontWorkspace);
        auto fontScriptPreview = InstanceCatalog::create("Script");
        ReplaceInstanceCommand fontReplacement(
            fontWorkspace, font, "Script", std::function<void(Instance*)>{}, fontSystem);
        fontReplacement.analyzeReferences(fontScriptPreview);
        const auto& incompatible = fontReplacement.incompatibleReferenceOwners();
        expect(std::find_if(incompatible.begin(), incompatible.end(), [](const std::string& owner) {
                   return owner.ends_with(".FontFile");
               }) != incompatible.end(),
               "FontFile to Script preview reports TextLabel.FontFile incompatibility");

        const auto fontScenePath = std::filesystem::temp_directory_path() /
            ("recubin_font_reference_replace_" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".yaml");
        {
            std::ofstream scene(fontScenePath);
            scene << "Root:\n"
                     "  Children:\n"
                     "    - ClassName: Workspace\n"
                     "      Name: Workspace\n"
                     "      Children:\n"
                     "        - ClassName: FontFile\n"
                     "          Name: FontFile\n"
                     "        - ClassName: TextLabel\n"
                     "          Name: Label\n"
                     "          Properties:\n"
                     "            FontFile: 'Workspace\\FontFile'\n";
        }
        auto fontContextSystem = std::make_shared<System>();
        SceneLoader::LoadContext fontContext;
        fontContext.registerMergeInstance("System", fontContextSystem);
        const auto loadedFontScene = SceneLoader::loadSceneResult(fontScenePath.string(), fontContext);
        auto loadedSystem = loadedFontScene.root
            ? std::dynamic_pointer_cast<System>(loadedFontScene.root)
            : nullptr;
        auto loadedFont = loadedSystem
            ? loadedSystem->getChildByPath("Workspace\\FontFile")
            : nullptr;
        auto loadedWorkspace = loadedSystem && loadedFont && loadedFont->Parent.lock()
            ? std::dynamic_pointer_cast<Workspace>(loadedFont->Parent.lock())
            : nullptr;
        auto loadedLabel = loadedSystem
            ? dynamic_cast<TextLabel*>(loadedSystem->getChildByPath("Workspace\\Label"))
            : nullptr;
        expect(loadedFontScene && loadedSystem && loadedWorkspace && loadedFont && loadedLabel,
               "FontFile reference fixture loads through SceneLoader");
        expect(loadedLabel && loadedLabel->FontFile == "Workspace\\FontFile" &&
                   loadedSystem->getChildByPath("Workspace\\FontFile") == loadedFont,
               "loaded TextLabel retains Workspace-relative FontFile reference");
        auto loadedPreview = InstanceCatalog::create("Script");
        ReplaceInstanceCommand loadedReplacement(
            loadedWorkspace, loadedFont->shared_from_this(), "Script",
            std::function<void(Instance*)>{}, loadedSystem);
        loadedReplacement.analyzeReferences(loadedPreview);
        const auto& loadedIncompatible = loadedReplacement.incompatibleReferenceOwners();
        expect(std::find_if(loadedIncompatible.begin(), loadedIncompatible.end(), [](const std::string& owner) {
                   return owner.ends_with(".FontFile");
               }) != loadedIncompatible.end(),
               "loaded FontFile to Script preview reports TextLabel.FontFile incompatibility");
        std::error_code fontSceneError;
        std::filesystem::remove(fontScenePath, fontSceneError);
    }

    {
        auto force = std::make_shared<Force>();
        auto forceHighlight = std::make_shared<Highlight>();
        force->Enabled = false;
        forceHighlight->Enabled = true;
        PropertyRegistry::copyCompatibleProperties(force.get(), forceHighlight.get());
        expect(!forceHighlight->Enabled,
               "unrelated Force to Highlight copies same-name same-type Enabled");
        auto vectorForce = std::make_shared<Force>();
        auto integerValue = std::make_shared<IntValue>();
        vectorForce->Value = Vector3(7, 8, 9);
        integerValue->Value = 42;
        PropertyRegistry::copyCompatibleProperties(vectorForce.get(), integerValue.get());
        expect(integerValue->Value == 42,
               "Force Vector3 Value does not overwrite IntValue integer Value");
    }
    std::cout << "[Grouping] failures=" << failures << " result="
              << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runPropertyTextInputRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[PropertyTextInput] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    std::vector<float> values;
    expect(PropertyTextInput::parseFloatList("1, 2, 3", 3, values) &&
               values == std::vector<float>({1.0f, 2.0f, 3.0f}),
           "parses three comma-separated values");
    expect(PropertyTextInput::parseFloatList(" 4\t, 5\n 6, 30, 60, 90 ", 6, values) &&
               values == std::vector<float>({4.0f, 5.0f, 6.0f, 30.0f, 60.0f, 90.0f}),
           "parses six values with mixed whitespace separators");
    expect(PropertyTextInput::parseFloatList("255, 128, 0, 64", 4, values) &&
               values == std::vector<float>({255.0f, 128.0f, 0.0f, 64.0f}),
           "parses four Color4 channels");
    expect(PropertyTextInput::parseFloatList("1, ", 3, values) &&
               values == std::vector<float>({1.0f, 1.0f, 1.0f}),
           "fills trailing Vector3 components from the final specified value");
    expect(PropertyTextInput::parseFloatList("4, 5", 6, values) &&
               values == std::vector<float>({4.0f, 5.0f, 5.0f, 5.0f, 5.0f, 5.0f}),
           "fills trailing CFrame components from the final specified value");
    expect(PropertyTextInput::parseFloatList("12", 4, values) &&
               values == std::vector<float>({12.0f, 12.0f, 12.0f, 12.0f}),
           "fills all omitted Color4 components from one value");
    expect(!PropertyTextInput::parseFloatList("1, 2, 3, 4", 3, values),
           "rejects extra values");
    expect(!PropertyTextInput::parseFloatList("1, nan, 3", 3, values) &&
               !PropertyTextInput::parseFloatList("1, inf, 3", 3, values),
           "rejects non-finite values");

    return failures == 0 ? 0 : 1;
}

int runActiveCameraRegression() {
    int failures = 0;
    auto expect = [&](bool ok, const char* label) {
        std::cout << "[ActiveCamera] " << (ok ? "PASS: " : "FAIL: ") << label << '\n';
        if (!ok) ++failures;
    };
    auto backend = std::make_unique<FrameRateTestInputBackend>();
    auto* input = backend.get();
    auto user = std::make_shared<User>(std::move(backend));
    const CFrame initial(Vector3(5, 6, 7), Quaternion::fromAxisAngle(Vector3(0, 1, 0), 60));
    user->getCamera()->setCFrame(initial);
    user->setControlMode(User::ControlMode::Program);
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(user->getCamera()->getPosition() == initial.Position, "Program keeps script position");
    expect((user->forward - initial.Rotation.getForward()).lengthSquared() < 0.0001f,
           "movement basis uses Camera orientation");
    user->setControlMode(User::ControlMode::Free);
    auto freeCamera = user->getFreeCamera();
    expect(user->getActiveCamera() == freeCamera, "Free renders the input Camera");
    auto measureMouseDrag = [&](float speed) {
        auto dragBackend = std::make_unique<FrameRateTestInputBackend>();
        auto* dragInput = dragBackend.get();
        auto dragUser = std::make_shared<User>(std::move(dragBackend));
        dragUser->getCamera()->setCFrame(initial);
        dragUser->setControlMode(User::ControlMode::Free);
        dragUser->getCamera()->mouseRotationSpeed = speed;
        dragUser->copySceneCameraSpeedsToFreeCameraIfEnabled();
        dragInput->pressedMouseButtons.insert(MouseButton::Right);
        dragUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
        dragInput->cursorX += 40.0;
        dragInput->cursorY += 20.0;
        dragUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
        return (dragUser->getFreeCamera()->getRotation().getForward() -
                initial.Rotation.getForward()).length();
    };
    const float lowSensitivityDrag = measureMouseDrag(0.10f);
    const float highSensitivityDrag = measureMouseDrag(0.50f);
    expect(highSensitivityDrag > lowSensitivityDrag * 1.5f,
           "the same mouse drag rotates farther at higher Camera sensitivity");
    auto relativeBackend = std::make_unique<FrameRateTestInputBackend>();
    auto* relativeInput = relativeBackend.get();
    relativeInput->relativeMouseInput = true;
    auto relativeUser = std::make_shared<User>(std::move(relativeBackend));
    relativeUser->getCamera()->setCFrame(initial);
    relativeUser->getCamera()->mouseRotationSpeed = 0.50f;
    relativeUser->setControlMode(User::ControlMode::Free);
    relativeUser->copySceneCameraSpeedsToFreeCameraIfEnabled();
    relativeInput->cursorX = 17.0;
    relativeInput->cursorY = 23.0;
    relativeInput->pressedMouseButtons.insert(MouseButton::Right);
    relativeUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
    relativeInput->relativeX = 40.0;
    relativeInput->relativeY = 20.0;
    relativeUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
    relativeInput->relativeX = -15.0;
    relativeInput->relativeY = 8.0;
    relativeUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(relativeInput->cursorWarpCount == 0,
           "relative mouse drag does not warp the cursor");
    expect((relativeUser->getFreeCamera()->getRotation().getForward() -
            initial.Rotation.getForward()).length() > 0.1f,
           "relative mouse drag preserves multiple continuous motions");
    relativeInput->cursorX = 99.0;
    relativeInput->cursorY = 101.0;
    relativeInput->pressedMouseButtons.clear();
    relativeUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(relativeInput->cursorWarpCount == 1 && relativeInput->cursorWarps.size() == 1 &&
               relativeInput->cursorWarps.back() == std::make_pair(17.0, 23.0) &&
               relativeInput->cursorWarpCaptured.back(),
           "relative mouse drag restores the pre-capture anchor once before release");
    auto focusBackend = std::make_unique<FrameRateTestInputBackend>();
    auto* focusInput = focusBackend.get();
    focusInput->relativeMouseInput = true;
    auto focusUser = std::make_shared<User>(std::move(focusBackend));
    focusUser->setControlMode(User::ControlMode::Free);
    focusInput->pressedMouseButtons.insert(MouseButton::Right);
    focusUser->processInput(nullptr, 1.0f / 60, true, true, false, false);
    focusUser->processInput(nullptr, 1.0f / 60, false, false, false, false);
    expect(focusInput->cursorWarpCount == 0 && !focusInput->mouseCaptured,
           "focus loss releases relative capture without warping to another window");
    auto externalBackend = std::make_unique<FrameRateTestInputBackend>();
    auto* externalInput = externalBackend.get();
    externalInput->relativeMouseInput = true;
    auto externalUser = std::make_shared<User>(std::move(externalBackend));
    externalUser->beginExternalCameraDrag();
    externalInput->relativeX = 12.0;
    externalInput->relativeY = -6.0;
    double externalDx = 0.0;
    double externalDy = 0.0;
    externalUser->sampleExternalCameraDrag(externalDx, externalDy);
    externalInput->relativeX = 5.0;
    externalInput->relativeY = 3.0;
    double secondExternalDx = 0.0;
    double secondExternalDy = 0.0;
    externalUser->sampleExternalCameraDrag(secondExternalDx, secondExternalDy);
    expect(externalInput->cursorWarpCount == 0 && externalDx == 12.0 &&
               externalDy == -6.0 && secondExternalDx == 5.0 && secondExternalDy == 3.0,
           "relative external drag consumes multiple deltas without warping");
    externalUser->endExternalCameraDrag();
    expect(externalInput->cursorWarpCount == 1,
           "relative external drag restores the anchor when capture ends");
    user->getCamera()->mouseRotationSpeed = 0.75f;
    user->copySceneCameraSpeedsToFreeCameraIfEnabled();
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(std::abs(user->mouseRotationSpeed - 0.75f) < 0.0001f,
           "Free input follows FreeCamera mouse rotation speed after the default-on speed copy");
    expect(std::abs(user->getFreeCamera()->mouseRotationSpeed - 0.75f) < 0.0001f,
           "default-on speed copy places User.Camera MouseRotationSpeed onto FreeCamera");
    freeCamera->mouseRotationSpeed = 0.05f;
    user->setControlMode(User::ControlMode::Character);
    expect(std::abs(user->getCamera()->mouseRotationSpeed - 0.75f) < 0.0001f,
           "Free to Character keeps User.Camera mouse rotation speed");
    user->setControlMode(User::ControlMode::Free);
    input->pressedKeys.insert(KeyCode::Right);
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect((freeCamera->getRotation().getForward() - initial.Rotation.getForward()).lengthSquared() > 0,
           "rotation changes active Camera property");
    expect((user->getCamera()->getRotation().getForward() - initial.Rotation.getForward()).lengthSquared() < 0.0001f,
           "Free input preserves inactive Character Camera");
    input->pressedKeys.clear();
    const Vector3 beforeDrag = freeCamera->getRotation().getForward();
    input->pressedMouseButtons.insert(MouseButton::Right);
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(input->mouseCaptured, "editor right drag captures cursor");
    input->cursorX += 40.0;
    input->cursorY += 20.0;
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    const Vector3 afterDrag = freeCamera->getRotation().getForward();
    expect((afterDrag - beforeDrag).lengthSquared() > 0.0001f,
           "editor right drag rotates FreeCamera without Character");
    input->pressedMouseButtons.clear();
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(!input->mouseCaptured, "editor right drag releases cursor");
    expect((freeCamera->getRotation().getForward() - afterDrag).lengthSquared() < 0.0001f,
           "editor rotation survives next input frame");
    auto workspace = std::make_shared<Workspace>();
    freeCamera->WorkspacePath = "Workspace";
    freeCamera->setRuntimeWorkspace(workspace.get());
    expect(freeCamera->getReferencedWorkspace() == workspace.get(), "active Workspace resolves");
    freeCamera->setRuntimeWorkspace(nullptr);
    expect(freeCamera->WorkspacePath.empty() && !freeCamera->getReferencedWorkspace(),
           "nil clears both Workspace reference sources");
    const CFrame focusedPose(Vector3(11, 12, 13), freeCamera->getCFrame().Rotation);
    user->setCameraCFrame(focusedPose);
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(freeCamera->getPosition() == focusedPose.Position,
           "setCameraCFrame survives next input frame");
    expect(user->cpos == focusedPose.Position,
           "User.cpos follows Camera after setCameraCFrame");
    const Vector3 cameraPosition = freeCamera->getPosition();
    user->cpos = Vector3(99, 98, 97);
    user->processInput(nullptr, 1.0f / 60, true, true, false, false);
    expect(user->cpos == cameraPosition,
           "cpos-only write is restored from active Camera");
    expect(freeCamera->getPosition() == cameraPosition,
           "cpos-only write does not move active Camera");

    auto playBackend = std::make_unique<FrameRateTestInputBackend>();
    auto playUser = std::make_shared<User>(std::move(playBackend));
    auto playSystem = std::make_shared<System>();
    auto playWorkspace = std::make_shared<Workspace>();
    playWorkspace->Name = "Workspace";
    playSystem->addChild(playWorkspace);
    playUser->getCamera()->cameraDistance = 958.0f;
    playUser->getCamera()->setCFrame(CFrame(Vector3(-13.0f, -3.5f, 966.0f), Quaternion()));
    playUser->setControlMode(User::ControlMode::Free);
    const CFrame editorPose(Vector3(-20.0f, 18.0f, -68.0f), Quaternion());
    playUser->setCameraCFrame(editorPose);
    playUser->spawnCharacter(playSystem.get(), playWorkspace.get(), Vector3(-13.0f, 1.0f, 8.0f));
    expect(playUser->character != nullptr, "Play spawn creates a character before L switch");
    if (playUser->character && playUser->character->Parent.expired()) {
        playWorkspace->addChild(playUser->character);
    }
    playUser->setControlMode(User::ControlMode::Character);
    playUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
    const Vector3 switched = playUser->getCameraCFrame().Position;
    expect(switched.z < 200.0f,
           "Free to Character switch does not jump to a stale far CameraDistance");
    expect((switched - Vector3(-13.0f, 1.0f, 8.0f)).length() < 200.0f,
           "Free to Character switch keeps the view near the spawned character");
    expect(playUser->getCamera()->cameraDistance < 200.0f,
           "Free to Character switch rebuilds follow distance from the current view");
    const CFrame characterFollowPose = playUser->getCamera()->getCFrame();
    expect(playUser->getFreeCamera() &&
               playUser->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "Character follow leaves the previous FreeCamera pose in place");
    playUser->setControlMode(User::ControlMode::Free);
    expect(playUser->getFreeCamera() &&
               playUser->getFreeCamera()->getCFrame().Position == characterFollowPose.Position &&
               (playUser->getFreeCamera()->getRotation().getForward() -
                characterFollowPose.Rotation.getForward()).lengthSquared() < 0.0001f,
           "leaving Character for Free starts from the followed character camera CFrame");
    expect(playUser->getCamera() &&
               playUser->getCamera()->getCFrame().Position == characterFollowPose.Position,
           "leaving Character for Free leaves User.Camera on the followed pose");

    auto sceneBackend = std::make_unique<FrameRateTestInputBackend>();
    auto sceneUser = std::make_shared<User>(std::move(sceneBackend));
    auto sceneSystem = std::make_shared<System>();
    SceneLoader::LoadContext sceneContext;
    sceneContext.registerMergeInstance("System", sceneSystem);
    sceneContext.registerMergeInstance("User", sceneUser);
    auto loadedScene = SceneLoader::loadSceneResult("assets/scenes/test_scene.yaml", sceneContext);
    expect(static_cast<bool>(loadedScene), "test_scene.yaml loads for Play then L switch");
    if (loadedScene) {
        auto loadedSystem = std::dynamic_pointer_cast<System>(loadedScene.root);
        Instance* workspaceNode = nullptr;
        if (loadedSystem) {
            for (const auto& [_, child] : loadedSystem->children) {
                if (child && child->IsA("Workspace")) {
                    workspaceNode = child.get();
                    break;
                }
            }
        }
        auto loadedWorkspace = workspaceNode
            ? std::dynamic_pointer_cast<Workspace>(workspaceNode->shared_from_this())
            : nullptr;
        expect(loadedSystem && loadedWorkspace, "test_scene.yaml has System and Workspace");
        if (loadedSystem && loadedWorkspace) {
            sceneUser->setControlMode(User::ControlMode::Free);
            sceneUser->setCameraCFrame(editorPose);
            sceneUser->spawnCharacter(loadedSystem.get(), loadedWorkspace.get(),
                                      Vector3(-13.0f, 1.0f, 8.0f));
            if (sceneUser->character && sceneUser->character->Parent.expired()) {
                loadedWorkspace->addChild(sceneUser->character);
            }
            sceneUser->setControlMode(User::ControlMode::Character);
            sceneUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
            const Vector3 sceneSwitched = sceneUser->getCameraCFrame().Position;
            expect(sceneUser->getCamera()->cameraDistance < 200.0f,
                   "test_scene Free to Character switch does not keep CameraDistance 958");
            expect(sceneSwitched.z < 200.0f,
                   "test_scene Free to Character switch does not jump to z=966");
        }
    }

    auto refBackend = std::make_unique<FrameRateTestInputBackend>();
    auto refUser = std::make_shared<User>(std::move(refBackend));
    auto refSystem = std::make_shared<System>();
    auto refWorkspace = std::make_shared<Workspace>();
    refWorkspace->Name = "Workspace";
    refSystem->addChild(refWorkspace);
    auto refUsers = std::make_shared<Users>();
    refSystem->addChild(refUsers);
    refUsers->addChild(refUser);
    refUser->initializeInventory();
    refUser->setControlMode(User::ControlMode::Free);
    refUser->getCamera()->WorkspacePath = "MissingWorkspace";
    refUser->getCamera()->markWorkspaceReferenceAssigned();
    refUser->getCamera()->setRuntimeWorkspace(refWorkspace.get());
    refUser->getCamera()->WorkspacePath = "MissingWorkspace";
    expect(!refUser->getCamera()->getReferencedWorkspace(),
           "invalid Camera path wins over a stale runtime Workspace");
    refUser->setFreeCameraFrom(*refUser->getCamera());
    expect(refUser->getFreeCamera()->WorkspacePath == "MissingWorkspace",
           "invalid Camera path is preserved on FreeCamera");
    expect(!refUser->getFreeCamera()->getReferencedWorkspace(),
           "invalid FreeCamera path stays unresolved");
    refUser->getCamera()->WorkspacePath = "Workspace";
    refUser->recoverFreeCameraWorkspace();
    expect(refUser->getCamera()->getReferencedWorkspace() == refWorkspace.get(),
           "valid Camera path resolves after an invalid reference");
    expect(refUser->getFreeCamera()->getReferencedWorkspace() == refWorkspace.get(),
           "FreeCamera recovers after the Camera reference becomes valid");

    const PropertyDesc* cameraWorkspaceDesc = nullptr;
    for (const PropertyDesc* desc : PropertyRegistry::collectSchema("Camera")) {
        if (desc && desc->name == "Workspace") {
            cameraWorkspaceDesc = desc;
            break;
        }
    }
    expect(cameraWorkspaceDesc && cameraWorkspaceDesc->set,
           "Camera Workspace property is writable");
    if (cameraWorkspaceDesc && cameraWorkspaceDesc->set) {
        PropertyRegistry::writeValue(
            refUser->getCamera().get(), *cameraWorkspaceDesc, PropValue(std::string{}));
        expect(refUser->getCamera()->WorkspacePath.empty() &&
                   !refUser->getCamera()->getReferencedWorkspace(),
               "live Camera Workspace clear empties User.Camera");
        expect(refUser->getFreeCamera()->WorkspacePath.empty() &&
                   !refUser->getFreeCamera()->getReferencedWorkspace(),
               "live Camera Workspace clear empties the following FreeCamera");
        PropertyRegistry::writeValue(
            refUser->getCamera().get(), *cameraWorkspaceDesc, PropValue(std::string("Workspace")));
        expect(refUser->getCamera()->getReferencedWorkspace() == refWorkspace.get(),
               "live Camera Workspace restore resolves User.Camera");
        expect(refUser->getFreeCamera()->getReferencedWorkspace() == refWorkspace.get(),
               "live Camera Workspace restore resolves the following FreeCamera");
    }

    auto otherWorkspace = std::make_shared<Workspace>();
    otherWorkspace->Name = "OtherWorkspace";
    refSystem->addChild(otherWorkspace);
    Camera movedViewCamera;
    movedViewCamera.WorkspacePath = "OtherWorkspace";
    movedViewCamera.markWorkspaceReferenceAssigned();
    refUser->setFreeCameraFrom(movedViewCamera);
    expect(refUser->getFreeCamera()->getReferencedWorkspace() == otherWorkspace.get(),
           "move-view copies the source Camera Workspace onto FreeCamera");
    if (cameraWorkspaceDesc && cameraWorkspaceDesc->set) {
        PropertyRegistry::writeValue(
            refUser->getCamera().get(), *cameraWorkspaceDesc, PropValue(std::string{}));
        expect(refUser->getCamera()->WorkspacePath.empty() &&
                   !refUser->getCamera()->getReferencedWorkspace(),
               "clearing User.Camera still empties User.Camera after move-view");
        expect(refUser->getFreeCamera()->WorkspacePath == "OtherWorkspace" &&
                   refUser->getFreeCamera()->getReferencedWorkspace() == otherWorkspace.get(),
               "moved FreeCamera keeps its Workspace after User.Camera is cleared");
    }
    refUser->setFreeCameraFrom(*refUser->getCamera());

    refUser->getCamera()->WorkspacePath.clear();
    refUser->getCamera()->markWorkspaceReferenceAssigned();
    expect(!refUser->getCamera()->getReferencedWorkspace(),
           "cleared Camera path ignores a leftover runtime Workspace");

    const auto refScenePath = std::filesystem::temp_directory_path() /
        "recubin_camera_workspace_ref.yaml";
    refUser->getCamera()->WorkspacePath.clear();
    refUser->getCamera()->markWorkspaceReferenceAssigned();
    expect(SceneLoader::saveSceneResult(refSystem.get(), refScenePath.string()),
           "cleared Camera Workspace saves");
    auto loadedSystem = std::make_shared<System>();
    auto loadedUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto stagedCleared = SceneRuntime::stageSceneLoad(
        refScenePath.string(), loadedSystem, loadedUser);
    expect(static_cast<bool>(stagedCleared), "cleared Camera Workspace scene stages");
    if (stagedCleared) {
        LuauEngine engine;
        const auto boundCleared = SceneRuntime::commitAndBind(
            std::move(stagedCleared), loadedSystem, loadedUser, engine);
        expect(static_cast<bool>(boundCleared.workspace),
               "cleared Camera Workspace scene binds");
        expect(loadedUser->getCamera() && loadedUser->getCamera()->WorkspacePath.empty(),
               "cleared Camera Workspace stays empty after load");
        expect(loadedUser->getCamera() && !loadedUser->getCamera()->getReferencedWorkspace(),
               "cleared Camera Workspace stays unresolved after load");
        expect(loadedUser->getFreeCamera() &&
                   loadedUser->getFreeCamera()->WorkspacePath.empty() &&
                   !loadedUser->getFreeCamera()->getReferencedWorkspace(),
               "cleared Camera Workspace stays empty on FreeCamera after load");
    }

    const auto legacyScenePath = std::filesystem::temp_directory_path() /
        "recubin_camera_workspace_legacy.yaml";
    {
        std::ofstream legacyOut(legacyScenePath);
        legacyOut <<
            "Root:\n"
            "  ClassName: System\n"
            "  Children:\n"
            "    - ClassName: Users\n"
            "      Name: Users\n"
            "      Children:\n"
            "        - ClassName: User\n"
            "          Name: User\n"
            "          Children:\n"
            "            - ClassName: Camera\n"
            "              Name: Camera\n"
            "              Properties:\n"
            "                CameraDistance: 10\n"
            "    - ClassName: Workspace\n"
            "      Name: Workspace\n";
    }
    auto legacySystem = std::make_shared<System>();
    auto legacyUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto stagedLegacy = SceneRuntime::stageSceneLoad(
        legacyScenePath.string(), legacySystem, legacyUser);
    expect(static_cast<bool>(stagedLegacy), "legacy Camera without Workspace stages");
    if (stagedLegacy) {
        LuauEngine engine;
        const auto boundLegacy = SceneRuntime::commitAndBind(
            std::move(stagedLegacy), legacySystem, legacyUser, engine);
        expect(boundLegacy.workspace && legacyUser->getCamera() &&
                   legacyUser->getCamera()->WorkspacePath == boundLegacy.workspace->Name,
               "legacy Camera without Workspace still receives the default reference");
    }
    std::error_code refRemoveError;
    std::filesystem::remove(refScenePath, refRemoveError);
    std::filesystem::remove(legacyScenePath, refRemoveError);

    const bool previousPlaying = SystemState::get().isPlaying;
    SystemState::get().isPlaying = true;
    auto followBackend = std::make_unique<FrameRateTestInputBackend>();
    auto* followInput = followBackend.get();
    auto followUser = std::make_shared<User>(std::move(followBackend));
    auto followSystem = std::make_shared<System>();
    auto followWorkspaceA = std::make_shared<Workspace>();
    auto followWorkspaceB = std::make_shared<Workspace>();
    followWorkspaceA->Name = "WorkspaceA";
    followWorkspaceB->Name = "WorkspaceB";
    followSystem->addChild(followWorkspaceA);
    followSystem->addChild(followWorkspaceB);
    auto followUsers = std::make_shared<Users>();
    followSystem->addChild(followUsers);
    followUsers->addChild(followUser);
    followUser->initializeInventory();
    followUser->setControlMode(User::ControlMode::Free);
    followUser->getCamera()->setWorkspaceReference("WorkspaceB");
    followUser->setFreeCameraFrom(*followUser->getCamera());
    followUser->spawnCharacter(followSystem.get(), followWorkspaceA.get());
    if (followUser->character && followUser->character->Parent.expired()) {
        followWorkspaceA->addChild(followUser->character);
    }
    followUser->setControlMode(User::ControlMode::Character);
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "Character mode start follows the Character Workspace");

    followUser->getCamera()->setWorkspaceReference("WorkspaceB");
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "Character mode rejects User.Camera Workspace writes");
    if (cameraWorkspaceDesc && cameraWorkspaceDesc->set) {
        PropertyRegistry::writeValue(
            followUser->getCamera().get(), *cameraWorkspaceDesc, PropValue(std::string{}));
        expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
               "Character mode rejects User.Camera Workspace clear");
    }

    expect(followUser->moveCharacterToWorkspace(*followWorkspaceB) &&
               followUser->getCharacterWorkspace() == followWorkspaceB.get(),
           "Character can move to the second Workspace");
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceB.get(),
           "Character Parent move rebinds User.Camera Workspace");

    // Detaching a Character clears User::character and switches to Free mode.
    // Keep a local owner so the same Character can be explicitly registered
    // again after it is attached to a Workspace.
    auto detachedCharacter = followUser->character;
    std::weak_ptr<Model> detachedCharacterWeak = detachedCharacter;
    detachedCharacter->setParent(nullptr);
    expect(!followUser->character &&
               followUser->getControlMode() == User::ControlMode::Free,
           "detached Character clears User ownership and enters Free mode");
    expect(followUser->getFreeCamera() && followUser->getCamera() &&
               followUser->getFreeCamera()->getCFrame().Position ==
                   followUser->getCamera()->getCFrame().Position &&
               (followUser->getFreeCamera()->getRotation().getForward() -
                followUser->getCamera()->getRotation().getForward()).lengthSquared() < 0.0001f,
           "detached Character starts Free from the released character camera CFrame");
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCharacterWorkspace() == nullptr &&
               followUser->getCamera()->getReferencedWorkspace() == followWorkspaceB.get(),
           "detached Character keeps the last Camera Workspace");
    followWorkspaceA->addChild(detachedCharacter);
    followUser->setCharacterFromScript(detachedCharacter);
    expect(!detachedCharacterWeak.expired(),
           "detached Character remains alive while held for reattachment");
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "reattached Character rebinds User.Camera Workspace");

    followUser->setControlMode(User::ControlMode::Free);
    followUser->getCamera()->setWorkspaceReference("WorkspaceA");
    followUser->moveCharacterToWorkspace(*followWorkspaceB);
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "Free mode does not rebind User.Camera when Character moves");
    followUser->setControlMode(User::ControlMode::Character);
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceB.get(),
           "entering Character mode rebinds User.Camera to the Character Workspace");

    followUser->setControlMode(User::ControlMode::Program);
    followUser->getCamera()->setWorkspaceReference("WorkspaceA");
    followUser->moveCharacterToWorkspace(*followWorkspaceA);
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "Program mode keeps the explicit User.Camera Workspace");
    followUser->moveCharacterToWorkspace(*followWorkspaceB);
    followUser->followCharacterCameraWorkspace();
    expect(followUser->getCamera()->getReferencedWorkspace() == followWorkspaceA.get(),
           "Program mode does not rebind User.Camera when Character moves");

    SystemState::get().isPlaying = false;
    followUser->setControlMode(User::ControlMode::Character);
    followUser->getCamera()->setWorkspaceReference("WorkspaceA");
    expect(followUser->getCamera()->WorkspacePath == "WorkspaceA",
           "edit mode still allows User.Camera Workspace writes");

    if (followUser->humanoid) {
        if (auto followRoot = followUser->humanoid->getRootPart()) {
            followUser->setControlMode(User::ControlMode::Character);
            followUser->processInput(nullptr, 1.0f / 60.0f, true, true, true, false);
            const Vector3 focusedCamera = followUser->getCameraCFrame().Position;
            followRoot->setWorldPosition(followRoot->getWorldPosition() + Vector3(8.0f, 0.0f, 0.0f));
            followUser->processInput(nullptr, 1.0f / 60.0f, false, false, true, false);
            const Vector3 unfocusedCamera = followUser->getCameraCFrame().Position;
            expect((unfocusedCamera - focusedCamera).lengthSquared() > 1.0f,
                   "Character camera keeps following Root when the viewport is not focused");
            followInput->pressedKeys.insert(KeyCode::W);
            followUser->lastMovementInput.isPressingMove = false;
            followUser->processInput(nullptr, 1.0f / 60.0f, false, false, true, false);
            expect(!followUser->lastMovementInput.isPressingMove,
                   "unfocused Character follow does not apply built-in Character movement");
            followInput->pressedKeys.clear();
        } else {
            expect(false, "spawned Character has a Root part for unfocused follow");
        }
    } else {
        expect(false, "spawned Character has a Humanoid for unfocused follow");
    }

    // Exercise the last-owner path.  Model::onAncestorChanged clears the
    // User reference while setParent is still executing; Instance::setParent
    // must keep the object alive until the mutation returns.
    detachedCharacter.reset();
    std::weak_ptr<Model> lastCharacter = followUser->character;
    followUser->character->setParent(nullptr);
    expect(!followUser->character && lastCharacter.expired(),
           "detaching the last Character owner completes safely");

    const auto poseScenePath = std::filesystem::temp_directory_path() /
        "recubin_legacy_user_camera_pose.yaml";
    {
        std::ofstream poseOut(poseScenePath);
        poseOut <<
            "Root:\n"
            "  ClassName: System\n"
            "  Children:\n"
            "    - ClassName: Users\n"
            "      Name: Users\n"
            "      Children:\n"
            "        - ClassName: User\n"
            "          Name: User\n"
            "          Properties:\n"
            "            Position: [12, 13, 14]\n"
            "            Rotation: [0, 0, 0, 1]\n"
            "            CameraDistance: 9\n"
            "    - ClassName: Workspace\n"
            "      Name: Workspace\n";
    }
    auto poseSystem = std::make_shared<System>();
    auto poseUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto stagedPose = SceneRuntime::stageSceneLoad(
        poseScenePath.string(), poseSystem, poseUser);
    expect(static_cast<bool>(stagedPose), "legacy User pose scene stages");
    if (stagedPose) {
        LuauEngine engine;
        const auto boundPose = SceneRuntime::commitAndBind(
            std::move(stagedPose), poseSystem, poseUser, engine);
        expect(static_cast<bool>(boundPose.workspace) && poseUser->getCamera(),
               "legacy User pose scene binds");
        expect(poseUser->getCamera() &&
                   poseUser->getCamera()->getPosition() == Vector3(12.0f, 13.0f, 14.0f),
               "legacy User Position migrates onto the default Camera");
        expect(poseUser->getCamera() &&
                   std::abs(poseUser->getCamera()->cameraDistance - 9.0f) < 0.001f,
               "legacy User camera distance still migrates with pose");
    }

    const auto cameraWinsPath = std::filesystem::temp_directory_path() /
        "recubin_legacy_user_camera_pose_wins.yaml";
    {
        std::ofstream poseOut(cameraWinsPath);
        poseOut <<
            "Root:\n"
            "  ClassName: System\n"
            "  Children:\n"
            "    - ClassName: Users\n"
            "      Name: Users\n"
            "      Children:\n"
            "        - ClassName: User\n"
            "          Name: User\n"
            "          Properties:\n"
            "            Position: [1, 2, 3]\n"
            "          Children:\n"
            "            - ClassName: Camera\n"
            "              Name: Camera\n"
            "              Properties:\n"
            "                Position: [21, 22, 23]\n"
            "                Rotation: [0, 0, 0, 1]\n"
            "    - ClassName: Workspace\n"
            "      Name: Workspace\n";
    }
    auto winsSystem = std::make_shared<System>();
    auto winsUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto stagedWins = SceneRuntime::stageSceneLoad(
        cameraWinsPath.string(), winsSystem, winsUser);
    expect(static_cast<bool>(stagedWins), "new-format Camera pose scene stages");
    if (stagedWins) {
        LuauEngine engine;
        const auto boundWins = SceneRuntime::commitAndBind(
            std::move(stagedWins), winsSystem, winsUser, engine);
        expect(static_cast<bool>(boundWins.workspace) && winsUser->getCamera(),
               "new-format Camera pose scene binds");
        expect(winsUser->getCamera() &&
                   winsUser->getCamera()->getPosition() == Vector3(21.0f, 22.0f, 23.0f),
               "new-format Camera Position wins over legacy User Position");
    }
    std::error_code poseRemoveError;
    std::filesystem::remove(poseScenePath, poseRemoveError);
    std::filesystem::remove(cameraWinsPath, poseRemoveError);

    SystemState::get().isPlaying = previousPlaying;
    return failures ? 1 : 0;
}

int runFreeCameraStopRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[FreeCameraStop] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "FreeCameraStopWorkspace";
    auto floor = std::make_shared<Cube>(Vector3(0.0f, -0.5f, 0.0f), Vector3(400.0f, 1.0f, 400.0f));
    floor->Name = "Floor";
    floor->Anchored = true;
    auto character = std::make_shared<Model>();
    character->Name = "Character";
    CharacterRig::buildDefaultRigParts(character, Vector3(0.0f, 3.0f, 0.0f));
    auto humanoid = std::dynamic_pointer_cast<Humanoid>(character->getChildren().at("Humanoid"));
    auto root = std::dynamic_pointer_cast<BaseCube>(character->getChildren().at("Root"));
    workspace->addChild(floor);
    workspace->addChild(character);
    workspace->initPhysics();
    Physics* physics = workspace->getPhysicsEngine();
    if (!physics || !humanoid || !root) {
        expect(false, "character scene initializes");
        return 1;
    }

    auto backend = std::make_unique<FrameRateTestInputBackend>();
    auto* input = backend.get();
    auto user = std::make_shared<User>(std::move(backend));
    user->character = character;
    user->humanoid = humanoid;
    user->setControlMode(User::ControlMode::Character);

    constexpr float dt = 1.0f / 60.0f;
    auto frame = [&]() {
        user->processInput(physics, dt, true, true, true, false);
        physics->update(*workspace, dt);
    };

    // 着地してから W で歩く
    for (int i = 0; i < 60; ++i) frame();
    input->pressedKeys.insert(KeyCode::W);
    for (int i = 0; i < 60; ++i) frame();
    const Vector3 walkingVelocity = physics->getLinearVelocity(*root);
    expect(Vector3(walkingVelocity.x, 0.0f, walkingVelocity.z).lengthSquared() > 1.0f,
           "the character walks while W is held");

    // W を押したまま L で Free へ
    const Vector3 velocityBeforeFree = physics->getLinearVelocity(*root);
    input->pressedKeys.insert(KeyCode::L);
    user->processInput(physics, dt, true, true, true, false);
    expect(user->getControlMode() == User::ControlMode::Free, "L switches to Free");
    input->pressedKeys.clear();

    const Vector3 velocityAfterFree = physics->getLinearVelocity(*root);
#if defined(RCBN_BETA_CHARACTER_INERTIA) && RCBN_BETA_CHARACTER_INERTIA
    expect(Vector3(velocityAfterFree.x, 0.0f, velocityAfterFree.z).length() > 8.0f,
           "entering Free preserves existing world momentum");
#else
    bool rigMotionStopped = true;
    for (const auto& body : CharacterRig::collectR6Bodies(character.get())) {
        if (!body || !physics->hasBody(*body)) {
            continue;
        }
        const Vector3 bodyVelocity = physics->getLinearVelocity(*body);
        const Vector3 bodyAngularVelocity = physics->getAngularVelocity(*body);
        rigMotionStopped = rigMotionStopped &&
            std::abs(bodyVelocity.x) < 0.01f && std::abs(bodyVelocity.z) < 0.01f &&
            bodyAngularVelocity.lengthSquared() < 0.0001f;
    }
    expect(rigMotionStopped, "entering Free stops rig horizontal and angular motion");
    expect(std::abs(velocityAfterFree.y - velocityBeforeFree.y) < 0.01f,
           "entering Free preserves the Root vertical velocity");
#endif

    const Vector3 stopped = root->getWorldPosition();
    for (int i = 0; i < 60; ++i) frame();
    const Vector3 after = root->getWorldPosition();
    const float drift = Vector3(after.x - stopped.x, 0.0f, after.z - stopped.z).length();
    const Vector3 velocity = physics->getLinearVelocity(*root);
    std::cout << "[FreeCameraStop] drift=" << drift << '\n';
#if defined(RCBN_BETA_CHARACTER_INERTIA) && RCBN_BETA_CHARACTER_INERTIA
    expect(drift < 1.5f, "the character brakes within a limited distance after switching to Free");
    expect(Vector3(velocity.x, 0.0f, velocity.z).lengthSquared() < 1.0f,
           "the character has only residual horizontal velocity in Free");
#else
    expect(drift < 0.2f, "the character remains stopped after switching to Free");
    expect(Vector3(velocity.x, 0.0f, velocity.z).lengthSquared() < 0.01f,
           "the character has no horizontal velocity in Free");
#endif
    return failures == 0 ? 0 : 1;
}

int runFreeCameraSerializationRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[FreeCameraSerialization] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    const auto yamlContainsInstanceName = [](const YAML::Node& document,
                                             const std::string& name) {
        std::function<bool(const YAML::Node&)> walk = [&](const YAML::Node& node) {
            if (!node) return false;
            if (node.IsSequence()) {
                for (const auto& item : node) {
                    if (walk(item)) return true;
                }
                return false;
            }
            if (!node.IsMap()) return false;
            if (node["ClassName"] && node["Name"] && node["Name"].IsScalar() &&
                node["Name"].as<std::string>() == name) {
                return true;
            }
            if (node["Root"] && walk(node["Root"])) return true;
            if (node["Children"] && walk(node["Children"])) return true;
            return false;
        };
        return walk(document);
    };

    const auto yamlContainsPosition = [](const YAML::Node& document,
                                         const Vector3& position) {
        std::function<bool(const YAML::Node&)> walk = [&](const YAML::Node& node) {
            if (!node) return false;
            if (node.IsSequence()) {
                for (const auto& item : node) {
                    if (walk(item)) return true;
                }
                return false;
            }
            if (!node.IsMap()) return false;
            const YAML::Node savedPosition = node["Properties"]["Position"];
            if (savedPosition && savedPosition.IsSequence() && savedPosition.size() == 3 &&
                savedPosition[0].as<float>() == position.x &&
                savedPosition[1].as<float>() == position.y &&
                savedPosition[2].as<float>() == position.z) {
                return true;
            }
            if (node["Root"] && walk(node["Root"])) return true;
            if (node["Children"] && walk(node["Children"])) return true;
            return false;
        };
        return walk(document);
    };

    const auto findUserCameraNode = [](const YAML::Node& document) -> YAML::Node {
        const YAML::Node rootChildren = document["Root"]["Children"];
        if (!rootChildren || !rootChildren.IsSequence()) return {};
        for (const YAML::Node& rootChild : rootChildren) {
            if (!rootChild["ClassName"] || rootChild["ClassName"].as<std::string>() != "Users") {
                continue;
            }
            const YAML::Node usersChildren = rootChild["Children"];
            if (!usersChildren || !usersChildren.IsSequence()) return {};
            for (const YAML::Node& userNode : usersChildren) {
                if (!userNode["ClassName"] || userNode["ClassName"].as<std::string>() != "User") {
                    continue;
                }
                const YAML::Node userChildren = userNode["Children"];
                if (!userChildren || !userChildren.IsSequence()) return {};
                for (const YAML::Node& userChild : userChildren) {
                    if (userChild["ClassName"] &&
                        userChild["ClassName"].as<std::string>() == "Camera" &&
                        userChild["Name"] &&
                        userChild["Name"].as<std::string>() == "Camera") {
                        return userChild;
                    }
                }
            }
        }
        return {};
    };

    const Vector3 savedCameraPosition(12.0f, -3.0f, 48.0f);
    const Vector3 internalFreeCameraPosition(91.0f, 17.0f, -64.0f);
    const auto yamlOmitsInternalFreeCamera = [&](const std::string& yaml,
                                                 const std::string& label) {
        try {
            const YAML::Node document = YAML::Load(yaml);
            const bool omittedName = !yamlContainsInstanceName(document, "FreeCamera");
            const YAML::Node cameraNode = findUserCameraNode(document);
            const YAML::Node position = cameraNode["Properties"]["Position"];
            const bool cameraSaved = position && position.IsSequence() &&
                position.size() == 3 &&
                position[0].as<float>() == savedCameraPosition.x &&
                position[1].as<float>() == savedCameraPosition.y &&
                position[2].as<float>() == savedCameraPosition.z;
            const bool leakedFreePose = yamlContainsPosition(
                document, internalFreeCameraPosition);
            expect(omittedName, (label + " omits a FreeCamera instance").c_str());
            expect(cameraSaved, (label + " keeps User.Camera CFrame").c_str());
            expect(!leakedFreePose, (label + " omits the internal FreeCamera pose").c_str());
        } catch (const std::exception& error) {
            const std::string message = label + " YAML parses: " + error.what();
            expect(false, message.c_str());
        }
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "Workspace";
    system->addChild(workspace);
    auto users = std::make_shared<Users>();
    system->addChild(users);
    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    users->addChild(user);
    user->initializeInventory();
    user->getCamera()->WorkspacePath = "Workspace";
    user->getCamera()->markWorkspaceReferenceAssigned();
    user->getCamera()->setCFrame(CFrame(savedCameraPosition));
    user->getFreeCamera()->setCFrame(CFrame(internalFreeCameraPosition));

    expect(user->getFreeCamera() != nullptr, "runtime FreeCamera exists");
    expect(user->getFreeCamera()->Parent.expired(),
           "runtime FreeCamera is not a scene child");
    expect(user->getChild("FreeCamera") == nullptr,
           "User children do not include FreeCamera");
    expect(user->getChild("Camera") == user->getCamera().get(),
           "User.Camera remains the serialized scene Camera");

    const auto serialized = SceneLoader::serializeSceneResult(system.get());
    expect(static_cast<bool>(serialized), "scene serialization succeeds");
    if (serialized) yamlOmitsInternalFreeCamera(serialized.yaml, "scene serialization");

    const auto tempRoot = std::filesystem::temp_directory_path() /
        ("recubin_free_camera_serialization_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(tempRoot, ec);
    expect(!ec, "temporary serialization directory is created");

    const auto savePath = tempRoot / "scene.rcbn";
    expect(SceneLoader::saveSceneResult(system.get(), savePath.string()),
           "scene save succeeds");
    yamlOmitsInternalFreeCamera(FileLoader::readText(savePath.string()), "scene save");

    const auto snapshotPath = tempRoot / "_snapshot.rcbn";
    expect(SceneLoader::saveSceneResult(system.get(), snapshotPath.string()),
           "Play snapshot save succeeds");
    yamlOmitsInternalFreeCamera(FileLoader::readText(snapshotPath.string()), "Play snapshot");

    AutosaveManager::Config autosaveConfig;
    autosaveConfig.recoveryDebounce = std::chrono::milliseconds(0);
    autosaveConfig.snapshotInterval = std::chrono::seconds(0);
    autosaveConfig.retryBackoff = std::chrono::seconds(0);
    autosaveConfig.snapshotCount = 1;
    std::filesystem::create_directories(tempRoot / "autosave-root", ec);
    expect(!ec, "autosave storage directory is created");
    AutosaveManager autosave(tempRoot / "autosave-root", autosaveConfig);
    expect(autosave.beginSession(system.get(), tempRoot / "Main.rcbn"),
           "autosave session starts");
    autosave.markSceneChanged();
    const auto autosaveNow = std::chrono::steady_clock::now() + std::chrono::milliseconds(1);
    expect(autosave.update(autosaveNow), "autosave writes recovery and snapshot");
    const auto recoveryPath = autosave.autosaveDirectory() / "recovery.rcbn";
    const auto autosaveSnapshotPath = autosave.autosaveDirectory() / "snapshot_0.rcbn";
    expect(std::filesystem::exists(recoveryPath), "autosave recovery file exists");
    expect(std::filesystem::exists(autosaveSnapshotPath), "autosave snapshot file exists");
    if (std::filesystem::exists(recoveryPath)) {
        yamlOmitsInternalFreeCamera(FileLoader::readText(recoveryPath.string()),
                                    "autosave recovery");
    }
    if (std::filesystem::exists(autosaveSnapshotPath)) {
        yamlOmitsInternalFreeCamera(FileLoader::readText(autosaveSnapshotPath.string()),
                                    "autosave snapshot");
    }
    autosave.endSessionNormally();

    const auto yamlChildPath = tempRoot / "yaml-freecamera-child.rcbn";
    {
        std::ofstream yamlChildOut(yamlChildPath, std::ios::binary);
        yamlChildOut <<
            "recubin:\n"
            "  type: scene\n"
            "  version: 0\n"
            "Root:\n"
            "  ClassName: System\n"
            "  Name: System\n"
            "  Children:\n"
            "    - ClassName: Users\n"
            "      Name: Users\n"
            "      Children:\n"
            "        - ClassName: User\n"
            "          Name: User\n"
            "          Children:\n"
            "            - ClassName: Camera\n"
            "              Name: Camera\n"
            "              Properties:\n"
            "                Position: [1, 2, 3]\n"
            "                Rotation: [0, 0, 0, 1]\n"
            "                Workspace: Workspace\n"
            "            - ClassName: Camera\n"
            "              Name: FreeCamera\n"
            "              Properties:\n"
            "                Position: [77, 66, 55]\n"
            "                Rotation: [0, 0, 0, 1]\n"
            "                Workspace: Workspace\n"
            "    - ClassName: Workspace\n"
            "      Name: Workspace\n";
    }

    auto liveSystem = std::make_shared<System>();
    auto liveUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto liveFreeCamera = liveUser->getFreeCamera();
    liveFreeCamera->setCFrame(CFrame(Vector3(-8.0f, 4.0f, 2.0f)));
    auto stagedYamlChild = SceneRuntime::stageSceneLoad(
        yamlChildPath.string(), liveSystem, liveUser);
    expect(static_cast<bool>(stagedYamlChild), "YAML FreeCamera child scene stages");
    if (stagedYamlChild) {
        LuauEngine engine;
        const auto boundYamlChild = SceneRuntime::commitAndBind(
            std::move(stagedYamlChild), liveSystem, liveUser, engine);
        expect(static_cast<bool>(boundYamlChild.workspace),
               "YAML FreeCamera child scene binds");
        expect(liveUser->getFreeCamera() == liveFreeCamera,
               "YAML FreeCamera child does not replace the runtime FreeCamera");
        expect(liveUser->getFreeCamera() && liveUser->getFreeCamera()->Parent.expired(),
               "runtime FreeCamera stays unparented after loading a YAML FreeCamera child");
        expect(liveUser->getFreeCamera().get() != liveUser->getChild("FreeCamera"),
               "YAML FreeCamera child is not adopted as the internal camera");
        expect(liveUser->getCamera() &&
                   liveUser->getCamera()->getPosition() == Vector3(1.0f, 2.0f, 3.0f),
               "YAML User.Camera loads as the scene Camera");
        expect(liveUser->getFreeCamera() &&
                   liveUser->getFreeCamera()->getPosition() != Vector3(77.0f, 66.0f, 55.0f),
               "internal FreeCamera does not take the YAML FreeCamera child pose");
        if (Instance* yamlFreeCameraChild = liveUser->getChild("FreeCamera")) {
            expect(yamlFreeCameraChild != liveUser->getFreeCamera().get(),
                   "loaded YAML FreeCamera child stays a separate scene object");
        }
    }

    std::filesystem::remove_all(tempRoot, ec);

    std::cout << "[FreeCameraSerialization] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}

int runStudioEditorCameraRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[StudioEditorCamera] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };
    auto findCameraProperty = [](const char* name) -> const PropertyDesc* {
        for (const PropertyDesc* desc : PropertyRegistry::collectSchema("Camera")) {
            if (desc && desc->name == name) {
                return desc;
            }
        }
        return nullptr;
    };
    auto writeCameraSpeed = [&](Camera* camera, const char* name, float value) {
        const PropertyDesc* desc = findCameraProperty(name);
        if (!camera || !desc || !desc->set) {
            expect(false, "Camera speed property is writable");
            return;
        }
        PropertyRegistry::writeValue(camera, *desc, PropValue(value));
    };
    auto samePose = [](const Camera& left, const Camera& right) {
        return left.getPosition() == right.getPosition() &&
               (left.getRotation().getForward() - right.getRotation().getForward())
                       .lengthSquared() < 0.0001f;
    };

    auto user = std::make_shared<User>(std::make_unique<NullInputBackend>());
    expect(user->copySceneCameraSpeedsEnabled(),
           "speed copy toggle defaults to on");

    const CFrame scenePose(Vector3(12.0f, 34.0f, 56.0f), Quaternion());
    const CFrame editorPose(Vector3(-20.0f, 18.0f, -68.0f), Quaternion());
    const CFrame characterPose(Vector3(-13.0f, -3.5f, 966.0f),
                               Quaternion::fromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), 35.0f));
    user->getCamera()->setCFrame(scenePose);
    user->getFreeCamera()->setCFrame(editorPose);
    user->setControlMode(User::ControlMode::Free);
    expect(user->getFreeCamera() && user->getCamera() &&
               samePose(*user->getFreeCamera(), *user->getCamera()),
           "releasing the character camera starts Free from that character camera CFrame");
    expect(user->getFreeCamera()->getCFrame().Position != editorPose.Position,
           "releasing the character camera does not keep the last free-camera pose");
    expect(user->getCamera()->getCFrame().Position == scenePose.Position,
           "releasing the character camera leaves User.Camera CFrame unchanged");

    user->getCamera()->setCFrame(characterPose);
    user->getFreeCamera()->setCFrame(editorPose);
    user->getCamera()->mouseRotationSpeed = 0.75f;
    user->getFreeCamera()->mouseRotationSpeed = 0.05f;
    user->setControlMode(User::ControlMode::Character);
    expect(user->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "Free to Character keeps the internal FreeCamera CFrame");
    expect(user->getCamera()->getCFrame().Position == characterPose.Position,
           "Free to Character does not copy FreeCamera CFrame onto User.Camera");
    expect(std::abs(user->getCamera()->mouseRotationSpeed - 0.75f) < 0.0001f,
           "Free to Character does not overwrite User.Camera mouse rotation speed");
    user->setControlMode(User::ControlMode::Free);
    expect(user->getFreeCamera() && user->getCamera() &&
               samePose(*user->getFreeCamera(), *user->getCamera()),
           "returning to Free starts from the character camera CFrame");
    expect(user->getFreeCamera()->getCFrame().Position != editorPose.Position,
           "returning to Free does not keep the previous free-camera CFrame");
    expect(user->getCamera()->getCFrame().Position == characterPose.Position,
           "returning to Free leaves User.Camera CFrame unchanged");

    user->getFreeCamera()->setCFrame(editorPose);
    user->getCamera()->setCFrame(characterPose);
    user->setControlMode(User::ControlMode::Program);
    user->setControlMode(User::ControlMode::Free);
    expect(user->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "Program to Free keeps the internal FreeCamera CFrame");
    expect(user->getCamera()->getCFrame().Position == characterPose.Position,
           "Program to Free leaves User.Camera CFrame unchanged");

    Camera movedViewCamera;
    const CFrame movedPose(Vector3(7.0f, 8.0f, 9.0f), Quaternion());
    movedViewCamera.setCFrame(movedPose);
    user->setFreeCameraFrom(movedViewCamera);
    expect(user->getFreeCamera()->getCFrame().Position == movedPose.Position,
           "explicit move-view still copies the chosen Camera CFrame");
    expect(user->getCamera()->getCFrame().Position == Vector3(-13.0f, -3.5f, 966.0f),
           "explicit move-view does not change User.Camera CFrame");

    user->getFreeCamera()->setCFrame(editorPose);
    user->getCamera()->rotationSpeed = 1.25f;
    user->getCamera()->mouseRotationSpeed = 0.40f;
    user->getCamera()->zoomSpeed = 0.20f;
    user->getCamera()->mouseZoomSpeed = 2.0f;
    user->getFreeCamera()->rotationSpeed = 0.10f;
    user->getFreeCamera()->mouseRotationSpeed = 0.05f;
    user->getFreeCamera()->zoomSpeed = 0.01f;
    user->getFreeCamera()->mouseZoomSpeed = 0.20f;
    user->setCopySceneCameraSpeedsEnabled(true);
    writeCameraSpeed(user->getCamera().get(), "RotationSpeed", 2.5f);
    writeCameraSpeed(user->getCamera().get(), "MouseRotationSpeed", 0.55f);
    writeCameraSpeed(user->getCamera().get(), "ZoomSpeed", 0.35f);
    writeCameraSpeed(user->getCamera().get(), "MouseZoomSpeed", 3.5f);
    expect(std::abs(user->getFreeCamera()->rotationSpeed - 2.5f) < 0.0001f &&
               std::abs(user->getFreeCamera()->mouseRotationSpeed - 0.55f) < 0.0001f &&
               std::abs(user->getFreeCamera()->zoomSpeed - 0.35f) < 0.0001f &&
               std::abs(user->getFreeCamera()->mouseZoomSpeed - 3.5f) < 0.0001f,
           "speed copy on copies RotationSpeed MouseRotationSpeed ZoomSpeed and MouseZoomSpeed");
    expect(user->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "speed copy on does not copy User.Camera CFrame");

    user->getCamera()->setCFrame(scenePose);
    expect(user->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "changing User.Camera CFrame does not move FreeCamera");

    user->setCopySceneCameraSpeedsEnabled(false);
    user->getFreeCamera()->rotationSpeed = 0.11f;
    user->getFreeCamera()->mouseRotationSpeed = 0.06f;
    user->getFreeCamera()->zoomSpeed = 0.02f;
    user->getFreeCamera()->mouseZoomSpeed = 0.21f;
    writeCameraSpeed(user->getCamera().get(), "RotationSpeed", 3.0f);
    writeCameraSpeed(user->getCamera().get(), "MouseRotationSpeed", 0.70f);
    writeCameraSpeed(user->getCamera().get(), "ZoomSpeed", 0.45f);
    writeCameraSpeed(user->getCamera().get(), "MouseZoomSpeed", 4.0f);
    expect(std::abs(user->getFreeCamera()->rotationSpeed - 0.11f) < 0.0001f &&
               std::abs(user->getFreeCamera()->mouseRotationSpeed - 0.06f) < 0.0001f &&
               std::abs(user->getFreeCamera()->zoomSpeed - 0.02f) < 0.0001f &&
               std::abs(user->getFreeCamera()->mouseZoomSpeed - 0.21f) < 0.0001f,
           "speed copy off keeps FreeCamera speeds when User.Camera speeds change");
    user->getCamera()->setCFrame(CFrame(Vector3(1.0f, 2.0f, 3.0f), Quaternion()));
    expect(user->getFreeCamera()->getCFrame().Position == editorPose.Position,
           "speed copy off still does not copy User.Camera CFrame");

    const float previousSpeed = user->speed;
    user->speed = 0.80f;
    user->setCopySceneCameraSpeedsEnabled(true);
    expect(std::abs(user->speed - 0.80f) < 0.0001f,
           "speed copy toggle does not change User.Speed");
    user->speed = previousSpeed;

    const auto suffix = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const auto scenePath = std::filesystem::temp_directory_path() /
        ("recubin_studio_editor_camera_" + suffix + ".yaml");
    {
        std::ofstream out(scenePath, std::ios::binary | std::ios::trunc);
        out <<
            "Root:\n"
            "  ClassName: System\n"
            "  Children:\n"
            "    - ClassName: Users\n"
            "      Name: Users\n"
            "      Children:\n"
            "        - ClassName: User\n"
            "          Name: User\n"
            "          Children:\n"
            "            - ClassName: Camera\n"
            "              Name: Camera\n"
            "              Properties:\n"
            "                Position: [12, 34, 56]\n"
            "                Rotation: [0, 0, 0, 1]\n"
            "                Workspace: Workspace\n"
            "    - ClassName: Workspace\n"
            "      Name: Workspace\n";
        expect(static_cast<bool>(out), "Studio bind scene fixture is written");
    }

    auto studioSystem = std::make_shared<System>();
    auto studioUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    studioUser->getFreeCamera()->setCFrame(editorPose);
    studioUser->getFreeCamera()->WorkspacePath = "Workspace";
    studioUser->getFreeCamera()->markWorkspaceReferenceAssigned();
    auto stagedStudio = SceneRuntime::stageSceneLoad(
        scenePath.string(), studioSystem, studioUser);
    expect(static_cast<bool>(stagedStudio), "Studio-style scene stages");
    if (stagedStudio) {
        LuauEngine engine;
        const auto boundStudio = SceneRuntime::commitAndBind(
            std::move(stagedStudio), studioSystem, studioUser, engine, false);
        expect(boundStudio.loadStatus == SceneLoader::LoadStatus::Success &&
                   boundStudio.workspace && studioUser->getCamera() &&
                   studioUser->getFreeCamera(),
               "Studio-style bind loads the scene");
        expect(studioUser->getCamera() &&
                   studioUser->getCamera()->getPosition() == Vector3(12.0f, 34.0f, 56.0f),
               "Studio-style bind still loads User.Camera CFrame");
        expect(studioUser->getFreeCamera() &&
                   studioUser->getFreeCamera()->getCFrame().Position == editorPose.Position,
               "Studio-style bind does not copy User.Camera CFrame onto FreeCamera");
        expect(studioUser->getCamera() && studioUser->getFreeCamera() &&
                   !samePose(*studioUser->getFreeCamera(), *studioUser->getCamera()),
               "Studio edit restore does not use the Engine User.Camera copy");
    }

    auto engineSystem = std::make_shared<System>();
    auto engineUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    engineUser->getFreeCamera()->setCFrame(editorPose);
    auto stagedEngine = SceneRuntime::stageSceneLoad(
        scenePath.string(), engineSystem, engineUser);
    expect(static_cast<bool>(stagedEngine), "Engine-style scene stages");
    if (stagedEngine) {
        LuauEngine engine;
        const auto boundEngine = SceneRuntime::commitAndBind(
            std::move(stagedEngine), engineSystem, engineUser, engine, true);
        expect(boundEngine.loadStatus == SceneLoader::LoadStatus::Success &&
                   engineUser->getCamera() && engineUser->getFreeCamera(),
               "Engine-style bind loads the scene");
        expect(engineUser->getFreeCamera() && engineUser->getCamera() &&
                   samePose(*engineUser->getFreeCamera(), *engineUser->getCamera()),
               "Engine bind still initializes FreeCamera from User.Camera including CFrame");
        expect(engineUser->getFreeCamera() &&
                   engineUser->getFreeCamera()->WorkspacePath == "Workspace",
               "Engine bind copies User.Camera Workspace onto FreeCamera");
    }

    auto inheritUser = std::make_shared<User>(std::make_unique<NullInputBackend>());
    auto inheritSystem = std::make_shared<System>();
    auto inheritWorkspace = std::make_shared<Workspace>();
    inheritWorkspace->Name = "Workspace";
    inheritSystem->addChild(inheritWorkspace);
    auto inheritUsers = std::make_shared<Users>();
    inheritSystem->addChild(inheritUsers);
    inheritUsers->addChild(inheritUser);
    inheritUser->initializeInventory();
    inheritUser->setControlMode(User::ControlMode::Free);
    inheritUser->getCamera()->WorkspacePath = "Workspace";
    inheritUser->getCamera()->markWorkspaceReferenceAssigned();
    inheritUser->getCamera()->setRuntimeWorkspace(inheritWorkspace.get());
    inheritUser->getFreeCamera()->WorkspacePath.clear();
    inheritUser->getFreeCamera()->clearRuntimeWorkspace();
    inheritUser->recoverFreeCameraWorkspace();
    expect(inheritUser->getFreeCamera()->WorkspacePath == "Workspace" &&
               inheritUser->getFreeCamera()->getReferencedWorkspace() == inheritWorkspace.get(),
           "unassigned FreeCamera Workspace can inherit from User.Camera once");
    inheritUser->getFreeCamera()->WorkspacePath.clear();
    inheritUser->getFreeCamera()->markWorkspaceReferenceAssigned();
    inheritUser->getFreeCamera()->clearRuntimeWorkspace();
    inheritUser->recoverFreeCameraWorkspace();
    expect(inheritUser->getFreeCamera()->WorkspacePath.empty() &&
               !inheritUser->getFreeCamera()->getReferencedWorkspace(),
           "cleared FreeCamera Workspace is not refilled from User.Camera");

    std::error_code removeError;
    std::filesystem::remove(scenePath, removeError);

    std::cout << "[StudioEditorCamera] failures=" << failures
              << " result=" << (failures == 0 ? "PASS" : "FAIL") << '\n';
    return failures == 0 ? 0 : 1;
}
