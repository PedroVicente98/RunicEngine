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

// ---- what both scenes write: textures from Godot's bytes ------------------------------------------------------------

// A texture as render.gd records it: "texture <name> kind <k> format <n> <its name> size w h d mipmaps 0|1 images n",
// then each image's offset and length in textures.bin.
struct ReferenceTexture {
    std::string kind; // 2d, array, cube, cube_array or 3d
    Core::ImageFormat format{};
    std::uint32_t width = 0, height = 0, depth = 0;
    bool mipmaps = false;
    std::vector<std::vector<std::uint8_t>> images; // a 2D texture's image, or each layer's or slice's
};

// Reads a texture record after its keyword and name.
void ReadTexture(std::istringstream &in, const std::vector<std::byte> &blob, ReferenceTexture &texture) {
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
}

TextureLayeredType LayeredType(const std::string &kind) {
    if (kind == "cube") {
        return TextureLayeredType::Cubemap;
    }
    return kind == "cube_array" ? TextureLayeredType::CubemapArray : TextureLayeredType::Array2D;
}

// Makes each texture through the scene renderer from Godot's bytes, as Godot's ImageTexture, Texture2DArray, Cubemap,
// CubemapArray and ImageTexture3D make theirs; the names of those the storage refused go to refused.
std::map<std::string, ShaderValue> MakeTextures(SceneRenderer &renderer,
                                                const std::map<std::string, ReferenceTexture> &textures,
                                                std::set<std::string> &refused) {
    std::map<std::string, ShaderValue> made;
    for (const auto &[name, texture] : textures) {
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
    std::map<std::string, ReferenceTexture> textures;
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
            ReadTexture(in, blob, scene.textures[Read<std::string>(in)]);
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

// ---- the material scene (Tests/References/materials) ---------------------------------------------------------------

const char *const kMaterialScene = "materials";

// StandardMaterial3D's and ORMMaterial3D's features, a cell each, ten columns by seven rows.
constexpr std::size_t kMaterialSceneCells = 70;

// The frame step BeginFrame is given (the scene does not move).
constexpr double kFrameStep = 1.0 / 60.0;

// The cells whose image is each GPU's own, compared within the whole image only: Godot's alpha hash (hash_3d)
// multiplies the sine of large numbers by 10^4, so its pattern follows the GPU's sine. Godot's own images of the cell
// on NVIDIA and on lavapipe have 64.5% of its pixels within the tolerance; Runic's equals Godot's on each device (P94).
// render.gd puts it last, where its shadow falls into no other cell.
const std::set<std::string> kDeviceDependentCells = {"alpha_hash"};

// scene.txt and textures.bin, as render.gd writes them.
struct MaterialScene {
    struct Material {
        std::string name;
        bool orm = false;
        std::vector<std::string> settings; // property=type:value, in the order render.gd applied them
    };
    struct Instance {
        std::string name, mesh, material;
        Math::Mat4 transform{1.0f};
    };
    Extent viewport;
    EnvironmentSpec environment;
    std::map<std::string, ReferenceTexture> textures;
    std::map<std::string, ReferenceMesh> meshes;
    std::vector<Material> materials;
    std::vector<Instance> instances;
    std::vector<ImageRegion> cells;                // compared on their own as well
    std::vector<ImageRegion> deviceDependentCells; // within the whole image only
    DirectionalLightSpec light;
    Math::Mat4 lightTransform{1.0f};
    CameraSpec camera;
};

MaterialScene LoadMaterialScene() {
    const std::filesystem::path dir = ReferenceDir(kMaterialScene);
    const std::vector<std::byte> blob = ReadBytes(dir / "textures.bin");
    MaterialScene scene;
    ReferenceMesh *mesh = nullptr; // the mesh whose arrays the next lines hold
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
            ReadTexture(in, blob, scene.textures[Read<std::string>(in)]);
        } else if (kind == "mesh") {
            mesh = &scene.meshes[Read<std::string>(in)];
        } else if (kind == "material") {
            MaterialScene::Material &material = scene.materials.emplace_back();
            material.name = Read<std::string>(in);
            Expect(in, "class");
            material.orm = Read<std::string>(in) == "ORM";
            for (std::string setting; in >> setting;) {
                material.settings.push_back(setting);
            }
        } else if (kind == "instance") {
            MaterialScene::Instance &instance = scene.instances.emplace_back();
            instance.name = Read<std::string>(in);
            Expect(in, "mesh");
            instance.mesh = Read<std::string>(in);
            Expect(in, "material");
            instance.material = Read<std::string>(in);
            Expect(in, "cell");
            Read<int>(in);
            Expect(in, "transform");
            instance.transform = ReadTransform(in);
        } else if (kind == "cell") {
            const int index = Read<int>(in);
            const std::string name = Read<std::string>(in);
            Expect(in, "rect");
            ImageRegion cell{std::to_string(index) + " " + name};
            cell.x0 = Read<int>(in);
            cell.y0 = Read<int>(in);
            cell.x1 = Read<int>(in);
            cell.y1 = Read<int>(in);
            (kDeviceDependentCells.contains(name) ? scene.deviceDependentCells : scene.cells).push_back(cell);
        } else if (kind == "light") {
            scene.light = ReadDirectionalLight(in, scene.lightTransform);
        } else if (kind == "camera") {
            scene.camera = ReadCamera(in);
        } else if (mesh != nullptr) {
            ReadMeshArray(kind, in, *mesh); // the current mesh's arrays; the rest are comments
        }
    }
    return scene;
}

