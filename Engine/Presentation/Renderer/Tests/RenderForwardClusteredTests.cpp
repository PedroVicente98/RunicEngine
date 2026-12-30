// REN-6 (checkpoint 1, step 6, part 3): Godot's RenderForwardClustered geometry instances, surface caches, render
// lists, pipeline requirements and shadow passes (forward_clustered/render_forward_clustered.cpp). The tests reach the
// renderer's private state through RenderForwardClusteredTestAccess (D130).

#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneCull.hpp"
#include "Scene/SceneMath.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/MeshStorage.hpp"
#include "Storage/RenderDataRd.hpp"
#include "Storage/RenderSceneBuffers.hpp"
#include "Storage/RenderSceneBuffersRd.hpp"
#include "Storage/RenderSceneDataRd.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/SurfaceArrays.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "Storage/Utilities.hpp"

#include "Color.hpp"
#include "RendererLtcLut.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// The renderer's private parts the tests read (RenderForwardClustered names it a friend).
struct RenderForwardClusteredTestAccess {
    using Instance = RenderForwardClustered::GeometryInstanceForwardClustered;
    using SurfaceCache = RenderForwardClustered::GeometryInstanceSurfaceDataCache;
    using RenderList = RenderForwardClustered::RenderList;
    using PassMode = RenderForwardClustered::PassMode;
    using BufferData = RenderForwardClustered::RenderBufferDataForwardClustered;

    static constexpr std::uint32_t kPassDepth = SurfaceCache::FLAG_PASS_DEPTH;
    static constexpr std::uint32_t kPassOpaque = SurfaceCache::FLAG_PASS_OPAQUE;
    static constexpr std::uint32_t kPassAlpha = SurfaceCache::FLAG_PASS_ALPHA;
    static constexpr std::uint32_t kPassShadow = SurfaceCache::FLAG_PASS_SHADOW;
    static constexpr std::uint32_t kPassMask = kPassDepth | kPassOpaque | kPassAlpha | kPassShadow;

    static Instance &InstanceOf(RenderGeometryInstance *geometry) { return *static_cast<Instance *>(geometry); }

    // The instance's surface caches, as Godot links them (the last added first).
    static std::vector<SurfaceCache *> Caches(RenderGeometryInstance *geometry) {
        std::vector<SurfaceCache *> caches;
        for (SurfaceCache *cache = InstanceOf(geometry).surfaceCaches; cache != nullptr; cache = cache->next) {
            caches.push_back(cache);
        }
        return caches;
    }
    static bool IsDirty(RenderGeometryInstance *geometry) { return InstanceOf(geometry).dirtyListElement.InList(); }
    static int TransformStatus(RenderGeometryInstance *geometry) { return InstanceOf(geometry).transformStatus; }
    static int Moved() { return Instance::MOVED; }
    static int Teleported() { return Instance::TELEPORTED; }
    static const Math::Mat4 &PrevTransform(RenderGeometryInstance *geometry) {
        return InstanceOf(geometry).prevTransform;
    }
    static std::uint64_t PrevTransformChangeFrame(RenderGeometryInstance *geometry) {
        return InstanceOf(geometry).prevTransformChangeFrame;
    }

    static void UpdateDirtyGeometryInstances(RenderForwardClustered &forward) {
        forward.UpdateDirtyGeometryInstances();
    }
    static bool Uses16BitShadows(const RenderForwardClustered &forward) {
        return forward.m_GlobalPipelineDataRequired.bits.use16BitShadows;
    }
    static bool Uses32BitShadows(const RenderForwardClustered &forward) {
        return forward.m_GlobalPipelineDataRequired.bits.use32BitShadows;
    }
    static std::uint32_t TextureSamples(const RenderForwardClustered &forward) {
        return forward.m_GlobalPipelineDataRequired.bits.textureSamples;
    }

    // _fill_render_list for the color pass, the lists sorted as _render_scene sorts them, then _fill_instance_data.
    static void FillColorLists(RenderForwardClustered &forward, const RenderDataRd &renderData) {
        forward.FillRenderList(RenderForwardClustered::RENDER_LIST_OPAQUE, &renderData,
                               RenderForwardClustered::PASS_MODE_COLOR);
        forward.m_RenderList[RenderForwardClustered::RENDER_LIST_OPAQUE].SortByKey();
        forward.m_RenderList[RenderForwardClustered::RENDER_LIST_MOTION].SortByKey();
        forward.m_RenderList[RenderForwardClustered::RENDER_LIST_ALPHA].SortByReverseDepthAndPriority();
        int *info = renderData.renderInfo->info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE];
        forward.FillInstanceData(RenderForwardClustered::RENDER_LIST_OPAQUE, info);
        forward.FillInstanceData(RenderForwardClustered::RENDER_LIST_MOTION, info);
        forward.FillInstanceData(RenderForwardClustered::RENDER_LIST_ALPHA, info);
    }
    static const RenderList &Opaque(const RenderForwardClustered &forward) {
        return forward.m_RenderList[RenderForwardClustered::RENDER_LIST_OPAQUE];
    }
    static const RenderList &Alpha(const RenderForwardClustered &forward) {
        return forward.m_RenderList[RenderForwardClustered::RENDER_LIST_ALPHA];
    }

    // _render_shadow_begin, _render_shadow_append, _render_shadow_process and _render_shadow_end.
    static void RenderShadowBegin(RenderForwardClustered &forward) { forward.RenderShadowBegin(); }
    static void RenderShadowAppend(RenderForwardClustered &forward, FramebufferId framebuffer,
                                   const std::vector<RenderGeometryInstance *> &instances, const Math::Mat4 &projection,
                                   const Math::Rect2i &rect, bool end, RenderingServerTypes::RenderInfo *renderInfo) {
        // As _pre_opaque_render appends a directional split: zfar the light's range, no bias, pancaked, flipped, the
        // region not cleared and the pass not begun here.
        constexpr float kRange = 10.0f;
        forward.RenderShadowAppend(framebuffer, instances, projection, Math::Mat4(1.0f), kRange, 0.0f, 0.0f, false,
                                   false, false, true, 1.0f, 0.0f, rect, true, false, false, end, renderInfo,
                                   Math::IVec2(64), Math::Mat4(1.0f));
    }
    static void RenderShadowProcess(RenderForwardClustered &forward) { forward.RenderShadowProcess(); }
    static void RenderShadowEnd(RenderForwardClustered &forward) { forward.RenderShadowEnd(); }
    static std::size_t ShadowPassCount(const RenderForwardClustered &forward) {
        return forward.m_SceneState.shadowPasses.size();
    }
    static const RenderForwardClustered::SceneState::ShadowPass &ShadowPass(const RenderForwardClustered &forward,
                                                                            std::size_t index) {
        return forward.m_SceneState.shadowPasses[index];
    }
    // The constructor's lookup textures, the LTC tables' textures and the base set update_render_base_uniform_set
    // makes.
    static TextureId BestFitNormal(const RenderForwardClustered &forward) { return forward.m_BestFitNormal.texture; }
    static ShaderId BestFitNormalShader(const RenderForwardClustered &forward) {
        return forward.m_BestFitNormal.shader;
    }
    static ComputePipelineId BestFitNormalPipeline(const RenderForwardClustered &forward) {
        return forward.m_BestFitNormal.pipeline;
    }
    static TextureId Dfg(const RenderForwardClustered &forward) { return forward.m_DfgLut.texture; }
    static Core::Rid LtcLut1(const RenderForwardClustered &forward) { return forward.m_Ltc.lut1Texture; }
    static Core::Rid LtcLut2(const RenderForwardClustered &forward) { return forward.m_Ltc.lut2Texture; }
    static void UpdateRenderBaseUniformSet(RenderForwardClustered &forward) { forward.UpdateRenderBaseUniformSet(); }
    static UniformSetId BaseUniformSet(const RenderForwardClustered &forward) { return forward.m_RenderBaseUniformSet; }
    static bool DebugDrawCanUseEffects(RSE::ViewportDebugDraw mode) {
        return RenderForwardClustered::DebugDrawCanUseEffects(mode);
    }

    static std::size_t SecondaryElements(const RenderForwardClustered &forward) {
        return forward.m_RenderList[RenderForwardClustered::RENDER_LIST_SECONDARY].elements.size();
    }
};

