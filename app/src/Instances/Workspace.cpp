#include <Instances/Workspace.hpp>
#include <Instances/BaseCube.hpp>
#include <Instances/Model.hpp>
#include <Instances/Humanoid.hpp>
#include <Instances/Skybox.hpp>
#include <Instances/Force.hpp>
#include <Instances/Attachment.hpp>
#include <Core/BaseCubeBvh.hpp>
#include <Instances/SurfaceMark.hpp>
#include <Instances/LightSource.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/ScreenGuiObject.hpp>
#include <Instances/WorldGuiObject.hpp>
#include <Instances/SurfaceGui.hpp>
#include <Instances/PostEffect.hpp>
#include <Instances/Highlight.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/CelestialBody.hpp>
#include <Instances/Weather.hpp>
#include <Core/Terrain.hpp>
#include <Core/Physics.hpp>
#include <Core/PropertyRegistry.hpp>
#include <Util/Logger.hpp>
#include <algorithm>

static const bool s_workspaceRegistered = []{
    using namespace PropertyRegistry;
    registerClass("Workspace", {
        method_prop<&Workspace::getGravity, &Workspace::setGravity>("Gravity"),
        field<&Workspace::Wind>("Wind"),
        method_prop<&Workspace::getPhysicsEnabled, &Workspace::setPhysicsEnabled>("PhysicsEnabled"),
        field<&Workspace::PhysicsSubsteps>("PhysicsSubsteps",
            static_cast<float>(Workspace::MIN_PHYSICS_SUBSTEPS),
            static_cast<float>(Workspace::MAX_PHYSICS_SUBSTEPS), 1.0f),
    });
    return true;
}();

void Workspace::registerScript(const std::shared_ptr<Instance>& s) {
    scripts.push_back(s);
}

void Workspace::unregisterScript(const std::shared_ptr<Instance>& s) {
    scripts.erase(std::remove(scripts.begin(), scripts.end(), s), scripts.end());
}

void Workspace::registerCube(const std::shared_ptr<Instance>& c) {
    if (m_pendingInstanceSet.size() != pendingInstances.size()) {
        m_pendingInstanceSet.clear();  // 外部でvectorを操作された(backendのclearなど)
        for (const auto& value : pendingInstances) m_pendingInstanceSet.insert(value.get());
    }
    if (m_pendingInstanceSet.insert(c.get()).second) pendingInstances.push_back(c);
}

void Workspace::unregisterCube(const Instance* c) {
    m_actorRetries.erase(c);
    if (m_pendingInstanceSet.size() != pendingInstances.size()) {
        m_pendingInstanceSet.clear();
        for (const auto& value : pendingInstances) m_pendingInstanceSet.insert(value.get());
    }
    if (m_pendingInstanceSet.erase(c) == 0) return;  // 未登録なら走査しない
    pendingInstances.erase(
        std::remove_if(pendingInstances.begin(), pendingInstances.end(),
            [c](const std::shared_ptr<Instance>& value) {
                return !value || value.get() == c;
            }),
        pendingInstances.end());
}

void Workspace::registerConstraint(const std::shared_ptr<Instance>& c) {
    if (std::find(pendingConstraints.begin(), pendingConstraints.end(), c) == pendingConstraints.end()) {
        pendingConstraints.push_back(c);
    }
}

void Workspace::unregisterConstraint(const Instance* c) {
    pendingConstraints.erase(
        std::remove_if(pendingConstraints.begin(), pendingConstraints.end(),
            [c](const std::shared_ptr<Instance>& value) {
                return !value || value.get() == c;
            }),
        pendingConstraints.end());
}

Workspace::Workspace() : Instance("Workspace") {}

BaseCubeBvh& Workspace::getPickBvh() {
    if (!m_pickBvh) m_pickBvh = std::make_unique<BaseCubeBvh>();
    return *m_pickBvh;
}

void Workspace::registerRenderSubtree(Instance* root) {
    if (!root || root == this) return;

    ++m_treeRevision;
    m_renderInstances.push_back(root);
    if (root->IsA("PhysicsConstraint")) m_renderConstraints.push_back(root);
    if (root->IsA("Model")) m_renderModels.push_back(static_cast<Model*>(root));
    if (root->IsA("Humanoid")) m_renderHumanoids.push_back(static_cast<Humanoid*>(root));
    if (root->IsA("Skybox")) m_renderSkyboxes.push_back(static_cast<Skybox*>(root));
    if (root->IsA("Force")) m_renderForces.push_back(static_cast<Force*>(root));
    if (root->IsA("Attachment")) m_renderAttachments.push_back(static_cast<Attachment*>(root));
    if (root->IsA("BaseCube")) m_renderBaseCubes.push_back(static_cast<BaseCube*>(root));
    if (root->IsA("SurfaceMark")) m_renderSurfaceMarks.push_back(static_cast<SurfaceMark*>(root));
    if (root->IsA("LightSource")) m_renderLights.push_back(static_cast<LightSource*>(root));
    if (root->IsA("ParticleEmitter")) m_renderParticleEmitters.push_back(static_cast<ParticleEmitter*>(root));
    if (root->IsA("ScreenGuiObject")) m_renderScreenGuiObjects.push_back(static_cast<ScreenGuiObject*>(root));
    if (root->IsA("WorldGuiObject")) m_renderWorldGuiObjects.push_back(static_cast<WorldGuiObject*>(root));
    if (root->IsA("SurfaceGui")) m_renderSurfaceGuis.push_back(static_cast<SurfaceGui*>(root));
    if (root->IsA("PostEffect")) m_renderPostEffects.push_back(static_cast<PostEffect*>(root));
    if (root->IsA("Highlight")) m_renderHighlights.push_back(static_cast<Highlight*>(root));
    if (root->IsA("Lighting")) m_renderLightings.push_back(static_cast<Lighting*>(root));
    if (root->IsA("CelestialBody")) m_renderCelestialBodies.push_back(static_cast<CelestialBody*>(root));
    if (root->IsA("Weather")) m_renderWeathers.push_back(static_cast<Weather*>(root));
    if (root->IsA("Terrain")) m_renderTerrains.push_back(static_cast<Terrain*>(root));

    for (const auto& [name, child] : root->getChildren()) {
        (void)name;
        registerRenderSubtree(child.get());
    }
}