// A material's setting as the material takes it (render.gd's parse_value): b, i, f, c (Color), v3 (Vector3), and t,
// a texture by its name.
ShaderValue SettingValue(const std::string &text, const std::map<std::string, ShaderValue> &textures) {
    const std::size_t colon = text.find(':');
    const std::string kind = text.substr(0, colon);
    const std::string body = text.substr(colon + 1);
    std::vector<float> numbers;
    std::istringstream parts(body);
    for (std::string part; std::getline(parts, part, ',');) {
        numbers.push_back(kind == "b" || kind == "t" ? 0.0f : std::stof(part));
    }
    if (kind == "b") {
        return ShaderValue(body == "true");
    }
    if (kind == "i") {
        return ShaderValue(std::int64_t(std::stoll(body)));
    }
    if (kind == "f") {
        return ShaderValue(std::stod(body));
    }
    if (kind == "c") {
        return ShaderValue(Color(numbers.at(0), numbers.at(1), numbers.at(2), numbers.at(3)));
    }
    if (kind == "v3") {
        return ShaderValue(Math::Vec3(numbers.at(0), numbers.at(1), numbers.at(2)));
    }
    EXPECT_EQ(kind, "t") << text;
    const auto texture = textures.find(body);
    if (texture == textures.end()) {
        ADD_FAILURE() << "no texture " << body;
        return ShaderValue();
    }
    return texture->second;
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
    const std::map<std::string, ShaderValue> textures = MakeTextures(renderer, scene.textures, refused);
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

TEST(ReferenceScenes, MaterialsMatchGodotsImage) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto created = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(created) << created.GetError().message;
    SceneRenderer &renderer = *created.Value();

    const MaterialScene scene = LoadMaterialScene();
    ASSERT_EQ(scene.cells.size() + scene.deviceDependentCells.size(), kMaterialSceneCells);
    ASSERT_EQ(scene.deviceDependentCells.size(), kDeviceDependentCells.size());

    std::set<std::string> refused;
    const std::map<std::string, ShaderValue> textures = MakeTextures(renderer, scene.textures, refused);
    EXPECT_TRUE(refused.empty());
    // render.gd's StandardMaterial3Ds and ORMMaterial3Ds, their settings applied in the same order through set().
    std::map<std::string, MaterialId> materials;
    for (const MaterialScene::Material &material : scene.materials) {
        const MaterialId made = material.orm ? renderer.CreateOrmMaterial3D() : renderer.CreateStandardMaterial3D();
        ASSERT_TRUE(made) << material.name;
        for (const std::string &setting : material.settings) {
            const std::size_t equals = setting.find('=');
            const Core::Result<void> set = renderer.SetMaterialProperty(
                made, setting.substr(0, equals), SettingValue(setting.substr(equals + 1), textures));
            EXPECT_TRUE(set) << material.name << " " << setting << ": " << (set ? "" : set.GetError().message);
        }
        materials.emplace(material.name, made);
    }
    std::map<std::string, MeshId> meshes;
    for (const auto &[name, mesh] : scene.meshes) {
        const MeshSurfaceData surface = mesh.Surface({});
        const MeshId made = renderer.CreateMesh({&surface, 1});
        ASSERT_TRUE(made) << name;
        meshes.emplace(name, made);
    }
    for (const MaterialScene::Instance &instance : scene.instances) {
        const InstanceId placed = renderer.CreateInstance(meshes.at(instance.mesh), instance.transform);
        ASSERT_TRUE(placed) << instance.name;
        renderer.SetInstanceMaterialOverride(placed, materials.at(instance.material));
    }
    ASSERT_TRUE(renderer.CreateDirectionalLight(scene.light, scene.lightTransform));
    renderer.SetEnvironment(scene.environment);
    const RenderTargetId target = renderer.CreateRenderTarget(scene.viewport);
    ASSERT_TRUE(target);

    // Godot's scene tree flushes the materials' changes when idle, before the server draws.
    renderer.BeginFrame(kFrameStep);
    renderer.Render(target, scene.camera);
    const std::vector<std::byte> image =
        AsGodotsViewportImage(TextureBytes(*test.device, renderer.GetRenderTargetTexture(target)));
    ExpectMatchesGodot(kMaterialScene, image, scene.viewport, scene.cells);
    ExpectValidationClean(*test.device);
}