// The scene data's private UBO layout and flags (RenderSceneDataRd names it a friend).
struct RenderSceneDataRdTestAccess {
    using Ubo = RenderSceneDataRd::Ubo;
    static constexpr std::uint32_t kUseAmbientLight = RenderSceneDataRd::SCENE_DATA_FLAGS_USE_AMBIENT_LIGHT;
    static constexpr std::uint32_t kUseAmbientCubemap = RenderSceneDataRd::SCENE_DATA_FLAGS_USE_AMBIENT_CUBEMAP;
    static constexpr std::uint32_t kUseReflectionColor = RenderSceneDataRd::SCENE_DATA_FLAGS_USE_REFLECTION_COLOR;
    static constexpr std::uint32_t kUseRoughnessLimiter = RenderSceneDataRd::SCENE_DATA_FLAGS_USE_ROUGHNESS_LIMITER;
    static constexpr std::uint32_t kUseFog = RenderSceneDataRd::SCENE_DATA_FLAGS_USE_FOG;
};

} // namespace Runic::Renderer::Detail

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

using Access = RenderForwardClusteredTestAccess;
using UboAccess = RenderSceneDataRdTestAccess;

namespace {

// The storages, the scene shader and the forward renderer, made as the scene renderer makes them.
struct Forward {
    explicit Forward(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), uniformSets(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebuffers), materials(device.GetRenderingDevice(), textures),
          meshes(device.GetRenderingDevice()), utilities(device.GetRenderingDevice(), textures, materials, meshes),
          sceneShader(device), cameraAttributes(std::string(kRenderingMethodForwardPlus)),
          forward(device, textures, materials, meshes, utilities, cameraAttributes, framebuffers, sceneShader) {}

    // The scene shader with the renderer's defines, then the renderer's GPU state and its pipeline requirements, then
    // the scene renderer's init (RendererCompositorRD's order).
    bool Initialize() {
        if (!sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()) ||
            !static_cast<bool>(forward.Initialize())) {
            return false;
        }
        forward.Init();
        return true;
    }

    FramebufferCacheRd framebuffers;
    UniformSetCacheRd uniformSets;
    TextureStorage textures;
    MaterialStorage materials;
    MeshStorage meshes;
    Utilities utilities;
    SceneShaderForwardClustered sceneShader;
    RendererCameraAttributes cameraAttributes;
    RenderForwardClustered forward;
};

constexpr const char *kOpaqueCode = R"(shader_type spatial;

void fragment() {
	ALBEDO = vec3(0.5);
}
)";
constexpr const char *kAlphaCode = R"(shader_type spatial;
render_mode blend_mix;

void fragment() {
	ALBEDO = vec3(0.5);
	ALPHA = 0.5;
}
)";

constexpr const char *kUv2Code = R"(shader_type spatial;
render_mode cull_disabled;

void fragment() {
	ALBEDO = vec3(0.25, 0.5, 0.75);
}
)";

Core::Rid CreateShader(MaterialStorage &materials, const std::string &code) {
    const Core::Rid shader = materials.ShaderAllocate();
    materials.ShaderInitialize(shader);
    materials.ShaderSetPathHint(shader, "engine:test_forward.gdshader");
    materials.ShaderSetCode(shader, code);
    return shader;
}

Core::Rid CreateMaterial(MaterialStorage &materials, Core::Rid shader) {
    const Core::Rid material = materials.MaterialAllocate();
    materials.MaterialInitialize(material);
    materials.MaterialSetShader(material, shader);
    return material;
}

