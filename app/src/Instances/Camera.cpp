#include "Instances/Camera.hpp"
#include "Instances/Workspace.hpp"
#include "Core/PropertyRegistry.hpp"
#include "Core/SystemState.hpp"
#include "Core/User.hpp"
#include "Util/Logger.hpp"
#include <cmath>

namespace {
const bool s_cameraRegistered = [] {
    using namespace PropertyRegistry;
    PropertyDesc workspaceRef =
        instanceRefField<&Camera::WorkspacePath>("Workspace", "Workspace");
    workspaceRef.set = [](Instance* obj, const PropValue& value) {
        static_cast<Camera*>(obj)->setWorkspaceReference(std::get<std::string>(value));
    };
    auto speedField = [](PropertyDesc desc) {
        const auto originalSet = desc.set;
        desc.set = [originalSet](Instance* obj, const PropValue& value) {
            if (!originalSet) {
                RCBN_ERROR("Camera speed property setter is unset");
                return;
            }
            originalSet(obj, value);
            User* user = User::getInstance();
            if (!user) {
                return;
            }
            user->notifySceneCameraSpeedChanged(static_cast<Camera*>(obj));
        };
        return desc;
    };
    registerClass("Camera", "Spatial", {
        speedField(field<&Camera::rotationSpeed>("RotationSpeed", 0.0f, 10.0f, 0.01f)),
        speedField(field<&Camera::mouseRotationSpeed>("MouseRotationSpeed", 0.0f, 2.0f, 0.01f)),
        field<&Camera::cameraDistance>("CameraDistance", 1.0f, 50.0f, 0.1f),
        speedField(field<&Camera::zoomSpeed>("ZoomSpeed", 0.0f, 1.0f, 0.01f)),
        speedField(field<&Camera::mouseZoomSpeed>("MouseZoomSpeed", 0.0f, 10.0f, 0.1f)),
        field<&Camera::firstPersonThreshold>("FirstPersonThreshold", 0.0f, 50.0f, 0.1f),
        field<&Camera::minCameraDistance>("MinCameraDistance", 0.0f, 50.0f, 0.1f),
        field<&Camera::ctrlLockOffsetDistance>("CtrlLockOffsetDistance", 0.0f, 50.0f, 0.1f),
        workspaceRef
            .yamlReadWith([](Instance* obj, const YAML::Node& value) {
                auto* camera = static_cast<Camera*>(obj);
                if (!value || !value.IsScalar()) {
                    RCBN_WARN("Camera '" << camera->getFullPath()
                              << "' Workspace YAML value is not a scalar");
                    return false;
                }
                camera->WorkspacePath = value.as<std::string>();
                camera->markWorkspaceReferenceAssigned();
                camera->clearRuntimeWorkspace();
                return true;
            })
            .copyStateWith([](const Instance* src, Instance* dst) {
                if (static_cast<const Camera*>(src)->hasAssignedWorkspaceReference()) {
                    static_cast<Camera*>(dst)->markWorkspaceReferenceAssigned();
                }
            })
    });
    return true;
}();
}

Camera::Camera()
    : Spatial(Vector3(0.0f, -2.0f, 5.0f), Vector3(1.0f, 1.0f, 1.0f), "Camera") {
    WorkspacePath.clear();
}

bool Camera::IsA(std::string className) {
    return className == "Camera" || Spatial::IsA(className);
}

void Camera::setProperty(const std::string& name, const YAML::Node& value) {
    if (name == "Workspace") {
        if (!value || !value.IsScalar()) {
            RCBN_WARN("Camera '" << getFullPath() << "' Workspace value is not a scalar");
            return;
        }
        setWorkspaceReference(value.as<std::string>());
        return;
    }
    if (PropertyRegistry::loadProperty(this, "Camera", name, value)) return;
    Spatial::setProperty(name, value);
}

std::shared_ptr<Instance> Camera::clone() const {
    auto result = std::make_shared<Camera>();
    result->Name = Name;
    result->setCFrame(getCFrame());
    result->Size = Size;
    result->rotationSpeed = rotationSpeed;
    result->mouseRotationSpeed = mouseRotationSpeed;
    result->cameraDistance = cameraDistance;
    result->zoomSpeed = zoomSpeed;
    result->mouseZoomSpeed = mouseZoomSpeed;
    result->firstPersonThreshold = firstPersonThreshold;
    result->minCameraDistance = minCameraDistance;
    result->ctrlLockOffsetDistance = ctrlLockOffsetDistance;
    result->WorkspacePath = WorkspacePath;
    if (m_workspaceReferenceAssigned) result->markWorkspaceReferenceAssigned();
    return result;
}

