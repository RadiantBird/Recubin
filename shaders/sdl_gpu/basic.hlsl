struct VSInput {
    float3 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
    float3 normal : TEXCOORD3;
};

struct VSOutput {
    float4 position : SV_Position;
    float4 color : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 shadowPosition0 : TEXCOORD3;
    float4 shadowPosition1 : TEXCOORD8;
    float4 shadowPosition2 : TEXCOORD9;
    float3 worldPosition : TEXCOORD4;
    float3 localPosition : TEXCOORD5;
    float3 localNormal : TEXCOORD6;
    float3 worldNormal : TEXCOORD7;
};

cbuffer BasicUniforms : register(b0, space1) {
    column_major float4x4 modelViewProjection;
    column_major float4x4 shadowModelViewProjection[3];
    float4 color;
    float4 renderParams;
    column_major float4x4 modelMatrix;
};
struct MeshDecalUniform {
    float4 projection;
    float4 tint;
};

cbuffer ShadowUniforms : register(b0, space3) {
    float4 shadowParams;
    float4 materialParams;
    float4 faceTint;
    float4 faceUvScale;
    float4 meshDecalMinimumAndCount;
    float4 meshDecalMaximum;
    MeshDecalUniform meshDecals[8];
    float4 meshTextureMask;
    float4 meshTextureTints[6];
    float4 meshTextureUvScales[6];
};

VSOutput VSMain(VSInput input) {
    VSOutput output;
    float4 position = float4(input.position, 1.0);
    if (renderParams.w > 0.5 && input.position.y > 0.0) {
        position.y += sin(renderParams.z * 1.5 + input.position.x * 4.0 +
                          input.position.z * 4.0) * 0.06;
    }
    output.position = renderParams.x > 0.5 ? mul(shadowModelViewProjection[0], position)
                                           : mul(modelViewProjection, position);
    if (renderParams.y > 0.5) {
        output.position.z = output.position.w;
    }
    output.color = color * input.color;
    output.uv = input.uv;
    output.shadowPosition0 = mul(shadowModelViewProjection[0], position);
    output.shadowPosition1 = mul(shadowModelViewProjection[1], position);
    output.shadowPosition2 = mul(shadowModelViewProjection[2], position);
    output.worldPosition = mul(modelMatrix, position).xyz;
    output.localPosition = position.xyz;
    output.localNormal = input.normal;
    const float3 modelX = mul(modelMatrix, float4(1.0, 0.0, 0.0, 0.0)).xyz;
    const float3 modelY = mul(modelMatrix, float4(0.0, 1.0, 0.0, 0.0)).xyz;
    const float3 modelZ = mul(modelMatrix, float4(0.0, 0.0, 1.0, 0.0)).xyz;
    output.worldNormal = cross(modelY, modelZ) * input.normal.x +
                         cross(modelZ, modelX) * input.normal.y +
                         cross(modelX, modelY) * input.normal.z;
    return output;
}

