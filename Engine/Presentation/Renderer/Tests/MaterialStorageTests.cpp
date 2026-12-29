// REN-6 (checkpoint 1, step 5, part 5): Godot's material storage (storage_rd/material_storage.cpp, with the
// RenderingServer's surface of it): the global shader uniforms and their buffer, an instance's uniforms in it
// (instance_uniforms.cpp), the samplers, the shaders and materials with their parameters and data; and what the
// texture storage takes with it: the texture blit shader, its default material, a drawable texture's blit and the
// canvas texture info.

#include "Device/RenderingDevice.hpp"
#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "RenderDevice.hpp"
#include "Scene/RenderForwardClustered.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Storage/FramebufferCacheRd.hpp"
#include "Storage/InstanceUniforms.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/UniformSetCacheRd.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

// What a material storage is built over, as the renderer builds it: the device's caches and the texture storage.
struct Storages {
    explicit Storages(RenderDevice &device)
        : framebuffers(device.GetRenderingDevice()), uniformSets(device.GetRenderingDevice()),
          textures(device.GetRenderingDevice(), framebuffers), materials(device.GetRenderingDevice(), textures) {}
    FramebufferCacheRd framebuffers;
    UniformSetCacheRd uniformSets;
    TextureStorage textures;
    MaterialStorage materials;
};

// One 16-byte slot of the global shader uniforms' buffer, read back from the device.
float FloatAt(const std::vector<std::uint8_t> &bytes, std::size_t slot, std::size_t component = 0) {
    float value = 0.0f;
    std::memcpy(&value, bytes.data() + slot * 16 + component * sizeof(float), sizeof(float));
    return value;
}

std::vector<std::uint8_t> GlobalBuffer(RenderDevice &device, const MaterialStorage &materials) {
    return device.GetRenderingDevice().BufferGetData(materials.GlobalShaderUniformsGetStorageBuffer());
}

// A shader of the storage, as RenderingServer::shader_create and shader_set_code make it.
Core::Rid CreateShader(MaterialStorage &materials, const std::string &code) {
    const Core::Rid shader = materials.ShaderAllocate();
    materials.ShaderInitialize(shader);
    materials.ShaderSetPathHint(shader, "engine:test_material.gdshader");
    materials.ShaderSetCode(shader, code);
    return shader;
}

Core::Rid CreateMaterial(MaterialStorage &materials, Core::Rid shader) {
    const Core::Rid material = materials.MaterialAllocate();
    materials.MaterialInitialize(material);
    materials.MaterialSetShader(material, shader);
    return material;
}

// A 2D texture of one color, and a drawable one to blit into.
Core::Rid Solid(TextureStorage &textures, std::uint32_t size, const Math::Vec4 &color) {
    Core::Image image = Core::Image::Create(size, size, false, Core::ImageFormat::Rgba8).Value();
    for (std::uint32_t y = 0; y < size; ++y) {
        for (std::uint32_t x = 0; x < size; ++x) {
            image.SetPixel(x, y, color);
        }
    }
    const Core::Rid texture = textures.TextureAllocate();
    textures.Texture2dInitialize(texture, image);
    return texture;
}

Core::Rid Drawable(TextureStorage &textures, int size, const Math::Vec4 &color) {
    const Core::Rid texture = textures.TextureAllocate();
    textures.TextureDrawableInitialize(texture, size, size, RSE::TEXTURE_DRAWABLE_FORMAT_RGBA8, color, false);
    return texture;
}

void ExpectColor(const Math::Vec4 &actual, const Math::Vec4 &expected, const char *what) {
    constexpr float kTolerance = 1.5f / 255.0f; // an RGBA8 texel
    for (int c = 0; c < 4; ++c) {
        EXPECT_NEAR(actual[c], expected[c], kTolerance) << what << ", channel " << c;
    }
}

const PropertyInfo *Find(const std::vector<PropertyInfo> &list, const std::string &name) {
    const auto found =
        std::find_if(list.begin(), list.end(), [&](const PropertyInfo &info) { return info.name == name; });
    return found != list.end() ? &*found : nullptr;
}

constexpr const char *kTintedBlit = R"(shader_type texture_blit;

uniform vec4 tint : source_color = vec4(0.0, 1.0, 0.0, 1.0);
uniform float strength = 0.5;
uniform sampler2D source_texture0 : hint_blit_source0;

void blit() {
	COLOR0 = texture(source_texture0, UV) * tint * strength;
}
)";

const Math::Vec4 kRed(1.0f, 0.0f, 0.0f, 1.0f);
const Math::Vec4 kBlack(0.0f, 0.0f, 0.0f, 1.0f);

} // namespace

