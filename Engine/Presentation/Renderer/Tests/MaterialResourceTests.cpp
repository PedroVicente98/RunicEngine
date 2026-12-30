// Godot's material resources (REN-6 checkpoint 1, step 6, part 6): the shader BaseMaterial3D writes for each
// configuration of Tests/References/standard_materials/configurations.txt, its parameters, the property list and the
// next pass a stencil mode makes, compared with what the official Godot 4.8 binary wrote for the same configurations
// (materials.txt, by render.gd); the ShaderMaterial of groups.gdshader likewise; then the rules Godot's code holds:
// materials of one key share a shader, changes wait for FlushChanges, the 2D materials, the stencil passes, the next
// pass cycle, the Shader resource's mode, includes and default textures, ShaderMaterial's parameters and Godot's
// object model (Set and Get by name). On the GPU with the validation layer: the material storage compiles the shaders.

#include "Color.hpp"
#include "GpuTestSupport.hpp"
#include "Image.hpp"
#include "RenderDevice.hpp"
#include "Rid.hpp"
#include "Scene/Material.hpp"
#include "Scene/RendererCompositorRd.hpp"
#include "Scene/SceneShaderForwardClustered.hpp"
#include "Scene/Shader.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Storage/MaterialStorage.hpp"
#include "Storage/RendererCameraAttributes.hpp"
#include "Storage/TextureStorage.hpp"
#include "Storage/Utilities.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace Runic::Renderer::Detail {

// BaseMaterial3D's shared state the tests read.
struct BaseMaterial3DTestAccess {
    static std::size_t ShaderCount(BaseMaterial3D::Shared &shared) {
        std::lock_guard lock(shared.shaderMapMutex);
        return shared.shaderMap.size();
    }
    static int Users(BaseMaterial3D::Shared &shared, Core::Rid shader) {
        std::lock_guard lock(shared.shaderMapMutex);
        for (const auto &[key, data] : shared.shaderMap) {
            if (data.shader == shader) {
                return data.users;
            }
        }
        return 0;
    }
    static bool IsDirty(const BaseMaterial3D &material) { return material.m_Element.InList(); }
    static std::size_t MaterialsFor2d(BaseMaterial3D::Shared &shared) { return shared.materialsFor2d.size(); }
};

} // namespace Runic::Renderer::Detail

using namespace Runic;
using namespace Runic::Renderer;
using namespace Runic::Renderer::Detail;
using namespace Runic::Renderer::Testing;

namespace {

const std::filesystem::path kReferenceDir =
    std::filesystem::path(RUNIC_RENDERER_TEST_REFERENCES_DIR) / "standard_materials";

constexpr double kValueTolerance = 1e-6; // relative, for the floats Godot printed with num_scientific

// The compositor as the rendering server makes it, the resources' server over its storages, and BaseMaterial3D's
// shared state (init_shaders), which goes before the compositor is finalized.
struct Server {
    explicit Server(RenderDevice &device) : cameraAttributes(device.GetRenderingDevice().GetSpec().renderingMethod) {
        auto created = RendererCompositorRd::Create(device, cameraAttributes);
        if (!created) {
            error = created.GetError().message;
            return;
        }
        compositor = std::move(created).Value();
        if (Core::Result<void> initialized = compositor->Initialize(); !initialized) {
            error = initialized.GetError().message;
            compositor.reset();
            return;
        }
        // A script run: not the editor, and physical light units off (render.gd's project).
        resources.emplace(ResourceServer{compositor->GetMaterialStorageRd(), compositor->GetTextureStorageRd(),
                                         compositor->GetUtilitiesRd(), ShaderIncludeLoader(), false, false});
        shared.emplace(*resources);
    }
    ~Server() {
        shared.reset();
        for (const Core::Rid &texture : textures) {
            compositor->GetTextureStorageRd().Free(texture);
        }
        if (compositor) {
            compositor->Finalize();
        }
    }
    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;

    MaterialStorage &Materials() { return compositor->GetMaterialStorageRd(); }

    // A white RGBA8 texture of that size (Godot's ImageTexture of a filled image).
    Core::Rid MakeTexture(std::uint32_t width, std::uint32_t height) {
        Core::Image image = Core::Image::Create(width, height, false, Core::ImageFormat::Rgba8).Value();
        image.Fill(Math::Vec4(1.0f));
        const Core::Rid texture = compositor->GetTextureStorageRd().TextureAllocate();
        compositor->GetTextureStorageRd().Texture2dInitialize(texture, image);
        textures.push_back(texture);
        return texture;
    }

    RendererCameraAttributes cameraAttributes;
    std::unique_ptr<RendererCompositorRd> compositor;
    std::optional<ResourceServer> resources;
    std::optional<BaseMaterial3D::Shared> shared;
    std::vector<Core::Rid> textures;
    std::string error;
};

std::vector<std::string> SplitText(const std::string &text, char separator) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (true) {
        const std::size_t end = text.find(separator, start);
        parts.push_back(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) {
            return parts;
        }
        start = end + 1;
    }
}