#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> diffuseTexture : register(t0, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState diffuseSampler : register(s0, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float> shadowTexture : register(t1, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState shadowSampler : register(s1, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float> shadowTexture1 : register(t9, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState shadowSampler1 : register(s9, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float> shadowTexture2 : register(t10, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState shadowSampler2 : register(s10, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture0 : register(t11, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler0 : register(s11, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture1 : register(t12, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler1 : register(s12, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture2 : register(t13, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler2 : register(s13, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture3 : register(t14, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler3 : register(s14, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture4 : register(t15, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler4 : register(s15, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshTexture5 : register(t16, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshTextureSampler5 : register(s16, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> surfaceTexture : register(t2, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState surfaceSampler : register(s2, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> materialTexture : register(t3, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState materialSampler : register(s3, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> meshDecalTexture : register(t4, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState meshDecalSampler : register(s4, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> roughnessTexture : register(t5, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState roughnessSampler : register(s5, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> metallicTexture : register(t6, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState metallicSampler : register(s6, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
Texture2D<float4> normalTexture : register(t7, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState normalSampler : register(s7, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
TextureCube<float4> environmentTexture : register(t8, space2);
#ifdef __spirv__
[[vk::combinedImageSampler]]
#endif
SamplerState environmentSampler : register(s8, space2);

struct SdlLocalLight {
    float4 positionAndRange;
    float4 directionAndCutoff;
    float4 radiance;
};

cbuffer MaterialLighting : register(b1, space3) {
    float4 cameraAndLightCount;
    float4 sunDirection;
    float4 sunIrradiance;
    SdlLocalLight lights[8];
    float4 environmentParams;
    float4 shadowSplits;
    float4 shadowBlendWidths;
    float4 shadowCameraForward;
};

float sampleCascadeShadow(float4 position, uint cascade, float3 worldNormal, float3 lightDirection) {
    if (position.w <= 0.0) {
        return 1.0;
    }
    const float3 coord = position.xyz / position.w;
    const float2 uv = float2(coord.x * 0.5 + 0.5, 0.5 - coord.y * 0.5);
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || coord.z < 0.0 || coord.z > 1.0) {
        return 1.0;
    }
    const float normalLength = length(worldNormal);
    const float lightLength = length(lightDirection);
    const float3 normal = normalLength > 1e-4 ? worldNormal / normalLength : float3(0.0, 1.0, 0.0);
    const float3 light = lightLength > 1e-4 ? lightDirection / lightLength : float3(0.0, 1.0, 0.0);
    const float normalLight = saturate(dot(normal, light));
    const float bias = max(0.0012 * (1.0 - normalLight), 0.00035);
    const float2 texel = float2(1.0 / 2048.0, 1.0 / 2048.0);
    float shadowed = 0.0;
    float samples = 0.0;
    [unroll]
    for (int oy = -1; oy <= 1; ++oy) {
        [unroll]
        for (int ox = -1; ox <= 1; ++ox) {
            const float2 sampleUv = uv + float2(ox, oy) * texel;
            if (sampleUv.x < 0.0 || sampleUv.x > 1.0 || sampleUv.y < 0.0 || sampleUv.y > 1.0) {
                continue;
            }
            const float depth = cascade == 0u ? shadowTexture.Sample(shadowSampler, sampleUv) :
                                (cascade == 1u ? shadowTexture1.Sample(shadowSampler1, sampleUv) :
                                                 shadowTexture2.Sample(shadowSampler2, sampleUv));
            shadowed += coord.z - bias > depth ? 1.0 : 0.0;
            samples += 1.0;
        }
    }
    return samples > 0.0 ? 1.0 - shadowed / samples : 1.0;
}

static const float PBR_PI = 3.14159265;

float3 safeNormalize(float3 value, float3 fallback) {
    const float lengthSquared = dot(value, value);
    return lengthSquared > 1e-8 ? value * rsqrt(lengthSquared) : fallback;
}

float pbrD(float ndh, float roughness) {
    float alpha = roughness * roughness;
    float a2 = alpha * alpha;
    float d = ndh * ndh * (a2 - 1.0) + 1.0;
    return a2 / max(PBR_PI * d * d, 1e-6);
}

float pbrG(float ndv, float ndl, float roughness) {
    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    return (ndv / (ndv * (1.0 - k) + k)) * (ndl / (ndl * (1.0 - k) + k));
}

float3 pbrF(float cosTheta, float3 f0) {
    return f0 + (1.0 - f0) * pow(saturate(1.0 - cosTheta), 5.0);
}

float3 pbrEnvBrdfApprox(float3 f0, float roughness, float ndv) {
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28 * ndv)) * r.x + r.y;
    const float2 ab = float2(-1.04, 1.04) * a004 + r.zw;
    return f0 * ab.x + ab.y;
}

float3 pbrDirect(float3 n, float3 v, float3 l, float3 irradiance,
                 float3 albedo, float metallic, float roughness, float3 f0) {
    const float ndl = max(dot(n, l), 0.0);
    if (ndl <= 0.0) return 0.0;
    const float ndv = max(dot(n, v), 1e-4);
    const float3 h = safeNormalize(v + l, n);
    const float3 f = pbrF(max(dot(v, h), 0.0), f0);
    const float specular = pbrD(max(dot(n, h), 0.0), roughness) *
                           pbrG(ndv, ndl, roughness);
    const float3 kd = (1.0 - f) * (1.0 - metallic);
    return (kd * albedo + specular * f * PBR_PI / max(4.0 * ndv * ndl, 1e-4)) * irradiance * ndl;
}