TEST(MaterialStorage, GlobalShaderParametersLiveInTheirBuffer) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        materials.SetEditorHint(true); // the list and the types are the editor's (Godot fails them elsewhere)
        materials.GlobalShaderParameterAdd("engine_test_tint", RSE::GLOBAL_VAR_TYPE_COLOR,
                                           ShaderValue(Color(1.0f, 0.0f, 0.0f, 1.0f)));
        materials.GlobalShaderParameterAdd("engine_test_strength", RSE::GLOBAL_VAR_TYPE_FLOAT, ShaderValue(0.25f));
        EXPECT_EQ(materials.GlobalShaderParameterGetList(),
                  (std::vector<std::string>{"engine_test_strength", "engine_test_tint"})); // sorted
        EXPECT_EQ(materials.GlobalShaderParameterGetType("engine_test_tint"), RSE::GLOBAL_VAR_TYPE_COLOR);
        EXPECT_EQ(materials.GlobalShaderParameterGet("engine_test_strength"), ShaderValue(0.25f));

        materials.GlobalShaderParameterSet("engine_test_strength", ShaderValue(0.5f));
        EXPECT_EQ(materials.GlobalShaderParameterGet("engine_test_strength"), ShaderValue(0.5f));
        // An override wins over the value until it is cleared (a NIL override).
        materials.GlobalShaderParameterSetOverride("engine_test_strength", ShaderValue(0.75f));
        EXPECT_EQ(materials.GlobalShaderParameterGet("engine_test_strength"), ShaderValue(0.5f));
        materials.UpdateGlobalShaderUniforms();
        // The tint came first: its two slots (the color, then its linear value) are 0 and 1; the float's is 2.
        std::vector<std::uint8_t> buffer = GlobalBuffer(*test.device, materials);
        ASSERT_GE(buffer.size(), 3u * 16u);
        EXPECT_EQ(FloatAt(buffer, 0, 0), 1.0f);
        EXPECT_EQ(FloatAt(buffer, 0, 1), 0.0f);
        EXPECT_EQ(FloatAt(buffer, 0, 3), 1.0f);
        EXPECT_EQ(FloatAt(buffer, 2), 0.75f);
        materials.GlobalShaderParameterSetOverride("engine_test_strength", ShaderValue());
        materials.UpdateGlobalShaderUniforms();
        EXPECT_EQ(FloatAt(GlobalBuffer(*test.device, materials), 2), 0.5f);

        materials.GlobalShaderParameterRemove("engine_test_tint");
        EXPECT_EQ(materials.GlobalShaderParameterGetList(), std::vector<std::string>{"engine_test_strength"});
        EXPECT_EQ(materials.GlobalShaderParameterGetType("engine_test_tint"), RSE::GLOBAL_VAR_TYPE_MAX);
        // Its slots are free again: a vec4 added now takes the first.
        materials.GlobalShaderParameterAdd("engine_test_offset", RSE::GLOBAL_VAR_TYPE_VEC4,
                                           ShaderValue(Math::Vec4(1.0f, 2.0f, 3.0f, 4.0f)));
        materials.UpdateGlobalShaderUniforms();
        buffer = GlobalBuffer(*test.device, materials);
        EXPECT_EQ(FloatAt(buffer, 0, 2), 3.0f);
        materials.GlobalShaderParametersClear();
        EXPECT_TRUE(materials.GlobalShaderParameterGetList().empty());
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, DefaultSamplersAreOnePerFilterAndRepeat) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        ASSERT_TRUE(materials.SamplersRdGetDefault().IsValid());
        std::vector<SamplerId> seen;
        for (int filter = RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST; filter < RSE::CANVAS_ITEM_TEXTURE_FILTER_MAX;
             ++filter) {
            for (int repeat = RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED; repeat < RSE::CANVAS_ITEM_TEXTURE_REPEAT_MAX;
                 ++repeat) {
                const SamplerId sampler = materials.SamplerRdGetDefault(RSE::CanvasItemTextureFilter(filter),
                                                                        RSE::CanvasItemTextureRepeat(repeat));
                EXPECT_TRUE(sampler.IsValid()) << filter << " " << repeat;
                EXPECT_EQ(std::count(seen.begin(), seen.end(), sampler), 0) << filter << " " << repeat;
                seen.push_back(sampler);
            }
        }
        // A viewport's own set (its mipmap bias and anisotropy), freed by whoever made it.
        MaterialStorage::Samplers viewport = materials.SamplersRdAllocate(-0.5f, RSE::VIEWPORT_ANISOTROPY_16X);
        EXPECT_TRUE(viewport.IsValid());
        EXPECT_EQ(viewport.mipmapBias, -0.5f);
        materials.SamplersRdFree(viewport);
        EXPECT_TRUE(viewport.IsNull());
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, ShadersAndMaterialsKeepTheirParameters) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        storages.textures.TexBlitShaderInitialize(*test.device, materials);
        // The texture blit's default shader and material (DrawableTexture2D's).
        const Core::Rid defaultMaterial = storages.textures.TextureDrawableGetDefaultMaterial();
        ASSERT_TRUE(defaultMaterial.IsValid());
        EXPECT_NE(materials.MaterialGetData(defaultMaterial, MaterialStorage::SHADER_TYPE_TEXTURE_BLIT), nullptr);

        const Core::Rid shader = CreateShader(materials, kTintedBlit);
        EXPECT_EQ(materials.ShaderGetCode(shader), kTintedBlit);
        ASSERT_NE(materials.ShaderGetData(shader), nullptr);
        std::vector<PropertyInfo> parameters;
        materials.GetShaderParameterList(shader, &parameters);
        const PropertyInfo *tint = Find(parameters, "tint");
        const PropertyInfo *strength = Find(parameters, "strength");
        ASSERT_NE(tint, nullptr);
        ASSERT_NE(strength, nullptr);
        EXPECT_EQ(tint->type, ShaderValue::COLOR); // source_color
        EXPECT_EQ(strength->type, ShaderValue::FLOAT);
        EXPECT_EQ(materials.ShaderGetParameterDefault(shader, "strength"), ShaderValue(0.5f));
        EXPECT_EQ(materials.ShaderGetParameterDefault(shader, "tint"), ShaderValue(Color(0.0f, 1.0f, 0.0f, 1.0f)));

        const Core::Rid material = CreateMaterial(materials, shader);
        auto *data = static_cast<MaterialStorage::TexBlitMaterialData *>(
            materials.MaterialGetData(material, MaterialStorage::SHADER_TYPE_TEXTURE_BLIT));
        ASSERT_NE(data, nullptr);
        materials.MaterialSetParam(material, "strength", ShaderValue(2.0f));
        EXPECT_EQ(materials.MaterialGetParam(material, "strength"), ShaderValue(2.0f));
        EXPECT_EQ(materials.MaterialGetParam(material, "tint"), ShaderValue()); // not set: none
        EXPECT_FALSE(materials.MaterialIsAnimated(material));
        // Godot's material_casts_shadows falls through to "by default everything casts shadows" when the shader does
        // not cast them and has no next pass, so it is true for every material with data (ported as is).
        EXPECT_TRUE(materials.MaterialCastsShadows(material));
        // The update makes its uniform set (the uniform buffer and the textures) when the queue is drained.
        materials.UpdateQueuedMaterials();
        EXPECT_TRUE(data->uniformSet.IsValid());

        // A shader freed under its material takes the material's data with it.
        materials.ShaderFree(shader);
        EXPECT_EQ(materials.MaterialGetData(material, MaterialStorage::SHADER_TYPE_TEXTURE_BLIT), nullptr);
        materials.MaterialFree(material);
        storages.textures.TexBlitShaderFree();
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, ADrawableTextureBlitsItsSources) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        TextureStorage &textures = storages.textures;
        MaterialStorage &materials = storages.materials;
        textures.TexBlitShaderInitialize(*test.device, materials);
        const Core::Rid source = Solid(textures, 4, kRed);

        // The default material copies the whole source to the rect, modulated.
        const Core::Rid whole = Drawable(textures, 4, kBlack);
        textures.TextureDrawableBlitRect({&whole, 1}, Math::Rect2i({0, 0}, {4, 4}), Core::Rid(), Math::Vec4(1.0f),
                                         {&source, 1}, 0);
        ExpectColor(textures.Texture2dGet(whole).PixelAt(1, 1), kRed, "the whole target");

        const Core::Rid half = Drawable(textures, 4, kBlack);
        textures.TextureDrawableBlitRect({&half, 1}, Math::Rect2i({2, 0}, {2, 4}), Core::Rid(),
                                         Math::Vec4(0.5f, 0.5f, 0.5f, 1.0f), {&source, 1}, 0);
        const Core::Image halfImage = textures.Texture2dGet(half);
        ExpectColor(halfImage.PixelAt(0, 1), kBlack, "outside the rect");
        ExpectColor(halfImage.PixelAt(3, 1), Math::Vec4(0.5f, 0.0f, 0.0f, 1.0f), "inside the rect, modulated");

        // A material of its own: its uniforms (set and default) reach the blit.
        const Core::Rid shader = CreateShader(materials, kTintedBlit);
        const Core::Rid material = CreateMaterial(materials, shader);
        materials.MaterialSetParam(material, "strength", ShaderValue(1.0f));
        materials.MaterialSetParam(material, "tint", ShaderValue(Color(1.0f, 1.0f, 1.0f, 1.0f)));
        const Core::Rid white = Solid(textures, 4, Math::Vec4(1.0f));
        const Core::Rid tinted = Drawable(textures, 4, kBlack);
        textures.TextureDrawableBlitRect({&tinted, 1}, Math::Rect2i({0, 0}, {4, 4}), material, Math::Vec4(1.0f),
                                         {&white, 1}, 0);
        ExpectColor(textures.Texture2dGet(tinted).PixelAt(2, 2), Math::Vec4(1.0f), "the material's tint");
        materials.MaterialSetParam(material, "tint", ShaderValue(Color(0.0f, 1.0f, 0.0f, 1.0f)));
        textures.TextureDrawableBlitRect({&tinted, 1}, Math::Rect2i({0, 0}, {4, 4}), material, Math::Vec4(1.0f),
                                         {&white, 1}, 0);
        ExpectColor(textures.Texture2dGet(tinted).PixelAt(2, 2), Math::Vec4(0.0f, 1.0f, 0.0f, 1.0f),
                    "the material's new tint");

        materials.MaterialFree(material);
        materials.ShaderFree(shader);
        for (const Core::Rid texture : {source, whole, half, white, tinted}) {
            textures.TextureFree(texture);
        }
        textures.TexBlitShaderFree();
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, AShaderReadsTheGlobalShaderParameters) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        TextureStorage &textures = storages.textures;
        MaterialStorage &materials = storages.materials;
        textures.TexBlitShaderInitialize(*test.device, materials);
        materials.GlobalShaderParameterAdd("engine_test_color", RSE::GLOBAL_VAR_TYPE_VEC4,
                                           ShaderValue(Math::Vec4(0.0f, 0.0f, 1.0f, 1.0f)));
        const Core::Rid shader = CreateShader(materials, R"(shader_type texture_blit;

global uniform vec4 engine_test_color;

void blit() {
	COLOR0 = engine_test_color;
}
)");
        const Core::Rid material = CreateMaterial(materials, shader);
        const Core::Rid source = Solid(textures, 4, kRed);
        const Core::Rid target = Drawable(textures, 4, kBlack);
        materials.UpdateGlobalShaderUniforms();
        textures.TextureDrawableBlitRect({&target, 1}, Math::Rect2i({0, 0}, {4, 4}), material, Math::Vec4(1.0f),
                                         {&source, 1}, 0);
        ExpectColor(textures.Texture2dGet(target).PixelAt(0, 0), Math::Vec4(0.0f, 0.0f, 1.0f, 1.0f), "the global");
        // A new value reaches the shader once the buffer is updated (Utilities::update_dirty_resources).
        materials.GlobalShaderParameterSet("engine_test_color", ShaderValue(Math::Vec4(0.0f, 1.0f, 0.0f, 1.0f)));
        materials.UpdateGlobalShaderUniforms();
        textures.TextureDrawableBlitRect({&target, 1}, Math::Rect2i({0, 0}, {4, 4}), material, Math::Vec4(1.0f),
                                         {&source, 1}, 0);
        ExpectColor(textures.Texture2dGet(target).PixelAt(0, 0), Math::Vec4(0.0f, 1.0f, 0.0f, 1.0f),
                    "the global's new value");

        materials.MaterialFree(material);
        materials.ShaderFree(shader);
        textures.TextureFree(source);
        textures.TextureFree(target);
        textures.TexBlitShaderFree();
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, CanvasTextureInfoTakesTheDefaultSampler) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        TextureStorage &textures = storages.textures;
        MaterialStorage &materials = storages.materials;
        textures.TexBlitShaderInitialize(*test.device, materials);
        const Core::Rid texture = Solid(textures, 4, kRed);

        // A texture is its own canvas texture: its diffuse, Godot's normal and white defaults for the rest.
        const TextureStorage::CanvasTextureInfo info = textures.CanvasTextureGetInfo(
            texture, RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED, false, false);
        ASSERT_TRUE(info.IsValid());
        EXPECT_EQ(info.diffuse, textures.TextureGetRdTexture(texture));
        EXPECT_EQ(info.normal, textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_NORMAL));
        EXPECT_EQ(info.specular, textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE));
        EXPECT_FALSE(info.useNormal);
        EXPECT_EQ(info.size, Math::IVec2(4, 4));
        EXPECT_EQ(info.sampler, materials.SamplerRdGetDefault(RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR,
                                                              RSE::CANVAS_ITEM_TEXTURE_REPEAT_ENABLED));

        // A canvas texture's own filter wins over the item's.
        const Core::Rid canvas = textures.CanvasTextureAllocate();
        textures.CanvasTextureInitialize(canvas);
        textures.CanvasTextureSetChannel(canvas, RSE::CANVAS_TEXTURE_CHANNEL_NORMAL, texture);
        textures.CanvasTextureSetTextureFilter(canvas, RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST);
        const TextureStorage::CanvasTextureInfo own = textures.CanvasTextureGetInfo(
            canvas, RSE::CANVAS_ITEM_TEXTURE_FILTER_LINEAR, RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED, false, false);
        EXPECT_EQ(own.diffuse, textures.TextureRdGetDefault(TextureStorage::DEFAULT_RD_TEXTURE_WHITE));
        EXPECT_EQ(own.size, Math::IVec2(1, 1));
        EXPECT_TRUE(own.useNormal);
        EXPECT_EQ(own.sampler, materials.SamplerRdGetDefault(RSE::CANVAS_ITEM_TEXTURE_FILTER_NEAREST,
                                                             RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED));
        // Neither says which filter: no info.
        const Core::Rid plain = textures.CanvasTextureAllocate();
        textures.CanvasTextureInitialize(plain);
        EXPECT_TRUE(textures
                        .CanvasTextureGetInfo(plain, RSE::CANVAS_ITEM_TEXTURE_FILTER_DEFAULT,
                                              RSE::CANVAS_ITEM_TEXTURE_REPEAT_DISABLED, false, false)
                        .IsNull());

        textures.CanvasTextureFree(canvas);
        textures.CanvasTextureFree(plain);
        textures.TextureFree(texture);
        textures.TexBlitShaderFree();
    }
    ExpectValidationClean(*test.device);
}

