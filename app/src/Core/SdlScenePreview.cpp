#include <Core/SdlScenePreview.hpp>
#include <Core/SelfCheck.hpp>
#include <Core/SdlHighlight.hpp>
#include <Core/RenderRibbons.hpp>

#include <Core/SceneRuntime.hpp>
#include <Core/CubeFaceVisuals.hpp>
#include <Core/SdlBasicRenderer.hpp>
#include <Core/SdlCelestialDraw.hpp>
#include <Core/PrimitiveMeshData.hpp>
#include <Core/RgbaImage.hpp>
#include <Core/MeshDecalAtlas.hpp>
#include <Core/SdlMeshDecalData.hpp>
#include <Core/SdlMaterialLighting.hpp>
#include <Core/SdlSurfaceMarkDraw.hpp>
#include <Core/SdlPostEffects.hpp>
#include <Core/TerrainStreamer.hpp>
#ifdef RECUBIN_SDL_GPU_STUDIO
#include <Core/SdlPreviewImGui.hpp>
#endif
#include <Instances/BaseCube.hpp>
#include <Instances/Canvas.hpp>
#include <Instances/Cube.hpp>
#include <Instances/Decal.hpp>
#include <Instances/Cylinder.hpp>
#include <Instances/Sphere.hpp>
#include <Instances/Skybox.hpp>
#include <Instances/TriangularPrism.hpp>
#include <Instances/Wedge.hpp>
#include <Util/Color4.hpp>
#include <Instances/MeshCube.hpp>
#include <Instances/Lighting.hpp>
#include <Instances/MaterialInstance.hpp>
#include <Instances/Sun.hpp>
#include <Instances/Moon.hpp>
#include <Instances/LiquidCube.hpp>
#include <Instances/SurfaceMark.hpp>
#include <Core/ShadowCascades.hpp>
#include <Instances/Weather.hpp>
#include <Instances/ParticleEmitter.hpp>
#include <Instances/SpotLight.hpp>
#include <Instances/Spatial.hpp>
#include <Instances/Workspace.hpp>
#include <Core/User.hpp>
#include <Math/Matrix4.hpp>
#include <Util/PngWriter.hpp>
#include <Util/AssetGuard.hpp>
#include <Util/AssetPath.hpp>
#include <Util/Logger.hpp>
#include <include/stb_image.h>

#include <SDL3/SDL.h>

#include <algorithm>
#include <bit>
#include <ranges>
#include <array>
#include <cmath>
#include <filesystem>
#include <functional>
#include <iostream>
#include <limits>
#include <map>
#include <numbers>
#include <memory>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {
constexpr unsigned PREVIEW_WIDTH = 1280;
constexpr unsigned PREVIEW_HEIGHT = 720;

constexpr int WEDGE_SHAPE = 4;
constexpr int SPHERE_SHAPE = 2;

struct CelestialSphere {
    SdlBasicCube draw;
    float depth = 0.0f;
};

int primitiveShape(const BaseCube& cube) {
    const int shape = cube.renderShapeIndex();
    if (shape >= 0) return shape;
    if (dynamic_cast<const Cube*>(&cube) && !dynamic_cast<const Skybox*>(&cube)) return 0;
    if (dynamic_cast<const LiquidCube*>(&cube)) return 0;
    return dynamic_cast<const Wedge*>(&cube) ? WEDGE_SHAPE : -1;
}

std::uint32_t uploadPrimitive(SdlBasicRenderer& renderer, PrimitiveMeshData mesh,
                              std::string& error) {
    constexpr auto stride = PrimitiveMeshData::FLOATS_PER_VERTEX;
    std::vector<SdlBasicVertex> vertices;
    vertices.reserve(mesh.vertices.size() / stride);
    for (std::size_t offset = 0; offset < mesh.vertices.size(); offset += stride) {
        const float* vertex = mesh.vertices.data() + offset;
        SdlBasicVertex gpuVertex;
        gpuVertex.position = {vertex[0], vertex[1], vertex[2]};
        gpuVertex.uv = {vertex[6], 1.0f - vertex[7]};
        gpuVertex.normal = {vertex[3], vertex[4], vertex[5]};
        vertices.push_back(gpuVertex);
    }

    // Legacy primitives bypass back-face culling, so some of their triangles
    // face inward. Match the authored normals in the GPU mesh.
    const auto vectorAt = [&](std::uint32_t index, std::size_t offset) {
        const auto start = index * stride + offset;
        return Vector3(mesh.vertices[start], mesh.vertices[start + 1], mesh.vertices[start + 2]);
    };
    for (std::size_t i = 0; i < mesh.indices.size(); i += 3) {
        const auto a = mesh.indices[i];
        const auto b = mesh.indices[i + 1];
        const auto c = mesh.indices[i + 2];
        const auto normal = vectorAt(a, 3) + vectorAt(b, 3) + vectorAt(c, 3);
        const auto cross = Vector3::Cross(vectorAt(b, 0) - vectorAt(a, 0),
                                          vectorAt(c, 0) - vectorAt(a, 0));
        if (Vector3::Dot(cross, normal) < 0.0f) {
            std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
        }
    }
    return renderer.uploadMesh(vertices, mesh.indices, error);
}

struct PreviewGeometry {
    Matrix4 model;
    const MeshCube* mesh;
};

Vector3 meshSectionCenter(const MeshCube& mesh, const MeshMaterialSection& section) {
    const auto indices = mesh.cpuIndices().subspan(section.firstIndex, section.indexCount);
    const auto vertices = mesh.cpuVertices();
    const auto& first = vertices[indices.front()].Position;
    Vector3 minimum = first;
    Vector3 maximum = first;
    for (const auto index : indices) {
        const auto& position = vertices[index].Position;
        minimum.x = (std::min)(minimum.x, position.x);
        minimum.y = (std::min)(minimum.y, position.y);
        minimum.z = (std::min)(minimum.z, position.z);
        maximum.x = (std::max)(maximum.x, position.x);
        maximum.y = (std::max)(maximum.y, position.y);
        maximum.z = (std::max)(maximum.z, position.z);
    }
    return (minimum + maximum) * 0.5f;
}

Vector3 transformScenePoint(const Matrix4& model, const Vector3& point) {
    return {
        model.m[0] * point.x + model.m[4] * point.y + model.m[8] * point.z + model.m[12],
        model.m[1] * point.x + model.m[5] * point.y + model.m[9] * point.z + model.m[13],
        model.m[2] * point.x + model.m[6] * point.y + model.m[10] * point.z + model.m[14],
    };
}

class TerrainGpuMeshes {
public:
    bool release(SdlBasicRenderer& renderer, std::string& error) {
        for (const auto& [key, mesh] : m_meshes) {
            if (mesh.handle && !renderer.releaseMesh(mesh.handle, error)) return false;
        }
        m_meshes.clear();
        return true;
    }

    bool sync(const TerrainStreamer& streamer, SdlBasicRenderer& renderer, std::string& error) {
        const auto& chunks = streamer.getChunks();
        for (auto it = m_meshes.begin(); it != m_meshes.end();) {
            if (chunks.contains(it->first)) {
                ++it;
                continue;
            }
            if (it->second.handle && !renderer.releaseMesh(it->second.handle, error)) {
                return false;
            }
            it = m_meshes.erase(it);
        }
        for (const auto& [key, entry] : chunks) {
            if (!entry.cpuGeometry) {
                continue;
            }
            auto& mesh = m_meshes[key];
            if (mesh.revision == entry.geometryRevision) {
                continue;
            }
            std::uint32_t replacement = 0;
            if (!entry.cpuGeometry->indices.empty()) {
                std::vector<SdlBasicVertex> vertices;
                vertices.reserve(entry.cpuGeometry->vertices.size());
                for (const auto& v : entry.cpuGeometry->vertices) {
                    vertices.push_back({{v.x, v.y, v.z}, {v.u, v.v}, {v.r, v.g, v.b, v.a}});
                }
                replacement = renderer.uploadMesh(vertices, entry.cpuGeometry->indices, error);
                if (!replacement) {
                    return false;
                }
            }
            if (mesh.handle && !renderer.releaseMesh(mesh.handle, error)) {
                return false;
            }
            mesh = {entry.geometryRevision, replacement};
        }
        return true;
    }

    void appendDraws(const Matrix4& viewProjection, const std::array<Matrix4, 3>* shadowProjections,
                     std::vector<SdlBasicCube>& draws) const {
        for (const auto& [key, mesh] : m_meshes) {
            if (mesh.handle) {
                auto& draw = draws.emplace_back();
                draw.geometry = mesh.handle;
                // Terrain faces authored for the legacy renderer have mixed winding.
                draw.doubleSided = true;
                std::copy_n(viewProjection.m, 16, draw.modelViewProjection.begin());
                if (shadowProjections) {
                    for (std::size_t i = 0; i < 3; ++i) {
                        std::copy_n((*shadowProjections)[i].m, 16,
                                    draw.shadowModelViewProjections[i].begin());
                    }
                }
            }
        }
    }

private:
    struct Mesh {
        std::uint64_t revision = 0;
        std::uint32_t handle = 0;
    };
    struct ChunkOrder {
        bool operator()(const TerrainStreamer::ChunkKey& a, const TerrainStreamer::ChunkKey& b) const {
            return std::tie(a.cx, a.cy, a.cz) < std::tie(b.cx, b.cy, b.cz);
        }
    };
    std::map<TerrainStreamer::ChunkKey, Mesh, ChunkOrder> m_meshes;
};

class PreviewTerrain {
public:
    explicit PreviewTerrain(Terrain& terrain)
        : m_terrain(terrain),
          m_streamer(nullptr, &terrain, terrain.DataPath, static_cast<uint32_t>(terrain.Seed),
                     terrain.Flat, true) {}

    float surfaceAtOrigin() const {
        return m_streamer.findSurfaceY(0, 0) * TerrainStreamer::BLOCK_STUD_SIZE;
    }
    bool update(const Vector3& center, SdlBasicRenderer& renderer, std::string& error) {
        m_streamer.update(center);
        return m_meshes.sync(m_streamer, renderer, error);
    }
    bool isSettled() const { return m_streamer.isSettled(); }
    const std::string& name() const { return m_terrain.Name; }
    void appendDraws(const Matrix4& viewProjection, const std::array<Matrix4, 3>* shadowProjections,
                     std::vector<SdlBasicCube>& draws) const {
        m_meshes.appendDraws(viewProjection, shadowProjections, draws);
    }

private:
    Terrain& m_terrain;
    TerrainStreamer m_streamer;
    TerrainGpuMeshes m_meshes;
};

std::uint32_t uploadEmbeddedTexture(SdlBasicRenderer& renderer,
                                    const MeshEmbeddedTexture& texture, std::string& error) {
    if (texture.bytes.empty() || texture.bytes.size() > std::numeric_limits<int>::max()) {
        error = "invalid embedded image size";
        return 0;
    }
    int width = 0;
    int height = 0;
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load_from_memory(texture.bytes.data(), static_cast<int>(texture.bytes.size()),
                              &width, &height, nullptr, STBI_rgb_alpha), stbi_image_free);
    if (!pixels || width <= 0 || height <= 0) {
        const char* reason = stbi_failure_reason();
        error = reason ? reason : "could not decode the embedded image";
        return 0;
    }
    const auto bytes = static_cast<std::size_t>(width) * height * 4;
    return renderer.uploadTexture(width, height, {pixels.get(), bytes}, error);
}

Matrix4 sdlClipDepth(const Matrix4& projection) {
    // Convert the engine projection's [-1, 1] clip depth to SDL GPU's [0, 1].
    Matrix4 depthRange;
    depthRange.m[10] = 0.5f;
    depthRange.m[14] = 0.5f;
    return depthRange * projection;
}

Matrix4 sdlPerspective(float fovY, float aspect, float nearPlane, float farPlane) {
    return sdlClipDepth(Matrix4::Perspective(fovY, aspect, nearPlane, farPlane));
}

const Sun* primarySun(const Workspace& workspace) {
    for (const CelestialBody* body : workspace.getRenderCelestialBodies()) {
        if (const auto* sun = dynamic_cast<const Sun*>(body)) return sun;
    }
    return nullptr;
}

