// REN-3's Done when: a cube on a plane with a sun shadow matches Godot 4.8's image of the same
// scene within the tolerance (99% of the pixels within 8/255 on every channel). The scene comes from
// Tests/References/first_lit_scene/scene.txt and the reference pixels from reference.rgba, both
// written by Godot (render.gd); the material is the same lit.gdshader file on both sides.

#include "Color.hpp"
#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "Log.hpp"
#include "ReferenceScene.hpp"
#include "RenderDevice.hpp"
#include "SceneRenderer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

const std::filesystem::path kSceneDir = ReferenceDir("first_lit_scene");

// The lines logged while it lives (installed as the log's sink; the renderer's workers may log too).
class CapturedLog {
  public:
    CapturedLog() { Core::SetLogSink(&CapturedLog::Sink, this); }
    ~CapturedLog() { Core::SetLogSink(nullptr, nullptr); }
    CapturedLog(const CapturedLog &) = delete;
    CapturedLog &operator=(const CapturedLog &) = delete;

    bool Contains(std::string_view text) {
        std::scoped_lock lock(m_Mutex);
        return std::any_of(m_Lines.begin(), m_Lines.end(),
                           [&](const std::string &line) { return line.find(text) != std::string::npos; });
    }

  private:
    static void Sink(const Core::LogRecord &record, void *user) {
        auto &log = *static_cast<CapturedLog *>(user);
        std::scoped_lock lock(log.m_Mutex);
        log.m_Lines.emplace_back(record.message);
    }
    std::mutex m_Mutex;
    std::vector<std::string> m_Lines;
};

// scene.txt, as render.gd writes it: one record per line, a keyword, then named fields.
struct SceneFile {
    struct Mesh : ReferenceMesh {
        std::string material;
        Math::Mat4 transform{1.0f};
    };
    struct Material {
        Color albedo{1.0f, 1.0f, 1.0f, 1.0f}; // a source_color uniform takes Godot's Color
        float uvScale = 1.0f;
        bool textured = false;
    };
    Extent viewport;
    EnvironmentSpec environment;
    std::vector<std::byte> checker;
    Extent checkerSize;
    std::map<std::string, Material> materials;
    std::vector<Mesh> meshes;
    DirectionalLightSpec light;
    Math::Mat4 lightTransform{1.0f};
    CameraSpec camera;
};

SceneFile LoadScene() {
    SceneFile scene;
    std::istringstream lines(ReadText(kSceneDir / "scene.txt"));
    std::string line;
    SceneFile::Mesh *mesh = nullptr;
    while (std::getline(lines, line)) {
        std::istringstream in(line);
        const std::string kind = Read<std::string>(in);
        if (kind == "viewport") {
            scene.viewport = {Read<std::uint32_t>(in), Read<std::uint32_t>(in)};
        } else if (kind == "environment") {
            scene.environment = ReadEnvironment(in);
        } else if (kind == "texture") {
            Read<std::string>(in);
            scene.checkerSize = {Read<std::uint32_t>(in), Read<std::uint32_t>(in)};
            for (int value = 0; in >> value;) {
                scene.checker.push_back(static_cast<std::byte>(value));
            }
        } else if (kind == "material") {
            SceneFile::Material &material = scene.materials[Read<std::string>(in)];
            Expect(in, "shader");
            EXPECT_EQ(Read<std::string>(in), "lit.gdshader");
            Expect(in, "albedo");
            const Math::Vec4 albedo{ReadVec3(in), Read<float>(in)}; // braces: read in order
            material.albedo = Color(albedo.r, albedo.g, albedo.b, albedo.a);
            Expect(in, "uv_scale");
            material.uvScale = Read<float>(in);
            Expect(in, "texture");
            material.textured = Read<std::string>(in) != "none";
        } else if (kind == "mesh") {
            mesh = &scene.meshes.emplace_back();
            Read<std::string>(in);
            Expect(in, "material");
            mesh->material = Read<std::string>(in);
            Expect(in, "transform");
            mesh->transform = ReadTransform(in);
        } else if (mesh != nullptr && ReadMeshArray(kind, in, *mesh)) {
            // one of the last mesh's arrays
        } else if (kind == "light") {
            scene.light = ReadDirectionalLight(in, scene.lightTransform);
        } else if (kind == "camera") {
            scene.camera = ReadCamera(in);
        }
    }
    return scene;
}

struct BuiltScene {
    std::vector<InstanceId> instances;
    LightId light;
    RenderTargetId target;
};