void Workspace::unregisterRenderSubtree(Instance* root) {
    if (!root || root == this) return;

    auto remove = [root](auto& values) {
        values.erase(std::remove(values.begin(), values.end(), root), values.end());
    };
    ++m_treeRevision;
    remove(m_renderInstances);
    if (root->IsA("PhysicsConstraint")) remove(m_renderConstraints);
    if (root->IsA("Model")) remove(m_renderModels);
    if (root->IsA("Humanoid")) remove(m_renderHumanoids);
    if (root->IsA("Skybox")) remove(m_renderSkyboxes);
    if (root->IsA("Force")) remove(m_renderForces);
    if (root->IsA("Attachment")) remove(m_renderAttachments);
    if (root->IsA("BaseCube")) remove(m_renderBaseCubes);
    if (root->IsA("SurfaceMark")) remove(m_renderSurfaceMarks);
    if (root->IsA("LightSource")) remove(m_renderLights);
    if (root->IsA("ParticleEmitter")) remove(m_renderParticleEmitters);
    if (root->IsA("ScreenGuiObject")) remove(m_renderScreenGuiObjects);
    if (root->IsA("WorldGuiObject")) remove(m_renderWorldGuiObjects);
    if (root->IsA("SurfaceGui")) remove(m_renderSurfaceGuis);
    if (root->IsA("PostEffect")) remove(m_renderPostEffects);
    if (root->IsA("Highlight")) remove(m_renderHighlights);
    if (root->IsA("Lighting")) remove(m_renderLightings);
    if (root->IsA("CelestialBody")) remove(m_renderCelestialBodies);
    if (root->IsA("Weather")) remove(m_renderWeathers);
    if (root->IsA("Terrain")) remove(m_renderTerrains);

    for (const auto& [name, child] : root->getChildren()) {
        (void)name;
        unregisterRenderSubtree(child.get());
    }
}

void Workspace::setGravity(const Vector3& value) {
    Gravity = value;
    if (physicsEngine) physicsEngine->setGravity(value);
}

Workspace::~Workspace() {
    m_renderInstances.clear();
    m_renderConstraints.clear();
    m_renderModels.clear();
    m_renderHumanoids.clear();
    m_renderSkyboxes.clear();
    m_renderForces.clear();
    m_renderAttachments.clear();
    m_renderBaseCubes.clear();
    m_renderSurfaceMarks.clear();
    m_renderLights.clear();
    m_renderParticleEmitters.clear();
    m_renderScreenGuiObjects.clear();
    m_renderWorldGuiObjects.clear();
    m_renderSurfaceGuis.clear();
    m_renderPostEffects.clear();
    m_renderHighlights.clear();
    m_renderLightings.clear();
    m_renderCelestialBodies.clear();
    m_renderWeathers.clear();
    m_renderTerrains.clear();
    for (auto& [name, child] : children) {
        child->Parent = {};
        child->onAncestorChanged();
    }
    this->children.clear();
}

std::shared_ptr<Instance> Workspace::clone() const {
    auto copy = std::make_shared<Workspace>();
    copy->Name = Name;
    PropertyRegistry::cloneFields(this, copy.get(), "Workspace");
    for (const auto& [name, child] : children) {
        if (child) copy->addChild(child->clone());
    }
    return copy;
}

std::string Workspace::getClassName() {
    return "Workspace";
}

bool Workspace::IsA(std::string className) {
    if (className == "Workspace") {
        return true;
    }
    return Instance::IsA(className);
}

void Workspace::setProperty(const std::string& name, const YAML::Node& value) {
    if (PropertyRegistry::loadProperty(this, "Workspace", name, value)) return;
    Instance::setProperty(name, value);
}

void Workspace::initPhysics() {
    if (m_ownedPhysics) return; // 既に初期化済み
    m_ownedPhysics = std::make_unique<Physics>();
    m_ownedPhysics->init();
    physicsEngine = m_ownedPhysics.get();
    if (!m_ownedPhysics->isAvailable())
        RCBN_ERROR("Workspace physics backend is unavailable");
}
