// REN-6 checkpoint 1's reference scenes (step 7; RunicDocs › Godot-derived code › Godot itself is the reference): each
// scene is built through the scene renderer from what Godot 4.8 wrote of it (Tests/References/<scene>/scene.txt), and
// its image is compared with Godot's (reference.rgba) within the owner's tolerance.

#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "ReferenceScene.hpp"
#include "RenderDevice.hpp"
#include "SceneRenderer.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

// ---- the texture scene (Tests/References/textures) -----------------------------------------------------------------

const char *const kTextureScene = "textures";

// Godot's 49 image formats and its five other texture types (mipmaps, 2D array, cube map, cube map array, 3D).
constexpr std::size_t kTextureSceneQuads = 54;

// Godot's etcpak decompressor knows neither the signed EAC formats nor ETC2 with punch-through alpha (P91): on a device
// that cannot sample them, as lavapipe (which rendered the reference) and the desktop GPUs, Godot's texture storage
// refuses their images, and their quads draw the default white texture.
const std::set<std::string> kRefusedWithoutEtc2 = {"ETC2_R11S", "ETC2_RG11S", "ETC2_RGB8A1"};

// scene.txt and textures.bin, as render.gd writes them.
struct TextureScene {
    struct Texture {
        std::string kind; // 2d, array, cube, cube_array or 3d
        Core::ImageFormat format{};
        std::uint32_t width = 0, height = 0, depth = 0;
        bool mipmaps = false;
        std::vector<std::vector<std::uint8_t>> images; // a 2D texture's image, or each layer's or slice's
    };
    struct Parameter {
        std::string name;
        std::string texture; // empty for a number
        float number = 0.0f;
    };
    struct Instance {
        std::string name;
        std::string shader;
        Math::Mat4 transform{1.0f};
        std::vector<Parameter> parameters;
    };
    Extent viewport;
    EnvironmentSpec environment;
    ReferenceMesh quad;
    std::map<std::string, Texture> textures;
    std::vector<Instance> instances;
    CameraSpec camera;
};

TextureScene LoadTextureScene() {
    const std::filesystem::path dir = ReferenceDir(kTextureScene);
    const std::vector<std::byte> blob = ReadBytes(dir / "textures.bin");
    TextureScene scene;
    std::istringstream lines(ReadText(dir / "scene.txt"));
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        const std::string kind = Read<std::string>(in);
        if (kind == "viewport") {
            scene.viewport = {Read<std::uint32_t>(in), Read<std::uint32_t>(in)};
        } else if (kind == "environment") {
            scene.environment = ReadEnvironment(in);
        } else if (kind == "texture") {
            TextureScene::Texture &texture = scene.textures[Read<std::string>(in)];
            Expect(in, "kind");
            texture.kind = Read<std::string>(in);
            Expect(in, "format");
            texture.format = static_cast<Core::ImageFormat>(Read<int>(in)); // Godot's Image::Format, the same order
            Read<std::string>(in);                                          // its name
            Expect(in, "size");
            texture.width = Read<std::uint32_t>(in);
            texture.height = Read<std::uint32_t>(in);
            texture.depth = Read<std::uint32_t>(in);
            Expect(in, "mipmaps");
            texture.mipmaps = Read<int>(in) != 0;
            Expect(in, "images");
            texture.images.resize(Read<std::size_t>(in));
            for (std::vector<std::uint8_t> &image : texture.images) {
                const std::size_t offset = Read<std::size_t>(in), length = Read<std::size_t>(in);
                if (offset + length > blob.size()) {
                    ADD_FAILURE() << "textures.bin is shorter than scene.txt says";
                    continue;
                }
                const auto *bytes = reinterpret_cast<const std::uint8_t *>(blob.data()) + offset;
                image.assign(bytes, bytes + length);
            }
        } else if (kind == "instance") {
            TextureScene::Instance &instance = scene.instances.emplace_back();
            instance.name = Read<std::string>(in);
            Expect(in, "shader");
            instance.shader = Read<std::string>(in);
            Expect(in, "transform");
            instance.transform = ReadTransform(in);
        } else if (kind == "parameter") {
            if (scene.instances.empty()) {
                ADD_FAILURE() << "a parameter before any instance";
                continue;
            }
            TextureScene::Parameter &parameter = scene.instances.back().parameters.emplace_back();
            parameter.name = Read<std::string>(in);
            const std::string type = Read<std::string>(in);
            if (type == "texture") {
                parameter.texture = Read<std::string>(in);
            } else {
                EXPECT_EQ(type, "float");
                parameter.number = Read<float>(in);
            }
        } else if (kind == "camera") {
            scene.camera = ReadCamera(in);
        } else {
            ReadMeshArray(kind, in, scene.quad); // the quad's arrays; the rest are comments
        }
    }
    return scene;
}