std::vector<std::string> ReadLines(const std::filesystem::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::vector<std::string> lines;
    std::string line;
    while (std::getline(file, line)) {
        lines.push_back(line);
    }
    return lines;
}

// A value as render.gd wrote it: its kind (nil, b, i, f, v2, v2i, v3, v4, c, rid, pf, object) and its numbers.
struct Value {
    std::string kind;
    std::vector<double> numbers;
    std::string text;
};

Value ParseValue(const std::string &text) {
    Value value;
    value.text = text;
    const std::size_t colon = text.find(':');
    value.kind = text.substr(0, colon);
    if (colon == std::string::npos) {
        return value;
    }
    const std::string body = text.substr(colon + 1);
    if (value.kind == "b") {
        value.numbers.push_back(body == "true" ? 1.0 : 0.0);
    } else if (value.kind == "rid") {
        value.numbers.push_back(body == "set" ? 1.0 : 0.0);
    } else if (value.kind != "object" && !body.empty()) {
        for (const std::string &part : SplitText(body, ',')) {
            value.numbers.push_back(std::stod(part));
        }
    }
    return value;
}

Value ValueOf(const ShaderValue &value) {
    Value out;
    switch (value.GetType()) {
    case ShaderValue::NIL:
        out.kind = "nil";
        break;
    case ShaderValue::BOOL:
        out.kind = "b";
        out.numbers = {value.ToBool() ? 1.0 : 0.0};
        break;
    case ShaderValue::INT:
        out.kind = "i";
        out.numbers = {double(value.ToInt<std::int64_t>())};
        break;
    case ShaderValue::FLOAT:
        out.kind = "f";
        out.numbers = {value.ToFloat<double>()};
        break;
    case ShaderValue::VECTOR2: {
        const Math::Vec2 v = value.ToVector2();
        out.kind = "v2";
        out.numbers = {v.x, v.y};
    } break;
    case ShaderValue::VECTOR2I: {
        const Math::IVec2 v = value.ToVector2i();
        out.kind = "v2i";
        out.numbers = {double(v.x), double(v.y)};
    } break;
    case ShaderValue::VECTOR3: {
        const Math::Vec3 v = value.ToVector3();
        out.kind = "v3";
        out.numbers = {v.x, v.y, v.z};
    } break;
    case ShaderValue::VECTOR4: {
        const Math::Vec4 v = value.ToVector4();
        out.kind = "v4";
        out.numbers = {v.x, v.y, v.z, v.w};
    } break;
    case ShaderValue::COLOR: {
        const Color c = value.ToColor();
        out.kind = "c";
        out.numbers = {c.r, c.g, c.b, c.a};
    } break;
    case ShaderValue::RID:
        out.kind = "rid";
        out.numbers = {value.ToRid().IsValid() ? 1.0 : 0.0};
        break;
    case ShaderValue::PACKED_FLOAT32_ARRAY:
        out.kind = "pf";
        for (float f : value.ToPackedFloat32Array()) {
            out.numbers.push_back(f);
        }
        break;
    default:
        out.kind = "type" + std::to_string(int(value.GetType()));
        break;
    }
    return out;
}

::testing::AssertionResult SameValue(const Value &godot, const Value &runic) {
    if (godot.kind != runic.kind || godot.numbers.size() != runic.numbers.size()) {
        return ::testing::AssertionFailure() << "Godot " << godot.text << ", Runic kind " << runic.kind << " with "
                                             << runic.numbers.size() << " numbers";
    }
    for (std::size_t i = 0; i < godot.numbers.size(); i++) {
        const double scale = std::max(1.0, std::abs(godot.numbers[i]));
        if (std::abs(godot.numbers[i] - runic.numbers[i]) > kValueTolerance * scale) {
            return ::testing::AssertionFailure()
                   << "Godot " << godot.text << ", Runic " << runic.numbers[i] << " at " << i;
        }
    }
    return ::testing::AssertionSuccess();
}

// A configuration's setting as the material takes it (render.gd's parse_value).
ShaderValue SettingValue(Server &server, const std::string &text) {
    const std::size_t colon = text.find(':');
    const std::string kind = text.substr(0, colon);
    const std::string body = text.substr(colon + 1);
    const std::vector<std::string> parts = SplitText(body, ',');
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
        return ShaderValue(Color(std::stof(parts[0]), std::stof(parts[1]), std::stof(parts[2]), std::stof(parts[3])));
    }
    if (kind == "v3") {
        return ShaderValue(Math::Vec3(std::stof(parts[0]), std::stof(parts[1]), std::stof(parts[2])));
    }
    const std::vector<std::string> size = SplitText(body, 'x');
    return ShaderValue(server.MakeTexture(std::uint32_t(std::stoul(size[0])), std::uint32_t(std::stoul(size[1]))));
}

// Reads materials.txt in order.
struct Reference {
    std::vector<std::string> lines;
    std::size_t at = 0;