CFrame Camera::getWorldCFrame() const {
    return getCFrame();
}

void Camera::setCFrame(const CFrame& value) {
    // Spatial::setCFrame only changes this node's local frame. Since the
    // world frame is intentionally parent-independent, that is the desired
    // operation for Camera as well.
    Spatial::commitCFrame(value, SpatialUpdateOrigin::Script);
}

namespace {
bool workspaceMatchesPath(Workspace& workspace, const std::string& path) {
    if (path.empty()) return false;
    if (workspace.Name == path) return true;
    if (!workspace.Parent.lock()) return false;
    return workspace.getWorkspaceRelativePath() == path;
}

Instance* cameraResolveRoot(const Camera& camera) {
    Instance* root = const_cast<Camera*>(&camera);
    while (auto parent = root->Parent.lock()) root = parent.get();
    if (root != &camera) return root;
    User* user = User::getInstance();
    if (!user || user->getFreeCamera().get() != &camera) return root;
    root = user;
    while (auto parent = root->Parent.lock()) root = parent.get();
    return root;
}
}

Workspace* Camera::getReferencedWorkspace() const {
    if (WorkspacePath.empty()) return nullptr;
    if (auto runtime = m_runtimeWorkspace.lock()) {
        if (workspaceMatchesPath(*runtime, WorkspacePath)) return runtime.get();
    }
    Instance* root = cameraResolveRoot(*this);
    Instance* found = root->getChildByPath(WorkspacePath);
    if (!found || !found->IsA("Workspace")) {
        return nullptr;
    }
    return static_cast<Workspace*>(found);
}

bool Camera::isWorkspaceReferenceLocked() const {
    if (!SystemState::get().isPlaying) return false;
    auto parent = Parent.lock();
    if (!parent) return false;
    auto* user = dynamic_cast<User*>(parent.get());
    if (!user) return false;
    if (user->getCamera().get() != this) return false;
    return user->getControlMode() == User::ControlMode::Character;
}

bool Camera::setWorkspaceReference(const std::string& path) {
    if (isWorkspaceReferenceLocked()) {
        RCBN_WARN("Camera '" << getFullPath()
                  << "' Workspace is owned by Character mode follow; write rejected: " << path);
        return false;
    }
    const std::string previousPath = WorkspacePath;
    WorkspacePath = path;
    markWorkspaceReferenceAssigned();
    clearRuntimeWorkspace();
    auto parent = Parent.lock();
    if (!parent) return true;
    auto* user = dynamic_cast<User*>(parent.get());
    if (!user) return true;
    if (user->getCamera().get() != this) return true;
    user->followCameraWorkspaceReference(previousPath);
    return true;
}

void Camera::applyEngineWorkspaceReference(Workspace& workspace) {
    const std::string previousPath = WorkspacePath;
    WorkspacePath = workspace.Name;
    markWorkspaceReferenceAssigned();
    try {
        m_runtimeWorkspace = std::static_pointer_cast<Workspace>(workspace.shared_from_this());
    } catch (const std::bad_weak_ptr&) {
        RCBN_WARN("Camera '" << getFullPath()
                  << "' cannot retain Character Workspace '" << workspace.Name
                  << "' without ownership");
        m_runtimeWorkspace.reset();
    }
    auto parent = Parent.lock();
    if (!parent) return;
    auto* user = dynamic_cast<User*>(parent.get());
    if (!user) return;
    if (user->getCamera().get() != this) return;
    user->followCameraWorkspaceReference(previousPath);
}

void Camera::clearRuntimeWorkspace() {
    m_runtimeWorkspace.reset();
}

void Camera::markWorkspaceReferenceAssigned() {
    m_workspaceReferenceAssigned = true;
}

bool Camera::hasAssignedWorkspaceReference() const {
    return m_workspaceReferenceAssigned;
}

void Camera::setRuntimeWorkspace(Workspace* workspace) {
    if (!workspace) {
        setWorkspaceReference("");
        return;
    }
    try {
        m_runtimeWorkspace = std::static_pointer_cast<Workspace>(workspace->shared_from_this());
        m_workspaceReferenceAssigned = true;
    } catch (const std::bad_weak_ptr&) {
        RCBN_WARN("Camera '" << getFullPath() << "' cannot retain runtime Workspace without ownership");
        m_runtimeWorkspace.reset();
    }
}