BuiltScene Build(SceneRenderer &renderer, const SceneFile &scene) {
    BuiltScene built;
    auto shader = renderer.CreateMaterialShader(
        {"lit.gdshader", ReadText(kSceneDir / "lit.gdshader")});
    EXPECT_TRUE(shader) << (shader ? "" : shader.GetError().message);
    if (!shader) {
        return built;
    }
    const Texture2DId checker = renderer.CreateTexture2D({scene.checkerSize, scene.checker});
    EXPECT_TRUE(checker);
    std::map<std::string, MaterialId> materials;
    for (const auto &[name, spec] : scene.materials) {
        const MaterialId material = renderer.CreateMaterial(shader.Value());
        EXPECT_TRUE(renderer.SetMaterialParameter(material, "albedo", spec.albedo));
        EXPECT_TRUE(renderer.SetMaterialParameter(material, "uv_scale", spec.uvScale));
        if (spec.textured) {
            EXPECT_TRUE(renderer.SetMaterialParameter(material, "albedo_texture", checker));
        }
        materials[name] = material;
    }
    for (const SceneFile::Mesh &mesh : scene.meshes) {
        const MeshSurfaceData surface = mesh.Surface(materials.at(mesh.material));
        const MeshId id = renderer.CreateMesh({&surface, 1});
        EXPECT_TRUE(id);
        built.instances.push_back(renderer.CreateInstance(id, mesh.transform));
    }
    built.light = renderer.CreateDirectionalLight(scene.light, scene.lightTransform);
    renderer.SetEnvironment(scene.environment);
    built.target = renderer.CreateRenderTarget(scene.viewport);
    return built;
}

} // namespace

TEST(SceneRenderer, MatchesGodotsImageOfTheFirstLitScene) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;

    const SceneFile scene = LoadScene();
    ASSERT_EQ(scene.meshes.size(), 2u);
    const BuiltScene built = Build(*renderer.Value(), scene);
    ASSERT_TRUE(built.target);

    renderer.Value()->Render(built.target, scene.camera);
    const std::vector<std::byte> image =
        AsGodotsViewportImage(TextureBytes(*test.device, renderer.Value()->GetRenderTargetTexture(built.target)));
    ExpectMatchesGodot("first_lit_scene", image, scene.viewport);

    const RenderStats &stats = renderer.Value()->LastRenderStats();
    EXPECT_EQ(stats.visibleInstances, 2u);
    EXPECT_EQ(stats.shadowCasters, 2u);
    // Godot's render info (REN-4): the plane's 2 triangles and the cube's 12, one draw each, in the
    // camera's passes and in the shadow's.
    EXPECT_EQ(stats.visible.objects, 2u);
    EXPECT_EQ(stats.visible.primitives, 14u);
    EXPECT_EQ(stats.visible.drawCalls, 2u);
    EXPECT_EQ(stats.shadow.objects, 2u);
    EXPECT_EQ(stats.shadow.primitives, 14u);
    EXPECT_EQ(stats.shadow.drawCalls, 2u);
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, CullsWhatTheCameraCannotSee) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const SceneFile scene = LoadScene();
    BuiltScene built = Build(*renderer.Value(), scene);
    ASSERT_EQ(built.instances.size(), 2u);

    // Move the cube far behind the camera: it is culled from the view.
    Math::Mat4 farAway(1.0f);
    farAway[3] = Math::Vec4(0.0f, 0.5f, 500.0f, 1.0f);
    renderer.Value()->SetInstanceTransform(built.instances[1], farAway);
    renderer.Value()->Render(built.target, scene.camera);
    SubmitAndSync(*test.device);
    EXPECT_EQ(renderer.Value()->LastRenderStats().visibleInstances, 1u);
    EXPECT_EQ(renderer.Value()->LastRenderStats().culledInstances, 1u);
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, ABrokenMaterialShaderNamesItsLine) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    auto shader = renderer.Value()->CreateMaterialShader(
        {"engine:test_broken.gdshader",
         "shader_type spatial;\n\nvoid fragment() {\n    ALBEDO = vec2(1.0);\n}\n"});
    ASSERT_FALSE(shader);
    EXPECT_NE(shader.GetError().message.find("engine:test_broken.gdshader:4:"), std::string::npos)
        << shader.GetError().message;
}