void collectCelestialDraws(const Workspace& workspace, const Matrix4& cameraRelativeProjection,
                           const Vector3& cameraForward, unsigned width, unsigned height,
                           std::vector<SdlCelestialDraw>& draws) {
    constexpr float PHASED_DISC = 1.0f;
    constexpr float GLOW_AND_SPIKES = 2.0f;
    constexpr float VEIL = 3.0f;
    constexpr float RADIANS_PER_DEGREE = std::numbers::pi_v<float> / 180.0f;
    constexpr float DISC_CLEARANCE = 1.15f;
    const auto finiteOr = [](float value, float fallback) {
        return std::isfinite(value) ? value : fallback;
    };
    const auto intersectsViewport = [](const std::array<float, 4>& placement) {
        return std::abs(placement[0]) < 1.0f + placement[2] &&
               std::abs(placement[1]) < 1.0f + placement[3];
    };
    draws.clear();
    const auto& bodies = workspace.getRenderCelestialBodies();
    if (bodies.empty() || width == 0 || height == 0) return;

    const auto* sun = primarySun(workspace);
    const Vector3 moonDirection = -Sun::directionFromAngle(sun ? sun->Angle : Sun::defaultAngle());
    const auto& m = cameraRelativeProjection.m;
    const Vector3 scaledRight(m[0], m[4], m[8]);
    const Vector3 scaledUp(m[1], m[5], m[9]);
    const Vector3 depthRow(m[2], m[6], m[10]);
    const float horizontalScale = scaledRight.length();
    const float verticalScale = scaledUp.length();
    const float depthScale = Vector3::Dot(cameraForward, depthRow);
    for (const CelestialBody* body : bodies) {
        if (!body) {
            RCBN_WARN("Workspace contains an empty celestial body render entry");
            continue;
        }
        if (body->Color.a <= 0.001f) continue;
        const auto* moon = dynamic_cast<const Moon*>(body);
        const auto* sunDisc = dynamic_cast<const Sun*>(body);
        if (!moon && !sunDisc) continue;
        const Vector3 direction = moon ? moonDirection : Sun::directionFromAngle(sunDisc->Angle);
        const float facing = Vector3::Dot(direction, cameraForward);
        const float right = Vector3::Dot(direction, scaledRight);
        const float up = Vector3::Dot(direction, scaledUp);
        const float radius = body->apparentDiameter() * 0.5f;
        const float centerDepth = facing * CelestialBody::SKY_RENDER_DISTANCE;
        const float occluderDistance = centerDepth - DISC_CLEARANCE * radius;
        SdlCelestialDraw draw{};
        draw.color = {body->Color.r, body->Color.g, body->Color.b, body->Color.a};
        draw.directionAndMode = {right / horizontalScale, up / verticalScale, facing, PHASED_DISC};
        draw.projection = {1.0f / horizontalScale, 1.0f / verticalScale,
                           1.0f / static_cast<float>(width), 1.0f / static_cast<float>(height)};
        if (centerDepth > 0.0f) {
            draw.placement = {right / facing, up / facing, radius * horizontalScale / centerDepth,
                              radius * verticalScale / centerDepth};
            draw.occlusion = {draw.placement[2], draw.placement[3],
                              occluderDistance > 0.0f ? depthScale + m[14] / occluderDistance : 0.0f,
                              0.0f};
            if (moon && moon->hasPhase()) {
                draw.appearance = {moon->wrappedPhase(),
                                   finiteOr(moon->PhaseRotation, 0.0f) * RADIANS_PER_DEGREE,
                                   std::clamp(finiteOr(moon->Earthshine, 0.0f), 0.0f, 1.0f), 0.0f};
                if (intersectsViewport(draw.placement)) draws.push_back(draw);
            }
        }
        const float t = std::clamp((direction.y + 0.05f) / 0.15f, 0.0f, 1.0f);
        if (body->HorizonFade) draw.color[3] *= t * t * (3.0f - 2.0f * t);
        if (draw.color[3] <= 0.001f || !body->hasFlareEffect()) continue;
        const float glowIntensity = std::max(finiteOr(body->GlowIntensity, 0.0f), 0.0f);
        const float glowRadius = std::clamp(finiteOr(body->GlowRadius, 6.0f), 1.0f, 60.0f);
        const float spikeIntensity = std::max(finiteOr(body->SpikeIntensity, 0.0f), 0.0f);
        const float spikeLength = std::clamp(finiteOr(body->SpikeLength, 12.0f), 1.0f, 60.0f);
        if (centerDepth > 0.0f && (glowIntensity > 0.0f || spikeIntensity > 0.0f)) {
            auto flare = draw;
            const float extent = std::max(glowIntensity > 0.0f ? glowRadius : 1.0f,
                                          spikeIntensity > 0.0f ? spikeLength : 1.0f);
            flare.placement[2] *= extent;
            flare.placement[3] *= extent;
            flare.directionAndMode[3] = GLOW_AND_SPIKES;
            flare.glow = {extent, glowIntensity, glowRadius, 0.0f};
            flare.spikes = {spikeIntensity, spikeLength,
                           finiteOr(body->SpikeRotation, 0.0f) * RADIANS_PER_DEGREE,
                           static_cast<float>(std::clamp(body->SpikeCount, 2, 16))};
            if (intersectsViewport(flare.placement)) draws.push_back(flare);
        }
        const float veilIntensity = std::max(finiteOr(body->VeilIntensity, 0.0f), 0.0f);
        if (veilIntensity > 0.0f) {
            draw.directionAndMode[3] = VEIL;
            draw.veil = {veilIntensity, std::clamp(finiteOr(body->VeilFalloff, 6.0f), 1.0f, 64.0f),
                         0.0f, 0.0f};
            draws.push_back(draw);
        }
    }
    std::stable_partition(draws.begin(), draws.end(), [](const SdlCelestialDraw& draw) {
        return draw.directionAndMode[3] < GLOW_AND_SPIKES;
    });
}

bool collectCelestialSpheres(const Workspace& workspace, const Matrix4& cameraRelativeProjection,
                             const Vector3& cameraForward,
                             std::uint32_t sphereGeometry, std::uint32_t sphereIndexCount,
                             std::vector<CelestialSphere>& spheres, std::string& error) {
    spheres.clear();
    if (!sphereGeometry || sphereIndexCount == 0) {
        error = "SDL celestial rendering requires initialized Sphere geometry";
        return false;
    }

    const auto* sun = primarySun(workspace);
    const Vector3 moonDirection = -Sun::directionFromAngle(sun ? sun->Angle : Sun::defaultAngle());
    for (const CelestialBody* body : workspace.getRenderCelestialBodies()) {
        if (!body) {
            error = "Workspace contains an empty celestial body render entry";
            return false;
        }
        if (body->Color.a <= 0.001f) continue;
        const auto* moon = dynamic_cast<const Moon*>(body);
        const auto* sunDisc = dynamic_cast<const Sun*>(body);
        if (!moon && !sunDisc) continue;
        if (moon && moon->hasPhase()) continue;

        const Vector3 direction = moon ? moonDirection : Sun::directionFromAngle(sunDisc->Angle);
        const float diameter = body->apparentDiameter();
        if (!std::isfinite(diameter) || diameter <= 0.0f) {
            RCBN_WARN("Celestial body has an invalid apparent diameter: " << body->getFullPath());
            continue;
        }
        const Vector3 relativeCenter = direction * CelestialBody::SKY_RENDER_DISTANCE;
        const Matrix4 model = Matrix4::Translate(relativeCenter.x, relativeCenter.y, relativeCenter.z) *
                              Matrix4::Scale(diameter, diameter, diameter);
        CelestialSphere sphere;
        sphere.draw.geometry = sphereGeometry;
        sphere.draw.indexCount = sphereIndexCount;
        sphere.draw.color = {body->Color.r, body->Color.g, body->Color.b, body->Color.a};
        sphere.draw.blend = body->Color.a < 0.999f;
        sphere.draw.castShadow = false;
        sphere.draw.receiveShadow = false;
        sphere.draw.unlit = true;
        sphere.draw.doubleSided = false;
        std::copy_n(model.m, 16, sphere.draw.modelMatrix.begin());
        const Matrix4 mvp = cameraRelativeProjection * model;
        std::copy_n(mvp.m, 16, sphere.draw.modelViewProjection.begin());
        sphere.depth = Vector3::Dot(relativeCenter, cameraForward);
        if (!std::isfinite(sphere.depth)) {
            RCBN_WARN("Celestial body has a non-finite view depth: " << body->getFullPath());
            continue;
        }
        spheres.push_back(sphere);
    }
    return true;
}

SdlMaterialLighting collectMaterialLighting(const Workspace& workspace, const Vector3& camera) {
    SdlMaterialLighting result;
    if (const auto* sun = primarySun(workspace)) {
        const auto direction = Sun::directionFromAngle(sun->Angle);
        const auto& lights = workspace.getRenderLightings();
        const auto* lighting = lights.empty() ? nullptr : lights.front();
        const auto color = lighting ? lighting->lightColor : Color4{};
        const float brightness = lighting ? lighting->brightness : 1.0f;
        result.sunDirection = {direction.x, direction.y, direction.z, 0.0f};
        result.sunIrradiance = {color.r * brightness, color.g * brightness, color.b * brightness, 0.0f};
    }
    if (!workspace.getRenderLightings().empty() && workspace.getRenderLightings().front()) {
        const auto* lighting = workspace.getRenderLightings().front();
        result.shadowDistance = std::isfinite(lighting->shadowDistance)
            ? std::max(lighting->shadowDistance, 0.0f) : 160.0f;
        result.shadowFadeDistance = std::isfinite(lighting->shadowFadeDistance)
            ? std::max(lighting->shadowFadeDistance, 0.0f) : 20.0f;
    }
    std::size_t count = 0;
    for (const auto* light : workspace.getRenderLights()) {
        if (count == result.lights.size()) break;
        if (!light) {
            RCBN_WARN("Workspace contains an empty light render entry");
            continue;
        }
        CFrame transform;
        const auto parent = light->Parent.lock();
        if (const auto* spatial = dynamic_cast<const Spatial*>(parent.get())) {
            transform = spatial->getWorldCFrame();
        }
        const auto& position = transform.Position;
        const auto direction = transform.Rotation.rotate(Vector3(0.0f, -1.0f, 0.0f));
        const auto* spot = dynamic_cast<const SpotLight*>(light);
        const float cutoff = spot ? std::cos(spot->Angle * std::numbers::pi_v<float> / 180.0f) : -2.0f;
        const auto& color = light->lightColor;
        result.lights[count++] = {
            {position.x, position.y, position.z, light->range},
            {direction.x, direction.y, direction.z, cutoff},
            {color.r * light->brightness, color.g * light->brightness, color.b * light->brightness, 0.0f}
        };
    }
    result.cameraAndLightCount = {camera.x, camera.y, camera.z, static_cast<float>(count)};
    return result;
}

std::optional<Matrix4> shadowProjection(const Workspace& workspace, const Vector3& position,
                                        const Vector3& forward) {
    const auto& lightings = workspace.getRenderLightings();
    if (lightings.empty() || !lightings.front()) return std::nullopt;
    const float distance = lightings.front()->shadowDistance;
    if (!std::isfinite(distance) || distance <= 0.1f) return std::nullopt;
    if (const auto* sun = primarySun(workspace)) {
        const Vector3 direction = Sun::directionFromAngle(sun->Angle);
        const Vector3 focus = position + forward * (distance * 0.3f);
        const Vector3 up = std::abs(direction.y) > 0.98f ? Vector3(0, 0, 1) : Vector3(0, 1, 0);
        const float extent = distance * 0.5f;
        const Matrix4 lightView = Matrix4::LookAt(focus + direction * distance, focus, up);
        return sdlClipDepth(Matrix4::Ortho(-extent, extent, -extent, extent, 0.05f, distance * 2.0f)) * lightView;
    }
    return std::nullopt;
}