// A quad in the XY plane facing +Z with normals and tangents, its surface drawn with material.
Core::Rid QuadMesh(MeshStorage &meshes, Core::Rid material) {
    SurfaceArrays arrays;
    arrays[RSE::ARRAY_VERTEX] = std::vector<Math::Vec3>{{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    arrays[RSE::ARRAY_NORMAL] = std::vector<Math::Vec3>(4, Math::Vec3(0, 0, 1));
    arrays[RSE::ARRAY_TANGENT] = std::vector<float>{1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 1};
    arrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>{0, 2, 1, 0, 3, 2};
    const Core::Rid mesh = meshes.MeshAllocate();
    meshes.MeshInitialize(mesh);
    MeshAddSurfaceFromArrays(meshes, mesh, RSE::PRIMITIVE_TRIANGLES, arrays);
    meshes.MeshSurfaceSetMaterial(mesh, 0, material);
    return mesh;
}

Math::Mat4 Translation(const Math::Vec3 &t) {
    Math::Mat4 m(1.0f);
    m[3] = Math::Vec4(t, 1.0f);
    return m;
}

// A geometry instance for the mesh, set up as the scene renderer sets one up (Godot's instance_set_base).
RenderGeometryInstance *Place(Forward &f, Core::Rid mesh, const Math::Mat4 &transform,
                              Core::Rid materialOverride = Core::Rid()) {
    RenderGeometryInstance *geometry = f.forward.GeometryInstanceCreate(mesh);
    if (geometry != nullptr) {
        SceneCull::SetupGeometryInstance(*geometry, materialOverride, transform, f.meshes.MeshGetAabb(mesh));
    }
    return geometry;
}

std::uint32_t PassFlags(Access::SurfaceCache *cache) { return cache->flags & Access::kPassMask; }

// best_fit_normal.glsl's error, on the CPU: how far 8-bit quantization moves the normal scaled to the length t, over t.
float BestFitNormalError(const Math::Vec3 &normal, float t) {
    const Math::Vec3 scaled = normal * t;
    float error = 0.0f;
    for (int c = 0; c < 3; c++) {
        const float quantized =
            std::round(std::clamp(scaled[c] * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f) * (1.0f / 255.0f) * 2.0f - 1.0f;
        error = std::max(error, std::abs((quantized - scaled[c]) / t));
    }
    return error;
}

// An environment as the scene renderer makes Phase A's: a color background, the ambient light's color with its
// energy and sky contribution, the background's reflections.
Core::Rid ColorEnvironment(RenderForwardClustered &forward, const Color &background, const Color &ambient, float energy,
                           float skyContribution) {
    const Core::Rid env = forward.EnvironmentAllocate();
    forward.EnvironmentInitialize(env);
    forward.EnvironmentSetBackground(env, RSE::ENV_BG_COLOR);
    forward.EnvironmentSetBgColor(env, background);
    forward.EnvironmentSetAmbientLight(env, ambient, RSE::ENV_AMBIENT_SOURCE_COLOR, energy, skyContribution,
                                       RSE::ENV_REFLECTION_SOURCE_BG);
    return env;
}

} // namespace

TEST(RenderForwardClustered, ASurfaceCacheTakesItsMaterialsPassesAndSortKey) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        f.forward.Update();
        const Core::Rid opaqueShader = CreateShader(f.materials, kOpaqueCode);
        const Core::Rid alphaShader = CreateShader(f.materials, kAlphaCode);
        const Core::Rid opaque = CreateMaterial(f.materials, opaqueShader);
        const Core::Rid alpha = CreateMaterial(f.materials, alphaShader);
        const Core::Rid nextPass = CreateMaterial(f.materials, alphaShader);
        const Core::Rid overlay = CreateMaterial(f.materials, alphaShader);
        const Core::Rid mesh = QuadMesh(f.meshes, opaque);

        RenderGeometryInstance *geometry = Place(f, mesh, Math::Mat4(1.0f));
        ASSERT_NE(geometry, nullptr);
        EXPECT_TRUE(Access::IsDirty(geometry));
        Access::UpdateDirtyGeometryInstances(f.forward);
        EXPECT_FALSE(Access::IsDirty(geometry));

        // The surface's own material: an opaque surface draws in the opaque, depth and shadow passes.
        std::vector<Access::SurfaceCache *> caches = Access::Caches(geometry);
        ASSERT_EQ(caches.size(), 1u);
        EXPECT_EQ(PassFlags(caches[0]), Access::kPassOpaque | Access::kPassDepth | Access::kPassShadow);
        EXPECT_EQ(caches[0]->sort.fields.surfaceIndex, 0u);
        EXPECT_EQ(caches[0]->sort.fields.geometryId, mesh.GetLocalIndex());
        EXPECT_EQ(caches[0]->sort.fields.shaderId, f.materials.MaterialGetShaderId(opaque));
        EXPECT_EQ(std::uint32_t(caches[0]->sort.fields.materialIdLo), opaque.GetLocalIndex() & 0x00FFFFFFu);
        EXPECT_EQ(caches[0]->owner, &Access::InstanceOf(geometry));

        // The override replaces it: a transparent material draws in the alpha pass only.
        geometry->SetMaterialOverride(alpha);
        EXPECT_TRUE(Access::IsDirty(geometry));
        EXPECT_TRUE(Access::Caches(geometry).empty()); // marking dirty clears the caches
        Access::UpdateDirtyGeometryInstances(f.forward);
        caches = Access::Caches(geometry);
        ASSERT_EQ(caches.size(), 1u);
        EXPECT_EQ(PassFlags(caches[0]), Access::kPassAlpha);

        // A next pass adds a cache after the material's (linked first), and the overlay one more.
        f.materials.MaterialSetNextPass(alpha, nextPass);
        EXPECT_TRUE(Access::IsDirty(geometry)); // the material's change reaches its instances
        Access::UpdateDirtyGeometryInstances(f.forward);
        caches = Access::Caches(geometry);
        ASSERT_EQ(caches.size(), 2u);
        EXPECT_EQ(std::uint32_t(caches[0]->sort.fields.materialIdLo), nextPass.GetLocalIndex() & 0x00FFFFFFu);
        EXPECT_EQ(std::uint32_t(caches[1]->sort.fields.materialIdLo), alpha.GetLocalIndex() & 0x00FFFFFFu);
        geometry->SetMaterialOverlay(overlay);
        Access::UpdateDirtyGeometryInstances(f.forward);
        caches = Access::Caches(geometry);
        ASSERT_EQ(caches.size(), 3u);
        EXPECT_EQ(std::uint32_t(caches[0]->sort.fields.materialIdLo), overlay.GetLocalIndex() & 0x00FFFFFFu);

        // The mesh's change reaches it too: a cleared mesh has no surface left to draw.
        f.meshes.MeshClear(mesh);
        EXPECT_TRUE(Access::IsDirty(geometry));
        Access::UpdateDirtyGeometryInstances(f.forward);
        EXPECT_TRUE(Access::Caches(geometry).empty());

        f.forward.GeometryInstanceFree(geometry);
        f.meshes.MeshFree(mesh);
        for (const Core::Rid material : {overlay, nextPass, alpha, opaque}) {
            f.materials.MaterialFree(material);
        }
        f.materials.ShaderFree(alphaShader);
        f.materials.ShaderFree(opaqueShader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, ListsRepeatEqualSurfacesAndSortTheAlphaByPriorityThenDepth) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        f.forward.Update();
        const Core::Rid opaqueShader = CreateShader(f.materials, kOpaqueCode);
        const Core::Rid alphaShader = CreateShader(f.materials, kAlphaCode);
        const Core::Rid opaque = CreateMaterial(f.materials, opaqueShader);
        const Core::Rid alphaLow = CreateMaterial(f.materials, alphaShader);
        const Core::Rid alphaHigh = CreateMaterial(f.materials, alphaShader);
        f.materials.MaterialSetRenderPriority(alphaHigh, 1);
        const Core::Rid mesh = QuadMesh(f.meshes, opaque);
        f.utilities.UpdateDirtyResources();

        // Three opaque instances of one mesh and material; three transparent ones: two at priority 0, near and far,
        // and one at priority 1, nearest.
        std::vector<RenderGeometryInstance *> instances = {
            Place(f, mesh, Translation({0, 0, -5})),           Place(f, mesh, Translation({2, 0, -5})),
            Place(f, mesh, Translation({-2, 0, -5})),          Place(f, mesh, Translation({0, 0, -4}), alphaLow),
            Place(f, mesh, Translation({0, 0, -8}), alphaLow), Place(f, mesh, Translation({0, 0, -2}), alphaHigh),
        };
        for (RenderGeometryInstance *geometry : instances) {
            ASSERT_NE(geometry, nullptr);
        }

        RenderSceneDataRd sceneData;
        sceneData.camTransform = Math::Mat4(1.0f);
        sceneData.camProjection = Perspective(70.0f, 1.0f, 0.05f, 100.0f);
        sceneData.viewCount = 1;
        sceneData.viewProjection[0] = sceneData.camProjection;
        sceneData.lodDistanceMultiplier = LodMultiplier(sceneData.camProjection);
        RenderingServerTypes::RenderInfo renderInfo;
        RenderDataRd renderData;
        renderData.sceneData = &sceneData;
        renderData.instances = &instances;
        renderData.renderInfo = &renderInfo;
        Access::FillColorLists(f.forward, renderData);

        // The opaque surfaces sort together and draw as one instanced call: the first of the run repeats it three
        // times.
        const Access::RenderList &opaqueList = Access::Opaque(f.forward);
        ASSERT_EQ(opaqueList.elements.size(), 3u);
        EXPECT_EQ(opaqueList.elementInfo[0].repeat, 3u);
        EXPECT_EQ(opaqueList.elementInfo[1].repeat, 2u);
        EXPECT_EQ(opaqueList.elementInfo[2].repeat, 1u);

        // The alpha list: by priority, then the farthest first.
        const Access::RenderList &alphaList = Access::Alpha(f.forward);
        ASSERT_EQ(alphaList.elements.size(), 3u);
        EXPECT_EQ(alphaList.elements[0]->owner, &Access::InstanceOf(instances[4]));
        EXPECT_EQ(alphaList.elements[1]->owner, &Access::InstanceOf(instances[3]));
        EXPECT_EQ(alphaList.elements[2]->owner, &Access::InstanceOf(instances[5]));

        // Godot's render info: every element is an object, each run of repeats one draw call, and each surface's two
        // triangles are counted while the color pass fills its lists.
        const int *visible = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_VISIBLE];
        EXPECT_EQ(visible[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME], 6);
        EXPECT_EQ(visible[RSE::VIEWPORT_RENDER_INFO_DRAW_CALLS_IN_FRAME], 4);
        EXPECT_EQ(visible[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME], 12);

        for (RenderGeometryInstance *geometry : instances) {
            f.forward.GeometryInstanceFree(geometry);
        }
        f.meshes.MeshFree(mesh);
        for (const Core::Rid material : {alphaHigh, alphaLow, opaque}) {
            f.materials.MaterialFree(material);
        }
        f.materials.ShaderFree(alphaShader);
        f.materials.ShaderFree(opaqueShader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, ShadowPassesTakeTheirSliceOfTheSecondaryListAndDraw) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        f.forward.Update();
        const Core::Rid opaqueShader = CreateShader(f.materials, kOpaqueCode);
        const Core::Rid alphaShader = CreateShader(f.materials, kAlphaCode);
        const Core::Rid opaque = CreateMaterial(f.materials, opaqueShader);
        const Core::Rid alpha = CreateMaterial(f.materials, alphaShader);
        const Core::Rid mesh = QuadMesh(f.meshes, opaque);
        f.utilities.UpdateDirtyResources();

        // Two casters and a transparent instance, which casts nothing (no FLAG_PASS_SHADOW).
        std::vector<RenderGeometryInstance *> casters = {
            Place(f, mesh, Translation({0, 0, -2})),
            Place(f, mesh, Translation({1, 0, -3})),
            Place(f, mesh, Translation({0, 1, -3}), alpha),
        };
        for (RenderGeometryInstance *geometry : casters) {
            ASSERT_NE(geometry, nullptr);
        }

        // A 16-bit depth atlas, as the renderer's directional one.
        TextureFormat format;
        format.format = DataFormat::D16Unorm;
        format.width = 1024;
        format.height = 1024;
        format.usageBits = TextureUsageBits(TextureUsage::Sampling | TextureUsage::DepthStencilAttachment);
        const TextureId atlasTexture = test.device->TextureCreate(format, TextureView());
        ASSERT_TRUE(atlasTexture.IsValid());
        const FramebufferId atlas = test.device->FramebufferCreate({atlasTexture});
        ASSERT_TRUE(atlas.IsValid());
        const Math::Mat4 projection = Orthogonal(-4.0f, 4.0f, -4.0f, 4.0f, 0.0f, 10.0f);
        RenderingServerTypes::RenderInfo renderInfo;
        const Math::Rect2i left{{0, 0}, {512, 1024}};
        const Math::Rect2i right{{512, 0}, {512, 1024}};

        // As _pre_opaque_render draws a directional light's splits: the atlas cleared once, then each split appended
        // without clearing its region, the last one closing the pass.
        test.device->DrawListBegin(atlas, DrawFlags::ClearDepth, {}, 0.0f);
        test.device->DrawListEnd();
        Access::RenderShadowBegin(f.forward);
        Access::RenderShadowAppend(f.forward, atlas, casters, projection, left, false, &renderInfo);
        Access::RenderShadowAppend(f.forward, atlas, casters, projection, right, true, &renderInfo);
        ASSERT_EQ(Access::ShadowPassCount(f.forward), 2u);
        const auto &first = Access::ShadowPass(f.forward, 0);
        const auto &second = Access::ShadowPass(f.forward, 1);
        EXPECT_EQ(first.elementFrom, 0u);
        EXPECT_EQ(first.elementCount, 2u);
        EXPECT_EQ(second.elementFrom, 2u);
        EXPECT_EQ(second.elementCount, 2u);
        EXPECT_EQ(Access::SecondaryElements(f.forward), 4u);
        EXPECT_EQ(first.rect, left);
        EXPECT_EQ(second.rect, right);
        EXPECT_FALSE(first.clearDepth);
        EXPECT_TRUE(first.flipCull); // flip_y flips the cull
        EXPECT_NE(first.uniformBufferIndex, second.uniformBufferIndex);

        const int *shadow = renderInfo.info[RSE::VIEWPORT_RENDER_INFO_TYPE_SHADOW];
        EXPECT_EQ(shadow[RSE::VIEWPORT_RENDER_INFO_OBJECTS_IN_FRAME], 4);
        // Godot counts every surface's primitives before it picks the pass: the transparent one's too.
        EXPECT_EQ(shadow[RSE::VIEWPORT_RENDER_INFO_PRIMITIVES_IN_FRAME], 12);

        // _render_shadow_process makes each pass's uniform set; _render_shadow_end draws them.
        Access::RenderShadowProcess(f.forward);
        EXPECT_TRUE(Access::ShadowPass(f.forward, 0).rpUniformSet.IsValid());
        Access::RenderShadowEnd(f.forward);
        SubmitAndSync(*test.device);
        test.device->FreeRid(atlas);
        test.device->FreeRid(atlasTexture);

        for (RenderGeometryInstance *geometry : casters) {
            f.forward.GeometryInstanceFree(geometry);
        }
        f.meshes.MeshFree(mesh);
        f.materials.MaterialFree(alpha);
        f.materials.MaterialFree(opaque);
        f.materials.ShaderFree(alphaShader);
        f.materials.ShaderFree(opaqueShader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, PipelineRequirementsAndTheRenderersAnswers) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());

        // _update_global_pipeline_data_requirements_from_project: both shadow atlases are 16-bit by default, and the
        // 3D MSAA is off (one sample).
        f.forward.Update();
        EXPECT_TRUE(Access::Uses16BitShadows(f.forward));
        EXPECT_FALSE(Access::Uses32BitShadows(f.forward));
        EXPECT_EQ(Access::TextureSamples(f.forward), std::uint32_t(TextureSamples::Samples1));

        // mesh_generate_pipelines compiles the mesh's pipelines ahead and waits for them.
        const Core::Rid shader = CreateShader(f.materials, kOpaqueCode);
        const Core::Rid material = CreateMaterial(f.materials, shader);
        const Core::Rid mesh = QuadMesh(f.meshes, material);
        const std::uint32_t before = f.forward.GetPipelineCompilations(RSE::PIPELINE_SOURCE_MESH);
        f.forward.MeshGeneratePipelines(mesh, false);
        EXPECT_GT(f.forward.GetPipelineCompilations(RSE::PIPELINE_SOURCE_MESH), before);

        EXPECT_EQ(f.forward.GetName(), "forward_clustered");
        EXPECT_EQ(f.forward.GeometryInstanceGetPairMask(), 1u << RSE::INSTANCE_VOXEL_GI);
        EXPECT_EQ(f.forward.GetMaxLightsTotal(), 0u);
        EXPECT_EQ(f.forward.GetMaxLightsPerMesh(), 0u);

        // Only geometry makes a geometry instance.
        EXPECT_EQ(f.forward.GeometryInstanceCreate(material), nullptr);

        f.meshes.MeshFree(mesh);
        f.materials.MaterialFree(material);
        f.materials.ShaderFree(shader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, TheFrameNumberTellsAMovedInstanceFromATeleportedOne) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        EXPECT_EQ(f.forward.GetFrameNumber(), RenderForwardClustered::kInitialFrameNumber);
        std::uint64_t frame = 7;
        f.forward.SetFrameNumberSource([&frame] { return frame; });
        EXPECT_EQ(f.forward.GetFrameNumber(), 7u);

        const Core::Rid shader = CreateShader(f.materials, kOpaqueCode);
        const Core::Rid material = CreateMaterial(f.materials, shader);
        const Core::Rid mesh = QuadMesh(f.meshes, material);
        const Math::AABB aabb = f.meshes.MeshGetAabb(mesh);
        RenderGeometryInstance *geometry = Place(f, mesh, Translation({1, 0, 0}));
        ASSERT_NE(geometry, nullptr);
        EXPECT_EQ(Access::PrevTransformChangeFrame(geometry), 7u);

        // A move in a later frame keeps the transform it moved from.
        frame = 8;
        const Math::Mat4 moved = Translation({2, 0, 0});
        geometry->SetTransform(moved, aabb, SceneCull::TransformedAabb(moved, aabb));
        EXPECT_EQ(Access::TransformStatus(geometry), Access::Moved());
        EXPECT_EQ(Access::PrevTransform(geometry), Translation({1, 0, 0}));
        EXPECT_EQ(Access::PrevTransformChangeFrame(geometry), 8u);
        // A second move in the same frame keeps the frame's first previous transform.
        const Math::Mat4 again = Translation({3, 0, 0});
        geometry->SetTransform(again, aabb, SceneCull::TransformedAabb(again, aabb));
        EXPECT_EQ(Access::PrevTransform(geometry), Translation({1, 0, 0}));

        // A teleport drops the motion: the previous transform is the current one, and follows it in the same frame.
        geometry->ResetMotionVectors();
        EXPECT_EQ(Access::TransformStatus(geometry), Access::Teleported());
        EXPECT_EQ(Access::PrevTransform(geometry), again);
        const Math::Mat4 teleported = Translation({9, 0, 0});
        geometry->SetTransform(teleported, aabb, SceneCull::TransformedAabb(teleported, aabb));
        EXPECT_EQ(Access::PrevTransform(geometry), again);

        f.forward.GeometryInstanceFree(geometry);
        f.meshes.MeshFree(mesh);
        f.materials.MaterialFree(material);
        f.materials.ShaderFree(shader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, TheLookupTexturesAndTheBaseSetAreGodots) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());

        // The best fit normal texture: each texel holds the length, among best_fit_normal.glsl's steps (t = n / 127.5
        // for n = 1.5, 2.5 ... 126.5, which R8 stores exactly, as 2n), that quantizes its direction with the least
        // error. Godot's texture cannot be copied from: the renderer's pipeline fills one of its format that can.
        const TextureId bestFit = Access::BestFitNormal(f.forward);
        TextureFormat bestFitFormat = test.device->TextureGetFormat(bestFit);
        EXPECT_EQ(bestFitFormat.format, DataFormat::R8Unorm);
        ASSERT_EQ(bestFitFormat.width, 1024u);
        ASSERT_EQ(bestFitFormat.height, 1024u);
        bestFitFormat.usageBits = TextureUsageBits(TextureUsage::Storage | TextureUsage::CanCopyFrom);
        const TextureId readable = test.device->TextureCreate(bestFitFormat, TextureView());
        ASSERT_TRUE(readable);
        Uniform image;
        image.binding = 0;
        image.uniformType = UniformType::StorageImage;
        image.AppendId(readable);
        const std::vector<Uniform> uniforms{image};
        const UniformSetId imageSet =
            test.device->UniformSetCreate(uniforms, Access::BestFitNormalShader(f.forward), 0);
        ASSERT_TRUE(imageSet);
        const ComputeListId list = test.device->ComputeListBegin();
        test.device->ComputeListBindComputePipeline(list, Access::BestFitNormalPipeline(f.forward));
        test.device->ComputeListBindUniformSet(list, imageSet, 0);
        test.device->ComputeListDispatchThreads(list, 1024, 1024, 1);
        test.device->ComputeListEnd();
        const std::vector<std::byte> texels = TextureBytes(*test.device, readable);
        test.device->FreeRid(readable);
        ASSERT_EQ(texels.size(), std::size_t(1024) * 1024);
        const std::pair<int, int> probes[] = {{0, 0}, {100, 37}, {511, 511}, {777, 300}, {1023, 0}, {1023, 1023}};
        for (const auto &[x, y] : probes) {
            Math::Vec2 uv = Math::Vec2(float(x), float(y)) * (1.0f / 1024.0f) + Math::Vec2(0.5f / 1024.0f);
            uv.y *= uv.x;
            const Math::Vec3 direction(uv.x, uv.y, 1.0f);
            float least = std::numeric_limits<float>::max();
            for (float step = 1.5f; step < 127.5f; step += 1.0f) {
                least = std::min(least, BestFitNormalError(direction, step / 127.5f));
            }
            const int stored = std::to_integer<int>(texels[std::size_t(y) * 1024 + std::size_t(x)]);
            EXPECT_EQ(stored % 2, 1) << x << ", " << y;
            EXPECT_GE(stored, 3) << x << ", " << y;
            EXPECT_LE(stored, 253) << x << ", " << y;
            EXPECT_LE(BestFitNormalError(direction, float(stored) / 255.0f), least + 1e-4f) << x << ", " << y;
        }

        // The DFG lookup texture: two half floats, 128 by 128.
        const TextureFormat dfg = test.device->TextureGetFormat(Access::Dfg(f.forward));
        EXPECT_EQ(dfg.format, DataFormat::R16G16Sfloat);
        EXPECT_EQ(dfg.width, 128u);
        EXPECT_EQ(dfg.height, 128u);

        // update_render_base_uniform_set makes the base set once, with the LTC tables uploaded as Godot's
        // ltc_lut.gen.h holds them.
        RenderingDevice &rd = test.device->GetRenderingDevice();
        EXPECT_TRUE(Access::BaseUniformSet(f.forward).IsNull());
        Access::UpdateRenderBaseUniformSet(f.forward);
        const UniformSetId base = Access::BaseUniformSet(f.forward);
        ASSERT_FALSE(base.IsNull());
        EXPECT_TRUE(rd.UniformSetIsValid(base));
        Access::UpdateRenderBaseUniformSet(f.forward);
        EXPECT_EQ(Access::BaseUniformSet(f.forward), base);
        const auto expectTable = [&](Core::Rid lut, std::span<const std::uint8_t> table) {
            const TextureId texture = f.textures.TextureGetRdTexture(lut);
            const TextureFormat format = test.device->TextureGetFormat(texture);
            EXPECT_EQ(format.format, DataFormat::R32G32B32A32Sfloat);
            EXPECT_EQ(format.width, std::uint32_t(kLtcLutDimensions));
            EXPECT_EQ(format.height, std::uint32_t(kLtcLutDimensions));
            const std::vector<std::byte> bytes = TextureBytes(*test.device, texture);
            ASSERT_EQ(bytes.size(), table.size());
            EXPECT_EQ(std::memcmp(bytes.data(), table.data(), table.size()), 0);
        };
        expectTable(Access::LtcLut1(f.forward), kLtcLut1);
        expectTable(Access::LtcLut2(f.forward), kLtcLut2);

        // A quality setting the shaders read (here a filter) frees the set; the next update makes a new one.
        f.forward.DecalsSetFilter(RSE::DECAL_FILTER_NEAREST);
        EXPECT_TRUE(Access::BaseUniformSet(f.forward).IsNull());
        EXPECT_FALSE(rd.UniformSetIsValid(base));
        Access::UpdateRenderBaseUniformSet(f.forward);
        EXPECT_FALSE(Access::BaseUniformSet(f.forward).IsNull());
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, SoftShadowFiltersGiveGodotsSamplesRadiiAndVogelKernels) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());

        // The project's defaults: hard directional shadows, soft and low positional ones.
        EXPECT_EQ(f.forward.DirectionalPenumbraShadowSamplesGet(), 4);
        EXPECT_EQ(f.forward.DirectionalSoftShadowSamplesGet(), 0);
        EXPECT_FLOAT_EQ(f.forward.DirectionalShadowQualityRadiusGet(), 1.0f);
        EXPECT_EQ(f.forward.PenumbraShadowSamplesGet(), 8);
        EXPECT_EQ(f.forward.SoftShadowSamplesGet(), 4);
        EXPECT_FLOAT_EQ(f.forward.ShadowsQualityRadiusGet(), 2.0f);

        // get_vogel_disk: sample i at i times the golden angle, sqrt((i + 0.5) / n) from the center.
        const auto expectVogel = [](const float *kernel, int samples) {
            for (int i = 0; i < samples; i++) {
                const float r = std::sqrt(float(i) + 0.5f) / std::sqrt(float(samples));
                const float theta = float(i) * 2.4f;
                EXPECT_FLOAT_EQ(kernel[i * 4], std::cos(theta) * r) << i;
                EXPECT_FLOAT_EQ(kernel[i * 4 + 1], std::sin(theta) * r) << i;
            }
        };
        expectVogel(f.forward.DirectionalPenumbraShadowKernelGet(), 4);
        expectVogel(f.forward.PenumbraShadowKernelGet(), 8);
        expectVogel(f.forward.SoftShadowKernelGet(), 4);

        f.forward.DirectionalSoftShadowFilterSetQuality(RSE::SHADOW_QUALITY_SOFT_ULTRA);
        EXPECT_EQ(f.forward.DirectionalPenumbraShadowSamplesGet(), 32);
        EXPECT_EQ(f.forward.DirectionalSoftShadowSamplesGet(), 32);
        EXPECT_FLOAT_EQ(f.forward.DirectionalShadowQualityRadiusGet(), 4.0f);
        expectVogel(f.forward.DirectionalSoftShadowKernelGet(), 32);
        f.forward.PositionalSoftShadowFilterSetQuality(RSE::SHADOW_QUALITY_SOFT_MEDIUM);
        EXPECT_EQ(f.forward.PenumbraShadowSamplesGet(), 12);
        EXPECT_EQ(f.forward.SoftShadowSamplesGet(), 8);
        EXPECT_FLOAT_EQ(f.forward.ShadowsQualityRadiusGet(), 2.0f);

        // The filters: the project's (linear with mipmaps, no material debanding), then as set.
        EXPECT_EQ(f.forward.DecalsGetFilter(), RSE::DECAL_FILTER_LINEAR_MIPMAPS);
        EXPECT_EQ(f.forward.LightProjectorsGetFilter(), RSE::LIGHT_PROJECTOR_FILTER_LINEAR_MIPMAPS);
        EXPECT_FALSE(f.forward.MaterialUseDebandingGet());
        f.forward.LightProjectorsSetFilter(RSE::LIGHT_PROJECTOR_FILTER_NEAREST);
        f.forward.MaterialSetUseDebanding(true);
        EXPECT_EQ(f.forward.LightProjectorsGetFilter(), RSE::LIGHT_PROJECTOR_FILTER_NEAREST);
        EXPECT_TRUE(f.forward.MaterialUseDebandingGet());
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, DebugDrawsThatReplaceTheImageTakeNoEffects) {
    // _debug_draw_can_use_effects: a mode that draws its own image instead of the scene's takes no camera effect; one
    // that draws over part of it, or shows a buffer that may be missing, keeps them.
    for (RSE::ViewportDebugDraw mode :
         {RSE::VIEWPORT_DEBUG_DRAW_UNSHADED, RSE::VIEWPORT_DEBUG_DRAW_OVERDRAW, RSE::VIEWPORT_DEBUG_DRAW_WIREFRAME,
          RSE::VIEWPORT_DEBUG_DRAW_CLUSTER_DECALS, RSE::VIEWPORT_DEBUG_DRAW_INTERNAL_BUFFER}) {
        EXPECT_FALSE(Access::DebugDrawCanUseEffects(mode)) << int(mode);
    }
    for (RSE::ViewportDebugDraw mode : {RSE::VIEWPORT_DEBUG_DRAW_DISABLED, RSE::VIEWPORT_DEBUG_DRAW_SHADOW_ATLAS,
                                        RSE::VIEWPORT_DEBUG_DRAW_MOTION_VECTORS, RSE::VIEWPORT_DEBUG_DRAW_NORMAL_BUFFER,
                                        RSE::VIEWPORT_DEBUG_DRAW_OCCLUDERS, RSE::VIEWPORT_DEBUG_DRAW_LIGHTING}) {
        EXPECT_TRUE(Access::DebugDrawCanUseEffects(mode)) << int(mode);
    }
}