struct MaterialMapping {
    float2 uvX;
    float2 uvY;
    float2 uvZ;
    float3 weights;
};

MaterialMapping materialMapping(float3 position, float3 normal, float scale) {
    const float3 p = position / max(scale, 1e-3);
    const float3 weights = pow(abs(normal), 4.0);
    MaterialMapping map;
    map.uvX = float2(p.z, 1.0 - p.y);
    map.uvY = float2(p.x, 1.0 - p.z);
    map.uvZ = float2(p.x, 1.0 - p.y);
    map.weights = weights / max(dot(weights, float3(1.0, 1.0, 1.0)), 1e-4);
    return map;
}

float3 sampleMaterialMap(Texture2D<float4> textureMap, SamplerState mapSampler, MaterialMapping map) {
    return textureMap.Sample(mapSampler, map.uvX).rgb * map.weights.x +
           textureMap.Sample(mapSampler, map.uvY).rgb * map.weights.y +
           textureMap.Sample(mapSampler, map.uvZ).rgb * map.weights.z;
}

float3 materialNormal(float3 n, float strength, MaterialMapping map) {
    if (strength == 0.0) return n;
    float3 tx = normalTexture.Sample(normalSampler, map.uvX).xyz * 2.0 - 1.0;
    float3 ty = normalTexture.Sample(normalSampler, map.uvY).xyz * 2.0 - 1.0;
    float3 tz = normalTexture.Sample(normalSampler, map.uvZ).xyz * 2.0 - 1.0;
    tx.xy *= strength;
    ty.xy *= strength;
    tz.xy *= strength;
    tx = float3(tx.xy + n.zy, abs(tx.z) * n.x);
    ty = float3(ty.xy + n.xz, abs(ty.z) * n.y);
    tz = float3(tz.xy + n.xy, abs(tz.z) * n.z);
    return safeNormalize(tx.zyx * map.weights.x + ty.xzy * map.weights.y + tz.xyz * map.weights.z, n);
}