SDL_GPUTransferBuffer* recordReadback(SDL_GPUDevice* device, SDL_GPUCommandBuffer* command,
                                      SDL_GPUTexture* texture, unsigned width, unsigned height,
                                      std::string& error) {
    const std::size_t byteCount = static_cast<std::size_t>(width) * height * 4;
    SDL_GPUTransferBufferCreateInfo transferInfo{};
    transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    transferInfo.size = static_cast<Uint32>(byteCount);
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transferInfo);
    if (!transfer) {
        error = SDL_GetError();
        return nullptr;
    }

    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
    if (!copy) {
        error = SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device, transfer);
        return nullptr;
    }
    SDL_GPUTextureRegion source{texture, 0, 0, 0, 0, 0, width, height, 1};
    SDL_GPUTextureTransferInfo destination{transfer, 0, width, height};
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    SDL_EndGPUCopyPass(copy);

    return transfer;
}

bool finishReadback(SDL_GPUDevice* device, SDL_GPUTransferBuffer* transfer,
                    SDL_GPUFence* fence, unsigned width, unsigned height,
                    const std::filesystem::path& path, std::string& error, bool writeRaw = false) {
    if (!fence || !SDL_WaitForGPUFences(device, true, &fence, 1)) {
        error = SDL_GetError();
        if (fence) SDL_ReleaseGPUFence(device, fence);
        SDL_ReleaseGPUTransferBuffer(device, transfer);
        return false;
    }
    auto* mapped = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(device, transfer, false));
    if (!mapped) {
        error = SDL_GetError();
        SDL_ReleaseGPUFence(device, fence);
        SDL_ReleaseGPUTransferBuffer(device, transfer);
        return false;
    }
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
    std::vector<std::uint8_t> pixels(rowBytes * height);
    for (unsigned y = 0; y < height; ++y) {
        std::copy_n(mapped + static_cast<std::size_t>(height - 1 - y) * rowBytes,
                    rowBytes, pixels.data() + static_cast<std::size_t>(y) * rowBytes);
    }
    SDL_UnmapGPUTransferBuffer(device, transfer);
    SDL_ReleaseGPUFence(device, fence);
    SDL_ReleaseGPUTransferBuffer(device, transfer);
    if (writeRaw) {
        SelfCheck::Image image;
        image.width = static_cast<int>(width);
        image.height = static_cast<int>(height);
        image.rgba = pixels;
        const auto rawPath = path.parent_path() / "render.rgba";
        if (!SelfCheck::writeRawImage(AssetPath::toStored(rawPath), image)) {
            error = "Could not write raw capture: " + AssetPath::toStored(rawPath);
            return false;
        }
    }
    return PngWriter::writeRgba8(path, static_cast<int>(width), static_cast<int>(height), pixels, &error);
}

#ifdef RECUBIN_SDL_GPU_STUDIO
SDL_GPUTexture* createStudioCaptureTarget(SDL_GPUDevice* device, unsigned width,
                                          unsigned height, std::string& error) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    info.width = width;
    info.height = height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;
    SDL_GPUTexture* target = SDL_CreateGPUTexture(device, &info);
    if (!target) error = SDL_GetError();
    return target;
}

struct StudioTextureDeleter {
    SDL_GPUDevice* device = nullptr;
    void operator()(SDL_GPUTexture* texture) const {
        if (device && texture) SDL_ReleaseGPUTexture(device, texture);
    }
};
#endif
}

struct SdlLiveScene::State {
    SdlBasicRenderer renderer;
    SdlPostEffects postEffects;
    SDL_GPUTexture* result = nullptr;
    struct MeshDraw {
        SdlBasicCube draw;
        Matrix4 model;
        const BaseCube* owner; // Borrowed from the Workspace until the next sync.
        Vector3 localCenter{};
    };
    struct TransparentDraw {
        const MeshDraw* mesh;
        const CelestialSphere* celestial;
        float depth;
    };
    std::vector<MeshDraw> meshes;
    std::vector<SdlBasicCube> frameDraws;
    std::vector<SdlCelestialDraw> celestialDraws;
    std::vector<CelestialSphere> celestialSpheres;
    std::vector<SdlSurfaceMarkDraw> surfaceMarks;
    std::array<SdlBasicCube, 6> skyFaces{};
    SdlSkyboxSource skyboxSource{};
    std::optional<Matrix4> skyModel;
    std::vector<TransparentDraw> transparent;
    std::vector<SdlBasicCube> outlineDraws;
    std::uint32_t cubeFaces = 0;
    std::array<std::uint32_t, WEDGE_SHAPE + 1> primitiveMeshes{};
    std::array<std::uint32_t, WEDGE_SHAPE + 1> primitiveIndexCounts{};
    std::array<PrimitiveFaceRanges, WEDGE_SHAPE + 1> primitiveFaces{};
    Matrix4 viewProjection;
    bool frameSucceeded = false;
    float effectTime = 0.0f;
    struct MeshCache {
        struct DecalImage {
            std::string path;
            std::optional<std::filesystem::file_time_type> timestamp;
            std::uintmax_t size = 0;
            bool permitted = false;

            bool operator==(const DecalImage&) const = default;
        };

        std::uint32_t handle = 0;
        std::weak_ptr<const Instance> owner;
        std::uint64_t revision = 0;
        std::vector<std::uint32_t> textures;
        std::vector<Vector3> sectionCenters;
        SdlMeshDecalData decalData;
    };
    std::unordered_map<const BaseCube*, MeshCache> meshCache;
    struct DecalAtlas {
        std::vector<MeshCache::DecalImage> images;
        std::uint32_t texture = 0;
        bool used = false;
    };
    std::map<std::vector<std::string>, DecalAtlas> decalAtlases;
    struct SceneImage {
        std::uint32_t handle = 0;
        std::optional<std::filesystem::file_time_type> timestamp;
        std::uintmax_t byteCount = 0;
        bool warned = false;
    };
    std::unordered_map<std::string, SceneImage> sceneImages;
    std::unordered_set<std::string> usedSceneImages;
    struct CanvasImage {
        std::uint32_t handle = 0;
        std::weak_ptr<const Instance> owner;
        std::uint64_t revision = 0;
        int width = 0;
        int height = 0;
    };
    std::unordered_map<const Canvas*, CanvasImage> canvasImages;
    std::unordered_set<const Canvas*> usedCanvasImages;
    std::unordered_set<std::string> materialWarnings;
    struct FaceImage {
        std::uint32_t handle = 0;
        Color4 tint;
        Vector2 uvScale{1, 1};
        bool decal = false;
    };
    struct FaceImages {
        std::array<FaceImage, 6> direct;
        std::array<FaceImage, 6> material;
    };
    std::unordered_map<const BaseCube*, FaceImages> faceImages;

    std::uint32_t resolveCanvasImage(Canvas& canvas, std::string& error) {
        canvas.ensureBuffer();
        auto& image = canvasImages[&canvas];
        const auto owner = canvas.weak_from_this().lock();
        if (!owner) {
            error = "Canvas owner expired while resolving image";
            return 0;
        }
        if (image.handle && image.revision == canvas.pixelRevision() &&
            image.width == canvas.Width && image.height == canvas.Height &&
            image.owner.lock().get() == owner.get()) {
            usedCanvasImages.insert(&canvas);
            return image.handle;
        }

        std::vector<unsigned char> pixels(canvas.m_pixels.size());
        const std::size_t rowBytes = static_cast<std::size_t>(canvas.Width) * 4;
        for (int y = 0; y < canvas.Height; ++y) {
            const auto source = canvas.m_pixels.begin() +
                static_cast<std::size_t>(canvas.Height - 1 - y) * rowBytes;
            std::copy_n(source, rowBytes,
                        pixels.begin() + static_cast<std::size_t>(y) * rowBytes);
        }
        const std::uint32_t replacement = renderer.uploadTexture(
            canvas.Width, canvas.Height, pixels, error);
        if (!replacement) return 0;
        if (image.handle) {
            std::string releaseError;
            if (!renderer.releaseTexture(image.handle, releaseError)) {
                std::string replacementError;
                renderer.releaseTexture(replacement, replacementError);
                error = "Failed to replace Canvas image: " + releaseError;
                return 0;
            }
        }
        image.handle = replacement;
        image.owner = owner;
        image.revision = canvas.pixelRevision();
        image.width = canvas.Width;
        image.height = canvas.Height;
        usedCanvasImages.insert(&canvas);
        return image.handle;
    }
    struct TerrainCache {
        TerrainGpuMeshes meshes;
        std::weak_ptr<const Instance> owner;
        std::uint64_t streamRevision = 0;
    };
    std::unordered_map<const Terrain*, TerrainCache> terrainCache;
    bool initialized = false;

    bool releaseCache(MeshCache& cache, std::string& error) {
        if (cache.handle && !renderer.releaseMesh(cache.handle, error)) return false;
        for (auto texture : cache.textures) {
            if (texture && !renderer.releaseTexture(texture, error)) return false;
        }
        return true;
    }

    bool refreshMeshDecals(MeshCube& mesh, MeshCache& cache, std::string& error) {
        std::vector<std::pair<std::string_view, const Decal*>> decals;
        for (const auto& [name, child] : mesh.getChildren()) {
            const auto* decal = dynamic_cast<const Decal*>(child.get());
            if (decal && !decal->texturePath.empty()) decals.emplace_back(name, decal);
        }
        std::ranges::sort(decals, {}, [](const auto& entry) { return entry.first; });
        if (decals.size() > SDL_MESH_DECAL_LIMIT) decals.resize(SDL_MESH_DECAL_LIMIT);
        cache.decalData.count = static_cast<std::uint32_t>(decals.size());
        cache.decalData.texture = 0;
        if (decals.empty()) return true;

        std::vector<std::string> paths;
        paths.reserve(decals.size());
        for (std::size_t index = 0; index < decals.size(); ++index) {
            const auto& decal = *decals[index].second;
            const bool uv = decal.Mode == DecalMode::UV;
            const auto face = static_cast<int>(decal.face);
            if (!uv && (face < 0 || face >= 6)) {
                error = "Invalid MeshCube decal face on " + decal.getFullPath();
                return false;
            }
            cache.decalData.decals[index] = {
                {decal.UVCenter.x, decal.UVCenter.y, decal.UVRadius, uv ? -1.0f : static_cast<float>(face)},
                {decal.Color.r, decal.Color.g, decal.Color.b, decal.Color.a}
            };
            paths.push_back(AssetPath::normalize(decal.texturePath));
        }
        auto& atlas = decalAtlases[paths];
        if (!atlas.used && !refreshDecalAtlas(paths, atlas, error)) return false;
        atlas.used = true;
        cache.decalData.texture = atlas.texture;
        return true;
    }

    bool refreshDecalAtlas(const std::vector<std::string>& paths, DecalAtlas& atlas,
                           std::string& error) {
        std::vector<MeshCache::DecalImage> images;
        images.reserve(paths.size());
        for (const auto& path : paths) {
            auto& image = images.emplace_back();
            image.path = path;
            image.permitted = AssetGuard::allow(image.path);
            if (!image.permitted) continue;
            std::error_code ec;
            const auto file = AssetPath::fromStored(image.path);
            const auto timestamp = std::filesystem::last_write_time(file, ec);
            if (!ec) image.size = std::filesystem::file_size(file, ec);
            if (!ec) image.timestamp = timestamp;
        }
        if (images == atlas.images) return true;
        std::vector<RgbaImage> decoded(images.size());
        for (std::size_t index = 0; index < images.size(); ++index) {
            const auto& image = images[index];
            if (!image.permitted) continue;
            std::string decodeError;
            if (!decodeRgbaImage(AssetPath::fromStored(image.path), decoded[index], decodeError)) {
                RCBN_WARN("MeshCube decal '" << image.path << "': " << decodeError);
            }
        }
        const auto pixels = buildMeshDecalAtlas(decoded);
        const auto replacement = renderer.uploadTexture(pixels.width, pixels.height, pixels.pixels, error);
        if (!replacement) return false;
        if (atlas.texture && !renderer.releaseTexture(atlas.texture, error)) return false;
        atlas.texture = replacement;
        atlas.images = std::move(images);
        return true;
    }

    bool trimDecalAtlases(std::string& error) {
        for (auto it = decalAtlases.begin(); it != decalAtlases.end();) {
            if (it->second.used) {
                it->second.used = false;
                ++it;
                continue;
            }
            if (it->second.texture && !renderer.releaseTexture(it->second.texture, error)) return false;
            it = decalAtlases.erase(it);
        }
        return true;
    }