TEST(MaterialStorage, AnInstancesUniformsTakeTheirSlots) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Storages storages(*test.device);
        MaterialStorage &materials = storages.materials;
        // The scene shader asks for the spatial shaders' and materials' data.
        SceneShaderForwardClustered sceneShader(*test.device);
        ASSERT_TRUE(sceneShader.Init(materials, RenderForwardClustered::SceneShaderDefines()));
        const Core::Rid shader = CreateShader(materials, R"(shader_type spatial;

instance uniform float engine_amount = 0.5;
instance uniform vec4 engine_tint : source_color = vec4(1.0);

void fragment() {
	ALBEDO = engine_tint.rgb * engine_amount;
}
)");
        const Core::Rid material = CreateMaterial(materials, shader);
        auto *data = static_cast<SceneShaderForwardClustered::MaterialData *>(
            materials.MaterialGetData(material, MaterialStorage::SHADER_TYPE_3D));
        ASSERT_NE(data, nullptr);
        ASSERT_TRUE(data->shaderData->IsValid());

        // An instance with that material exports its instance uniforms and takes slots for them.
        const Core::Rid instance = Core::Rid::FromUint64(0x1234);
        InstanceUniforms uniforms;
        uniforms.MaterialsStart();
        uniforms.MaterialsAppend(materials, material);
        EXPECT_TRUE(uniforms.MaterialsFinish(materials, instance));
        ASSERT_TRUE(uniforms.IsAllocated());
        EXPECT_EQ(uniforms.GetDefault("engine_amount"), ShaderValue(0.5f));
        std::vector<PropertyInfo> properties;
        uniforms.GetPropertyList(properties);
        ASSERT_EQ(properties.size(), 2u); // by name, as GeometryInstance3D lists them under its own prefix
        EXPECT_EQ(properties[0].name, "engine_amount");
        EXPECT_EQ(properties[1].name, "engine_tint");
        EXPECT_EQ(properties[1].type, ShaderValue::COLOR);

        uniforms.Set(materials, instance, "engine_amount", ShaderValue(0.75f));
        EXPECT_EQ(uniforms.Get("engine_amount"), ShaderValue(0.75f));
        materials.UpdateGlobalShaderUniforms();
        // The instance's slots start at its location, in the order the shader declares its instance uniforms.
        EXPECT_EQ(FloatAt(GlobalBuffer(*test.device, materials), std::size_t(uniforms.Location())), 0.75f);

        uniforms.Free(materials, instance);
        EXPECT_FALSE(uniforms.IsAllocated());
        materials.MaterialFree(material);
        materials.ShaderFree(shader);
    }
    ExpectValidationClean(*test.device);
}