float4 sampleMeshDecal(float4 projection, float4 tint, float layer, float2 meshUv,
                       float3 localPosition, float3 localNormal) {
    const float mode = projection.w;
    float2 uv = float2(0.0, 0.0);
    float mask = 0.0;
    if (mode < -0.5) {
        const float radius = max(projection.z, 0.0001);
        const float2 delta = float2(meshUv.x, 1.0 - meshUv.y) - projection.xy;
        mask = 1.0 - smoothstep(radius * 0.85, radius, length(delta));
        uv = delta / radius * 0.5 + 0.5;
    } else {
        const float normalLength = length(localNormal);
        const float3 normal = normalLength > 0.0001 ? localNormal / normalLength : float3(0.0, 0.0, 0.0);
        const float3 faceNormals[6] = {
            float3(0.0, 0.0, -1.0), float3(0.0, 0.0, 1.0),
            float3(0.0, 1.0, 0.0), float3(0.0, -1.0, 0.0),
            float3(1.0, 0.0, 0.0), float3(-1.0, 0.0, 0.0)};
        const float3 extent = max(meshDecalMaximum.xyz - meshDecalMinimumAndCount.xyz, 0.0001);
        const float3 local = saturate((localPosition - meshDecalMinimumAndCount.xyz) / extent);
        const uint face = min((uint)mode, 5u);
        mask = smoothstep(0.35, 0.6, dot(normal, faceNormals[face]));
        if (face == 0u) uv = float2(1.0 - local.x, local.y);
        if (face == 1u) uv = float2(local.x, local.y);
        if (face == 2u) uv = float2(1.0 - local.x, local.z);
        if (face == 3u) uv = float2(1.0 - local.x, 1.0 - local.z);
        if (face == 4u) uv = float2(1.0 - local.z, local.y);
        if (face == 5u) uv = float2(local.z, local.y);
    }
    if (mask <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    uv = saturate(uv);
    const float2 tile = float2(fmod(layer, 4.0), floor(layer / 4.0));
    const float2 pixel = clamp(uv * 256.0, 0.5, 255.5);
    const float2 atlasUv = (tile * 256.0 + float2(pixel.x, 256.0 - pixel.y)) / float2(1024.0, 512.0);
    float4 sample = meshDecalTexture.SampleLevel(meshDecalSampler, atlasUv, 0.0);
    sample.rgb *= tint.rgb;
    sample.a *= tint.a * mask;
    return sample;
}

float4 sampleMeshTextureFace(uint face, float4 tint, float2 uvScale,
                             float3 localPosition, float3 localNormal) {
    const float normalLength = length(localNormal);
    const float3 normal = normalLength > 0.0001 ? localNormal / normalLength : float3(0.0, 0.0, 0.0);
    const float3 faceNormals[6] = {
        float3(0.0, 0.0, -1.0), float3(0.0, 0.0, 1.0),
        float3(0.0, 1.0, 0.0), float3(0.0, -1.0, 0.0),
        float3(1.0, 0.0, 0.0), float3(-1.0, 0.0, 0.0)};
    const float3 extent = max(meshDecalMaximum.xyz - meshDecalMinimumAndCount.xyz, 0.0001);
    const float3 local = saturate((localPosition - meshDecalMinimumAndCount.xyz) / extent);
    float2 uv = float2(0.0, 0.0);
    const float mask = smoothstep(0.35, 0.6, dot(normal, faceNormals[face]));
    if (face == 0u) uv = float2(1.0 - local.x, local.y);
    if (face == 1u) uv = float2(local.x, local.y);
    if (face == 2u) uv = float2(1.0 - local.x, local.z);
    if (face == 3u) uv = float2(1.0 - local.x, 1.0 - local.z);
    if (face == 4u) uv = float2(1.0 - local.z, local.y);
    if (face == 5u) uv = float2(local.z, local.y);
    if (mask <= 0.0) return float4(0.0, 0.0, 0.0, 0.0);
    const float2 tiled = float2(uv.x * uvScale.x, uv.y * uvScale.y);
    float4 sample = float4(0.0, 0.0, 0.0, 0.0);
    if (face == 0u) sample = meshTexture0.Sample(meshTextureSampler0, tiled);
    if (face == 1u) sample = meshTexture1.Sample(meshTextureSampler1, tiled);
    if (face == 2u) sample = meshTexture2.Sample(meshTextureSampler2, tiled);
    if (face == 3u) sample = meshTexture3.Sample(meshTextureSampler3, tiled);
    if (face == 4u) sample = meshTexture4.Sample(meshTextureSampler4, tiled);
    if (face == 5u) sample = meshTexture5.Sample(meshTextureSampler5, tiled);
    sample.rgb *= tint.rgb;
    sample.a *= tint.a * mask;
    return sample;
}

float4 PSMain(VSOutput input) : SV_Target0 {
    float4 diffuse = diffuseTexture.Sample(diffuseSampler, input.uv);
    if (shadowParams.z >= 0.0 && diffuse.a < shadowParams.z) {
        discard;
    }
    float shadowFactor = 1.0;
    if (shadowParams.x > 0.5) {
        const float viewDepth = dot(input.worldPosition - cameraAndLightCount.xyz,
                                    shadowCameraForward.xyz);
        const bool cascadesValid = shadowSplits.w > 0.5;
        const float3 shadowNormal = input.worldNormal;
        const float3 shadowLight = sunDirection.xyz;
        if (cascadesValid && viewDepth >= 0.0 && viewDepth <= shadowSplits.z) {
            const uint cascade = viewDepth < shadowSplits.x ? 0u :
                                 (viewDepth < shadowSplits.y ? 1u : 2u);
            const float4 shadowPosition = cascade == 0u ? input.shadowPosition0 :
                                          (cascade == 1u ? input.shadowPosition1 : input.shadowPosition2);
            shadowFactor = sampleCascadeShadow(shadowPosition, cascade, shadowNormal, shadowLight);
            if (cascade > 0u) {
                const float previousSplit = cascade == 1u ? shadowSplits.x : shadowSplits.y;
                const float previousWidth = cascade == 1u ? shadowBlendWidths.x : shadowBlendWidths.y;
                if (previousWidth > 0.0 && abs(viewDepth - previousSplit) < previousWidth) {
                    const float blend = smoothstep(previousSplit - previousWidth,
                                                   previousSplit + previousWidth, viewDepth);
                    const float4 previousPosition = cascade == 1u ? input.shadowPosition0 : input.shadowPosition1;
                    shadowFactor = lerp(sampleCascadeShadow(previousPosition, cascade - 1u,
                                                            shadowNormal, shadowLight),
                                        shadowFactor, blend);
                }
            }
            if (cascade < 2u) {
                const float nextSplit = cascade == 0u ? shadowSplits.x : shadowSplits.y;
                const float nextWidth = cascade == 0u ? shadowBlendWidths.x : shadowBlendWidths.y;
                if (nextWidth > 0.0 && abs(viewDepth - nextSplit) < nextWidth) {
                    const float blend = smoothstep(nextSplit - nextWidth,
                                                   nextSplit + nextWidth, viewDepth);
                    const uint nextCascade = cascade + 1u;
                    const float4 nextPosition = nextCascade == 1u ? input.shadowPosition1 : input.shadowPosition2;
                    shadowFactor = lerp(shadowFactor,
                                        sampleCascadeShadow(nextPosition, nextCascade, shadowNormal, shadowLight),
                                        blend);
                }
            }
        } else if (!cascadesValid) {
            shadowFactor = sampleCascadeShadow(input.shadowPosition0, 0u, shadowNormal, shadowLight);
        }
        const float fragmentDistance = length(input.worldPosition - cameraAndLightCount.xyz);
        const float fadeDistance = max(environmentParams.z, 0.0);
        const float fadeWidth = max(environmentParams.w, 0.0);
        float shadowFade = 0.0;
        if (fadeWidth <= 0.0) {
            shadowFade = fragmentDistance <= fadeDistance ? 1.0 : 0.0;
        } else {
            shadowFade = 1.0 - smoothstep(max(fadeDistance - fadeWidth, 0.0),
                                         fadeDistance, fragmentDistance);
        }
        shadowFactor = lerp(1.0, shadowFactor, shadowFade);
    }
    float4 result = input.color * diffuse;
    if (shadowParams.y > 1.5) {
        float2 faceUv = float2(input.uv.x * faceUvScale.x,
                               1.0 - (1.0 - input.uv.y) * faceUvScale.y);
        float4 overlay = surfaceTexture.Sample(surfaceSampler, faceUv);
        result.rgb = lerp(result.rgb, overlay.rgb * faceTint.rgb, overlay.a * faceTint.a);
    }
    const uint meshTextureMaskBits = (uint)meshTextureMask.x;
    [unroll]
    for (uint face = 0u; face < 6u; ++face) {
        if ((meshTextureMaskBits & (1u << face)) == 0u) continue;
        const float4 overlay = sampleMeshTextureFace(face, meshTextureTints[face],
                                                     meshTextureUvScales[face].xy,
                                                     input.localPosition, input.localNormal);
        result.rgb = lerp(result.rgb, overlay.rgb, overlay.a);
    }
    const uint meshDecalCount = min((uint)meshDecalMinimumAndCount.w, 8u);
    for (uint i = 0u; i < meshDecalCount; ++i) {
        const float4 decal = sampleMeshDecal(meshDecals[i].projection, meshDecals[i].tint,
                                              (float)i, input.uv, input.localPosition,
                                              input.localNormal);
        result.rgb = lerp(result.rgb, decal.rgb, decal.a);
    }
    const uint materialFlags = (uint)max(meshDecalMaximum.w, 0.0);
    const bool usePbr = (materialFlags & 1u) != 0u;
    const bool unlit = (materialFlags & 16u) != 0u;
    float3 normal = float3(0.0, 0.0, 1.0);
    MaterialMapping map = (MaterialMapping)0;
    {
        const float3 geometric = cross(ddx(input.worldPosition), ddy(input.worldPosition));
        const float3 faceNormal = safeNormalize(geometric, normal);
        normal = safeNormalize(input.worldNormal, faceNormal);
        if (usePbr || materialParams.y > 0.5) {
            map = materialMapping(input.worldPosition, normal, materialParams.x);
        }
        if (materialParams.y > 0.5) {
            result.rgb *= sampleMaterialMap(materialTexture, materialSampler, map);
        }
    }
    if (shadowParams.y > 0.5 && shadowParams.y < 1.5) {
        float4 overlay = surfaceTexture.Sample(surfaceSampler, input.uv);
        result.rgb = result.rgb * (1.0 - overlay.a) + overlay.rgb;
    }
    if (shadowParams.w < 0.5) {
        result.a = input.color.a;
    }
    if (unlit) {
        return result;
    }
    if (usePbr) {
        const float3 view = safeNormalize(cameraAndLightCount.xyz - input.worldPosition,
                                          float3(0.0, 0.0, 1.0));
        if (dot(normal, view) < 0.0) normal = -normal;
        float metallic = materialParams.z;
        float roughness = materialParams.w;
        if ((materialFlags & 4u) != 0u) {
            metallic *= sampleMaterialMap(metallicTexture, metallicSampler, map).r;
        }
        if ((materialFlags & 2u) != 0u) {
            roughness *= sampleMaterialMap(roughnessTexture, roughnessSampler, map).r;
        }
        if ((materialFlags & 8u) != 0u) {
            normal = materialNormal(normal, faceUvScale.w, map);
        }
        metallic = saturate(metallic);
        roughness = clamp(roughness, 0.045, 1.0);
        const float3 albedo = result.rgb;
        const float reflectance = saturate(faceUvScale.z);
        const float dielectric = 0.16 * reflectance * reflectance;
        const float3 f0 = lerp(float3(dielectric, dielectric, dielectric), albedo, metallic);
        float3 lightingResult = albedo * (1.0 - metallic) * 0.3;
        const float3 sunL = safeNormalize(sunDirection.xyz, float3(0.0, 1.0, 0.0));
        lightingResult += pbrDirect(normal, view, sunL,
                                    sunIrradiance.rgb * shadowFactor,
                                    albedo, metallic, roughness, f0);
        const uint lightCount = min((uint)max(cameraAndLightCount.w, 0.0), 8u);
        for (uint i = 0u; i < lightCount; ++i) {
            const float3 toLight = lights[i].positionAndRange.xyz - input.worldPosition;
            const float distanceToLight = length(toLight);
            const float3 lightDirection = toLight / max(distanceToLight, 1e-4);
            float attenuation = saturate(1.0 - distanceToLight /
                                         max(lights[i].positionAndRange.w, 1e-4));
            attenuation *= attenuation;
            if (lights[i].directionAndCutoff.w > -1.5) {
                const float cone = dot(-lightDirection,
                                       safeNormalize(lights[i].directionAndCutoff.xyz,
                                                     float3(0.0, -1.0, 0.0)));
                attenuation *= step(lights[i].directionAndCutoff.w, cone);
            }
            lightingResult += pbrDirect(normal, view, lightDirection,
                                        lights[i].radiance.rgb * attenuation,
                                        albedo, metallic, roughness, f0);
        }
        const float ndv = max(dot(normal, view), 1e-4);
        const float3 reflection = reflect(-view, normal);
        const float3 prefiltered = environmentTexture.SampleLevel(
            environmentSampler, reflection, roughness * environmentParams.y).rgb;
        lightingResult += prefiltered * pbrEnvBrdfApprox(f0, roughness, ndv) * environmentParams.x;
        result.rgb = lightingResult;
        return result;
    }
    const float3 lambertNormal = safeNormalize(normal, float3(0.0, 0.0, 1.0));
    float3 lambertLighting = float3(0.3, 0.3, 0.3);
    const float3 sunL = safeNormalize(sunDirection.xyz, float3(0.0, 1.0, 0.0));
    lambertLighting += max(dot(lambertNormal, sunL), 0.0) *
                       sunIrradiance.rgb * shadowFactor;
    const uint lightCount = min((uint)max(cameraAndLightCount.w, 0.0), 8u);
    for (uint i = 0u; i < lightCount; ++i) {
        const float3 toLight = lights[i].positionAndRange.xyz - input.worldPosition;
        const float distanceToLight = length(toLight);
        const float3 lightDirection = toLight / max(distanceToLight, 1e-4);
        float attenuation = saturate(1.0 - distanceToLight /
                                     max(lights[i].positionAndRange.w, 1e-4));
        attenuation *= attenuation;
        if (lights[i].directionAndCutoff.w > -1.5) {
            const float cone = dot(-lightDirection,
                                   safeNormalize(lights[i].directionAndCutoff.xyz,
                                                 float3(0.0, -1.0, 0.0)));
            attenuation *= step(lights[i].directionAndCutoff.w, cone);
        }
        lambertLighting += max(dot(lambertNormal, lightDirection), 0.0) *
                           lights[i].radiance.rgb * attenuation;
    }
    result.rgb *= lambertLighting;
    return result;
}