    const std::string &Next() { return lines.at(at++); }
    std::vector<std::string> Words() { return SplitText(Next(), ' '); }
    std::vector<std::string> Code() {
        const std::vector<std::string> header = Words();
        EXPECT_EQ(header.at(0), "code");
        std::vector<std::string> code;
        for (int i = 0; i < std::stoi(header.at(1)); i++) {
            code.push_back(Next());
        }
        return code;
    }
};

// The shader's code as render.gd split it (each line; the last one after the final newline is empty).
std::vector<std::string> CodeLines(MaterialStorage &materials, Core::Rid shader) {
    return SplitText(materials.ShaderGetCode(shader), '\n');
}

void ExpectSameCode(const std::vector<std::string> &godot, const std::vector<std::string> &runic,
                    const std::string &className) {
    ASSERT_FALSE(godot.empty());
    ASSERT_FALSE(runic.empty());
    // The NOTE line names the engine: Godot's name and version there, RunicEngine's here.
    EXPECT_EQ(godot[0], "// NOTE: Shader automatically converted from Godot Engine 4.8.stable's " + className + ".");
    EXPECT_TRUE(runic[0].starts_with("// NOTE: Shader automatically converted from RunicEngine ")) << runic[0];
    EXPECT_TRUE(runic[0].ends_with("'s " + className + ".")) << runic[0];
    ASSERT_EQ(godot.size(), runic.size()) << "the code's line count";
    for (std::size_t i = 1; i < godot.size(); i++) {
        ASSERT_EQ(godot[i], runic[i]) << "line " << i + 1;
    }
}

// The scene shader compiled the code (Runic's shader compiler takes what Godot's BaseMaterial3D writes).
::testing::AssertionResult Compiled(MaterialStorage &materials, Core::Rid shader) {
    const auto *data = static_cast<const SceneShaderForwardClustered::ShaderData *>(materials.ShaderGetData(shader));
    if (data == nullptr) {
        return ::testing::AssertionFailure() << "no shader data";
    }
    if (!data->IsValid()) {
        return ::testing::AssertionFailure()
               << data->diagnostic.file << ":" << data->diagnostic.line << ": " << data->diagnostic.message;
    }
    return ::testing::AssertionSuccess();
}

void ExpectSameParams(Reference &reference, Server &server, const Material &material, Core::Rid shader) {
    const std::vector<std::string> header = reference.Words();
    ASSERT_EQ(header.at(0), "params");
    std::vector<PropertyInfo> uniforms;
    server.Materials().GetShaderParameterList(shader, &uniforms);
    std::erase_if(uniforms, [](const PropertyInfo &info) {
        return (info.usage & (PROPERTY_USAGE_GROUP | PROPERTY_USAGE_SUBGROUP | PROPERTY_USAGE_CATEGORY)) != 0;
    });
    ASSERT_EQ(uniforms.size(), std::size_t(std::stoi(header.at(1))));
    for (const PropertyInfo &uniform : uniforms) {
        const std::vector<std::string> param = reference.Words();
        ASSERT_EQ(param.at(1), uniform.name);
        EXPECT_TRUE(SameValue(ParseValue(param.at(2)),
                              ValueOf(server.Materials().MaterialGetParam(material.GetRid(), uniform.name))))
            << uniform.name;
    }
}

void ExpectSameProperties(Reference &reference, const Material &material) {
    const std::vector<std::string> header = reference.Words();
    ASSERT_EQ(header.at(0), "properties");
    std::vector<PropertyInfo> list;
    material.GetPropertyList(&list);
    ASSERT_EQ(list.size(), std::size_t(std::stoi(header.at(1))));
    for (const PropertyInfo &info : list) {
        const std::string line = reference.Next();
        const std::vector<std::string> fields = SplitText(line.substr(std::string("property ").size()), '\t');
        ASSERT_EQ(fields.size(), 6u) << line;
        EXPECT_EQ(fields[0], info.name);
        EXPECT_EQ(std::stoi(fields[1]), int(info.type)) << info.name;
        EXPECT_EQ(fields[2], info.className) << info.name;
        EXPECT_EQ(std::stoi(fields[3]), int(info.hint)) << info.name;
        EXPECT_EQ(fields[4], info.hintString) << info.name;
        EXPECT_EQ(std::stoul(fields[5]), info.usage) << info.name;
    }
}

} // namespace