    void applyMaterial(const BaseCube& cube, SdlBasicCube& draw) {
        draw.owner = &cube;
        draw.liquid = dynamic_cast<const LiquidCube*>(&cube) != nullptr;
        draw.unlit = cube.Unlit;
        const auto material = cube.getMaterialInstance();
        if (!material) return;
        draw.materialPbr = !cube.Unlit;
        draw.materialMetallic = material->Metallic;
        draw.materialRoughness = material->Roughness;
        draw.materialReflectance = material->Reflectance;
        draw.materialNormalStrength = material->NormalStrength;
        if (!material->hasMaps()) return;
        if (!(material->TextureScale > 0.0f) || !std::isfinite(material->TextureScale)) {
            const auto key = material->getFullPath() + ": TextureScale";
            if (materialWarnings.insert(key).second) {
                RCBN_WARN("SDL Material has invalid tile size " << material->TextureScale << ": " << key);
            }
            return;
        }
        const auto loadMap = [&](MaterialInstance::MapSlot slot) {
            const auto& reference = material->mapReference(slot);
            if (reference.empty()) return std::uint32_t{0};
            const auto path = AssetPath::normalize(material->resolveMapPath(slot));
            if (path.empty()) {
                const auto key = material->getFullPath() + ": " + reference;
                if (materialWarnings.insert(key).second) {
                    RCBN_WARN("SDL Material map FileRef could not be resolved: " << key);
                }
            }
            return resolveSceneImage(path);
        };
        draw.materialTileSize = material->TextureScale;
        draw.materialBaseColor = loadMap(MaterialInstance::MapSlot::BaseColor);
        if (draw.materialPbr) {
            draw.materialRoughnessMap = loadMap(MaterialInstance::MapSlot::Roughness);
            draw.materialMetallicMap = loadMap(MaterialInstance::MapSlot::Metallic);
            draw.materialNormalMap = loadMap(MaterialInstance::MapSlot::Normal);
        }
    }

    std::uint32_t resolveSceneImage(const std::string& path) {
        if (path.empty()) return 0;
        auto& image = sceneImages[path];
        if (usedSceneImages.insert(path).second) refreshSceneImage(path, image);
        return image.handle;
    }

    bool syncSkybox(const Workspace& workspace, std::string& error) {
        skyModel.reset();
        skyboxSource = {};
        for (auto* skybox : workspace.getRenderSkyboxes() | std::views::reverse) {
            if (!skybox) {
                error = "Workspace contains an empty Skybox render entry";
                return false;
            }
            if (skybox->Color.a <= 0.0f) continue;

            const Vector3 size = skybox->Size;
            if (!std::isfinite(size.x) || !std::isfinite(size.y) || !std::isfinite(size.z) ||
                size.x <= 0.0f || size.y <= 0.0f || size.z <= 0.0f) {
                error = skybox->getFullPath() + ": Skybox Size must contain positive finite values";
                return false;
            }
            const float largestSide = std::max({size.x, size.y, size.z});
            const Matrix4 rotation = Matrix4::FromQuaternion(skybox->getWorldCFrame().Rotation);
            std::copy_n(rotation.m, 16, skyboxSource.rotation.begin());
            skyboxSource.size = {size.x, size.y, size.z};
            std::uint64_t signature = 1469598103934665603ULL;
            const auto mixSignature = [&signature](std::uint64_t value) {
                signature ^= value;
                signature *= 1099511628211ULL;
            };
            for (float value : {size.x, size.y, size.z, skybox->Color.r, skybox->Color.g,
                                skybox->Color.b, skybox->Color.a}) {
                mixSignature(std::bit_cast<std::uint32_t>(value));
            }
            for (const float value : rotation.m) {
                mixSignature(std::bit_cast<std::uint32_t>(value));
            }
            for (const auto& path : skybox->skyboxPaths) {
                for (const unsigned char character : path) mixSignature(character);
                mixSignature(0);
            }
            skyboxSource.signature = signature;
            skyModel = rotation * Matrix4::Scale(size.x / largestSide,
                                                 size.y / largestSide,
                                                 size.z / largestSide);
            const auto visuals = collectCubeFaceVisuals(*skybox);
            for (std::size_t i = 0; i < Skybox::IMAGE_FACES.size(); ++i) {
                const auto face = static_cast<std::size_t>(Skybox::IMAGE_FACES[i]);
                auto visual = visuals.direct[face];
                if (visual.path.empty()) visual = visuals.material[face];
                const auto& path = skybox->skyboxPaths[i];
                if (!path.empty()) {
                    if (visual.path != path) visual = CubeFaceVisual{};
                    visual.path = path;
                }
                SdlBasicCube draw;
                draw.geometry = cubeFaces;
                draw.firstIndex = primitiveFaces[0][face].firstIndex;
                draw.indexCount = primitiveFaces[0][face].indexCount;
                draw.color = {skybox->Color.r, skybox->Color.g, skybox->Color.b, 1.0f};
                draw.faceTexture = resolveSceneImage(AssetPath::normalize(visual.path));
                draw.faceTint = {visual.tint.r, visual.tint.g, visual.tint.b, visual.tint.a};
                draw.faceUvScale = {visual.uvScale.x, visual.uvScale.y};
                draw.castShadow = false;
                draw.receiveShadow = false;
                draw.unlit = true;
                skyFaces[i] = draw;
            }
            for (const auto& face : skyFaces) {
                mixSignature(face.faceTexture);
                mixSignature(std::bit_cast<std::uint32_t>(face.faceTint[0]));
                mixSignature(std::bit_cast<std::uint32_t>(face.faceTint[1]));
                mixSignature(std::bit_cast<std::uint32_t>(face.faceTint[2]));
                mixSignature(std::bit_cast<std::uint32_t>(face.faceTint[3]));
                mixSignature(std::bit_cast<std::uint32_t>(face.faceUvScale[0]));
                mixSignature(std::bit_cast<std::uint32_t>(face.faceUvScale[1]));
            }
            skyboxSource.signature = signature;
            break;
        }
        return true;
    }

    bool collectFaceImages(BaseCube& cube, std::string& error) {
        const auto visuals = collectCubeFaceVisuals(cube);
        FaceImages faces;
        bool found = false;
        for (std::size_t face = 0; face < faces.direct.size(); ++face) {
            const auto resolve = [&](const CubeFaceVisual& source) {
                const auto handle = resolveSceneImage(AssetPath::normalize(source.path));
                found |= handle != 0;
                return FaceImage{handle, source.tint, source.uvScale, source.decal};
            };
            faces.direct[face] = resolve(visuals.direct[face]);
            faces.material[face] = resolve(visuals.material[face]);
        }
        std::array<const Canvas*, 6> selectedCanvas{};
        for (const auto& [name, child] : cube.getChildren()) {
            auto* canvas = dynamic_cast<Canvas*>(child.get());
            if (!canvas || canvas->face < Face::Front || canvas->face > Face::Left) continue;
            const std::size_t face = static_cast<std::size_t>(canvas->face);
            if (!selectedCanvas[face] || name < selectedCanvas[face]->Name)
                selectedCanvas[face] = canvas;
        }
        for (std::size_t face = 0; face < selectedCanvas.size(); ++face) {
            if (!selectedCanvas[face]) continue;
            if (visuals.direct[face].decal) continue;
            auto* canvas = const_cast<Canvas*>(selectedCanvas[face]);
            const std::uint32_t handle = resolveCanvasImage(*canvas, error);
            if (!handle) return false;
            faces.direct[face] = FaceImage{handle, Color4(1, 1, 1, 1), Vector2(1, 1), false};
            found = true;
        }
        if (found) faceImages.emplace(&cube, std::move(faces));
        return true;
    }

    void refreshSceneImage(const std::string& path, SceneImage& image) {
        if (!AssetGuard::allow(path)) return;
        const auto file = AssetPath::fromStored(path);
        std::error_code ec;
        const auto timestamp = std::filesystem::last_write_time(file, ec);
        const auto size = ec ? 0 : std::filesystem::file_size(file, ec);
        if (ec) {
            if (!image.warned) RCBN_WARN("SDL scene image '" << path << "': " << ec.message());
            image.warned = true;
            image.timestamp.reset();
            return;
        }
        if (image.timestamp == timestamp && image.byteCount == size) return;

        RgbaImage decoded;
        std::string error;
        std::uint32_t replacement = 0;
        if (decodeRgbaImage(file, decoded, error)) {
            replacement = renderer.uploadTexture(decoded.width, decoded.height, decoded.pixels, error);
        }
        image.timestamp = timestamp;
        image.byteCount = size;
        if (!replacement) {
            if (!image.warned) RCBN_WARN("SDL scene image '" << path << "': " << error);
            image.warned = true;
            return;
        }
        if (image.handle && !renderer.releaseTexture(image.handle, error)) {
            RCBN_WARN("SDL scene image '" << path << "': " << error);
        }
        image.handle = replacement;
        image.warned = false;
    }
};

SdlLiveScene::SdlLiveScene() : m_state(std::make_unique<State>()) {}
SdlLiveScene::~SdlLiveScene() = default;

bool SdlLiveScene::initialize(SDL_GPUDevice& device, std::string& error) {
    if (!m_state->renderer.initialize(device, error)) return false;
    if (!m_state->postEffects.initialize(device, error)) return false;
    // The renderer-owned default geometry is the shared 24-vertex cube.
    // Handle zero is reserved for that geometry; only non-default meshes are uploaded here.
    m_state->cubeFaces = SdlBasicRenderer::DEFAULT_GEOMETRY_HANDLE;
    auto& cubeRanges = m_state->primitiveFaces[0];
    for (std::uint32_t face = 0; face < cubeRanges.size(); ++face) {
        cubeRanges[face] = {face * 6, 6};
    }
    const std::array builders{&Cylinder::buildGeometry, &Sphere::buildGeometry,
                              &TriangularPrism::buildGeometry, &Wedge::buildGeometry};
    for (std::size_t i = 0; i < builders.size(); ++i) {
        auto mesh = builders[i]();
        m_state->primitiveFaces[i + 1] = mesh.faces;
        m_state->primitiveIndexCounts[i + 1] = static_cast<std::uint32_t>(mesh.indices.size());
        const auto handle = uploadPrimitive(m_state->renderer, std::move(mesh), error);
        if (!handle) return false;
        m_state->primitiveMeshes[i + 1] = handle;
    }
    m_state->initialized = true;
    return true;
}