TEST(RenderForwardClustered, RenderBuffersCarryTheRenderersDataAndItsFramebuffers) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());

        // render_buffers_create: the buffers hold this renderer's data under its scope.
        const std::shared_ptr<RenderSceneBuffersRd> buffers =
            std::dynamic_pointer_cast<RenderSceneBuffersRd>(f.forward.RenderBuffersCreate());
        ASSERT_TRUE(buffers);
        ASSERT_TRUE(buffers->HasCustomData(kRbScopeForwardClustered));
        const std::shared_ptr<Access::BufferData> data =
            std::dynamic_pointer_cast<Access::BufferData>(buffers->GetCustomData(kRbScopeForwardClustered));
        ASSERT_TRUE(data);

        // Configured for a target, the data's framebuffers are made on the buffers' textures, once (the framebuffer
        // cache), and its specular texture only when asked for.
        const Core::Rid target = f.textures.RenderTargetCreate();
        f.textures.RenderTargetSetSize(target, 64, 32, 1);
        RenderSceneBuffersConfiguration config;
        config.SetRenderTarget(target);
        config.SetInternalSize(Math::IVec2(64, 32));
        config.SetTargetSize(Math::IVec2(64, 32));
        config.SetViewCount(1);
        config.SetFsrSharpness(0.2f);
        buffers->Configure(&config);

        const FramebufferId colorPass = data->GetColorPassFb(0);
        ASSERT_TRUE(colorPass);
        EXPECT_EQ(data->GetColorPassFb(0), colorPass);
        EXPECT_TRUE(data->GetDepthFb());
        EXPECT_TRUE(data->GetColorOnlyFb());
        EXPECT_TRUE(data->clusterBuffer);
        EXPECT_FALSE(data->HasSpecular());
        data->EnsureSpecular();
        ASSERT_TRUE(data->HasSpecular());
        const TextureFormat specular = test.device->TextureGetFormat(data->GetSpecular());
        EXPECT_EQ(specular.format, Access::BufferData::GetSpecularFormat());
        EXPECT_EQ(specular.width, 64u);
        EXPECT_EQ(specular.height, 32u);

        buffers->Configure(&config); // frees the data's textures and framebuffers, as a resize does
        EXPECT_FALSE(data->HasSpecular());
        f.textures.Free(target);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, BakingUv2DrawsTheMaterialWhereTheUv2LayoutPutsIt) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        const Core::Rid shader = CreateShader(f.materials, kUv2Code);
        const Core::Rid material = CreateMaterial(f.materials, shader);

        // A quad laid out on the left half of the UV2 square.
        SurfaceArrays arrays;
        arrays[RSE::ARRAY_VERTEX] = std::vector<Math::Vec3>{{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
        arrays[RSE::ARRAY_NORMAL] = std::vector<Math::Vec3>(4, Math::Vec3(0, 0, 1));
        arrays[RSE::ARRAY_TEX_UV2] = std::vector<Math::Vec2>{{0, 0}, {0.5f, 0}, {0.5f, 1}, {0, 1}};
        arrays[RSE::ARRAY_INDEX] = std::vector<std::int32_t>{0, 2, 1, 0, 3, 2};
        const Core::Rid mesh = f.meshes.MeshAllocate();
        f.meshes.MeshInitialize(mesh);
        MeshAddSurfaceFromArrays(f.meshes, mesh, RSE::PRIMITIVE_TRIANGLES, arrays);
        f.meshes.MeshSurfaceSetMaterial(mesh, 0, material);

        // bake_render_uv2: the albedo and alpha, the normal, the ORM (RGBA8) and the emission (RGBAH), at the size.
        const std::vector<Core::Image> images = f.forward.BakeRenderUv2(mesh, {}, Math::IVec2(64, 64));
        ASSERT_EQ(images.size(), 4u);
        const Core::ImageFormat formats[] = {Core::ImageFormat::Rgba8, Core::ImageFormat::Rgba8,
                                             Core::ImageFormat::Rgba8, Core::ImageFormat::Rgbah};
        for (std::size_t i = 0; i < images.size(); i++) {
            EXPECT_EQ(images[i].Width(), 64u) << i;
            EXPECT_EQ(images[i].Height(), 64u) << i;
            EXPECT_EQ(images[i].Format(), formats[i]) << i;
        }
        const auto albedoAt = [&](int x, int y) {
            const std::span<const std::uint8_t> pixels = images[0].Pixels();
            const std::size_t at = (std::size_t(y) * 64 + std::size_t(x)) * 4;
            return std::array<int, 4>{pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]};
        };
        // Inside the layout, the material's albedo, opaque; outside, the clear color.
        const std::array<int, 4> inside = albedoAt(16, 32);
        EXPECT_NEAR(inside[0], 64, 1);
        EXPECT_NEAR(inside[1], 128, 1);
        EXPECT_NEAR(inside[2], 191, 1);
        EXPECT_EQ(inside[3], 255);
        EXPECT_EQ(albedoAt(48, 32), (std::array<int, 4>{0, 0, 0, 0}));

        f.meshes.MeshFree(mesh);
        f.materials.MaterialFree(material);
        f.materials.ShaderFree(shader);
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, ThePanoramaOfAColorBackgroundTakesTheAmbientLight) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        const Color background(0.5f, 0.25f, 1.0f);
        const Color ambient(0.2f, 0.4f, 0.6f);
        const Core::Rid env = ColorEnvironment(f.forward, background, ambient, 2.0f, 0.25f);

        // environment_bake_panorama: the background in linear (its energy multiplier is 1), which the ambient light
        // in linear, times its energy, moves toward by its sky contribution.
        const Core::Image panorama = f.forward.EnvironmentBakePanorama(env, false, Math::IVec2(8, 4));
        ASSERT_EQ(panorama.Format(), Core::ImageFormat::Rgbaf);
        ASSERT_EQ(panorama.Width(), 8u);
        ASSERT_EQ(panorama.Height(), 4u);
        const Color light = ambient.SrgbToLinear();
        const Color sky = background.SrgbToLinear();
        float last[4];
        std::memcpy(last, panorama.Pixels().data() + panorama.Pixels().size() - sizeof(last), sizeof(last));
        EXPECT_FLOAT_EQ(last[0], light.r * 2.0f + 0.25f * (sky.r - light.r * 2.0f));
        EXPECT_FLOAT_EQ(last[1], light.g * 2.0f + 0.25f * (sky.g - light.g * 2.0f));
        EXPECT_FLOAT_EQ(last[2], light.b * 2.0f + 0.25f * (sky.b - light.b * 2.0f));
        EXPECT_FLOAT_EQ(last[3], 1.0f);

        // A background with nothing to bake gives no image.
        f.forward.EnvironmentSetBackground(env, RSE::ENV_BG_CANVAS);
        EXPECT_TRUE(f.forward.EnvironmentBakePanorama(env, false, Math::IVec2(8, 4)).IsEmpty());
        EXPECT_TRUE(f.forward.Free(env));
    }
    ExpectValidationClean(*test.device);
}