// Every configuration's shader is the code Godot wrote, which compiles, with the same parameters, property list and
// next pass.
TEST(MaterialResources, StandardMaterialsWriteGodotsShaders) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        Reference reference{ReadLines(kReferenceDir / "materials.txt")};
        ASSERT_FALSE(reference.lines.empty());
        reference.Next(); // the header comment
        int compared = 0;
        for (const std::string &line : ReadLines(kReferenceDir / "configurations.txt")) {
            if (line.empty() || line.starts_with("#")) {
                continue;
            }
            const std::vector<std::string> fields = SplitText(line, ' ');
            SCOPED_TRACE(fields[0]);
            const bool orm = fields[1] == "ORM";
            std::shared_ptr<BaseMaterial3D> material;
            if (orm) {
                material = std::make_shared<ORMMaterial3D>(*server.shared);
            } else {
                material = std::make_shared<StandardMaterial3D>(*server.shared);
            }
            for (std::size_t i = 2; i < fields.size(); i++) {
                const std::vector<std::string> setting = SplitText(fields[i], '=');
                EXPECT_TRUE(material->Set(setting[0], SettingValue(server, setting[1]))) << setting[0];
            }
            const std::vector<std::string> header = reference.Words();
            ASSERT_EQ(header.at(0), "material");
            ASSERT_EQ(header.at(1), fields[0]);
            const std::string className = orm ? "ORMMaterial3D" : "StandardMaterial3D";
            ExpectSameCode(reference.Code(), CodeLines(server.Materials(), material->GetShaderRid()), className);
            EXPECT_TRUE(Compiled(server.Materials(), material->GetShaderRid()));
            ExpectSameParams(reference, server, *material, material->GetShaderRid());
            ExpectSameProperties(reference, *material);
            const std::vector<std::string> nextPass = reference.Words();
            ASSERT_EQ(nextPass.at(0), "next_pass");
            const auto next = std::dynamic_pointer_cast<BaseMaterial3D>(material->GetNextPass());
            if (nextPass.at(1) == "none") {
                EXPECT_FALSE(next);
            } else {
                ASSERT_TRUE(next);
                EXPECT_EQ(next->GetRenderPriority(), std::stoi(nextPass.at(2)));
                ExpectSameCode(reference.Code(), CodeLines(server.Materials(), next->GetShaderRid()),
                               "StandardMaterial3D");
                EXPECT_TRUE(Compiled(server.Materials(), next->GetShaderRid()));
                ExpectSameParams(reference, server, *next, next->GetShaderRid());
            }
            EXPECT_EQ(reference.Next(), "end");
            compared++;
        }
        EXPECT_EQ(compared, 52);
    }
    ExpectValidationClean(*test.device);
}

// The ShaderMaterial of groups.gdshader lists its parameters in Godot's groups, with Godot's values and revert values,
// before and after two are set.
TEST(MaterialResources, AShaderMaterialListsItsParametersAsGodotDoes) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        Reference reference{ReadLines(kReferenceDir / "materials.txt")};
        while (reference.at < reference.lines.size() && !reference.lines[reference.at].starts_with("shader_material")) {
            reference.at++;
        }
        ASSERT_LT(reference.at, reference.lines.size());
        reference.Next();

        std::ifstream file(kReferenceDir / "groups.gdshader", std::ios::binary);
        std::stringstream code;
        code << file.rdbuf();
        auto shader = std::make_shared<Shader>(*server.resources);
        shader->SetIncludePath("res://groups.gdshader");
        shader->SetCode(code.str());
        shader->SetPath("res://groups.gdshader");
        ShaderMaterial material(*server.resources);
        material.SetShader(shader);

        const auto expectGets = [&](int count) {
            for (int i = 0; i < count; i++) {
                const std::vector<std::string> get = reference.Words();
                ASSERT_EQ(get.at(0), "get");
                bool valid = false;
                EXPECT_TRUE(SameValue(ParseValue(get.at(2)), ValueOf(material.Get(get.at(1), &valid)))) << get.at(1);
                EXPECT_TRUE(valid) << get.at(1);
                EXPECT_TRUE(SameValue(ParseValue(get.at(4)), ValueOf(material.PropertyGetRevert(get.at(1)))))
                    << get.at(1);
            }
        };
        ExpectSameProperties(reference, material);
        expectGets(5);
        material.SetShaderParameter("plain_value", 2.0);
        EXPECT_TRUE(material.Set("shader_parameter/steps", std::int64_t(5)));
        EXPECT_EQ(reference.Next(), "after_set");
        ExpectSameProperties(reference, material);
        expectGets(2);
        for (const char *name : {"plain_value", "steps"}) {
            const std::vector<std::string> param = reference.Words();
            ASSERT_EQ(param.at(1), name);
            EXPECT_TRUE(SameValue(ParseValue(param.at(2)),
                                  ValueOf(server.Materials().MaterialGetParam(material.GetRid(), name))));
        }
        EXPECT_EQ(reference.Next(), "end");
    }
    ExpectValidationClean(*test.device);
}

// Materials of one key share one shader, counted by its users; the last one frees it.
TEST(MaterialResources, MaterialsOfOneKeyShareAShader) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        BaseMaterial3D::Shared &shared = *server.shared;
        auto first = std::make_unique<StandardMaterial3D>(shared);
        auto second = std::make_unique<StandardMaterial3D>(shared);
        auto other = std::make_unique<StandardMaterial3D>(shared);
        other->SetShadingMode(BaseMaterial3D::SHADING_MODE_UNSHADED);
        const Core::Rid shader = first->GetShaderRid();
        EXPECT_TRUE(shader.IsValid());
        EXPECT_EQ(second->GetShaderRid(), shader);
        EXPECT_NE(other->GetShaderRid(), shader);
        EXPECT_EQ(BaseMaterial3DTestAccess::ShaderCount(shared), 2u);
        EXPECT_EQ(BaseMaterial3DTestAccess::Users(shared, shader), 2);
        // An ORM material of the same settings has another key.
        auto orm = std::make_unique<ORMMaterial3D>(shared);
        EXPECT_NE(orm->GetShaderRid(), shader);
        orm.reset();
        first.reset();
        EXPECT_EQ(BaseMaterial3DTestAccess::Users(shared, shader), 1);
        EXPECT_FALSE(server.Materials().ShaderGetCode(shader).empty());
        second.reset();
        EXPECT_EQ(BaseMaterial3DTestAccess::ShaderCount(shared), 1u);
        EXPECT_TRUE(server.Materials().ShaderGetCode(shader).empty()); // freed
    }
    ExpectValidationClean(*test.device);
}

