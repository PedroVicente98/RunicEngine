// REN-6 (checkpoint 1, step 6, part 1): Godot's clustered forward scene shader (scene_shader_forward_clustered.cpp,
// with pipeline_hash_map_rd.h): its groups and variants, its default materials and buffers, the specialization bits the
// shaders unpack, the pipeline key and the pipelines a shader's hash map compiles; and the defines the forward
// renderer gives it.
#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "RenderDevice.hpp"
#include "RenderingServerEnums.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"
#include "WorkerPool.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

using SceneShader = SceneShaderForwardClustered;
using PipelineKey = SceneShader::ShaderData::PipelineKey;

// What the scene shader is built over, as the renderer builds it.
struct Storages {
    explicit Storages(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), uniformSets(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebuffers), materials(device.GetRenderingDevice(), textures) {}
    FramebufferCacheRd framebuffers;
    UniformSetCacheRd uniformSets;
    TextureStorage textures;
    MaterialStorage materials;
};

Core::Rid CreateShader(MaterialStorage &materials, const std::string &code) {
    const Core::Rid shader = materials.ShaderAllocate();
    materials.ShaderInitialize(shader);
    materials.ShaderSetPathHint(shader, "engine:test_scene_shader.gdshader");
    materials.ShaderSetCode(shader, code);
    return shader;
}

Core::Rid CreateMaterial(MaterialStorage &materials, Core::Rid shader) {
    const Core::Rid material = materials.MaterialAllocate();
    materials.MaterialInitialize(material);
    materials.MaterialSetShader(material, shader);
    return material;
}

SceneShader::MaterialData *MaterialDataOf(MaterialStorage &materials, Core::Rid material) {
    return static_cast<SceneShader::MaterialData *>(
        materials.MaterialGetData(material, MaterialStorage::SHADER_TYPE_3D));
}

// A key every field of which is set, so that changing any one of them shows.
PipelineKey FullKey() {
    PipelineKey key;
    key.vertexFormatId = 3;
    key.framebufferFormatId = 5;
    key.cullMode = CullMode::Back;
    key.primitiveType = RSE::PRIMITIVE_TRIANGLES;
    key.version = SceneShader::PIPELINE_VERSION_COLOR_PASS;
    key.colorPassFlags = SceneShader::PIPELINE_COLOR_PASS_FLAG_TRANSPARENT;
    key.shaderSpecialization.packed0 = 7;
    key.shaderSpecialization.packed1 = 11;
    key.shaderSpecialization.packed2 = 13;
    key.wireframe = false;
    key.ubershader = false;
    return key;
}

// A vertex format with a float attribute, in its own buffer, at every location the mask asks for.
VertexFormatId VertexFormatFor(RenderDevice &device, std::uint64_t inputMask) {
    std::vector<VertexAttribute> attributes;
    for (std::uint32_t location = 0; location < 64; location++) {
        if ((inputMask & (std::uint64_t(1) << location)) == 0) {
            continue;
        }
        VertexAttribute attribute;
        attribute.location = location;
        attribute.format = DataFormat::R32G32B32A32Sfloat;
        attribute.stride = 16;
        attributes.push_back(attribute);
    }
    return device.VertexFormatCreate(attributes);
}

// The color pass's framebuffer as the forward renderer makes it: the HDR color and a depth buffer.
FramebufferFormatId ColorPassFormat(RenderDevice &device) {
    AttachmentFormat color;
    color.format = DataFormat::R16G16B16A16Sfloat;
    color.usageFlags = std::uint32_t(TextureUsage::ColorAttachment) | std::uint32_t(TextureUsage::Sampling);
    AttachmentFormat depth;
    depth.format = DataFormat::D16Unorm;
    depth.usageFlags = std::uint32_t(TextureUsage::DepthStencilAttachment);
    return device.FramebufferFormatCreate({color, depth});
}