// Godot's Shader resource takes any shader_type; the scene renderer draws spatial materials, and says so at line 1.
TEST(SceneRenderer, AMaterialShaderOfAnotherTypeFails) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    auto shader = renderer.Value()->CreateMaterialShader(
        {"engine:test_canvas.gdshader", "shader_type canvas_item;\nvoid fragment() {}\n"});
    ASSERT_FALSE(shader);
    EXPECT_NE(shader.GetError().message.find("engine:test_canvas.gdshader:1:"), std::string::npos)
        << shader.GetError().message;
}

// Godot's Shader::set_code: when the preprocessor fails, the code goes on as written and the shading language reports
// the error, at the first directive (D85).
TEST(SceneRenderer, AMaterialShadersPreprocessorErrorNamesTheDirective) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    auto shader = renderer.Value()->CreateMaterialShader(
        {"engine:test_include.gdshader",
         "shader_type spatial;\n#include \"engine:test_missing.gdshaderinc\"\nvoid fragment() {}\n"});
    ASSERT_FALSE(shader);
    EXPECT_NE(shader.GetError().message.find("engine:test_include.gdshader:2:"), std::string::npos)
        << shader.GetError().message;
}

// A material whose shader is freed draws with the default material (Godot's shader_free leaves its materials without
// data), and freeing what was freed changes nothing.
TEST(SceneRenderer, AMaterialOutlivesItsShader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    SceneRenderer &scene = *renderer.Value();
    auto shader = scene.CreateMaterialShader({"lit.gdshader", ReadText(kSceneDir / "lit.gdshader")});
    ASSERT_TRUE(shader) << shader.GetError().message;
    const MaterialId material = scene.CreateMaterial(shader.Value());
    ASSERT_TRUE(material);
    const std::vector<Math::Vec3> positions{{-1.0f, -1.0f, -3.0f}, {1.0f, -1.0f, -3.0f}, {0.0f, 1.0f, -3.0f}};
    const std::vector<std::uint32_t> indices{0, 2, 1};
    const MeshSurfaceData surface{positions, {}, {}, {}, indices, material, {}, {}};
    const MeshId mesh = scene.CreateMesh({&surface, 1});
    ASSERT_TRUE(scene.CreateInstance(mesh, Math::Mat4(1.0f)));
    const RenderTargetId target = scene.CreateRenderTarget({16, 16});
    ASSERT_TRUE(target);
    scene.Free(shader.Value());
    scene.Free(shader.Value());
    scene.Render(target, CameraSpec{});
    EXPECT_EQ(scene.LastRenderStats().visibleInstances, 1u);
    EXPECT_FALSE(scene.SetMaterialParameter(material, "roughness", 0.5f)); // no shader: no uniform
    scene.Free(material);
    EXPECT_FALSE(scene.SetMaterialParameter(material, "roughness", 0.5f));
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, RefusesParametersTheShaderDoesNotDeclare) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    auto shader = renderer.Value()->CreateMaterialShader(
        {"lit.gdshader", ReadText(kSceneDir / "lit.gdshader")});
    ASSERT_TRUE(shader) << shader.GetError().message;
    const MaterialId material = renderer.Value()->CreateMaterial(shader.Value());
    EXPECT_TRUE(renderer.Value()->SetMaterialParameter(material, "roughness", 0.5f));
    EXPECT_FALSE(renderer.Value()->SetMaterialParameter(material, "no_such_uniform", 0.5f));
    EXPECT_FALSE(renderer.Value()->SetMaterialParameter(material, "roughness", Math::Vec3(1.0f)));
}

TEST(SceneRenderer, AMeshKnowsItsBounds) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const std::vector<Math::Vec3> positions{{-1.0f, 0.0f, -2.0f}, {3.0f, 1.0f, 0.0f}, {0.0f, 4.0f, 1.0f}};
    const MeshSurfaceData surface{positions, {}, {}, {}, {}, {}, {}, {}};
    const MeshId mesh = renderer.Value()->CreateMesh({&surface, 1});
    ASSERT_TRUE(mesh);
    const Math::AABB box = renderer.Value()->GetMeshAABB(mesh);
    EXPECT_EQ(box.position, Math::Vec3(-1.0f, 0.0f, -2.0f));
    EXPECT_EQ(box.size, Math::Vec3(4.0f, 4.0f, 3.0f));

    const std::vector<std::uint32_t> outOfRange{0, 1, 7};
    const MeshSurfaceData broken{positions, {}, {}, {}, outOfRange, {}, {}, {}};
    EXPECT_FALSE(renderer.Value()->CreateMesh({&broken, 1}));
}