// A material writes its shader when first asked for it; after that, a change waits in the dirty list for FlushChanges.
TEST(MaterialResources, AChangeWaitsForFlushChanges) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        BaseMaterial3D::Shared &shared = *server.shared;
        StandardMaterial3D material(shared);
        // Not initialized yet: a change is not queued (the first GetRid writes the shader).
        material.SetTransparency(BaseMaterial3D::TRANSPARENCY_ALPHA);
        EXPECT_FALSE(material.IsInitialized());
        EXPECT_FALSE(BaseMaterial3DTestAccess::IsDirty(material));
        const Core::Rid materialRid = material.GetRid();
        EXPECT_TRUE(material.IsInitialized());
        const Core::Rid alphaShader = material.GetShaderRid();
        EXPECT_NE(server.Materials().ShaderGetCode(alphaShader).find("blend_mix"), std::string::npos);
        EXPECT_EQ(server.Materials().MaterialGetParam(materialRid, "albedo"), ShaderValue(Color(1, 1, 1, 1)));

        // A parameter goes to the material at once; a shader change waits.
        material.SetAlbedo(Color(0.5f, 0.25f, 1.0f, 1.0f));
        EXPECT_EQ(server.Materials().MaterialGetParam(materialRid, "albedo"),
                  ShaderValue(Color(0.5f, 0.25f, 1.0f, 1.0f)));
        EXPECT_FALSE(BaseMaterial3DTestAccess::IsDirty(material));
        material.SetBlendMode(BaseMaterial3D::BLEND_MODE_ADD);
        EXPECT_TRUE(BaseMaterial3DTestAccess::IsDirty(material));
        BaseMaterial3D::FlushChanges(shared);
        EXPECT_FALSE(BaseMaterial3DTestAccess::IsDirty(material));
        const Core::Rid addShader = material.GetShaderRid();
        EXPECT_NE(addShader, alphaShader);
        EXPECT_NE(server.Materials().ShaderGetCode(addShader).find("blend_add"), std::string::npos);
        // The old key had one user: its shader is freed.
        EXPECT_TRUE(server.Materials().ShaderGetCode(alphaShader).empty());
    }
    ExpectValidationClean(*test.device);
}

// get_material_for_2d makes one StandardMaterial3D per combination of its settings, kept until the shared state goes.
TEST(MaterialResources, TheMaterialFor2dIsOnePerSettings) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        BaseMaterial3D::Shared &shared = *server.shared;
        Core::Rid shader;
        const std::shared_ptr<Material> label = BaseMaterial3D::GetMaterialFor2d(
            shared, false, BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR, true, true, false, true, true, true,
            BaseMaterial3D::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS, BaseMaterial3D::ALPHA_ANTIALIASING_OFF, false, &shader);
        ASSERT_TRUE(label);
        EXPECT_TRUE(shader.IsValid());
        EXPECT_EQ(label->GetShaderRid(), shader);
        const auto material = std::dynamic_pointer_cast<BaseMaterial3D>(label);
        ASSERT_TRUE(material);
        EXPECT_EQ(material->GetShadingMode(), BaseMaterial3D::SHADING_MODE_UNSHADED);
        EXPECT_EQ(material->GetCullMode(), BaseMaterial3D::CULL_DISABLED);
        EXPECT_TRUE(material->GetFlag(BaseMaterial3D::FLAG_ALBEDO_TEXTURE_MSDF));
        EXPECT_TRUE(material->GetFlag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST));
        EXPECT_TRUE(material->GetFlag(BaseMaterial3D::FLAG_FIXED_SIZE));
        EXPECT_TRUE(material->GetFlag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE));
        EXPECT_EQ(material->GetBillboardMode(), BaseMaterial3D::BILLBOARD_ENABLED);
        EXPECT_FALSE(material->GetFlag(BaseMaterial3D::FLAG_USE_TEXTURE_REPEAT));

        EXPECT_EQ(BaseMaterial3D::GetMaterialFor2d(shared, false, BaseMaterial3D::TRANSPARENCY_ALPHA_SCISSOR, true,
                                                   true, false, true, true, true),
                  label);
        const std::shared_ptr<Material> shaded =
            BaseMaterial3D::GetMaterialFor2d(shared, true, BaseMaterial3D::TRANSPARENCY_ALPHA, false);
        EXPECT_NE(shaded, label);
        EXPECT_EQ(BaseMaterial3DTestAccess::MaterialsFor2d(shared), 2u);
    }
    ExpectValidationClean(*test.device);
}