// A key for the default material's color pass, with the formats it draws to and reads.
PipelineKey ColorPassKey(RenderDevice &device, SceneShader &sceneShader, SceneShader::ShaderData &shader) {
    PipelineKey key;
    key.version = SceneShader::PIPELINE_VERSION_COLOR_PASS;
    key.primitiveType = RSE::PRIMITIVE_TRIANGLES;
    key.cullMode = shader.GetCullModeFromCullVariant(SceneShader::ShaderData::CULL_VARIANT_NORMAL);
    key.shaderSpecialization = sceneShader.defaultSpecialization;
    key.framebufferFormatId = ColorPassFormat(device);
    key.vertexFormatId =
        VertexFormatFor(device, shader.GetVertexInputMask(key.version, key.colorPassFlags, key.ubershader));
    return key;
}

} // namespace

TEST(SceneShader, TheSpecializationBitsAreWhereTheShadersReadThem) {
    // scene_forward_clustered_inc.glsl unpacks sc_packed_0 and sc_packed_1 at these bits.
    SceneShader::ShaderSpecialization specialization = {};
    specialization.bits0.useForwardGi = true;
    EXPECT_EQ(specialization.packed0, 1u << 0);
    specialization = {};
    specialization.bits0.useLightmapBicubicFilter = true;
    EXPECT_EQ(specialization.packed0, 1u << 7);
    specialization = {};
    specialization.bits0.softShadowSamples = 63;
    EXPECT_EQ(specialization.packed0, 63u << 8);
    specialization = {};
    specialization.bits0.penumbraShadowSamples = 1;
    EXPECT_EQ(specialization.packed0, 1u << 14);
    specialization = {};
    specialization.bits0.directionalSoftShadowSamples = 1;
    EXPECT_EQ(specialization.packed0, 1u << 20);
    specialization = {};
    specialization.bits0.directionalPenumbraShadowSamples = 63;
    EXPECT_EQ(specialization.packed0, 63u << 26);

    specialization = {};
    specialization.bits1.multimesh = true;
    EXPECT_EQ(specialization.packed1, 1u << 0);
    specialization = {};
    specialization.bits1.fogUseLegacyBlending = true;
    EXPECT_EQ(specialization.packed1, 1u << 4);
    specialization = {};
    specialization.bits1.materialFeedback = true;
    EXPECT_EQ(specialization.packed1, 1u << 7);

    // The ubershader's push constant: the cull mode in the low two bits (uc_cull_mode).
    SceneShader::UbershaderConstants constants = {};
    constants.bits0.cullMode = std::uint32_t(CullMode::Back);
    EXPECT_EQ(constants.packed0, 2u);
}

TEST(SceneShader, APipelineKeysHashTakesEveryField) {
    const PipelineKey key = FullKey();
    EXPECT_EQ(key.Hash(), FullKey().Hash());

    std::vector<PipelineKey> changed(11, key);
    changed[0].vertexFormatId = 4;
    changed[1].framebufferFormatId = 6;
    changed[2].cullMode = CullMode::Front;
    changed[3].primitiveType = RSE::PRIMITIVE_LINES;
    changed[4].version = SceneShader::PIPELINE_VERSION_DEPTH_PASS;
    changed[5].colorPassFlags = SceneShader::PIPELINE_COLOR_PASS_FLAG_MOTION_VECTORS;
    changed[6].shaderSpecialization.packed0 = 8;
    changed[7].shaderSpecialization.packed1 = 12;
    changed[8].shaderSpecialization.packed2 = 14;
    changed[9].wireframe = true;
    changed[10].ubershader = true;
    for (std::size_t i = 0; i < changed.size(); i++) {
        EXPECT_NE(changed[i].Hash(), key.Hash()) << "field " << i;
    }

    // As Godot's: the whole 64-bit vertex format, and the framebuffer format's low 32 bits only.
    PipelineKey high = key;
    high.vertexFormatId = key.vertexFormatId + (std::int64_t(1) << 32);
    EXPECT_NE(high.Hash(), key.Hash());
    high = key;
    high.framebufferFormatId = key.framebufferFormatId + (std::int64_t(1) << 32);
    EXPECT_EQ(high.Hash(), key.Hash());
}