bool SdlLiveScene::sync(Workspace& workspace, std::string& error) {
    if (!m_state->initialized) {
        error = "SdlLiveScene: renderer is not initialized";
        return false;
    }
    m_state->meshes.clear();
    m_state->faceImages.clear();
    m_state->usedSceneImages.clear();
    m_state->usedCanvasImages.clear();
    if (!m_state->syncSkybox(workspace, error)) return false;
    std::unordered_set<const BaseCube*> highlightedTargets;
    std::vector<SdlHighlightDraw> highlightDescriptors;
    collectSdlHighlightDraws(workspace, highlightDescriptors);
    for (const auto& descriptor : highlightDescriptors) {
        if (descriptor.target) {
            highlightedTargets.insert(descriptor.target);
        }
    }
    std::unordered_set<const BaseCube*> active;
    for (BaseCube* cube : workspace.getRenderBaseCubes()) {
        if (!cube) {
            error = "Workspace contains an empty render entry";
            return false;
        }
        auto* mesh = dynamic_cast<MeshCube*>(cube);
        const int shape = primitiveShape(*cube);
        if (!mesh && shape < 0) continue;
        const bool castShadow = cube->shouldCastShadow(mesh && mesh->isUsingFallback());
        const float opacity = cube->Color.a;
        if (opacity <= 0.0f && !castShadow && !highlightedTargets.contains(cube)) continue;
        const bool blend = opacity < 1.0f;
        const Matrix4 model = cube->getWorldCFrame().toMatrix4() *
                              Matrix4::Scale(cube->Size.x, cube->Size.y, cube->Size.z);
        SdlBasicCube base;
        m_state->applyMaterial(*cube, base);
        if (shape >= 0 && !m_state->collectFaceImages(*cube, error)) return false;
        if (mesh && !mesh->isUsingFallback() && !mesh->cpuVertices().empty() &&
            !mesh->cpuIndices().empty()) {
            active.insert(cube);
            auto& cache = m_state->meshCache[cube];
            if (!cache.handle || cache.owner.expired() || cache.revision != mesh->cpuGeometryRevision()) {
                std::vector<SdlBasicVertex> vertices;
                vertices.reserve(mesh->cpuVertices().size());
                State::MeshCache replacement;
                const auto& first = mesh->cpuVertices().front().Position;
                auto& min = replacement.decalData.minimum;
                auto& max = replacement.decalData.maximum;
                min = max = {first.x, first.y, first.z};
                for (const auto& vertex : mesh->cpuVertices()) {
                    SdlBasicVertex gpuVertex;
                    gpuVertex.position = {vertex.Position.x, vertex.Position.y, vertex.Position.z};
                    gpuVertex.uv = {vertex.U, 1.0f - vertex.V};
                    gpuVertex.normal = {vertex.Normal.x, vertex.Normal.y, vertex.Normal.z};
                    vertices.push_back(gpuVertex);
                    for (std::size_t axis = 0; axis < min.size(); ++axis) {
                        min[axis] = (std::min)(min[axis], gpuVertex.position[axis]);
                        max[axis] = (std::max)(max[axis], gpuVertex.position[axis]);
                    }
                }
                replacement.handle = m_state->renderer.uploadMesh(vertices, mesh->cpuIndices(), error);
                if (!replacement.handle) return false;
                replacement.owner = mesh->weak_from_this();
                replacement.revision = mesh->cpuGeometryRevision();
                for (const auto& section : mesh->cpuMaterialSections()) {
                    const auto count = mesh->cpuIndices().size();
                    if (section.indexCount == 0 || section.firstIndex >= count ||
                        section.indexCount > count - section.firstIndex) {
                        error = "MeshCube '" + mesh->Name + "' has an invalid material index range";
                        return false;
                    }
                    replacement.sectionCenters.push_back(meshSectionCenter(*mesh, section));
                }
                for (const auto& image : mesh->cpuEmbeddedTextures()) {
                    const auto texture = uploadEmbeddedTexture(m_state->renderer, image, error);
                    if (!texture) return false;
                    replacement.textures.push_back(texture);
                }
                if (!m_state->releaseCache(cache, error)) return false;
                cache = std::move(replacement);
            }
            if (!m_state->refreshMeshDecals(*mesh, cache, error)) return false;
            if (cache.decalData.count) base.meshDecals = &cache.decalData;
            const auto geometry = cache.handle;
            const auto sections = mesh->cpuMaterialSections();
            if (sections.empty()) {
                auto draw = base;
                draw.geometry = geometry;
                draw.castShadow = castShadow;
                draw.receiveShadow = !cube->Unlit;
                draw.blend = blend;
                draw.color = {cube->Color.r, cube->Color.g, cube->Color.b, opacity};
                m_state->meshes.push_back({draw, model, cube});
            } else {
                for (std::size_t index = 0; index < sections.size(); ++index) {
                    const auto& section = sections[index];
                    auto draw = base;
                    draw.geometry = geometry;
                    draw.castShadow = castShadow;
                    draw.receiveShadow = !cube->Unlit;
                    draw.doubleSided = section.doubleSided;
                    draw.useTextureAlpha = section.alphaMode == MeshAlphaMode::Blend;
                    draw.blend = blend || draw.useTextureAlpha;
                    if (section.alphaMode == MeshAlphaMode::Mask) {
                        if (section.alphaCutoff <= 0.0f) {
                            draw.alphaThreshold = 0.0f;
                        } else {
                            draw.alphaThreshold = section.baseColor.a > 0.0f
                                ? section.alphaCutoff / section.baseColor.a : 2.0f;
                        }
                    }
                    draw.firstIndex = section.firstIndex;
                    draw.indexCount = section.indexCount;
                    if (section.textureIndex > cache.textures.size()) {
                        error = "MeshCube '" + mesh->Name + "' has an invalid material texture index";
                        return false;
                    }
                    if (section.textureIndex) {
                        draw.texture = cache.textures[section.textureIndex - 1];
                    }
                    draw.color = {cube->Color.r * section.baseColor.r,
                                  cube->Color.g * section.baseColor.g,
                                  cube->Color.b * section.baseColor.b,
                                  draw.useTextureAlpha ? opacity * section.baseColor.a : opacity};
                    m_state->meshes.push_back({draw, model, cube, cache.sectionCenters[index]});
                }
            }
            continue;
        }
        if (mesh && !mesh->isUsingFallback()) continue;
        auto draw = base;
        if (!mesh) draw.geometry = m_state->primitiveMeshes[static_cast<std::size_t>(shape)];
        draw.castShadow = castShadow;
        draw.receiveShadow = !cube->Unlit;
        draw.blend = blend;
        draw.color = {cube->Color.r, cube->Color.g, cube->Color.b, opacity};
        m_state->meshes.push_back({draw, model, cube});
    }
    for (SurfaceMark* mark : workspace.getRenderSurfaceMarks()) {
        if (!mark || mark->texturePath.empty()) continue;
        m_state->resolveSceneImage(AssetPath::normalize(mark->texturePath));
    }
    if (!m_state->trimDecalAtlases(error)) return false;
    for (auto it = m_state->sceneImages.begin(); it != m_state->sceneImages.end();) {
        if (m_state->usedSceneImages.contains(it->first)) {
            ++it;
            continue;
        }
        if (it->second.handle && !m_state->renderer.releaseTexture(it->second.handle, error)) return false;
        it = m_state->sceneImages.erase(it);
    }
    for (auto it = m_state->canvasImages.begin(); it != m_state->canvasImages.end();) {
        if (m_state->usedCanvasImages.contains(it->first)) {
            ++it;
            continue;
        }
        if (it->second.handle && !m_state->renderer.releaseTexture(it->second.handle, error)) return false;
        it = m_state->canvasImages.erase(it);
    }
    m_state->usedCanvasImages.clear();
    for (auto it = m_state->meshCache.begin(); it != m_state->meshCache.end();) {
        if (active.contains(it->first)) {
            ++it;
            continue;
        }
        if (!m_state->releaseCache(it->second, error)) return false;
        it = m_state->meshCache.erase(it);
    }
    std::unordered_set<const Terrain*> activeTerrains;
    for (const Terrain* terrain : workspace.getRenderTerrains()) {
        if (!terrain) {
            error = "Workspace contains an empty Terrain render entry";
            return false;
        }
        if (!terrain->Enabled || !terrain->streamer) continue;
        activeTerrains.insert(terrain);
        auto& cache = m_state->terrainCache[terrain];
        if (cache.owner.expired() || cache.streamRevision != terrain->streamerRevision()) {
            if (!cache.meshes.release(m_state->renderer, error)) return false;
            cache.owner = terrain->weak_from_this();
            cache.streamRevision = terrain->streamerRevision();
        }
        if (!cache.meshes.sync(*terrain->streamer, m_state->renderer, error)) {
            error = "Terrain '" + terrain->Name + "': " + error;
            return false;
        }
    }
    for (auto it = m_state->terrainCache.begin(); it != m_state->terrainCache.end();) {
        if (activeTerrains.contains(it->first)) {
            ++it;
            continue;
        }
        if (!it->second.meshes.release(m_state->renderer, error)) return false;
        it = m_state->terrainCache.erase(it);
    }
    return true;
}