// An outline or x-ray stencil mode makes an owned StandardMaterial3D the next pass, which follows the stencil settings
// and goes with the mode; a custom mode keeps the next pass a user set.
TEST(MaterialResources, AStencilEffectOwnsItsNextPass) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        BaseMaterial3D::Shared &shared = *server.shared;
        auto userPass = std::make_shared<StandardMaterial3D>(shared);
        StandardMaterial3D material(shared);
        material.SetNextPass(userPass);
        material.SetRenderPriority(3);
        material.SetStencilEffectColor(Color(1, 0, 0, 1));
        material.SetStencilMode(BaseMaterial3D::STENCIL_MODE_OUTLINE);
        auto outline = std::dynamic_pointer_cast<BaseMaterial3D>(material.GetNextPass());
        ASSERT_TRUE(outline);
        EXPECT_TRUE(outline->IsStencilOwned());
        EXPECT_EQ(outline->GetNextPass(), userPass); // the user's pass follows the owned one
        EXPECT_EQ(outline->GetRenderPriority(), 4);
        EXPECT_EQ(outline->GetStencilMode(), BaseMaterial3D::STENCIL_MODE_CUSTOM);
        EXPECT_EQ(outline->GetStencilFlags(), int(BaseMaterial3D::STENCIL_FLAG_READ));
        EXPECT_EQ(outline->GetStencilCompare(), BaseMaterial3D::STENCIL_COMPARE_NOT_EQUAL);
        EXPECT_TRUE(outline->IsGrowEnabled());
        EXPECT_EQ(outline->GetAlbedo(), Color(1, 0, 0, 1));
        EXPECT_EQ(material.GetStencilFlags(), int(BaseMaterial3D::STENCIL_FLAG_WRITE));
        material.SetStencilReference(9);
        EXPECT_EQ(outline->GetStencilReference(), 9);
        material.SetStencilEffectOutlineThickness(0.25f);
        EXPECT_FLOAT_EQ(outline->GetGrow(), 0.25f);
        // X-ray reuses the owned pass.
        material.SetStencilMode(BaseMaterial3D::STENCIL_MODE_XRAY);
        EXPECT_EQ(material.GetNextPass(), outline);
        EXPECT_TRUE(outline->GetFlag(BaseMaterial3D::FLAG_DISABLE_DEPTH_TEST));
        EXPECT_FALSE(outline->IsGrowEnabled());
        // Disabled: the owned pass goes, the user's comes back.
        material.SetStencilMode(BaseMaterial3D::STENCIL_MODE_DISABLED);
        EXPECT_EQ(material.GetNextPass(), userPass);

        // At the highest render priority an outline has no priority left for its pass: Godot refuses it.
        StandardMaterial3D top(shared);
        top.SetRenderPriority(Material::RENDER_PRIORITY_MAX);
        top.SetStencilMode(BaseMaterial3D::STENCIL_MODE_OUTLINE);
        EXPECT_EQ(top.GetStencilMode(), BaseMaterial3D::STENCIL_MODE_DISABLED);
        EXPECT_FALSE(top.GetNextPass());
    }
    ExpectValidationClean(*test.device);
}

// set_next_pass refuses a chain that comes back to the material; the server's material follows the next pass.
TEST(MaterialResources, TheNextPassRefusesALoop) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        auto first = std::make_shared<StandardMaterial3D>(*server.shared);
        auto second = std::make_shared<StandardMaterial3D>(*server.shared);
        first->SetNextPass(second);
        second->SetNextPass(first);
        EXPECT_FALSE(second->GetNextPass());
        first->SetNextPass(first);
        EXPECT_EQ(first->GetNextPass(), second);
        // Out of range priorities are refused.
        first->SetRenderPriority(Material::RENDER_PRIORITY_MAX + 1);
        EXPECT_EQ(first->GetRenderPriority(), 0);
        first->SetNextPass(nullptr);
        EXPECT_FALSE(first->GetNextPass());
    }
    ExpectValidationClean(*test.device);
}

