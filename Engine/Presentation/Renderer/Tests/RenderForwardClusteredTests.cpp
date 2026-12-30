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
#include "Storage/RenderSceneDataRd.hpp"
#include "Storage/SurfaceArrays.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "Storage/Utilities.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <string>
#include <vector>

namespace Runic::Renderer::Detail {

// The renderer's private parts the tests read (RenderForwardClustered names it a friend).
struct RenderForwardClusteredTestAccess {
    using Instance = RenderForwardClustered::GeometryInstanceForwardClustered;
    using SurfaceCache = RenderForwardClustered::GeometryInstanceSurfaceDataCache;
    using RenderList = RenderForwardClustered::RenderList;
    using PassMode = RenderForwardClustered::PassMode;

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
    static std::size_t SecondaryElements(const RenderForwardClustered &forward) {
        return forward.m_RenderList[RenderForwardClustered::RENDER_LIST_SECONDARY].elements.size();
    }
};

} // namespace Runic::Renderer::Detail

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

using Access = RenderForwardClusteredTestAccess;

namespace {

// The storages, the scene shader and the forward renderer, made as the scene renderer makes them.
struct Forward {
    explicit Forward(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), uniformSets(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebuffers), materials(device.GetRenderingDevice(), textures),
          meshes(device.GetRenderingDevice()), utilities(device.GetRenderingDevice(), textures, materials, meshes),
          sceneShader(device), forward(device, textures, materials, meshes, utilities, sceneShader) {}

    // The scene shader with the renderer's defines, then the renderer's GPU state and its pipeline requirements.
    bool Initialize() {
        return sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()) &&
               static_cast<bool>(forward.Initialize());
    }

    FramebufferCacheRd framebuffers;
    UniformSetCacheRd uniformSets;
    TextureStorage textures;
    MaterialStorage materials;
    MeshStorage meshes;
    Utilities utilities;
    SceneShaderForwardClustered sceneShader;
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