bool SdlLiveScene::draw(Workspace& workspace, const Matrix4& viewProjection,
                        const Vector3& cameraPosition, const Vector3& cameraForward, const Vector3& cameraUp,
                        float fovYDegrees,
                        float effectTime,
                        SDL_GPUCommandBuffer& commandBuffer, unsigned width, unsigned height,
                        std::string& error, std::span<BaseCube* const> selected,
                        SdlSurfaceGuiLayers* surfaceLayers) {
    m_state->viewProjection = viewProjection;
    m_state->effectTime = effectTime;
    m_state->frameSucceeded = false;
    const auto cascadeSet = [&]() -> std::optional<ShadowCascadeSet> {
        const auto& lightings = workspace.getRenderLightings();
        const auto* sun = primarySun(workspace);
        if (lightings.empty() || !lightings.front() || !sun) return std::nullopt;
        const float aspect = height == 0 ? 1.0f : static_cast<float>(width) / static_cast<float>(height);
        return buildShadowCascades(lightings.front()->shadowDistance, fovYDegrees, aspect,
                                   cameraPosition, cameraForward, cameraUp,
                                   Sun::lightDirectionFromAngle(sun->Angle));
    }();
    const auto lightProjection = shadowProjection(workspace, cameraPosition, cameraForward);
    std::array<Matrix4, 3> terrainShadowProjections{};
    const std::array<Matrix4, 3>* terrainShadowProjectionPtr = nullptr;
    if (cascadeSet) {
        for (std::size_t i = 0; i < 3; ++i) {
            terrainShadowProjections[i] = sdlClipDepth(cascadeSet->lightSpaceMatrices[i]);
        }
        terrainShadowProjectionPtr = &terrainShadowProjections;
    } else if (lightProjection) {
        terrainShadowProjections.fill(*lightProjection);
        terrainShadowProjectionPtr = &terrainShadowProjections;
    }
    auto& draws = m_state->frameDraws;
    draws.clear();
    draws.reserve(m_state->meshes.size());
    const Matrix4 cameraTranslation = Matrix4::Translate(cameraPosition.x, cameraPosition.y,
                                                          cameraPosition.z);
    const Matrix4 cameraRelativeProjection = viewProjection * cameraTranslation;
    const auto append = [&](const State::MeshDraw& mesh) {
        auto draw = mesh.draw;
        std::copy_n(mesh.model.m, 16, draw.modelMatrix.begin());
        const Matrix4 mvp = viewProjection * mesh.model;
        std::copy_n(mvp.m, 16, draw.modelViewProjection.begin());
        if (cascadeSet) {
            for (std::size_t i = 0; i < 3; ++i) {
                const Matrix4 shadowMvp = sdlClipDepth(cascadeSet->lightSpaceMatrices[i]) * mesh.model;
                std::copy_n(shadowMvp.m, 16, draw.shadowModelViewProjections[i].begin());
            }
        } else if (lightProjection) {
            const Matrix4 shadowMvp = *lightProjection * mesh.model;
            for (auto& matrix : draw.shadowModelViewProjections) {
                std::copy_n(shadowMvp.m, 16, matrix.begin());
            }
        }
        std::array<SDL_GPUTexture*, 6>* surfaces = nullptr;
        if (surfaceLayers) {
            const auto layers = surfaceLayers->find(mesh.owner);
            if (layers != surfaceLayers->end()) surfaces = &layers->second;
        }
        const auto faces = m_state->faceImages.find(mesh.owner);
        if (surfaces || faces != m_state->faceImages.end()) {
            const auto shape = static_cast<std::size_t>(primitiveShape(*mesh.owner));
            if (shape == 0) draw.geometry = m_state->cubeFaces;
            const auto& ranges = m_state->primitiveFaces[shape];
            for (std::size_t face = 0; face < 6; ++face) {
                const auto& range = ranges[face];
                if (range.indexCount == 0) continue;
                draw.firstIndex = range.firstIndex;
                draw.indexCount = range.indexCount;
                auto surface = surfaces ? (*surfaces)[face] : nullptr;
                State::FaceImage image;
                if (faces != m_state->faceImages.end()) {
                    const auto& direct = faces->second.direct[face];
                    if (direct.handle && direct.decal) {
                        image = direct;
                        if (surfaces) (*surfaces)[face] = nullptr;
                        surface = nullptr;
                    } else if (!surface) {
                        image = direct.handle ? direct : faces->second.material[face];
                    }
                }
                draw.surfaceTexture = surface;
                draw.faceTexture = image.handle;
                draw.faceTint = {image.tint.r, image.tint.g, image.tint.b, image.tint.a};
                draw.faceUvScale = {image.uvScale.x, image.uvScale.y};
                draws.push_back(draw);
            }
            return;
        }
        draws.push_back(draw);
    };
    auto& transparent = m_state->transparent;
    transparent.clear();
    for (const auto& mesh : m_state->meshes) {
        if (mesh.draw.blend) {
            const auto center = transformScenePoint(mesh.model, mesh.localCenter);
            const float depth = Vector3::Dot(center - cameraPosition, cameraForward);
            if (!std::isfinite(depth)) {
                error = "Non-finite transparent mesh depth for " + mesh.owner->getFullPath();
                return false;
            }
            transparent.push_back({&mesh, nullptr, depth});
        } else {
            append(mesh);
        }
    }
    if (!collectCelestialSpheres(workspace, cameraRelativeProjection, cameraForward,
                                 m_state->primitiveMeshes[SPHERE_SHAPE],
                                 m_state->primitiveIndexCounts[SPHERE_SHAPE],
                                 m_state->celestialSpheres, error)) {
        return false;
    }
    for (const auto& sphere : m_state->celestialSpheres) {
        if (sphere.draw.blend) {
            transparent.push_back({nullptr, &sphere, sphere.depth});
        } else {
            draws.push_back(sphere.draw);
        }
    }
    for (const auto& [terrain, cache] : m_state->terrainCache) {
            cache.meshes.appendDraws(viewProjection, terrainShadowProjectionPtr, draws);
    }
    std::ranges::stable_sort(transparent, std::greater{}, &State::TransparentDraw::depth);
    for (const auto& draw : transparent) {
        if (draw.mesh) {
            append(*draw.mesh);
        } else if (draw.celestial) {
            draws.push_back(draw.celestial->draw);
        }
    }
    std::span<const SdlBasicCube> skyFaces;
    if (m_state->skyModel) {
        const Matrix4 skyMvp = cameraRelativeProjection * *m_state->skyModel;
        for (auto& face : m_state->skyFaces) {
            std::copy_n(skyMvp.m, 16, face.modelViewProjection.begin());
        }
        skyFaces = m_state->skyFaces;
    }
    collectCelestialDraws(workspace, cameraRelativeProjection, cameraForward, width, height,
                          m_state->celestialDraws);
    std::array<SdlCloudDraw, 1> cloudDraws{};
    std::span<const SdlCloudDraw> clouds;
    const auto& weatherEntries = workspace.getRenderWeathers();
    if (!weatherEntries.empty()) {
        const auto* weather = weatherEntries.front();
        if (!weather) {
            error = "Workspace contains an empty Weather render entry";
            return false;
        }
        if (weather->Enabled) {
            constexpr float halfSize = 2000.0f;
            const Matrix4 cloudModel = Matrix4::Translate(cameraPosition.x, weather->CloudHeight,
                                                          cameraPosition.z) * Matrix4::Scale(halfSize, 1.0f, halfSize);
            std::copy_n(viewProjection.m, 16, cloudDraws[0].projection.begin());
            const Matrix4 cloudView;
            std::copy_n(cloudView.m, 16, cloudDraws[0].view.begin());
            std::copy_n(cloudModel.m, 16, cloudDraws[0].model.begin());
            cloudDraws[0].color = {weather->CloudColor.r, weather->CloudColor.g,
                                   weather->CloudColor.b, weather->CloudColor.a};
            const auto scroll = weather->getCloudScrollOffset();
            cloudDraws[0].windOffset = {scroll.x, scroll.y};
            cloudDraws[0].cover = weather->CloudCover;
            cloudDraws[0].density = weather->CloudDensity;
            clouds = cloudDraws;
        }
    }
    std::vector<SdlParticleVertex> particleVertices;
    const auto& emitters = workspace.getRenderParticleEmitters();
    if (!emitters.empty()) {
        if (!std::isfinite(cameraForward.x) || !std::isfinite(cameraForward.y) ||
            !std::isfinite(cameraForward.z) || !std::isfinite(cameraUp.x) ||
            !std::isfinite(cameraUp.y) || !std::isfinite(cameraUp.z)) {
            error = "Particle billboard camera basis contains non-finite values";
            return false;
        }
        Vector3 particleRight = Vector3::Cross(cameraForward, cameraUp).normalize();
        if (!std::isfinite(particleRight.length()) || particleRight.length() < 0.0001f) {
            error = "Particle billboard camera forward and up vectors are parallel";
            return false;
        }
        const Vector3 particleUp = Vector3::Cross(particleRight, cameraForward).normalize();
        for (const ParticleEmitter* emitter : emitters) {
            if (!emitter) {
                error = "Workspace contains an empty ParticleEmitter render entry";
                return false;
            }
            for (const auto& particle : emitter->getParticles()) {
                if (!std::isfinite(particle.lifetime) || particle.lifetime <= 0.0f) {
                    error = "ParticleEmitter '" + emitter->getFullPath() +
                            "' contains a particle with invalid lifetime";
                    return false;
                }
                const float t = particle.lifetime > 0.0001f
                    ? std::clamp(particle.age / particle.lifetime, 0.0f, 1.0f) : 1.0f;
                const Color4 color = emitter->StartColor + (emitter->EndColor - emitter->StartColor) * t;
                const float half = (emitter->StartSize + (emitter->EndSize - emitter->StartSize) * t) * 0.5f;
                const float cs = std::cos(particle.spinAngle);
                const float sn = std::sin(particle.spinAngle);
                const Vector3 right = particleRight * cs + particleUp * sn;
                const Vector3 up = particleUp * cs - particleRight * sn;
                const Vector3 corners[4] = {
                    particle.position - right * half - up * half,
                    particle.position + right * half - up * half,
                    particle.position + right * half + up * half,
                    particle.position - right * half + up * half};
                constexpr int order[6] = {0, 1, 2, 2, 3, 0};
                for (const int index : order) {
                    particleVertices.push_back({{corners[index].x, corners[index].y, corners[index].z},
                                                {color.r, color.g, color.b, color.a}});
                }
            }
        }
    }
    std::array<float, 16> particleView{};
    std::array<float, 16> particleProjection{};
    const Matrix4 particleViewMatrix;
    std::copy_n(particleViewMatrix.m, 16, particleView.begin());
    std::copy_n(viewProjection.m, 16, particleProjection.begin());
    m_state->surfaceMarks.clear();
    for (SurfaceMark* mark : workspace.getRenderSurfaceMarks()) {
        if (!mark) {
            RCBN_WARN("Workspace contains an empty SurfaceMark render entry");
            continue;
        }
        if (mark->texturePath.empty()) continue;
        if (!std::isfinite(mark->Size.x) || !std::isfinite(mark->Size.y) ||
            !std::isfinite(mark->Size.z) || mark->Size.x <= 0.0f ||
            mark->Size.y <= 0.0f || mark->Size.z <= 0.0f) {
            RCBN_WARN("SurfaceMark has invalid Size: " << mark->getFullPath());
            continue;
        }
        if (!std::isfinite(mark->Color.r) || !std::isfinite(mark->Color.g) ||
            !std::isfinite(mark->Color.b) || !std::isfinite(mark->Color.a)) {
            RCBN_WARN("SurfaceMark has non-finite Color: " << mark->getFullPath());
            continue;
        }
        if (mark->Color.a <= 0.001f) {
            continue;
        }
        const auto texture = m_state->resolveSceneImage(AssetPath::normalize(mark->texturePath));
        if (!texture) {
            RCBN_WARN("SurfaceMark texture could not be resolved: " << mark->getFullPath());
            continue;
        }
        const CFrame markFrame = mark->getWorldCFrame();
        const Matrix4 markView = markFrame.inverse().toMatrix4();
        const Matrix4 markProjection = Matrix4::Ortho(
            -mark->Size.x * 0.5f, mark->Size.x * 0.5f,
            -mark->Size.y * 0.5f, mark->Size.y * 0.5f,
            0.001f, mark->Size.z);
        SdlSurfaceMarkDraw surfaceMark;
        surfaceMark.path = mark->getFullPath();
        std::copy_n(markView.m, 16, surfaceMark.worldToLocal.begin());
        const Matrix4 markViewProjection = markProjection * markView;
        std::copy_n(markViewProjection.m, 16, surfaceMark.projection.begin());
        surfaceMark.size = {mark->Size.x, mark->Size.y, mark->Size.z};
        surfaceMark.tint = {mark->Color.r, mark->Color.g, mark->Color.b, mark->Color.a};
        surfaceMark.texture = texture;
        std::unordered_set<const BaseCube*> seenTargets;
        for (const auto& mesh : m_state->meshes) {
            const auto* target = mesh.owner;
            if (!target || !seenTargets.insert(target).second) continue;
            const auto* meshCube = dynamic_cast<const MeshCube*>(target);
            const bool visible = target->Color.a > 0.001f ||
                (meshCube && meshCube->isUsingFallback());
            if (dynamic_cast<const Skybox*>(target) || !visible ||
                !mark->allowsSurfaceTarget(*target)) continue;
            if (!mark->intersectsSphere(target->getWorldCFrame().Position,
                                        target->Size.length() * 0.5f)) continue;
            surfaceMark.targets.push_back(target);
        }
        if (!surfaceMark.targets.empty()) {
            m_state->surfaceMarks.push_back(std::move(surfaceMark));
        }
    }
    std::ranges::sort(m_state->surfaceMarks, {}, [](const SdlSurfaceMarkDraw& mark) {
        return mark.path;
    });
    auto materialLighting = collectMaterialLighting(workspace, cameraPosition);
    materialLighting.shadowCameraForward = {cameraForward.x, cameraForward.y, cameraForward.z};
    if (cascadeSet) {
        materialLighting.shadowCascades.valid = true;
        materialLighting.shadowCascades.splits = cascadeSet->splits;
        materialLighting.shadowCascades.blendWidths = cascadeSet->blendWidths;
        for (std::size_t i = 0; i < 3; ++i) {
            const Matrix4 matrix = sdlClipDepth(cascadeSet->lightSpaceMatrices[i]);
            std::copy_n(matrix.m, 16, materialLighting.shadowCascades.lightSpaceMatrices[i].begin());
        }
    }
    const bool drawn = m_state->renderer.draw(commandBuffer, width, height, draws,
                                               error, cascadeSet.has_value() || lightProjection.has_value(),
                                               materialLighting,
                                               skyFaces, m_state->skyModel ? &m_state->skyboxSource : nullptr,
                                               m_state->celestialDraws, clouds, particleVertices,
                                               &particleView, &particleProjection, effectTime,
                                               m_state->surfaceMarks);
    if (!drawn) {
        return false;
    }
    std::vector<SdlHighlightDraw> highlightDraws;
    collectSdlHighlightDraws(workspace, highlightDraws);
    for (const auto& highlight : highlightDraws) {
        std::vector<SdlBasicCube> targets;
        for (const auto& draw : draws) {
            if (draw.owner == highlight.target) {
                targets.push_back(draw);
            }
        }
        if (targets.empty()) {
            RCBN_WARN("Highlight target has no SDL draw geometry: "
                      << highlight.target->getFullPath());
            continue;
        }
        if (!m_state->renderer.drawHighlightFill(commandBuffer,
                                                  *m_state->renderer.colorTarget(),
                                                  targets, highlight.fillColor, error,
                                                  effectTime)) {
            return false;
        }
        const auto& localEdges = highlight.target->getHighlightEdgeVerts();
        if (!localEdges.empty()) {
            std::vector<float> worldSegments(localEdges.size());
            const CFrame worldFrame = highlight.target->getWorldCFrame();
            for (std::size_t i = 0; i + 2 < localEdges.size(); i += 3) {
                const Vector3 local(localEdges[i] * highlight.target->Size.x,
                                    localEdges[i + 1] * highlight.target->Size.y,
                                    localEdges[i + 2] * highlight.target->Size.z);
                const Vector3 world = worldFrame.Position + worldFrame.Rotation.rotate(local);
                worldSegments[i] = world.x;
                worldSegments[i + 1] = world.y;
                worldSegments[i + 2] = world.z;
            }
            std::vector<float> ribbonVertices;
            buildSegmentRibbons(worldSegments, cameraPosition, fovYDegrees,
                                static_cast<int>(height), highlight.outlineThickness,
                                ribbonVertices);
            std::vector<SdlParticleVertex> ribbonDraw;
            ribbonDraw.reserve(ribbonVertices.size() / 3);
            for (std::size_t i = 0; i + 2 < ribbonVertices.size(); i += 3) {
                ribbonDraw.push_back({{ribbonVertices[i], ribbonVertices[i + 1], ribbonVertices[i + 2]},
                                      {highlight.outlineColor.r, highlight.outlineColor.g,
                                       highlight.outlineColor.b, highlight.outlineColor.a}});
            }
            const std::array<float, 16> ribbonView = {
                1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f};
            std::array<float, 16> ribbonProjection{};
            std::copy_n(m_state->viewProjection.m, 16, ribbonProjection.begin());
            if (!m_state->renderer.drawHighlightRibbons(commandBuffer,
                                                        *m_state->renderer.colorTarget(),
                                                        ribbonDraw, ribbonView, ribbonProjection,
                                                        error)) {
                return false;
            }
        }
    }
    if (!recordOutline(commandBuffer, *m_state->renderer.colorTarget(), selected,
                       Color4(0.25f, 0.9f, 1.0f, 1.0f), 2.0f, error) ||
        !m_state->postEffects.apply(workspace, commandBuffer,
                                               *m_state->renderer.colorTarget(), width, height,
                                               effectTime, m_state->result, error)) {
        return false;
    }
    m_state->frameSucceeded = true;
    return true;
}