// The Shader resource: the mode its shader_type gives, the files its code includes, the default textures and the
// parameter list without them.
TEST(MaterialResources, AShaderTakesItsModeIncludesAndDefaultTextures) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        std::map<std::string, std::string> files = {
            {"res://common.gdshaderinc", "uniform float shared_value = 1.0;\n"}};
        server.resources->includeLoader = [&](std::string_view path, std::string_view) -> std::optional<ShaderSource> {
            const auto found = files.find(std::string(path));
            if (found == files.end()) {
                return std::nullopt;
            }
            return ShaderSource{found->first, found->second};
        };
        Shader shader(*server.resources);
        EXPECT_EQ(shader.GetMode(), Shader::MODE_SPATIAL);
        shader.SetCode("shader_type canvas_item;\nvoid fragment() {}\n");
        EXPECT_EQ(shader.GetMode(), Shader::MODE_CANVAS_ITEM);
        shader.SetCode("shader_type sky;\nvoid sky() {}\n");
        EXPECT_EQ(shader.GetMode(), Shader::MODE_SKY);
        shader.SetCode("shader_type fog;\nvoid fog() {}\n");
        EXPECT_EQ(shader.GetMode(), Shader::MODE_FOG);

        const std::uint64_t revision = shader.GetChangedRevision();
        shader.SetPath("res://material.gdshader");
        shader.SetCode("shader_type spatial;\n#include \"res://common.gdshaderinc\"\nuniform sampler2D albedo_map;\n"
                       "void fragment() { ALBEDO = vec3(shared_value) * texture(albedo_map, UV).rgb; }\n");
        EXPECT_EQ(shader.GetMode(), Shader::MODE_SPATIAL);
        EXPECT_EQ(shader.GetChangedRevision(), revision + 1);
        EXPECT_EQ(shader.GetIncludeDependencies(), std::set<std::string>{"res://common.gdshaderinc"});
        const Core::Rid rid = shader.GetRid();
        ASSERT_TRUE(rid.IsValid());
        EXPECT_NE(server.Materials().ShaderGetCode(rid).find("shared_value"), std::string::npos);

        std::vector<PropertyInfo> uniforms;
        shader.GetShaderUniformList(&uniforms);
        ASSERT_EQ(uniforms.size(), 2u);
        EXPECT_EQ(uniforms[1].name, "albedo_map");
        EXPECT_EQ(uniforms[1].type, ShaderValue::OBJECT); // the RID is listed as Godot's object

        // A default texture leaves the parameter list.
        const Core::Rid texture = server.MakeTexture(2, 2);
        shader.SetDefaultTextureParameter("albedo_map", texture);
        EXPECT_EQ(shader.GetDefaultTextureParameter("albedo_map"), texture);
        EXPECT_EQ(server.Materials().ShaderGetDefaultTextureParameter(rid, "albedo_map", 0), texture);
        uniforms.clear();
        shader.GetShaderUniformList(&uniforms);
        EXPECT_EQ(uniforms.size(), 1u);
        std::vector<std::string> defaults;
        shader.GetDefaultTextureParameterList(&defaults);
        EXPECT_EQ(defaults, std::vector<std::string>{"albedo_map"});
        shader.SetDefaultTextureParameter("albedo_map", Core::Rid());
        EXPECT_FALSE(shader.GetDefaultTextureParameter("albedo_map").IsValid());

        // A changed include compiles the shader again.
        files["res://common.gdshaderinc"] = "uniform float shared_value = 2.0;\nuniform float added_value;\n";
        shader.DependencyChanged();
        EXPECT_NE(server.Materials().ShaderGetCode(rid).find("added_value"), std::string::npos);
    }
    ExpectValidationClean(*test.device);
}

// ShaderMaterial's parameters: set, read, erased by a nil value or a null texture, Godot's older names remapped, and
// given again to the server's material when it is made.
TEST(MaterialResources, AShaderMaterialKeepsItsParameters) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        auto shader = std::make_shared<Shader>(*server.resources);
        shader->SetCode("shader_type spatial;\nuniform float amount = 0.5;\nuniform sampler2D map;\n"
                        "void fragment() { ALBEDO = vec3(amount) * texture(map, UV).rgb; }\n");
        ShaderMaterial material(*server.resources);
        EXPECT_FALSE(material.Set("shader_parameter/amount", 1.0)); // no shader yet
        material.SetShader(shader);
        EXPECT_EQ(material.GetShaderMode(), Shader::MODE_SPATIAL);
        material.SetShaderParameter("amount", 0.75);
        const Core::Rid texture = server.MakeTexture(2, 2);
        material.SetShaderParameter("map", texture);
        // The server's material is made when first asked for, with the parameters set so far.
        const Core::Rid rid = material.GetRid();
        ASSERT_TRUE(rid.IsValid());
        EXPECT_EQ(server.Materials().MaterialGetParam(rid, "amount"), ShaderValue(0.75));
        EXPECT_EQ(server.Materials().MaterialGetParam(rid, "map"), ShaderValue(texture));
        // By name, and by Godot's older names (which warn).
        EXPECT_TRUE(material.Set("shader_parameter/amount", 0.25));
        EXPECT_EQ(material.Get("shader_parameter/amount"), ShaderValue(0.25));
        EXPECT_TRUE(material.Set("shader_uniform/amount", 0.125));
        EXPECT_EQ(material.GetShaderParameter("amount"), ShaderValue(0.125));
        EXPECT_FALSE(material.Set("not_a_parameter", 1.0));
        // A null texture and a nil value erase.
        material.SetShaderParameter("map", Core::Rid());
        EXPECT_EQ(material.GetShaderParameter("map"), ShaderValue());
        EXPECT_EQ(server.Materials().MaterialGetParam(rid, "map"), ShaderValue());
        material.SetShaderParameter("amount", ShaderValue());
        EXPECT_EQ(material.GetShaderParameter("amount"), ShaderValue());
        // The revert values are the shader's defaults; render_priority and next_pass revert too.
        EXPECT_TRUE(material.PropertyCanRevert("shader_parameter/amount"));
        EXPECT_EQ(material.PropertyGetRevert("shader_parameter/amount"), ShaderValue(0.5));
        EXPECT_TRUE(material.PropertyCanRevert("render_priority"));
        EXPECT_EQ(material.PropertyGetRevert("render_priority"), ShaderValue(0));
        // Next pass and render priority are a spatial shader's.
        std::vector<PropertyInfo> list;
        material.GetPropertyList(&list);
        const auto nextPass = std::ranges::find(list, std::string("next_pass"), &PropertyInfo::name);
        ASSERT_NE(nextPass, list.end());
        EXPECT_NE(nextPass->usage, std::uint32_t(PROPERTY_USAGE_NONE));
        shader->SetCode("shader_type canvas_item;\nvoid fragment() {}\n");
        list.clear();
        material.GetPropertyList(&list);
        EXPECT_EQ(std::ranges::find(list, std::string("next_pass"), &PropertyInfo::name)->usage,
                  std::uint32_t(PROPERTY_USAGE_NONE));
        EXPECT_EQ(material.GetPropertyListRevision(), 1u); // set_shader notified the list
    }
    ExpectValidationClean(*test.device);
}