TEST(SceneRenderer, ARenderTargetHasItsSize) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const RenderTargetId target = renderer.Value()->CreateRenderTarget({64, 32});
    ASSERT_TRUE(target);
    const TextureFormat format = test.device->TextureGetFormat(renderer.Value()->GetRenderTargetTexture(target));
    EXPECT_EQ(format.width, 64u);
    EXPECT_EQ(format.height, 32u);
    // An empty scene renders the background color (sRGB in, sRGB out through the linear tonemapper).
    EnvironmentSpec environment;
    environment.backgroundColor = {0.5f, 0.25f, 1.0f};
    renderer.Value()->SetEnvironment(environment);
    renderer.Value()->Render(target, CameraSpec{});
    const std::vector<std::byte> pixels = TextureBytes(*test.device, renderer.Value()->GetRenderTargetTexture(target));
    ASSERT_EQ(pixels.size(), 64u * 32u * kRgba);
    EXPECT_NEAR(std::to_integer<int>(pixels[0]), 128, 1);
    EXPECT_NEAR(std::to_integer<int>(pixels[1]), 64, 1);
    EXPECT_NEAR(std::to_integer<int>(pixels[2]), 255, 1);
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, TheTonemapperScalesTheSceneByTheExposure) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const RenderTargetId target = renderer.Value()->CreateRenderTarget({64, 32});
    ASSERT_TRUE(target);
    // ToneMapper's linear tonemapper: the linear color times the exposure, converted to sRGB for the 8-bit target
    // (clamped there).
    EnvironmentSpec environment;
    environment.backgroundColor = {0.5f, 0.25f, 1.0f};
    environment.exposure = 2.0f;
    renderer.Value()->SetEnvironment(environment);
    renderer.Value()->Render(target, CameraSpec{});
    const std::vector<std::byte> pixels = TextureBytes(*test.device, renderer.Value()->GetRenderTargetTexture(target));
    ASSERT_EQ(pixels.size(), 64u * 32u * kRgba);
    const auto exposed = [](float srgb) {
        const float linear = Color::SrgbToLinear(srgb) * 2.0f;
        const float out = linear < 0.0031308f ? linear * 12.92f : 1.055f * std::pow(linear, 1.0f / 2.4f) - 0.055f;
        return int(std::lround(std::clamp(out, 0.0f, 1.0f) * 255.0f));
    };
    EXPECT_NEAR(std::to_integer<int>(pixels[0]), exposed(0.5f), 1);
    EXPECT_NEAR(std::to_integer<int>(pixels[1]), exposed(0.25f), 1);
    EXPECT_NEAR(std::to_integer<int>(pixels[2]), 255, 1);
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, ATextureTheStorageRefusesLeavesNoRidBehind) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    constexpr std::uint32_t kSide = 4;
    Core::Result<Core::Image> face = Core::Image::FromData(kSide, kSide, false, Core::ImageFormat::Rgba8,
                                                           std::vector<std::uint8_t>(kSide * kSide * kRgba, 0x80));
    ASSERT_TRUE(face);
    const std::vector<Core::Image> fiveFaces(5, face.Value());
    CapturedLog log;
    {
        auto renderer = SceneRenderer::Create(*test.device);
        ASSERT_TRUE(renderer) << renderer.GetError().message;
        // Godot's texture storage wants a cube map's six faces and each slice of a 3D texture: it refuses both, and
        // the RIDs it was given stay uninitialized, which the facade gives a placeholder to free them.
        EXPECT_FALSE(renderer.Value()->CreateTextureLayered(fiveFaces, TextureLayeredType::Cubemap));
        EXPECT_FALSE(
            renderer.Value()->CreateTexture3D(Core::ImageFormat::Rgba8, kSide, kSide, 2, false, {&face.Value(), 1}));
        // What it accepts is made, and freed with the renderer.
        EXPECT_TRUE(renderer.Value()->CreateTextureLayered({fiveFaces.data(), 1}, TextureLayeredType::Array2D));
        ExpectValidationClean(*test.device);
    }
    // The renderer is gone, its texture storage with it, and no RID was left allocated.
    EXPECT_FALSE(log.Contains("leaked at exit"));
}