bool SdlLiveScene::drawOutline(SDL_GPUCommandBuffer& commandBuffer,
                               std::span<BaseCube* const> targets,
                               const Color4& color, float thickness, std::string& error) {
    if (!m_state->frameSucceeded || !m_state->result) {
        error = "SDL scene outline requested before a successful scene frame";
        return false;
    }
    return recordOutline(commandBuffer, *m_state->result, targets, color, thickness, error);
}

bool SdlLiveScene::recordOutline(SDL_GPUCommandBuffer& commandBuffer, SDL_GPUTexture& destination,
                                std::span<BaseCube* const> targets, const Color4& color,
                                float thickness, std::string& error) {
    if (targets.empty()) {
        return true;
    }
    const std::unordered_set<const BaseCube*> targetSet(targets.begin(), targets.end());
    auto& selected = m_state->outlineDraws;
    selected.clear();
    for (const auto& mesh : m_state->meshes) {
        if (!targetSet.contains(mesh.owner)) continue;
        auto& draw = selected.emplace_back(mesh.draw);
        const Matrix4 mvp = m_state->viewProjection * mesh.model;
        std::copy_n(mvp.m, 16, draw.modelViewProjection.begin());
    }
    return selected.empty() || m_state->renderer.drawOutline(commandBuffer, destination, selected,
                                                              color, thickness, error,
                                                              m_state->effectTime);
}

bool SdlLiveScene::drawTerrainGuide(SDL_GPUCommandBuffer& commandBuffer, const Vector3& center,
                                    const Vector3& normal, float radius, std::string& error) {
    if (!m_state->frameSucceeded || !m_state->result) {
        error = "SDL terrain guide requested before a successful scene frame";
        return false;
    }
    const Vector3 n = normal.normalize();
    if (!std::isfinite(n.length()) || n.length() < 0.5f) {
        error = "SDL terrain guide requires a finite nonzero normal";
        return false;
    }
    const Vector3 worldUp(0.0f, 1.0f, 0.0f);
    const Vector3 worldForward(0.0f, 0.0f, 1.0f);
    const Vector3 reference = std::abs(Vector3::Dot(n, worldUp)) > 0.99f
        ? worldForward : worldUp;
    const Vector3 tangentU = Vector3::Cross(reference, n).normalize();
    const Vector3 tangentV = Vector3::Cross(n, tangentU);
    const Vector3 origin = center + n * 0.05f;
    Matrix4 model;
    model.m[0] = tangentU.x;
    model.m[1] = tangentU.y;
    model.m[2] = tangentU.z;
    model.m[4] = tangentV.x;
    model.m[5] = tangentV.y;
    model.m[6] = tangentV.z;
    model.m[8] = n.x;
    model.m[9] = n.y;
    model.m[10] = n.z;
    model.m[12] = origin.x;
    model.m[13] = origin.y;
    model.m[14] = origin.z;
    const Matrix4 guideMvp = m_state->viewProjection * model;
    std::array<float, 16> transform;
    std::copy_n(guideMvp.m, transform.size(), transform.begin());
    return m_state->renderer.drawTerrainGuide(commandBuffer, *m_state->result,
                                               transform, radius, error);
}

SDL_GPUTexture* SdlLiveScene::colorTarget() const {
    return m_state->result;
}

Matrix4 sdlSceneViewProjection(const User& user, float aspect) {
    return sdlPerspective(45.0f, aspect, 0.1f, 10000.0f) *
           Matrix4::LookAt(user.cpos, user.cpos + user.forward, user.up);
}

void blitSdlSceneFrame(SDL_GPUCommandBuffer& command, SDL_GPUTexture& source,
                       SDL_GPUTexture& destination, unsigned width, unsigned height) {
    SDL_GPUBlitInfo blit{};
    blit.source = {&source, 0, 0, 0, 0, width, height};
    blit.destination = {&destination, 0, 0, 0, 0, width, height};
    blit.load_op = SDL_GPU_LOADOP_DONT_CARE;
    blit.filter = SDL_GPU_FILTER_LINEAR;
    SDL_BlitGPUTexture(&command, &blit);
}

bool captureSdlSceneFrame(SdlGpuWindow& window, SdlGpuWindow::Frame& frame,
                         SDL_GPUTexture* source, unsigned width, unsigned height,
                         const std::string& outputDir, std::string& error) {
    return captureSdlFrameToPng(window, frame, source, width, height,
        std::filesystem::u8path(outputDir) / "render.png", error, true);
}

bool captureSdlFrameToPng(SdlGpuWindow& window, SdlGpuWindow::Frame& frame,
                          SDL_GPUTexture* source, unsigned width, unsigned height,
                          const std::filesystem::path& outputPath, std::string& error, bool writeRaw) {
    auto* transfer = recordReadback(window.device(), frame.command, source, width, height, error);
    if (!transfer) {
        std::string retireError;
        if (!window.submit(frame, nullptr, &retireError)) {
            error += "; " + retireError;
        }
        return false;
    }
    SDL_GPUFence* fence = nullptr;
    if (!window.submit(frame, &fence, &error)) {
        SDL_ReleaseGPUTransferBuffer(window.device(), transfer);
        return false;
    }
    return finishReadback(window.device(), transfer, fence, width, height,
                          outputPath, error, writeRaw);
}

bool captureSdlTargetToPng(SDL_GPUDevice& device, SDL_GPUCommandBuffer& command,
                           SDL_GPUTexture& source, unsigned width, unsigned height,
                           const std::filesystem::path& outputPath, std::string& error) {
    auto* transfer = recordReadback(&device, &command, &source, width, height, error);
    if (!transfer) {
        if (!SDL_SubmitGPUCommandBuffer(&command)) {
            error += std::string(". Submit failed: ") + SDL_GetError();
        }
        return false;
    }
    auto* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(&command);
    return finishReadback(&device, transfer, fence, width, height, outputPath, error);
}