TEST(SceneShader, TheRendererDefinesItsLimitsAndTheMaterialSet) {
    const std::string defines = RenderForwardClustered::SceneShaderDefines();
    EXPECT_NE(defines.find("\n#define MAX_ROUGHNESS_LOD 7.0\n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define USE_RADIANCE_OCTMAP_ARRAY \n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define SDFGI_OCT_SIZE 6\n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define MAX_DIRECTIONAL_LIGHT_DATA_STRUCTS 8\n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define MAX_LIGHTMAP_TEXTURES 8\n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define MAX_LIGHTMAPS 8\n"), std::string::npos);
    EXPECT_NE(defines.find("\n#define MATERIAL_UNIFORM_SET 3\n"), std::string::npos);
    // The project settings at their defaults: no vertex shading, no multi-bounce occlusion, specular occlusion on, no
    // texture streaming.
    EXPECT_EQ(defines.find("USE_VERTEX_LIGHTING"), std::string::npos);
    EXPECT_EQ(defines.find("MULTI_BOUNCE_OCCLUSION_ENABLED"), std::string::npos);
    EXPECT_EQ(defines.find("SPECULAR_OCCLUSION_DISABLED"), std::string::npos);
    EXPECT_EQ(defines.find("TEXTURE_STREAMING"), std::string::npos);
}

TEST(SceneShader, InitMakesTheBaseGroupTheDefaultMaterialsAndBuffers) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        SceneShader sceneShader(*test.device);
        ASSERT_TRUE(sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()));

        // The base group only: the advanced and multiview ones wait for a feature that asks for them.
        EXPECT_TRUE(sceneShader.shader->IsGroupEnabled(SceneShader::SHADER_GROUP_BASE));
        EXPECT_FALSE(sceneShader.IsAdvancedShaderGroupEnabled(false));
        EXPECT_FALSE(sceneShader.IsMultiviewShaderGroupEnabled());

        // The three default materials, each with its own shader compiled.
        for (const Core::Rid material :
             {sceneShader.defaultMaterial, sceneShader.overdrawMaterial, sceneShader.debugShadowSplitsMaterial}) {
            SceneShader::MaterialData *data = MaterialDataOf(materials, material);
            ASSERT_NE(data, nullptr);
            ASSERT_NE(data->shaderData, nullptr);
            EXPECT_TRUE(data->shaderData->IsValid());
        }
        // The overdraw material draws additively and unshaded (its render modes), so it goes in the alpha pass; it
        // keeps the default depth drawing.
        const SceneShader::ShaderData *overdraw = MaterialDataOf(materials, sceneShader.overdrawMaterial)->shaderData;
        EXPECT_EQ(overdraw->blendMode, SceneShader::ShaderData::BLEND_MODE_ADD);
        EXPECT_EQ(overdraw->depthDraw, SceneShader::ShaderData::DEPTH_DRAW_OPAQUE);
        EXPECT_TRUE(overdraw->unshaded);
        EXPECT_TRUE(overdraw->UsesAlphaPass());

        // The default shader's color pass is the shader the renderer makes its sets with.
        EXPECT_TRUE(sceneShader.defaultShaderRd.IsValid());
        EXPECT_EQ(sceneShader.GetDefaultShaderRd(), sceneShader.defaultShaderRd);
        EXPECT_TRUE(sceneShader.defaultVec4XformBuffer.IsValid());
        EXPECT_TRUE(sceneShader.defaultVec4XformUniformSet.IsValid());
        EXPECT_TRUE(sceneShader.defaultMaterialFeedbackBuffer.IsValid());
        EXPECT_TRUE(sceneShader.shadowSampler.IsValid());
    }
    ExpectValidationClean(*test.device);
}

TEST(SceneShader, AMaterialMayUseThePiTauAndEConstants) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        SceneShader sceneShader(*test.device);
        ASSERT_TRUE(sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()));
        // The compiler writes the three constants as numbers (Godot renames them to their values).
        const Core::Rid shader = CreateShader(materials, R"(shader_type spatial;

void fragment() {
	ALBEDO = vec3(PI / 4.0, TAU / 8.0, E / 4.0);
}
)");
        const Core::Rid material = CreateMaterial(materials, shader);
        SceneShader::MaterialData *data = MaterialDataOf(materials, material);
        ASSERT_NE(data, nullptr);
        EXPECT_TRUE(data->shaderData->IsValid()) << data->shaderData->diagnostic.message;
        materials.MaterialFree(material);
        materials.ShaderFree(shader);
    }
    ExpectValidationClean(*test.device);
}