TEST(RenderForwardClustered, TheSceneUboTakesTheEnvironmentsLight) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Forward f(*test.device);
        ASSERT_TRUE(f.Initialize());
        RenderingDevice &rd = test.device->GetRenderingDevice();
        const Color background(0.5f, 0.25f, 1.0f);
        const Color ambient(0.2f, 0.4f, 0.6f);
        const Core::Rid env = ColorEnvironment(f.forward, background, ambient, 2.0f, 1.0f);
        const Color defaultBackground(0.3f, 0.3f, 0.3f);

        // Godot's uniform buffer cannot be copied from: update_ubo writes the buffer it is given, here a storage buffer
        // of the UBO's size that can.
        RenderSceneDataRd sceneData;
        sceneData.zNear = 0.05f;
        sceneData.zFar = 100.0f;
        const std::vector<std::uint8_t> zeros(RenderSceneDataRd::GetUniformBufferSizeBytes());
        const BufferId buffer = test.device->StorageBufferCreate(std::uint32_t(zeros.size()), zeros);
        ASSERT_TRUE(buffer);
        const auto uboFor = [&](RSE::ViewportDebugDraw mode, Core::Rid environment) {
            sceneData.UpdateUbo(f.forward, rd, buffer, mode, environment, Core::Rid(), Core::Rid(), false,
                                Math::IVec2(64, 32), Math::Vec2(64.0f, 32.0f), defaultBackground, 1.0f, true, false);
            const std::vector<std::byte> bytes = BufferBytes(*test.device, buffer);
            UboAccess::Ubo ubo;
            EXPECT_GE(bytes.size(), sizeof(ubo));
            std::memcpy(&ubo, bytes.data(), std::min(bytes.size(), sizeof(ubo)));
            return ubo;
        };

        // The environment's: the ambient color in linear times its energy, the background's energy multiplier,
        // the background's color reflected, the fog's depth ending at z_far, and the project's roughness limiter.
        const UboAccess::Ubo lit = uboFor(RSE::VIEWPORT_DEBUG_DRAW_DISABLED, env);
        EXPECT_TRUE(lit.flags & UboAccess::kUseAmbientLight);
        EXPECT_TRUE(lit.flags & UboAccess::kUseReflectionColor);
        EXPECT_TRUE(lit.flags & UboAccess::kUseRoughnessLimiter);
        EXPECT_FALSE(lit.flags & UboAccess::kUseAmbientCubemap);
        EXPECT_FALSE(lit.flags & UboAccess::kUseFog);
        const Color light = ambient.SrgbToLinear();
        EXPECT_FLOAT_EQ(lit.ambientLightColorEnergy[0], light.r * 2.0f);
        EXPECT_FLOAT_EQ(lit.ambientLightColorEnergy[1], light.g * 2.0f);
        EXPECT_FLOAT_EQ(lit.ambientLightColorEnergy[2], light.b * 2.0f);
        EXPECT_FLOAT_EQ(lit.ambientLightColorEnergy[3], 1.0f);
        const Color sky = background.SrgbToLinear();
        EXPECT_FLOAT_EQ(lit.reflectionColor[0], sky.r);
        EXPECT_FLOAT_EQ(lit.reflectionColor[1], sky.g);
        EXPECT_FLOAT_EQ(lit.reflectionColor[2], sky.b);
        EXPECT_FLOAT_EQ(lit.ambientColorSkyMix, 1.0f);
        EXPECT_FLOAT_EQ(lit.zFar, 100.0f);
        EXPECT_FLOAT_EQ(lit.fogDepthEnd, 100.0f);

        // Unshaded: a white ambient light, whatever the environment.
        const UboAccess::Ubo unshaded = uboFor(RSE::VIEWPORT_DEBUG_DRAW_UNSHADED, env);
        EXPECT_TRUE(unshaded.flags & UboAccess::kUseAmbientLight);
        for (float channel : unshaded.ambientLightColorEnergy) {
            EXPECT_FLOAT_EQ(channel, 1.0f);
        }

        // No environment: the default clear color, in linear, lights the scene.
        const UboAccess::Ubo none = uboFor(RSE::VIEWPORT_DEBUG_DRAW_DISABLED, Core::Rid());
        const Color clear = defaultBackground.SrgbToLinear();
        EXPECT_TRUE(none.flags & UboAccess::kUseAmbientLight);
        EXPECT_FALSE(none.flags & UboAccess::kUseReflectionColor);
        EXPECT_FLOAT_EQ(none.ambientLightColorEnergy[0], clear.r);
        EXPECT_FLOAT_EQ(none.ambientLightColorEnergy[3], 1.0f);

        test.device->FreeRid(buffer);
        EXPECT_TRUE(f.forward.Free(env));
    }
    ExpectValidationClean(*test.device);
}