int runSdlScenePreview(const std::string& scenePath,
                       const std::string& title,
                       SdlGpuDriver driver,
                       const std::optional<std::string>& captureDir,
                       bool studio) {
    const auto staged = SceneRuntime::stageSceneLoad(scenePath, {}, {});
    if (!staged) {
        std::cerr << "SDL scene preview: failed to load " << scenePath << ": " << staged.message << '\n';
        return 1;
    }
    const auto workspaces = SceneRuntime::collectWorkspaces(staged.system);
    if (workspaces.empty() || !workspaces.front()) {
        std::cerr << "SDL scene preview: scene has no Workspace: " << scenePath << '\n';
        return 1;
    }

    std::vector<SdlBasicCube> cubes;
    std::vector<PreviewGeometry> geometrySources;
    Vector3 minBounds(std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max());
    Vector3 maxBounds(std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest());
    std::size_t skipped = 0;
    for (BaseCube* cube : workspaces.front()->getRenderBaseCubes()) {
        if (!cube) {
            std::cerr << "SDL scene preview: Workspace contains an empty render entry\n";
            return 1;
        }
        const auto* mesh = dynamic_cast<const MeshCube*>(cube);
        if ((!mesh && cube->renderShapeIndex() != 0) || cube->Color.a < 1.0f) {
            ++skipped;
            continue;
        }
        if (mesh && !mesh->isUsingFallback() &&
            (mesh->cpuVertices().empty() || mesh->cpuIndices().empty())) {
            std::cerr << "SDL scene preview: MeshCube '" << mesh->Name << "' has no loaded geometry\n";
            ++skipped;
            continue;
        }
        const CFrame world = cube->getWorldCFrame();
        const Matrix4 model = world.toMatrix4() * Matrix4::Scale(cube->Size.x, cube->Size.y, cube->Size.z);
        const float halfExtent = cube->Size.length() * 0.5f;
        const Color4 color = cube->Color;
        if (!std::isfinite(halfExtent) || !std::ranges::all_of(model.m, [](float value) {
                return std::isfinite(value);
            })) {
            std::cerr << "SDL scene preview: invalid transform for Cube '" << cube->Name << "'\n";
            return 1;
        }
        if (!std::isfinite(color.r) || !std::isfinite(color.g) ||
            !std::isfinite(color.b) || !std::isfinite(color.a)) {
            std::cerr << "SDL scene preview: non-finite color for Cube '" << cube->Name << "'\n";
            return 1;
        }
        const Vector3 half(halfExtent, halfExtent, halfExtent);
        minBounds.x = std::min(minBounds.x, world.Position.x - half.x);
        minBounds.y = std::min(minBounds.y, world.Position.y - half.y);
        minBounds.z = std::min(minBounds.z, world.Position.z - half.z);
        maxBounds.x = std::max(maxBounds.x, world.Position.x + half.x);
        maxBounds.y = std::max(maxBounds.y, world.Position.y + half.y);
        maxBounds.z = std::max(maxBounds.z, world.Position.z + half.z);
        geometrySources.push_back({model, mesh});
        cubes.push_back({{}, {color.r, color.g, color.b, color.a}});
        cubes.back().castShadow = cube->shouldCastShadow(mesh && mesh->isUsingFallback());
        cubes.back().receiveShadow = !cube->Unlit;
    }
    if (skipped != 0) {
        std::cerr << "SDL scene preview: skipped " << skipped << " unsupported or transparent shapes\n";
    }

    std::vector<std::unique_ptr<PreviewTerrain>> terrains;
    for (Terrain* terrain : SceneRuntime::collectTerrains(workspaces.front().get())) {
        if (terrain->Enabled && !terrain->DataPath.empty()) {
            terrains.push_back(std::make_unique<PreviewTerrain>(*terrain));
        }
    }
    Vector3 center = cubes.empty() ? Vector3(0, 0, 0) : minBounds * 0.5f + maxBounds * 0.5f;
    constexpr float chunkWidth = CHUNK_SIZE * TerrainStreamer::BLOCK_STUD_SIZE;
    const float radius = cubes.empty() ? (terrains.empty() ? 1.0f : chunkWidth * 0.5f)
                                       : std::max(1.0f, (maxBounds - minBounds).length() * 0.5f);
    bool terrainCameraPending = cubes.empty() && !terrains.empty();
    if (terrainCameraPending) {
        center.y = terrains.front()->surfaceAtOrigin();
    }
    if (!std::isfinite(radius)) {
        std::cerr << "SDL scene preview: bounds exceed the supported camera range\n";
        return 1;
    }

    SdlGpuWindow window;
    SdlGpuWindowConfig config;
    config.title = title.c_str();
    config.width = PREVIEW_WIDTH;
    config.height = PREVIEW_HEIGHT;
    config.driver = driver;
    config.shaderFormats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL |
                           SDL_GPU_SHADERFORMAT_MSL;
    config.present = !captureDir.has_value();
    config.createWindowOffscreen = studio && captureDir.has_value();
    config.visible = !captureDir.has_value();
    std::string error;
    if (!window.initialize(config, &error)) {
        std::cerr << "SDL scene preview: GPU initialization failed: " << error << '\n';
        return 1;
    }
    SdlBasicRenderer renderer;
    if (!renderer.initialize(*window.device(), error)) {
        std::cerr << "SDL scene preview: renderer initialization failed: " << error << '\n';
        return 1;
    }
    SdlPostEffects postEffects;
    if (!postEffects.initialize(*window.device(), error)) {
        std::cerr << "SDL scene preview: post processing initialization failed: " << error << '\n';
        return 1;
    }
    std::vector<SdlBasicCube> drawItems;
    std::vector<Matrix4> drawModels;
    for (std::size_t index = 0; index < geometrySources.size(); ++index) {
        const MeshCube* mesh = geometrySources[index].mesh;
        auto item = cubes[index];
        const Matrix4& model = geometrySources[index].model;
        if (!mesh || mesh->isUsingFallback()) {
            drawItems.push_back(item);
            drawModels.push_back(model);
            continue;
        }
        std::vector<SdlBasicVertex> vertices;
        vertices.reserve(mesh->cpuVertices().size());
        for (const MeshVertex& vertex : mesh->cpuVertices()) {
            // MeshCube keeps GL-oriented UVs. The decoded SDL texture starts at its top row.
            vertices.push_back({{vertex.Position.x, vertex.Position.y, vertex.Position.z},
                                {vertex.U, 1.0f - vertex.V}});
        }
        const auto geometry = renderer.uploadMesh(vertices, mesh->cpuIndices(), error);
        if (geometry == 0) {
            std::cerr << "SDL scene preview: could not upload MeshCube '" << mesh->Name
                      << "': " << error << '\n';
            return 1;
        }
        item.geometry = geometry;
        const auto sections = mesh->cpuMaterialSections();
        const auto images = mesh->cpuEmbeddedTextures();
        std::vector<std::uint32_t> uploadedTextures(images.size());
        if (sections.empty()) {
            drawItems.push_back(item);
            drawModels.push_back(model);
        }
        std::size_t translucentSections = 0;
        for (const MeshMaterialSection& section : sections) {
            if (section.alphaMode != MeshAlphaMode::Opaque) {
                ++translucentSections;
                continue;
            }
            auto draw = item;
            draw.firstIndex = section.firstIndex;
            draw.indexCount = section.indexCount;
            draw.color[0] *= section.baseColor.r;
            draw.color[1] *= section.baseColor.g;
            draw.color[2] *= section.baseColor.b;
            if (section.textureIndex != 0) {
                if (section.textureIndex > uploadedTextures.size()) {
                    std::cerr << "SDL scene preview: invalid material texture index on '" << mesh->Name << "'\n";
                    return 1;
                }
                auto& handle = uploadedTextures[section.textureIndex - 1];
                if (handle == 0) {
                    handle = uploadEmbeddedTexture(renderer, images[section.textureIndex - 1], error);
                    if (handle == 0) {
                        std::cerr << "SDL scene preview: texture upload failed on '" << mesh->Name
                                  << "': " << error << '\n';
                        return 1;
                    }
                }
                draw.texture = handle;
            }
            drawItems.push_back(draw);
            drawModels.push_back(model);
        }
        if (translucentSections != 0) {
            std::cerr << "SDL scene preview: skipped " << translucentSections
                      << " mask/blend material sections on '" << mesh->Name << "'\n";
        }
    }

#ifdef RECUBIN_SDL_GPU_STUDIO
    std::unique_ptr<SdlPreviewImGui> studioUi;
    if (studio) {
        studioUi = std::make_unique<SdlPreviewImGui>();
        SDL_GPUTextureFormat uiFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        if (!captureDir) {
            uiFormat = SDL_GetGPUSwapchainTextureFormat(window.device(), window.window());
            if (uiFormat == SDL_GPU_TEXTUREFORMAT_INVALID) {
                error = SDL_GetError();
                std::cerr << "SDL scene preview: could not query Studio swapchain format: "
                          << error << '\n';
                return 1;
            }
        }
        if (!studioUi->initialize(*window.window(), *window.device(), uiFormat, error)) {
            std::cerr << "SDL scene preview: ImGui initialization failed: " << error << '\n';
            return 1;
        }
    }
#endif

#ifdef RECUBIN_SDL_GPU_STUDIO
    std::unique_ptr<SDL_GPUTexture, StudioTextureDeleter> studioCaptureTarget(nullptr,
                                                                                {window.device()});
#endif
    if (studio && captureDir) {
#ifdef RECUBIN_SDL_GPU_STUDIO
        studioCaptureTarget.reset(createStudioCaptureTarget(window.device(), PREVIEW_WIDTH,
                                                            PREVIEW_HEIGHT, error));
        if (!studioCaptureTarget.get()) {
            std::cerr << "SDL scene preview: cannot create Studio capture target: "
                      << error << '\n';
            return 1;
        }
#else
        std::cerr << "SDL scene preview: Studio support is not compiled in\n";
        return 1;
#endif
    }

    bool running = true;
    unsigned layoutAttempts = 0;
    unsigned previousWidth = 0;
    unsigned previousHeight = 0;
    float orbitAngle = 0.0f;
    bool cameraDirty = true;
    Matrix4 viewProjection;
    std::optional<Matrix4> lightProjection;
    const std::size_t staticDrawCount = drawItems.size();
    const Uint64 streamStart = SDL_GetTicks();
    std::cout << "SDL scene preview (" << window.driverName() << "): " << cubes.size()
              << " opaque Cube/MeshCube instances\n";
    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            bool acceptCameraInput = !captureDir.has_value();
#ifdef RECUBIN_SDL_GPU_STUDIO
            if (studioUi) {
                studioUi->processEvent(event);
                acceptCameraInput = acceptCameraInput && !studioUi->wantsKeyboard();
            }
#endif
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
                running = false;
            }
            if (acceptCameraInput && event.type == SDL_EVENT_KEY_DOWN) {
                if (event.key.key == SDLK_LEFT || event.key.key == SDLK_RIGHT) {
                    const float step = event.key.key == SDLK_LEFT ? -0.1f : 0.1f;
                    orbitAngle = std::remainder(orbitAngle + step, 2.0f * std::numbers::pi_v<float>);
                    cameraDirty = true;
                } else if (event.key.key == SDLK_HOME) {
                    orbitAngle = 0.0f;
                    cameraDirty = true;
                } else if (!terrains.empty()) {
                    switch (event.key.key) {
                    case SDLK_A: center.x -= chunkWidth; break;
                    case SDLK_D: center.x += chunkWidth; break;
                    case SDLK_W: center.z -= chunkWidth; break;
                    case SDLK_S: center.z += chunkWidth; break;
                    default: continue;
                    }
                    terrainCameraPending = false;
                    cameraDirty = true;
                }
            }
        }
        if (!running) {
            break;
        }
        drawItems.resize(staticDrawCount);
        bool terrainSettled = true;
        for (const auto& terrain : terrains) {
            if (!terrain->update(center, renderer, error)) {
                std::cerr << "SDL scene preview: Terrain '" << terrain->name() << "': " << error << '\n';
                return 1;
            }
            terrainSettled = terrain->isSettled() && terrainSettled;
        }
        if (captureDir && !terrainSettled) {
            constexpr Uint64 terrainTimeoutMs = 30000;
            if (SDL_GetTicks() - streamStart >= terrainTimeoutMs) {
                std::cerr << "SDL scene preview: timed out waiting for Terrain in " << scenePath << '\n';
                return 1;
            }
            SDL_Delay(1);
            continue;
        }
        if (terrainCameraPending && terrainSettled) {
            center.y = terrains.front()->surfaceAtOrigin();
            terrainCameraPending = false;
            cameraDirty = true;
        }
        auto frame = window.beginFrame(&error);
        if (!frame) {
            std::cerr << "SDL scene preview: frame acquisition failed: " << error << '\n';
            return 1;
        }
        const unsigned width = frame.width != 0 ? frame.width : PREVIEW_WIDTH;
        const unsigned height = frame.height != 0 ? frame.height : PREVIEW_HEIGHT;
        if (config.present && !frame.swapchain) {
            if (!window.cancel(frame, &error)) {
                std::cerr << "SDL scene preview: cannot cancel unavailable swapchain frame: " << error << '\n';
                return 1;
            }
            SDL_Delay(16);
            continue;
        }
        if (cameraDirty || width != previousWidth || height != previousHeight) {
            const float aspect = static_cast<float>(width) / static_cast<float>(height);
            const float distance = radius * std::max(1.0f, 1.0f / aspect);
            const float sine = std::sin(orbitAngle);
            const float cosine = std::cos(orbitAngle);
            const Vector3 eye = center +
                Vector3(1.35f * cosine + 1.65f * sine, 0.9f, 1.65f * cosine - 1.35f * sine) * distance;
            const Matrix4 view = Matrix4::LookAt(eye, center, Vector3(0, 1, 0));
            // The orbit preview frames the loaded scene, so center its shadow coverage there.
            lightProjection = shadowProjection(*workspaces.front(), center, (center - eye).normalize());
            const Matrix4 projection = sdlPerspective(60.0f, aspect, std::max(0.01f, distance * 0.01f),
                                                          distance * 8.0f);
            viewProjection = projection * view;
            for (std::size_t index = 0; index < drawItems.size(); ++index) {
                const Matrix4 mvp = viewProjection * drawModels[index];
                std::copy_n(mvp.m, 16, drawItems[index].modelViewProjection.begin());
                if (lightProjection) {
                    const Matrix4 shadowMvp = *lightProjection * drawModels[index];
                    std::copy_n(shadowMvp.m, 16, drawItems[index].shadowModelViewProjections[0].begin());
                }
            }
            previousWidth = width;
            previousHeight = height;
            cameraDirty = false;
        }
        std::array<Matrix4, 3> orbitShadowProjections{};
        const std::array<Matrix4, 3>* orbitShadowProjectionPtr = nullptr;
        if (lightProjection) {
            orbitShadowProjections.fill(*lightProjection);
            orbitShadowProjectionPtr = &orbitShadowProjections;
        }
        for (const auto& terrain : terrains) {
            terrain->appendDraws(viewProjection, orbitShadowProjectionPtr, drawItems);
        }
        SDL_GPUTexture* resultTexture = nullptr;
        const float effectTime = captureDir ? 0.0f : static_cast<float>(SDL_GetTicks() - streamStart) / 1000.0f;
        if (!renderer.draw(*frame.command, width, height, drawItems, error, lightProjection.has_value(),
                           {}, {}, nullptr, {}, {}, {}, nullptr, nullptr, effectTime) ||
            !postEffects.apply(*workspaces.front(), *frame.command, *renderer.colorTarget(),
                               width, height, effectTime, resultTexture, error)) {
            std::cerr << "SDL scene preview: draw failed: " << error << '\n';
            if (!window.submit(frame, nullptr, &error)) {
                std::cerr << "SDL scene preview: cannot retire failed frame: " << error << '\n';
            }
            return 1;
        }
        bool captureReady = true;
#ifdef RECUBIN_SDL_GPU_STUDIO
        if (studioUi) {
            SDL_GPUTexture* destination = captureDir ? studioCaptureTarget.get() : frame.swapchain;
            if (!studioUi->draw(*frame.command, *destination, *resultTexture, error)) {
                std::cerr << "SDL scene preview: Studio UI draw failed: " << error << '\n';
                const bool retired = frame.swapchain ? window.submit(frame, nullptr, &error)
                                                    : window.cancel(frame, &error);
                if (!retired) {
                    std::cerr << "SDL scene preview: cannot retire failed UI frame: " << error << '\n';
                }
                return 1;
            }
            resultTexture = destination;
            captureReady = studioUi->hasSceneImage();
        } else
#endif
        if (frame.swapchain) {
            blitSdlSceneFrame(*frame.command, *resultTexture, *frame.swapchain, width, height);
        }

        if (!captureDir || !captureReady) {
            if (!window.submit(frame, nullptr, &error)) {
                std::cerr << "SDL scene preview: submit failed: " << error << '\n';
                return 1;
            }
            if (captureDir && ++layoutAttempts == 8) {
                std::cerr << "SDL scene preview: ImGui did not emit the Scene image for capture\n";
                return 1;
            }
            continue;
        }
        if (!captureSdlSceneFrame(window, frame, resultTexture, width, height, *captureDir, error)) {
            std::cerr << "SDL scene preview: capture failed: " << error << '\n';
            return 1;
        }
        running = false;
    }
#ifdef RECUBIN_SDL_GPU_STUDIO
    // Destroy the UI resources while the GPU device is still alive. The
    // capture texture has a device-bound RAII deleter and is released first.
    studioCaptureTarget.reset();
    studioUi.reset();
#endif
    return 0;
}