TextureLayeredType LayeredType(const std::string &kind) {
    if (kind == "cube") {
        return TextureLayeredType::Cubemap;
    }
    return kind == "cube_array" ? TextureLayeredType::CubemapArray : TextureLayeredType::Array2D;
}

// Makes each texture through the scene renderer from Godot's bytes, as Godot's ImageTexture, Texture2DArray, Cubemap,
// CubemapArray and ImageTexture3D make theirs; the names of those the storage refused go to refused.
std::map<std::string, ShaderValue> MakeTextures(SceneRenderer &renderer, const TextureScene &scene,
                                                std::set<std::string> &refused) {
    std::map<std::string, ShaderValue> made;
    for (const auto &[name, texture] : scene.textures) {
        std::vector<Core::Image> images;
        for (const std::vector<std::uint8_t> &bytes : texture.images) {
            Core::Result<Core::Image> image =
                Core::Image::FromData(texture.width, texture.height, texture.mipmaps, texture.format, bytes);
            if (!image) {
                ADD_FAILURE() << name << ": " << image.GetError().message;
                return made;
            }
            images.push_back(std::move(image).Value());
        }
        std::uint64_t id = 0;
        if (texture.kind == "2d") {
            const Texture2DId texture2d = renderer.CreateTexture2D(images.front());
            id = texture2d.value;
            made.emplace(name, ShaderValue(texture2d));
        } else if (texture.kind == "3d") {
            const Texture3DId texture3d = renderer.CreateTexture3D(
                texture.format, static_cast<int>(texture.width), static_cast<int>(texture.height),
                static_cast<int>(texture.depth), texture.mipmaps, images);
            id = texture3d.value;
            made.emplace(name, ShaderValue(texture3d));
        } else {
            const TextureLayeredId layered = renderer.CreateTextureLayered(images, LayeredType(texture.kind));
            id = layered.value;
            made.emplace(name, ShaderValue(layered));
        }
        if (id == 0) {
            made.erase(name);
            refused.insert(name);
        }
    }
    return made;
}

} // namespace

TEST(ReferenceScenes, TexturesMatchGodotsImage) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto created = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(created) << created.GetError().message;
    SceneRenderer &renderer = *created.Value();

    const TextureScene scene = LoadTextureScene();
    ASSERT_EQ(scene.instances.size(), kTextureSceneQuads);
    ASSERT_EQ(scene.textures.size(), kTextureSceneQuads);

    std::set<std::string> refused;
    const std::map<std::string, ShaderValue> textures = MakeTextures(renderer, scene, refused);
    const bool samplesEac = test.device->TextureIsFormatSupportedForUsage(
        DataFormat::EacR11SnormBlock, TextureUsage::Sampling | TextureUsage::CanUpdate);
    if (samplesEac) {
        EXPECT_TRUE(refused.empty());
    } else {
        EXPECT_EQ(refused, kRefusedWithoutEtc2);
    }

    const MeshSurfaceData surface = scene.quad.Surface({});
    const MeshId quad = renderer.CreateMesh({&surface, 1});
    ASSERT_TRUE(quad);
    std::map<std::string, MaterialShaderId> shaders;
    for (const TextureScene::Instance &instance : scene.instances) {
        auto shader = shaders.find(instance.shader);
        if (shader == shaders.end()) {
            auto compiled = renderer.CreateMaterialShader(
                {instance.shader, ReadText(ReferenceDir(kTextureScene) / instance.shader)});
            ASSERT_TRUE(compiled) << compiled.GetError().message;
            shader = shaders.emplace(instance.shader, compiled.Value()).first;
        }
        const MaterialId material = renderer.CreateMaterial(shader->second);
        for (const TextureScene::Parameter &parameter : instance.parameters) {
            if (parameter.texture.empty()) {
                EXPECT_TRUE(renderer.SetMaterialParameter(material, parameter.name, parameter.number));
            } else if (!kRefusedWithoutEtc2.contains(parameter.texture)) {
                // (Godot's reference has no texture behind the refused ones: their quads draw the default white.)
                EXPECT_TRUE(renderer.SetMaterialParameter(material, parameter.name, textures.at(parameter.texture)))
                    << instance.name;
            }
        }
        const InstanceId placed = renderer.CreateInstance(quad, instance.transform);
        ASSERT_TRUE(placed);
        renderer.SetInstanceMaterialOverride(placed, material);
    }
    renderer.SetEnvironment(scene.environment);
    const RenderTargetId target = renderer.CreateRenderTarget(scene.viewport);
    ASSERT_TRUE(target);

    renderer.Render(target, scene.camera);
    const std::vector<std::byte> image =
        AsGodotsViewportImage(TextureBytes(*test.device, renderer.GetRenderTargetTexture(target)));
    ExpectMatchesGodot(kTextureScene, image, scene.viewport);
    EXPECT_EQ(renderer.LastRenderStats().visibleInstances, kTextureSceneQuads);
    ExpectValidationClean(*test.device);
}