// Godot's object model: Set and Get by name go through the class's property table (a value of another type is still
// given to the setter, and reported), then _set; StandardMaterial3D takes Godot 3.x's names and reports any other name
// set (Godot's quirk), ORMMaterial3D does not; an object property has no setter by name.
TEST(MaterialResources, SetAndGetByNameFollowGodotsObject) {
    TestDevice test = MakeTestDevice();
    RUNIC_REQUIRE_TEST_DEVICE(test);
    {
        Server server(*test.device);
        ASSERT_TRUE(server.compositor) << server.error;
        StandardMaterial3D standard(*server.shared);
        EXPECT_TRUE(standard.Set("metallic", 0.5));
        EXPECT_TRUE(standard.Set("metallic", std::int64_t(1))); // an int converts strictly to a float
        EXPECT_FLOAT_EQ(standard.GetMetallic(), 1.0f);
        EXPECT_FALSE(standard.Set("albedo_color", 0.5));             // a float does not convert to a color...
        EXPECT_EQ(standard.GetAlbedo(), ShaderValue(0.5).ToColor()); // ...and the setter still takes it
        EXPECT_TRUE(standard.Set("transparency", std::int64_t(BaseMaterial3D::TRANSPARENCY_ALPHA)));
        EXPECT_EQ(standard.Get("transparency"), ShaderValue(std::int64_t(BaseMaterial3D::TRANSPARENCY_ALPHA)));
        EXPECT_TRUE(standard.Set("billboard_keep_scale", true));
        EXPECT_TRUE(standard.GetFlag(BaseMaterial3D::FLAG_BILLBOARD_KEEP_SCALE));
        // A texture is a 2D texture of the storage; another RID is given as no texture.
        const Core::Rid texture = server.MakeTexture(4, 2);
        EXPECT_TRUE(standard.Set("albedo_texture", texture));
        EXPECT_EQ(standard.GetTexture(BaseMaterial3D::TEXTURE_ALBEDO), texture);
        EXPECT_EQ(standard.GetTextureByName("texture_albedo"), texture);
        EXPECT_FALSE(standard.Set("albedo_texture", Core::Rid::FromUint64(12345)));
        EXPECT_FALSE(standard.GetTexture(BaseMaterial3D::TEXTURE_ALBEDO).IsValid());
        // The next pass is an object: listed, not set by name.
        EXPECT_FALSE(standard.Set("next_pass", ShaderValue()));
        bool valid = false;
        EXPECT_EQ(standard.Get("next_pass", &valid), ShaderValue());
        EXPECT_TRUE(valid);
        // Godot 3.x's names.
        EXPECT_TRUE(standard.Set("flags_unshaded", true));
        EXPECT_EQ(standard.GetShadingMode(), BaseMaterial3D::SHADING_MODE_UNSHADED);
        EXPECT_TRUE(standard.Set("params_grow_amount", 0.5));
        EXPECT_FLOAT_EQ(standard.GetGrow(), 0.5f);
        EXPECT_TRUE(standard.Set("no_such_property", true)); // Godot's quirk (P87)
        EXPECT_EQ(standard.Get("no_such_property", &valid), ShaderValue());
        EXPECT_FALSE(valid);
        ORMMaterial3D orm(*server.shared);
        EXPECT_FALSE(orm.Set("no_such_property", true));
        EXPECT_FALSE(orm.Set("flags_unshaded", true));
        // A placeholder has no shader and draws as a canvas item.
        const std::shared_ptr<Material> placeholder = standard.CreatePlaceholder();
        EXPECT_FALSE(placeholder->GetShaderRid().IsValid());
        EXPECT_EQ(placeholder->GetShaderMode(), Shader::MODE_CANVAS_ITEM);
    }
    ExpectValidationClean(*test.device);
}