TEST(SceneShader, AShadersPipelinesAreCompiledOnceUntilTheSpecializationChanges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        SceneShader sceneShader(*test.device);
        ASSERT_TRUE(sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()));
        SceneShader::ShaderData &shader = *MaterialDataOf(materials, sceneShader.defaultMaterial)->shaderData;

        PipelineKey key = ColorPassKey(*test.device, sceneShader, shader);
        ASSERT_NE(key.framebufferFormatId, kInvalidFormatId);
        ASSERT_NE(key.vertexFormatId, kInvalidFormatId);

        const std::uint32_t compiled = sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION);
        const RenderPipelineId pipeline =
            shader.pipelineHashMap.GetPipeline(key, key.Hash(), true, RSE::PIPELINE_SOURCE_SPECIALIZATION);
        EXPECT_TRUE(pipeline.IsValid());
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 1);

        // The same key again: the map's pipeline, nothing compiled.
        EXPECT_EQ(shader.pipelineHashMap.GetPipeline(key, key.Hash(), true, RSE::PIPELINE_SOURCE_SPECIALIZATION),
                  pipeline);
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 1);

        // A new default specialization clears every shader's pipelines: the next request compiles again.
        SceneShader::ShaderSpecialization specialization = sceneShader.defaultSpecialization;
        specialization.bits1.fogUseLegacyBlending = true;
        sceneShader.SetDefaultSpecialization(specialization);
        key.shaderSpecialization = sceneShader.defaultSpecialization;
        EXPECT_TRUE(
            shader.pipelineHashMap.GetPipeline(key, key.Hash(), true, RSE::PIPELINE_SOURCE_SPECIALIZATION).IsValid());
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 2);
    }
    ExpectValidationClean(*test.device);
}

TEST(SceneShader, APipelineCompiledInTheBackgroundArrivesInTheMap) {
    // Godot compiles a pipeline it does not wait for as a WorkerThreadPool task; Runic's is a job on the device's pool.
    Core::WorkerPoolSpec poolSpec;
    poolSpec.workers = 4;
    Core::WorkerPool pool(poolSpec);
    RenderDeviceSpec spec = TestDeviceSpec();
    spec.workerPool = &pool;
    auto created = RenderDevice::Create(spec);
    TestDevice test{created ? std::move(created).Value() : nullptr,
                    created ? std::string() : created.GetError().message};
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        SceneShader sceneShader(*test.device);
        ASSERT_TRUE(sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()));
        SceneShader::ShaderData &shader = *MaterialDataOf(materials, sceneShader.defaultMaterial)->shaderData;
        const PipelineKey key = ColorPassKey(*test.device, sceneShader, shader);
        const std::uint32_t compiled = sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION);

        // Not waited for: nothing yet, and the compilation counted.
        EXPECT_FALSE(
            shader.pipelineHashMap.GetPipeline(key, key.Hash(), false, RSE::PIPELINE_SOURCE_SPECIALIZATION).IsValid());
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 1);

        // Asked again until it arrives: the map takes it and waits for its task before freeing it (P68).
        RenderPipelineId pipeline;
        for (int attempt = 0; attempt < 2000 && !pipeline; attempt++) {
            pipeline = shader.pipelineHashMap.GetPipeline(key, key.Hash(), false, RSE::PIPELINE_SOURCE_SPECIALIZATION);
            if (!pipeline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
        EXPECT_TRUE(pipeline.IsValid());
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 1);

        // Another key still compiling when the pipelines are cleared: clearing waits for it.
        PipelineKey front = key;
        front.cullMode = CullMode::Front;
        EXPECT_FALSE(shader.pipelineHashMap.GetPipeline(front, front.Hash(), false, RSE::PIPELINE_SOURCE_SPECIALIZATION)
                         .IsValid());
        shader.pipelineHashMap.ClearPipelines();
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 2);
        // Cleared: the first key compiles again.
        EXPECT_TRUE(
            shader.pipelineHashMap.GetPipeline(key, key.Hash(), true, RSE::PIPELINE_SOURCE_SPECIALIZATION).IsValid());
        EXPECT_EQ(sceneShader.GetPipelineCompilations(RSE::PIPELINE_SOURCE_SPECIALIZATION), compiled + 3);
    }
    ExpectValidationClean(*test.device);
}
