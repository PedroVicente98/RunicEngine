// REN-3's Done when: a cube on a plane with a sun shadow matches Godot 4.8's image of the same
// scene within the tolerance (99% of the pixels within 8/255 on every channel). The scene comes from
// Tests/References/first_lit_scene/scene.txt and the reference pixels from reference.rgba, both
// written by Godot (render.gd); the material is the same lit.gdshader file on both sides.

#include "Color.hpp"
#include "GpuTestSupport.hpp"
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
#include <sstream>
#include <string>
#include <vector>

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Testing;

namespace {

const std::filesystem::path kSceneDir =
    std::filesystem::path(RUNIC_RENDERER_TEST_REFERENCES_DIR) / "first_lit_scene";

constexpr double kRequiredMatch = 0.99;   // the owner's tolerance: 99% of the pixels...
constexpr int kChannelTolerance = 8;      // ...within 8/255 on every channel
constexpr std::size_t kRgba = 4;
constexpr std::size_t kAlpha = 3; // the alpha's byte in an RGBA8 pixel

std::string ReadText(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

std::vector<std::byte> ReadBytes(const std::filesystem::path &path) {
    const std::string text = ReadText(path);
    std::vector<std::byte> bytes(text.size());
    std::memcpy(bytes.data(), text.data(), text.size());
    return bytes;
}

// scene.txt, as render.gd writes it: one record per line, a keyword, then named fields.
struct SceneFile {
    struct Mesh {
        std::string material;
        Math::Mat4 transform{1.0f};
        std::vector<Math::Vec3> positions, normals;
        std::vector<Math::Vec4> tangents;
        std::vector<Math::Vec2> uvs;
        std::vector<std::uint32_t> indices;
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

template <class T> T Read(std::istringstream &in) {
    T value{};
    in >> value;
    return value;
}

Math::Vec3 ReadVec3(std::istringstream &in) {
    const float x = Read<float>(in), y = Read<float>(in), z = Read<float>(in);
    return {x, y, z};
}

// Godot's Transform3D as render.gd writes it: the basis columns, then the origin.
Math::Mat4 ReadTransform(std::istringstream &in) {
    Math::Mat4 m(1.0f);
    for (int column = 0; column < 4; column++) {
        m[column] = Math::Vec4(ReadVec3(in), column == 3 ? 1.0f : 0.0f);
    }
    return m;
}

void Expect(std::istringstream &in, const char *word) {
    EXPECT_EQ(Read<std::string>(in), word);
}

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
            Expect(in, "background");
            scene.environment.backgroundColor = ReadVec3(in);
            Expect(in, "ambient");
            scene.environment.ambientColor = ReadVec3(in);
            Expect(in, "ambient_energy");
            scene.environment.ambientEnergy = Read<float>(in);
            Expect(in, "tonemap");
            EXPECT_EQ(Read<std::string>(in), "linear");
            Expect(in, "exposure");
            scene.environment.exposure = Read<float>(in);
            Expect(in, "white");
            scene.environment.white = Read<float>(in);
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
        } else if (kind == "positions" || kind == "normals") {
            auto &values = kind == "positions" ? mesh->positions : mesh->normals;
            values.resize(Read<std::size_t>(in));
            for (Math::Vec3 &v : values) {
                v = ReadVec3(in);
            }
        } else if (kind == "tangents") {
            mesh->tangents.resize(Read<std::size_t>(in));
            for (Math::Vec4 &v : mesh->tangents) {
                v = Math::Vec4{ReadVec3(in), Read<float>(in)}; // braces: read in order
            }
        } else if (kind == "uvs") {
            mesh->uvs.resize(Read<std::size_t>(in));
            for (Math::Vec2 &v : mesh->uvs) {
                v = {Read<float>(in), Read<float>(in)};
            }
        } else if (kind == "indices") {
            mesh->indices.resize(Read<std::size_t>(in));
            for (std::uint32_t &i : mesh->indices) {
                i = Read<std::uint32_t>(in);
            }
        } else if (kind == "light") {
            Expect(in, "directional");
            Expect(in, "color");
            scene.light.color = ReadVec3(in);
            Expect(in, "energy");
            scene.light.energy = Read<float>(in);
            Expect(in, "specular");
            scene.light.specular = Read<float>(in);
            Expect(in, "shadow");
            EXPECT_EQ(Read<std::string>(in), "orthogonal");
            scene.light.shadow = true;
            Expect(in, "max_distance");
            scene.light.shadowMaxDistance = Read<float>(in);
            Expect(in, "bias");
            scene.light.shadowBias = Read<float>(in);
            Expect(in, "normal_bias");
            scene.light.shadowNormalBias = Read<float>(in);
            Expect(in, "blur");
            scene.light.shadowBlur = Read<float>(in);
            Expect(in, "transform");
            scene.lightTransform = ReadTransform(in);
        } else if (kind == "camera") {
            Expect(in, "perspective");
            Expect(in, "fov");
            scene.camera.fovDegrees = Read<float>(in);
            Expect(in, "near");
            scene.camera.zNear = Read<float>(in);
            Expect(in, "far");
            scene.camera.zFar = Read<float>(in);
            Expect(in, "transform");
            scene.camera.transform = ReadTransform(in);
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
        const MeshSurfaceData surface{mesh.positions, mesh.normals, mesh.tangents,
                                      mesh.uvs,       mesh.indices, materials.at(mesh.material)};
        const MeshId id = renderer.CreateMesh({&surface, 1});
        EXPECT_TRUE(id);
        built.instances.push_back(renderer.CreateInstance(id, mesh.transform));
    }
    built.light = renderer.CreateDirectionalLight(scene.light, scene.lightTransform);
    renderer.SetEnvironment(scene.environment);
    built.target = renderer.CreateRenderTarget(scene.viewport);
    return built;
}

// The share of pixels within the tolerance, and the image of the differences for a failure.
double MatchShare(const std::vector<std::byte> &image, const std::vector<std::byte> &reference,
                  int &largestDifference) {
    std::size_t matching = 0;
    largestDifference = 0;
    const std::size_t pixels = reference.size() / kRgba;
    for (std::size_t p = 0; p < pixels; p++) {
        int difference = 0;
        for (std::size_t c = 0; c < kRgba; c++) {
            difference = std::max(difference, std::abs(std::to_integer<int>(image[p * kRgba + c]) -
                                                       std::to_integer<int>(reference[p * kRgba + c])));
        }
        largestDifference = std::max(largestDifference, difference);
        matching += difference <= kChannelTolerance ? 1 : 0;
    }
    return static_cast<double>(matching) / static_cast<double>(pixels);
}

// The target's pixels as Godot's capture reads them: texture_2d_get converts the image of a viewport that is not
// transparent to its RGB8 format, dropping the alpha its color buffer holds (the opaque pass clears it to 0 behind the
// scene, as Godot's does), and render.gd converts the image back to RGBA8, with an opaque alpha.
std::vector<std::byte> AsGodotsViewportImage(std::vector<std::byte> pixels) {
    for (std::size_t p = 0; p < pixels.size() / kRgba; p++) {
        pixels[p * kRgba + kAlpha] = std::byte{0xFF};
    }
    return pixels;
}

// Writes the rendered image beside the test binary as a PPM, so a failure can be looked at.
void SaveForInspection(const std::vector<std::byte> &image, Extent size) {
    std::ofstream file("first_lit_scene_runic.ppm", std::ios::binary);
    file << "P6\n" << size.width << " " << size.height << "\n255\n";
    for (std::size_t p = 0; p < image.size() / kRgba; p++) {
        file.write(reinterpret_cast<const char *>(&image[p * kRgba]), 3);
    }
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
    const std::vector<std::byte> reference = ReadBytes(kSceneDir / "reference.rgba");
    ASSERT_EQ(image.size(), reference.size());

    int largest = 0;
    const double share = MatchShare(image, reference, largest);
    // The measurement (REN-14 on): the share within the tolerance and the largest difference, in the test's output.
    RecordProperty("share_within_tolerance", std::to_string(share));
    RecordProperty("largest_difference", largest);
    std::printf("RUNIC: first lit scene against Godot's image: %.3f%% of the pixels within %d/255, largest %d/255\n",
                share * 100.0, kChannelTolerance, largest);
    if (share < kRequiredMatch) {
        SaveForInspection(image, scene.viewport);
    }
    EXPECT_GE(share, kRequiredMatch) << "largest difference " << largest << "/255; the image is in "
                                     << "first_lit_scene_runic.ppm";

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
    const MeshSurfaceData surface{positions, {}, {}, {}, indices, material};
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
    const MeshSurfaceData surface{positions, {}, {}, {}, {}, {}};
    const MeshId mesh = renderer.Value()->CreateMesh({&surface, 1});
    ASSERT_TRUE(mesh);
    const Math::AABB box = renderer.Value()->GetMeshAABB(mesh);
    EXPECT_EQ(box.position, Math::Vec3(-1.0f, 0.0f, -2.0f));
    EXPECT_EQ(box.size, Math::Vec3(4.0f, 4.0f, 3.0f));

    const std::vector<std::uint32_t> outOfRange{0, 1, 7};
    const MeshSurfaceData broken{positions, {}, {}, {}, outOfRange, {}};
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