TEST(SceneRenderer, AMaterialShaderIncludesFilesThroughTheLoader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto renderer = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(renderer) << renderer.GetError().message;
    const MaterialShaderSource source{"engine:test_includes.gdshader", "shader_type spatial;\n"
                                                                       "#include \"test_albedo.gdshaderinc\"\n"
                                                                       "void fragment() { ALBEDO = test_albedo(); }\n"};
    // Without a loader the include cannot resolve, and the shader fails at its line.
    const Core::Result<MaterialShaderId> without = renderer.Value()->CreateMaterialShader(source);
    ASSERT_FALSE(without);
    EXPECT_NE(without.GetError().message.find("engine:test_includes.gdshader:2:"), std::string::npos)
        << without.GetError().message;
    // The loader is asked for the path as written, with the path of the file that includes it.
    std::vector<std::pair<std::string, std::string>> asked;
    renderer.Value()->SetShaderIncludeLoader(
        [&](std::string_view path, std::string_view includer) -> std::optional<MaterialShaderInclude> {
            asked.emplace_back(path, includer);
            if (path != "test_albedo.gdshaderinc") {
                return std::nullopt;
            }
            return MaterialShaderInclude{"engine:test_albedo.gdshaderinc",
                                         "vec3 test_albedo() { return vec3(0.25, 0.5, 1.0); }\n"};
        });
    const Core::Result<MaterialShaderId> with = renderer.Value()->CreateMaterialShader(source);
    ASSERT_TRUE(with) << with.GetError().message;
    ASSERT_EQ(asked.size(), 1u);
    EXPECT_EQ(asked[0].first, "test_albedo.gdshaderinc");
    EXPECT_EQ(asked[0].second, "engine:test_includes.gdshader");
    ExpectValidationClean(*test.device);
}

TEST(SceneRenderer, AStandardMaterialTakesItsPropertiesByName) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    auto created = SceneRenderer::Create(*test.device);
    ASSERT_TRUE(created) << created.GetError().message;
    SceneRenderer &renderer = *created.Value();
    const MaterialId standard = renderer.CreateStandardMaterial3D();
    const MaterialId orm = renderer.CreateOrmMaterial3D();
    ASSERT_TRUE(standard);
    ASSERT_TRUE(orm);
    EXPECT_TRUE(renderer.SetMaterialProperty(standard, "albedo_color", Color(0.5f, 0.25f, 1.0f, 1.0f)));
    EXPECT_TRUE(renderer.SetMaterialProperty(standard, "roughness", 0.5));
    EXPECT_TRUE(renderer.SetMaterialProperty(orm, "transparency", std::int64_t(1)));
    // A texture by its handle.
    const std::vector<std::byte> white(4 * 4 * kRgba, std::byte{0xFF});
    const Texture2DId texture = renderer.CreateTexture2D(ImageData{{4, 4}, white});
    ASSERT_TRUE(texture);
    EXPECT_TRUE(renderer.SetMaterialProperty(orm, "orm_texture", texture));
    // A value of a type that does not convert is reported, as Godot's setter reports it.
    EXPECT_FALSE(renderer.SetMaterialProperty(standard, "albedo_color", true));
    // An unknown name fails on an ORMMaterial3D; StandardMaterial3D's 3.x remap reports it set (Godot's, P87).
    EXPECT_FALSE(renderer.SetMaterialProperty(orm, "engine_test_no_such_property", 1.0));
    EXPECT_TRUE(renderer.SetMaterialProperty(standard, "engine_test_no_such_property", 1.0));
    // A material of a shader takes no properties.
    auto shader = renderer.CreateMaterialShader(
        {"engine:test_plain.gdshader", "shader_type spatial;\nvoid fragment() { ALBEDO = vec3(1.0); }\n"});
    ASSERT_TRUE(shader) << shader.GetError().message;
    const MaterialId plain = renderer.CreateMaterial(shader.Value());
    EXPECT_FALSE(renderer.SetMaterialProperty(plain, "albedo_color", Color(1.0f, 1.0f, 1.0f, 1.0f)));
    // A mesh and an instance take it; a freed one takes nothing more.
    const std::vector<Math::Vec3> positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    const MeshSurfaceData surface{positions, {}, {}, {}, {}, standard, {}, {}};
    const MeshId mesh = renderer.CreateMesh({&surface, 1});
    ASSERT_TRUE(mesh);
    const InstanceId instance = renderer.CreateInstance(mesh, Math::Mat4(1.0f));
    renderer.SetInstanceMaterialOverride(instance, orm);
    renderer.Free(standard);
    EXPECT_FALSE(renderer.SetMaterialProperty(standard, "roughness", 0.25));
    const RenderTargetId target = renderer.CreateRenderTarget({32, 32});
    ASSERT_TRUE(target);
    renderer.BeginFrame(1.0 / 60.0);
    renderer.Render(target, CameraSpec{});
    ExpectValidationClean(*test.device);
}
