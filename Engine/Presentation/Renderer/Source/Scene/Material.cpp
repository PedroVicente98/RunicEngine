/**************************************************************************/
/*  material.cpp                                                          */
/**************************************************************************/
/*                         This file is part of:                          */
/*                             GODOT ENGINE                               */
/*                        https://godotengine.org                         */
/**************************************************************************/
/* Copyright (c) 2014-present Godot Engine contributors (see AUTHORS.md). */
/* Copyright (c) 2007-2014 Juan Linietsky, Ariel Manzur.                  */
/*                                                                        */
/* Permission is hereby granted, free of charge, to any person obtaining  */
/* a copy of this software and associated documentation files (the        */
/* "Software"), to deal in the Software without restriction, including    */
/* without limitation the rights to use, copy, modify, merge, publish,    */
/* distribute, sublicense, and/or sell copies of the Software, and to     */
/* permit persons to whom the Software is furnished to do so, subject to  */
/* the following conditions:                                              */
/*                                                                        */
/* The above copyright notice and this permission notice shall be         */
/* included in all copies or substantial portions of the Software.        */
/*                                                                        */
/* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,        */
/* EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF     */
/* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. */
/* IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY   */
/* CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,   */
/* TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE      */
/* SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.                 */
/**************************************************************************/
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/material.cpp, core/object/object.cpp (set, get, get_property_list, property_can_revert, property_get_revert), core/object/class_db.cpp (get_property_list), core/variant/variant.cpp (can_convert and can_convert_strict, the cases the materials reach), core/variant/binder_common.h (VariantCasterAndValidate), core/string/ustring.cpp (capitalize, _separate_compound_words); rewritten in Runic types.

// Godot's material resources: see Material.hpp.

#include "Scene/Material.hpp"

#include "Device/ErrorChecks.hpp"
#include "EngineVersion.hpp"
#include "Shaders/ShaderStrings.hpp"
#include "Storage/RendererMaterialStorage.hpp"
#include "Storage/TextureStorage.hpp"

#include <algorithm>
#include <cctype>
#include <type_traits>
#include <unordered_set>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "material";

// The NOTE line BaseMaterial3D's shader begins with names the engine (Godot's GODOT_VERSION_NAME) and the class.
constexpr std::string_view kEngineName = "RunicEngine";
constexpr std::string_view kStandardMaterialClass = "StandardMaterial3D";
constexpr std::string_view kOrmMaterialClass = "ORMMaterial3D";

// Godot's classes' names: the categories of the property list.
constexpr const char *kMaterialClass = "Material";
constexpr const char *kShaderMaterialClass = "ShaderMaterial";
constexpr const char *kBaseMaterial3DClass = "BaseMaterial3D";
constexpr const char *kPlaceholderMaterialClass = "PlaceholderMaterial";
constexpr const char *kShaderClass = "Shader";
constexpr const char *kTexture2DClass = "Texture2D";
constexpr std::string_view kTextureLayeredClass = "TextureLayered";
constexpr std::string_view kTexture3DClass = "Texture3D";

// Material's properties.
constexpr std::string_view kRenderPriorityProperty = "render_priority";
constexpr std::string_view kNextPassProperty = "next_pass";

// ShaderMaterial's parameter names, and the older ones Godot reads while DISABLE_DEPRECATED is off.
constexpr std::string_view kShaderParameterPrefix = "shader_parameter/";
constexpr std::string_view kDeprecatedParamPrefix = "param/";
constexpr std::string_view kDeprecatedShaderParamPrefix = "shader_param/";
constexpr std::string_view kDeprecatedShaderUniformPrefix = "shader_uniform/";
constexpr std::string_view kNoneGroup = "<None>";
constexpr std::string_view kShaderParametersGroup = "Shader Parameters";
constexpr int kVector4Components = 4;

// BaseMaterial3D's clamps.
constexpr float kTriplanarSharpnessMin = 0.0f;
constexpr float kTriplanarSharpnessMax = 150.0f;
constexpr float kProximityFadeDistanceMin = 0.01f;

// Godot 3.x's SpatialMaterial::DEPTH_DRAW_ALPHA_OPAQUE_PREPASS, which StandardMaterial3D reads as a depth pre-pass.
constexpr int kGodot3DepthDrawAlphaOpaquePrepass = 3;

// Godot's vformat as material.cpp uses it: each %s or %d takes the next argument, a string or an integer.
std::string FormatArgument(std::string_view value) { return std::string(value); }
std::string FormatArgument(const std::string &value) { return value; }
std::string FormatArgument(const char *value) { return value; }
template <typename T>
    requires std::is_integral_v<T>
std::string FormatArgument(T value) {
    return std::to_string(value);
}

template <typename... Args> std::string Vformat(std::string_view format, const Args &...args) {
    const std::array<std::string, sizeof...(Args)> arguments = {FormatArgument(args)...};
    std::string result;
    std::size_t next = 0;
    for (std::size_t i = 0; i < format.size(); i++) {
        if (format[i] == '%' && i + 1 < format.size() && (format[i + 1] == 's' || format[i + 1] == 'd') &&
            next < sizeof...(Args)) {
            result += arguments[next++];
            i++;
        } else {
            result += format[i];
        }
    }
    return result;
}

// Godot's String::_separate_compound_words and capitalize, for the ASCII names a shader's groups have.
std::string SeparateCompoundWords(std::string_view text) {
    if (text.empty()) {
        return std::string(text);
    }

    const auto isUpper = [](char c) { return std::isupper(static_cast<unsigned char>(c)) != 0; };
    const auto isLower = [](char c) { return std::islower(static_cast<unsigned char>(c)) != 0; };

    std::size_t startIndex = 0;
    std::string newString;

    bool isPrevUpper = isUpper(text[0]);
    bool isPrevLower = isLower(text[0]);
    bool isPrevDigit = IsDigit(text[0]);

    for (std::size_t i = 1; i < text.size(); i++) {
        const bool isCurrUpper = isUpper(text[i]);
        const bool isCurrLower = isLower(text[i]);
        const bool isCurrDigit = IsDigit(text[i]);

        bool isNextLower = false;
        if (i + 1 < text.size()) {
            isNextLower = isLower(text[i + 1]);
        }

        const bool condA = isPrevLower && isCurrUpper;                                 // aA
        const bool condB = (isPrevUpper || isPrevDigit) && isCurrUpper && isNextLower; // AAa, 2Aa
        const bool condC = isPrevDigit && isCurrLower && isNextLower;                  // 2aa
        const bool condD = (isPrevUpper || isPrevLower) && isCurrDigit;                // A2, a2

        if (condA || condB || condC || condD) {
            newString += std::string(text.substr(startIndex, i - startIndex)) + " ";
            startIndex = i;
        }

        isPrevUpper = isCurrUpper;
        isPrevLower = isCurrLower;
        isPrevDigit = isCurrDigit;
    }

    newString += std::string(text.substr(startIndex));

    for (char &c : newString) {
        const bool whitespace = IsWhitespace(c);
        const bool underscore = c == '_';
        const bool hyphen = c == '-';

        if (whitespace || underscore || hyphen) {
            c = ' ';
        }
    }

    return ToLower(newString);
}

std::string Capitalize(std::string_view text) {
    const std::string words = StripEdges(SeparateCompoundWords(text));
    std::string ret;
    const std::vector<std::string> slices = Split(words, " ");
    for (std::size_t i = 0; i < slices.size(); i++) {
        std::string slice = slices[i];
        if (!slice.empty()) {
            slice[0] = char(std::toupper(static_cast<unsigned char>(slice[0])));
            if (i > 0) {
                ret += " ";
            }
            ret += slice;
        }
    }
    return ret;
}

// Godot's Variant::can_convert where ShaderMaterial calls it: the cached value is an array, so the type converted to
// is one; an array converts from every packed array and a packed array from an array.
bool CanConvert(ShaderValue::Type typeFrom, ShaderValue::Type typeTo) {
    if (typeFrom == typeTo) {
        return true;
    }
    if (typeTo == ShaderValue::NIL) { // nil can convert to anything
        return true;
    }

    if (typeFrom == ShaderValue::NIL) {
        return (typeTo == ShaderValue::OBJECT);
    }

    if (typeTo == ShaderValue::ARRAY) {
        return typeFrom > ShaderValue::ARRAY;
    }
    if (typeTo > ShaderValue::ARRAY) {
        return typeFrom == ShaderValue::ARRAY;
    }
    return false;
}

// Godot's Variant::can_convert_strict for the types the materials' setters take: a bool, an integer (and so an enum),
// a float, a Vector3 and a Color. A texture is an object, which a RID (the texture) or nothing stands for.
bool CanConvertStrict(ShaderValue::Type typeFrom, ShaderValue::Type typeTo) {
    if (typeFrom == typeTo) {
        return true;
    }
    if (typeTo == ShaderValue::NIL) { // nil can convert to anything
        return true;
    }

    if (typeFrom == ShaderValue::NIL) {
        return (typeTo == ShaderValue::OBJECT);
    }

    switch (typeTo) {
    case ShaderValue::BOOL:
        return typeFrom == ShaderValue::INT || typeFrom == ShaderValue::FLOAT;
    case ShaderValue::INT:
        return typeFrom == ShaderValue::BOOL || typeFrom == ShaderValue::FLOAT;
    case ShaderValue::FLOAT:
        return typeFrom == ShaderValue::BOOL || typeFrom == ShaderValue::INT;
    case ShaderValue::VECTOR3:
        return typeFrom == ShaderValue::VECTOR3I;
    case ShaderValue::COLOR:
        return typeFrom == ShaderValue::STRING || typeFrom == ShaderValue::INT;
    case ShaderValue::OBJECT:
        return typeFrom == ShaderValue::RID;
    default:
        return false;
    }
}

Math::Vec4 GetTextureMask(BaseMaterial3D::TextureChannel channel) {
    static const Math::Vec4 masks[BaseMaterial3D::TEXTURE_CHANNEL_MAX] = {
        Math::Vec4(1, 0, 0, 0),
        Math::Vec4(0, 1, 0, 0),
        Math::Vec4(0, 0, 1, 0),
        Math::Vec4(0, 0, 0, 1),
        Math::Vec4(0.3333333f, 0.3333333f, 0.3333333f, 0),
    };

    return masks[channel];
}

// The Variant type of a setter's argument (Godot's GetTypeInfo<T>::VARIANT_TYPE), its value from a Variant
// (VariantCaster) and a getter's result as a Variant. An enum is an integer; a texture (Godot's Ref<Texture2D>) is an
// object, the texture storage's RID here.
template <typename T>
constexpr ShaderValue::Type kArgumentType = std::is_enum_v<T> ? ShaderValue::INT : ShaderValue::NIL;
template <> constexpr ShaderValue::Type kArgumentType<bool> = ShaderValue::BOOL;
template <> constexpr ShaderValue::Type kArgumentType<int> = ShaderValue::INT;
template <> constexpr ShaderValue::Type kArgumentType<float> = ShaderValue::FLOAT;
template <> constexpr ShaderValue::Type kArgumentType<Math::Vec3> = ShaderValue::VECTOR3;
template <> constexpr ShaderValue::Type kArgumentType<Color> = ShaderValue::COLOR;
template <> constexpr ShaderValue::Type kArgumentType<Core::Rid> = ShaderValue::OBJECT;

template <typename T> T FromValue(const ShaderValue &value) {
    if constexpr (std::is_enum_v<T>) {
        return T(value.ToInt<std::int64_t>());
    } else if constexpr (std::is_same_v<T, bool>) {
        return value.ToBool();
    } else if constexpr (std::is_same_v<T, int>) {
        return value.ToInt<int>();
    } else if constexpr (std::is_same_v<T, float>) {
        return value.ToFloat<float>();
    } else if constexpr (std::is_same_v<T, Math::Vec3>) {
        return value.ToVector3();
    } else if constexpr (std::is_same_v<T, Color>) {
        return value.ToColor();
    } else {
        static_assert(std::is_same_v<T, Core::Rid>);
        return value.ToRid();
    }
}

template <typename T> ShaderValue ToValue(const T &value) {
    if constexpr (std::is_enum_v<T>) {
        return ShaderValue(std::int64_t(value));
    } else {
        return ShaderValue(value);
    }
}

template <typename T> struct SetterTraits;
template <typename C, typename A> struct SetterTraits<void (C::*)(A)> {
    using Class = C;
    using Argument = std::remove_cvref_t<A>;
    static constexpr bool kIndexed = false;
};
template <typename C, typename I, typename A> struct SetterTraits<void (C::*)(I, A)> {
    using Class = C;
    using Index = I;
    using Argument = std::remove_cvref_t<A>;
    static constexpr bool kIndexed = true;
};

template <typename T> struct GetterTraits;
template <typename C, typename R> struct GetterTraits<R (C::*)() const> {
    using Class = C;
    static constexpr bool kIndexed = false;
};
template <typename C, typename I, typename R> struct GetterTraits<R (C::*)(I) const> {
    using Class = C;
    using Index = I;
    static constexpr bool kIndexed = true;
};

// A bound setter called by name (Object::set_native and VariantCasterAndValidate): the value converted to the
// argument, whether its type converts strictly or not, and whether it did. A texture must be one of the texture
// storage's 2D textures (VariantObjectClassChecker): another RID is given as no texture.
template <auto Setter> bool SetByName(Material &material, int index, const ShaderValue &value) {
    using Traits = SetterTraits<decltype(Setter)>;
    using Argument = typename Traits::Argument;
    auto &object = static_cast<typename Traits::Class &>(material);

    bool valid = CanConvertStrict(value.GetType(), kArgumentType<Argument>);
    Argument argument = FromValue<Argument>(value);
    if constexpr (std::is_same_v<Argument, Core::Rid>) {
        TextureStorage &textures = material.GetResourceServer().textureStorage;
        if (argument.IsValid() &&
            (!textures.OwnsTexture(argument) || textures.TextureGetType(argument) != TextureStorage::TYPE_2D)) {
            valid = false;
            argument = Core::Rid();
        }
    }
    if constexpr (Traits::kIndexed) {
        (object.*Setter)(typename Traits::Index(index), argument);
    } else {
        (object.*Setter)(argument);
    }
    return valid;
}

template <auto Getter> ShaderValue GetByName(const Material &material, int index) {
    using Traits = GetterTraits<decltype(Getter)>;
    const auto &object = static_cast<const typename Traits::Class &>(material);
    if constexpr (Traits::kIndexed) {
        return ToValue((object.*Getter)(typename Traits::Index(index)));
    } else {
        return ToValue((object.*Getter)());
    }
}

// ADD_GROUP, ADD_SUBGROUP, ADD_PROPERTY and ADD_PROPERTYI.
MaterialProperty Group(const std::string &name, const std::string &prefix) {
    return MaterialProperty{PropertyInfo(ShaderValue::NIL, name, PROPERTY_HINT_NONE, prefix, PROPERTY_USAGE_GROUP)};
}
MaterialProperty Subgroup(const std::string &name, const std::string &prefix) {
    return MaterialProperty{PropertyInfo(ShaderValue::NIL, name, PROPERTY_HINT_NONE, prefix, PROPERTY_USAGE_SUBGROUP)};
}
template <auto Setter, auto Getter> MaterialProperty Property(const PropertyInfo &info) {
    return MaterialProperty{info, -1, &SetByName<Setter>, &GetByName<Getter>};
}
template <auto Setter, auto Getter> MaterialProperty PropertyI(const PropertyInfo &info, int index) {
    return MaterialProperty{info, index, &SetByName<Setter>, &GetByName<Getter>};
}
// A property whose value is an object (a Material or a Shader): listed, with no setter or getter by name (D143).
MaterialProperty ObjectProperty(const PropertyInfo &info) { return MaterialProperty{info}; }

// Object::is_class for a texture: the texture storage's type of the texture stands for its class (Texture2D,
// TextureLayered or Texture3D, the classes a sampler's hint names). A RID that is no texture of the storage (a freed
// one) is of no class.
bool IsTextureOfClass(TextureStorage &textures, Core::Rid texture, std::string_view className) {
    if (!textures.OwnsTexture(texture)) {
        return false;
    }
    switch (textures.TextureGetType(texture)) {
    case TextureStorage::TYPE_2D:
        return className == kTexture2DClass;
    case TextureStorage::TYPE_LAYERED:
        return className == kTextureLayeredClass;
    case TextureStorage::TYPE_3D:
        return className == kTexture3DClass;
    }
    return false;
}

bool IsGroupOrSubgroup(const PropertyInfo &info) {
    return info.usage == PROPERTY_USAGE_GROUP || info.usage == PROPERTY_USAGE_SUBGROUP;
}

const MaterialProperty *FindIn(const std::vector<MaterialProperty> &properties, const std::string &name) {
    for (const MaterialProperty &property : properties) {
        if (!IsGroupOrSubgroup(property.info) && property.info.name == name) {
            return &property;
        }
    }
    return nullptr;
}

} // namespace

/* MATERIAL */

void Material::SetNextPass(const std::shared_ptr<Material> &pass) {
    for (std::shared_ptr<Material> passChild = pass; passChild; passChild = passChild->GetNextPass()) {
        RUNIC_ERR_FAIL_COND_MSG(passChild.get() == this,
                                "Can't set as next_pass one of its parents to prevent crashes due to recursive loop.");
    }

    if (m_NextPass == pass) {
        return;
    }

    m_NextPass = pass;

    if (m_Material.IsValid()) {
        Core::Rid nextPassRid;
        if (m_NextPass) {
            nextPassRid = m_NextPass->GetRid();
        }

        m_Server.materialStorage.MaterialSetNextPass(m_Material, nextPassRid);
    }
}

std::shared_ptr<Material> Material::GetNextPass() const { return m_NextPass; }

void Material::SetRenderPriority(int priority) {
    RUNIC_ERR_FAIL_COND(priority < RENDER_PRIORITY_MIN);
    RUNIC_ERR_FAIL_COND(priority > RENDER_PRIORITY_MAX);

    m_RenderPriority = priority;

    if (m_Material.IsValid()) {
        m_Server.materialStorage.MaterialSetRenderPriority(m_Material, priority);
    }
}

int Material::GetRenderPriority() const { return m_RenderPriority; }

Core::Rid Material::GetRid() const { return m_Material; }

void Material::ValidateProperty(PropertyInfo &property) const {
    if (!CanDoNextPass() && property.name == kNextPassProperty) {
        property.usage = PROPERTY_USAGE_NONE;
    } else if (!CanUseRenderPriority() && property.name == kRenderPriorityProperty) {
        property.usage = PROPERTY_USAGE_NONE;
    }
}

void Material::MarkReady() { m_InitState = INIT_STATE_READY; }

// GDVIRTUAL_CALL: the overrides scripts give are not taken (the renderer runs no scripts), so Godot's defaults stay.
Core::Rid Material::GetShaderRid() const {
    Core::Rid ret;
    return ret;
}
Shader::Mode Material::GetShaderMode() const {
    Shader::Mode ret = Shader::MODE_MAX;
    return ret;
}

bool Material::CanDoNextPass() const {
    bool ret = false;
    return ret;
}

bool Material::CanUseRenderPriority() const {
    bool ret = false;
    return ret;
}

std::shared_ptr<Material> Material::CreatePlaceholder() const {
    std::shared_ptr<PlaceholderMaterial> placeholder = std::make_shared<PlaceholderMaterial>(m_Server);
    return placeholder;
}

const std::vector<MaterialProperty> &Material::ClassProperties() {
    static const std::vector<MaterialProperty> properties = {
        Property<&Material::SetRenderPriority, &Material::GetRenderPriority>(
            PropertyInfo(ShaderValue::INT, std::string(kRenderPriorityProperty), PROPERTY_HINT_RANGE,
                         std::to_string(RENDER_PRIORITY_MIN) + "," + std::to_string(RENDER_PRIORITY_MAX) + ",1")),
        ObjectProperty(PropertyInfo(ShaderValue::OBJECT, std::string(kNextPassProperty), PROPERTY_HINT_RESOURCE_TYPE,
                                    kMaterialClass)),
    };
    return properties;
}

Material::Material(ResourceServer &server) : m_Server(server) { m_RenderPriority = 0; }

Material::~Material() {
    if (m_Material.IsValid()) {
        m_Server.FreeRid(m_Material);
    }
}

/* OBJECT */

bool Material::Set(const std::string &name, const ShaderValue &value) {
    // Try built-in setter.
    if (const MaterialProperty *property = FindProperty(name)) {
        if (!property->set) {
            return false;
        }
        return property->set(*this, property->index, value);
    }

    // Something inside the object... :|
    return SetV(name, value);
}

ShaderValue Material::Get(const std::string &name, bool *outValid) const {
    // Try built-in getter.
    if (const MaterialProperty *property = FindProperty(name)) {
        if (outValid) {
            *outValid = true; // Set to true for compat reasons when there is no getter.
        }
        if (!property->get) {
            return ShaderValue();
        }
        return property->get(*this, property->index);
    }

    // Something inside the object... :|
    ShaderValue ret;
    const bool success = GetV(name, ret);
    if (outValid) {
        *outValid = success;
    }
    return success ? ret : ShaderValue();
}

void Material::GetPropertyList(std::vector<PropertyInfo> *list) const { GetPropertyListV(list); }

bool Material::PropertyCanRevert(const std::string &name) const { return PropertyCanRevertV(name); }

ShaderValue Material::PropertyGetRevert(const std::string &name) const {
    ShaderValue ret;
    if (PropertyGetRevertV(name, ret)) {
        return ret;
    }
    return ShaderValue();
}

void Material::GetPropertyListInner(std::vector<PropertyInfo> *list, const char *className,
                                    const std::vector<MaterialProperty> &properties) const {
    list->push_back(PropertyInfo(ShaderValue::NIL, className, PROPERTY_HINT_NONE, className, PROPERTY_USAGE_CATEGORY));
    for (const MaterialProperty &property : properties) {
        list->push_back(property.info);
        ValidatePropertyV(list->back());
    }
}

void Material::ValidatePropertyV(PropertyInfo &property) const { ValidateProperty(property); }

bool Material::SetV(const std::string &, const ShaderValue &) { return false; }

bool Material::GetV(const std::string &, ShaderValue &) const { return false; }

void Material::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    GetPropertyListInner(list, kMaterialClass, ClassProperties());
}

bool Material::PropertyCanRevertV(const std::string &) const { return false; }

bool Material::PropertyGetRevertV(const std::string &, ShaderValue &) const { return false; }

const MaterialProperty *Material::FindProperty(const std::string &name) const {
    return FindIn(ClassProperties(), name);
}

/* SHADER MATERIAL */

bool ShaderMaterial::SetInternal(const std::string &name, const ShaderValue &value) {
    if (m_Shader) {
        const auto sn = m_RemapCache.find(name);
        if (sn != m_RemapCache.end()) {
            SetShaderParameter(sn->second, value);
            return true;
        }
        std::string s = name;
        if (s.starts_with(kShaderParameterPrefix)) {
            std::string param = ReplaceFirst(s, kShaderParameterPrefix, "");
            m_RemapCache[s] = param;
            SetShaderParameter(param, value);
            return true;
        }
        // DISABLE_DEPRECATED is off (Godot's default).
        // Compatibility remaps are only needed here.
        if (s.starts_with(kDeprecatedParamPrefix)) {
            s = ReplaceFirst(s, kDeprecatedParamPrefix, kShaderParameterPrefix);
        } else if (s.starts_with(kDeprecatedShaderParamPrefix)) {
            s = ReplaceFirst(s, kDeprecatedShaderParamPrefix, kShaderParameterPrefix);
        } else if (s.starts_with(kDeprecatedShaderUniformPrefix)) {
            s = ReplaceFirst(s, kDeprecatedShaderUniformPrefix, kShaderParameterPrefix);
        } else {
            return false; // Not a shader parameter.
        }

        RUNIC_WARN_PRINT("This material (containing shader with path: '" + m_Shader->GetPath() +
                         "') uses an old deprecated parameter names. Consider re-saving this resource (or scene which "
                         "contains it) in order for it to continue working in future versions.");
        std::string param = ReplaceFirst(s, kShaderParameterPrefix, "");
        m_RemapCache[s] = param;
        SetShaderParameter(param, value);
        return true;
    }

    return false;
}

bool ShaderMaterial::GetInternal(const std::string &name, ShaderValue &outRet) const {
    if (m_Shader) {
        const auto sn = m_RemapCache.find(name);
        if (sn != m_RemapCache.end()) {
            // Only return a parameter if it was previously set.
            outRet = GetShaderParameter(sn->second);
            return true;
        }
    }

    return false;
}

void ShaderMaterial::GetPropertyListInternal(std::vector<PropertyInfo> *list) const {
    if (m_Shader) {
        std::vector<PropertyInfo> uniforms;
        m_Shader->GetShaderUniformList(&uniforms, true);

        // Godot's HashMap of groups, read in the order vgroups keeps.
        std::unordered_map<std::string, std::vector<PropertyInfo>> groups;
        std::vector<std::string> vgroups;

        std::string lastGroup(kNoneGroup);

        bool isNoneGroupUndefined = true;
        bool isNoneGroup = true;

        for (const PropertyInfo &pi : uniforms) {
            if (pi.usage == PROPERTY_USAGE_GROUP) {
                if (!pi.name.empty()) {
                    lastGroup = pi.name;
                    isNoneGroup = false;

                    if (!groups.contains(lastGroup)) {
                        PropertyInfo info;
                        info.usage = PROPERTY_USAGE_GROUP;
                        info.name = Capitalize(lastGroup);
                        info.hintString = kShaderParameterPrefix;

                        std::vector<PropertyInfo> props;
                        props.push_back(info);

                        groups.emplace(lastGroup, props);
                        vgroups.push_back(lastGroup);
                    }
                } else {
                    lastGroup = kNoneGroup;
                    isNoneGroup = true;
                }
                continue; // Pass group.
            }

            if (isNoneGroupUndefined && isNoneGroup) {
                isNoneGroupUndefined = false;

                PropertyInfo info;
                info.usage = PROPERTY_USAGE_GROUP;
                info.name = kShaderParametersGroup;
                info.hintString = kShaderParameterPrefix;

                std::vector<PropertyInfo> props;
                props.push_back(info);

                groups.emplace(std::string(kNoneGroup), props);
                vgroups.push_back(std::string(kNoneGroup));
            }

            const bool isUniformCached = m_ParamCache.contains(pi.name);
            bool isUniformTypeCompatible = true;

            if (isUniformCached) {
                // Check if the uniform Variant type changed, for example vec3 to vec4.
                const ShaderValue &cached = m_ParamCache.at(pi.name);

                if (cached.IsArray()) {
                    // Allow some array conversions for backwards compatibility.
                    isUniformTypeCompatible = CanConvert(pi.type, cached.GetType());
                } else {
                    // A texture is cached as its RID, which stands for Godot's object (D143).
                    const ShaderValue::Type cachedType =
                        cached.GetType() == ShaderValue::RID ? ShaderValue::OBJECT : cached.GetType();
                    isUniformTypeCompatible = pi.type == cachedType;
                }

                // DISABLE_DEPRECATED is off (Godot's default).
                // PackedFloat32Array -> PackedVector4Array conversion.
                if (!isUniformTypeCompatible && pi.type == ShaderValue::PACKED_VECTOR4_ARRAY &&
                    cached.GetType() == ShaderValue::PACKED_FLOAT32_ARRAY) {
                    std::vector<Math::Vec4> varray;
                    std::vector<float> array = cached.ToPackedFloat32Array();

                    for (std::size_t i = 0; i + 3 < array.size(); i += kVector4Components) {
                        varray.push_back(Math::Vec4(array[i], array[i + 1], array[i + 2], array[i + 3]));
                    }

                    m_ParamCache.insert_or_assign(pi.name, ShaderValue(varray));
                    isUniformTypeCompatible = true;
                }

                if (isUniformTypeCompatible && pi.type == ShaderValue::OBJECT &&
                    m_ParamCache.at(pi.name).GetType() == ShaderValue::RID) {
                    // Check if the Object class (hint string) changed, for example Texture2D sampler to Texture3D.
                    // Allow inheritance, Texture2D type sampler should also accept CompressedTexture2D.
                    // The texture's class is its type in the texture storage.
                    if (!IsTextureOfClass(m_Server.textureStorage, m_ParamCache.at(pi.name).ToRid(), pi.hintString)) {
                        isUniformTypeCompatible = false;
                    }
                }
            }

            PropertyInfo info = pi;
            info.name = std::string(kShaderParameterPrefix) + info.name;
            if (!isUniformCached || !isUniformTypeCompatible) {
                // Property has never been edited or its type changed, retrieve with default value.
                ShaderValue defaultValue =
                    m_Server.materialStorage.ShaderGetParameterDefault(m_Shader->GetRid(), pi.name);
                m_ParamCache.insert_or_assign(pi.name, defaultValue);
                m_RemapCache.insert_or_assign(info.name, pi.name);
            }
            groups[lastGroup].push_back(info);
        }

        for (const std::string &group : vgroups) {
            std::vector<PropertyInfo> &propInfos = groups[group];
            for (const PropertyInfo &item : propInfos) {
                list->push_back(item);
            }
        }
    }
}

bool ShaderMaterial::PropertyCanRevertInternal(const std::string &name) const {
    if (m_Shader) {
        if (m_RemapCache.contains(name)) {
            return true;
        }
        const std::string &sname = name;
        return sname == kRenderPriorityProperty || sname == kNextPassProperty;
    }
    return false;
}

bool ShaderMaterial::PropertyGetRevertInternal(const std::string &name, ShaderValue &outProperty) const {
    if (m_Shader) {
        const auto pr = m_RemapCache.find(name);
        if (pr != m_RemapCache.end()) {
            outProperty = m_Server.materialStorage.ShaderGetParameterDefault(m_Shader->GetRid(), pr->second);
            return true;
        } else if (name == kRenderPriorityProperty) {
            outProperty = 0;
            return true;
        } else if (name == kNextPassProperty) {
            outProperty = ShaderValue();
            return true;
        }
    }
    return false;
}

void ShaderMaterial::SetShader(const std::shared_ptr<Shader> &shader) {
    // Godot connects to the shader's changed signal (_shader_changed) only when running in the editor: here whoever
    // watches the shader's revision calls ShaderChanged.

    m_Shader = shader;

    Core::Rid rid;
    if (m_Shader) {
        rid = m_Shader->GetRid();
    }

    Core::Rid materialRid = GetMaterial();
    if (materialRid.IsValid()) {
        m_Server.materialStorage.MaterialSetShader(materialRid, rid);
    }

    NotifyPropertyListChanged(); // properties for shader exposed
    EmitChanged();
}

std::shared_ptr<Shader> ShaderMaterial::GetShader() const { return m_Shader; }

void ShaderMaterial::SetShaderParameter(const std::string &param, const ShaderValue &value) {
    Core::Rid materialRid = GetMaterial();
    if (value.GetType() == ShaderValue::NIL) {
        m_ParamCache.erase(param);
        if (materialRid.IsValid()) {
            m_Server.materialStorage.MaterialSetParam(materialRid, param, ShaderValue());
        }
    } else {
        const auto v = m_ParamCache.find(param);
        if (v == m_ParamCache.end()) {
            // Never assigned, also update the remap cache.
            m_RemapCache[std::string(kShaderParameterPrefix) + param] = param;
            m_ParamCache.emplace(param, value);
        } else {
            v->second = value;
        }

        // A texture is its RID: Godot's object branch (D143).
        if (value.GetType() == ShaderValue::RID) {
            Core::Rid texRid = value.ToRid();
            if (texRid == Core::Rid()) {
                m_ParamCache.erase(param);

                if (materialRid.IsValid()) {
                    m_Server.materialStorage.MaterialSetParam(materialRid, param, ShaderValue());
                }
            } else if (materialRid.IsValid()) {
                m_Server.materialStorage.MaterialSetParam(materialRid, param, texRid);
            }
        } else if (materialRid.IsValid()) {
            m_Server.materialStorage.MaterialSetParam(materialRid, param, value);
        }
    }
}

ShaderValue ShaderMaterial::GetShaderParameter(const std::string &param) const {
    const auto found = m_ParamCache.find(param);
    if (found != m_ParamCache.end()) {
        return found->second;
    } else {
        return ShaderValue();
    }
}

void ShaderMaterial::ShaderChanged() {
    NotifyPropertyListChanged(); // update all properties
}

void ShaderMaterial::CheckMaterialRid() const {
    std::lock_guard lock(m_MaterialRidMutex);
    if (GetMaterial().IsNull()) {
        Core::Rid shaderRid = m_Shader ? m_Shader->GetRid() : Core::Rid();
        Core::Rid nextPassRid;
        if (GetNextPass()) {
            nextPassRid = GetNextPass()->GetRid();
        }

        SetMaterial(m_Server.MaterialCreateFromShader(nextPassRid, GetRenderPriority(), shaderRid));

        for (const auto &[key, value] : m_ParamCache) {
            if (value.GetType() == ShaderValue::RID) {
                Core::Rid texRid = value.ToRid();
                if (texRid.IsValid()) {
                    m_Server.materialStorage.MaterialSetParam(GetMaterial(), key, texRid);
                } else {
                    m_Server.materialStorage.MaterialSetParam(GetMaterial(), key, ShaderValue());
                }
            } else {
                m_Server.materialStorage.MaterialSetParam(GetMaterial(), key, value);
            }
        }
    }
}

const std::vector<MaterialProperty> &ShaderMaterial::ClassProperties() {
    static const std::vector<MaterialProperty> properties = {
        ObjectProperty(PropertyInfo(ShaderValue::OBJECT, "shader", PROPERTY_HINT_RESOURCE_TYPE, kShaderClass)),
    };
    return properties;
}

bool ShaderMaterial::CanDoNextPass() const { return m_Shader && m_Shader->GetMode() == Shader::MODE_SPATIAL; }

bool ShaderMaterial::CanUseRenderPriority() const { return m_Shader && m_Shader->GetMode() == Shader::MODE_SPATIAL; }

Shader::Mode ShaderMaterial::GetShaderMode() const {
    if (m_Shader) {
        return m_Shader->GetMode();
    } else {
        return Shader::MODE_SPATIAL;
    }
}

Core::Rid ShaderMaterial::GetRid() const {
    CheckMaterialRid();
    return Material::GetRid();
}

Core::Rid ShaderMaterial::GetShaderRid() const {
    if (m_Shader) {
        return m_Shader->GetRid();
    } else {
        return Core::Rid();
    }
}

ShaderMaterial::ShaderMaterial(ResourceServer &server) : Material(server) {
    // Material RID will be empty until it is required.
}

ShaderMaterial::~ShaderMaterial() {}

bool ShaderMaterial::SetV(const std::string &name, const ShaderValue &value) {
    if (Material::SetV(name, value)) {
        return true;
    }
    return SetInternal(name, value);
}

bool ShaderMaterial::GetV(const std::string &name, ShaderValue &outRet) const {
    if (GetInternal(name, outRet)) {
        return true;
    }
    return Material::GetV(name, outRet);
}

void ShaderMaterial::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    Material::GetPropertyListV(list);
    GetPropertyListInner(list, kShaderMaterialClass, ClassProperties());
    GetPropertyListInternal(list);
}

bool ShaderMaterial::PropertyCanRevertV(const std::string &name) const {
    if (PropertyCanRevertInternal(name)) {
        return true;
    }
    return Material::PropertyCanRevertV(name);
}

bool ShaderMaterial::PropertyGetRevertV(const std::string &name, ShaderValue &outProperty) const {
    if (PropertyGetRevertInternal(name, outProperty)) {
        return true;
    }
    return Material::PropertyGetRevertV(name, outProperty);
}

const MaterialProperty *ShaderMaterial::FindProperty(const std::string &name) const {
    if (const MaterialProperty *property = FindIn(ClassProperties(), name)) {
        return property;
    }
    return Material::FindProperty(name);
}

/* BASE MATERIAL 3D */

BaseMaterial3D::Shared::Shared(ResourceServer &resourceServer) : server(resourceServer) {
    // Godot's init_shaders.
    shaderNames.albedo = "albedo";
    shaderNames.specular = "specular";
    shaderNames.roughness = "roughness";
    shaderNames.metallic = "metallic";
    shaderNames.emission = "emission";
    shaderNames.emissionEnergy = "emission_energy";
    shaderNames.normalScale = "normal_scale";
    shaderNames.rim = "rim";
    shaderNames.rimTint = "rim_tint";
    shaderNames.clearcoat = "clearcoat";
    shaderNames.clearcoatRoughness = "clearcoat_roughness";
    shaderNames.anisotropy = "anisotropy_ratio";
    shaderNames.heightmapScale = "heightmap_scale";
    shaderNames.subsurfaceScatteringStrength = "subsurface_scattering_strength";
    shaderNames.backlight = "backlight";
    shaderNames.refraction = "refraction";
    shaderNames.pointSize = "point_size";
    shaderNames.uv1Scale = "uv1_scale";
    shaderNames.uv1Offset = "uv1_offset";
    shaderNames.uv2Scale = "uv2_scale";
    shaderNames.uv2Offset = "uv2_offset";
    shaderNames.uv1BlendSharpness = "uv1_blend_sharpness";
    shaderNames.uv2BlendSharpness = "uv2_blend_sharpness";

    shaderNames.particlesAnimHFrames = "particles_anim_h_frames";
    shaderNames.particlesAnimVFrames = "particles_anim_v_frames";
    shaderNames.particlesAnimLoop = "particles_anim_loop";
    shaderNames.heightmapMinLayers = "heightmap_min_layers";
    shaderNames.heightmapMaxLayers = "heightmap_max_layers";
    shaderNames.heightmapFlip = "heightmap_flip";

    shaderNames.grow = "grow";

    shaderNames.aoLightAffect = "ao_light_affect";

    shaderNames.proximityFadeDistance = "proximity_fade_distance";
    shaderNames.distanceFadeMin = "distance_fade_min";
    shaderNames.distanceFadeMax = "distance_fade_max";

    shaderNames.msdfPixelRange = "msdf_pixel_range";
    shaderNames.msdfOutlineSize = "msdf_outline_size";

    shaderNames.metallicTextureChannel = "metallic_texture_channel";
    shaderNames.aoTextureChannel = "ao_texture_channel";
    shaderNames.clearcoatTextureChannel = "clearcoat_texture_channel";
    shaderNames.rimTextureChannel = "rim_texture_channel";
    shaderNames.heightmapTextureChannel = "heightmap_texture_channel";
    shaderNames.refractionTextureChannel = "refraction_texture_channel";

    shaderNames.transmittanceColor = "transmittance_color";
    shaderNames.transmittanceDepth = "transmittance_depth";
    shaderNames.transmittanceBoost = "transmittance_boost";

    shaderNames.textureNames[TEXTURE_ALBEDO] = "texture_albedo";
    shaderNames.textureNames[TEXTURE_METALLIC] = "texture_metallic";
    shaderNames.textureNames[TEXTURE_ROUGHNESS] = "texture_roughness";
    shaderNames.textureNames[TEXTURE_EMISSION] = "texture_emission";
    shaderNames.textureNames[TEXTURE_NORMAL] = "texture_normal";
    shaderNames.textureNames[TEXTURE_BENT_NORMAL] = "texture_bent_normal";
    shaderNames.textureNames[TEXTURE_RIM] = "texture_rim";
    shaderNames.textureNames[TEXTURE_CLEARCOAT] = "texture_clearcoat";
    shaderNames.textureNames[TEXTURE_FLOWMAP] = "texture_flowmap";
    shaderNames.textureNames[TEXTURE_AMBIENT_OCCLUSION] = "texture_ambient_occlusion";
    shaderNames.textureNames[TEXTURE_HEIGHTMAP] = "texture_heightmap";
    shaderNames.textureNames[TEXTURE_SUBSURFACE_SCATTERING] = "texture_subsurface_scattering";
    shaderNames.textureNames[TEXTURE_SUBSURFACE_TRANSMITTANCE] = "texture_subsurface_transmittance";
    shaderNames.textureNames[TEXTURE_BACKLIGHT] = "texture_backlight";
    shaderNames.textureNames[TEXTURE_REFRACTION] = "texture_refraction";
    shaderNames.textureNames[TEXTURE_DETAIL_MASK] = "texture_detail_mask";
    shaderNames.textureNames[TEXTURE_DETAIL_ALBEDO] = "texture_detail_albedo";
    shaderNames.textureNames[TEXTURE_DETAIL_NORMAL] = "texture_detail_normal";
    shaderNames.textureNames[TEXTURE_ORM] = "texture_orm";

    shaderNames.alphaScissorThreshold = "alpha_scissor_threshold";
    shaderNames.alphaHashScale = "alpha_hash_scale";

    shaderNames.alphaAntialiasingEdge = "alpha_antialiasing_edge";
    shaderNames.albedoTextureSize = "albedo_texture_size";
    shaderNames.zClipScale = "z_clip_scale";
    shaderNames.fovOverride = "fov_override";
}

BaseMaterial3D::Shared::~Shared() {
    // Godot's finish_shaders.
    materialsFor2d.clear();

    dirtyMaterials.Clear();

    // (Godot deletes the names here: they are a member.)
}

/* BASE MATERIAL 3D: THE SHADER */

void BaseMaterial3D::UpdateShader() {
    if (!IsInitialized()) {
        MarkReady();
    }

    MaterialKey mk = ComputeKey();
    if (mk == m_CurrentKey) {
        return; // no update required in the end
    }

    {
        std::lock_guard lock(m_Shared.shaderMapMutex);
        auto found = m_Shared.shaderMap.find(m_CurrentKey);
        ShaderData *v = found != m_Shared.shaderMap.end() ? &found->second : nullptr;
        if (v) {
            v->users--;
            if (v->users == 0) {
                // Deallocate shader which is no longer in use.
                m_ShaderRid = Core::Rid();
                m_Server.FreeRid(v->shader);
                m_Shared.shaderMap.erase(m_CurrentKey);
            }
        }

        m_CurrentKey = mk;

        found = m_Shared.shaderMap.find(mk);
        v = found != m_Shared.shaderMap.end() ? &found->second : nullptr;
        if (v) {
            m_ShaderRid = v->shader;
            v->users++;

            if (GetMaterial().IsValid()) {
                m_Server.materialStorage.MaterialSetShader(GetMaterial(), m_ShaderRid);
            }

            return;
        }
    }

    // From this point, it is possible that multiple threads requesting the same key will
    // race to create the shader. The winner, which is the one found in shader_map, will be
    // used. The losers will free their shader.

    std::string texfilterStr;
    // Force linear filtering for the heightmap texture, as the heightmap effect
    // looks broken with nearest-neighbor filtering (with and without Deep Parallax).
    std::string texfilterHeightStr;
    switch (m_TextureFilter) {
    case TEXTURE_FILTER_NEAREST:
        texfilterStr = "filter_nearest";
        texfilterHeightStr = "filter_linear";
        break;
    case TEXTURE_FILTER_LINEAR:
        texfilterStr = "filter_linear";
        texfilterHeightStr = "filter_linear";
        break;
    case TEXTURE_FILTER_NEAREST_WITH_MIPMAPS:
        texfilterStr = "filter_nearest_mipmap";
        texfilterHeightStr = "filter_linear_mipmap";
        break;
    case TEXTURE_FILTER_LINEAR_WITH_MIPMAPS:
        texfilterStr = "filter_linear_mipmap";
        texfilterHeightStr = "filter_linear_mipmap";
        break;
    case TEXTURE_FILTER_NEAREST_WITH_MIPMAPS_ANISOTROPIC:
        texfilterStr = "filter_nearest_mipmap_anisotropic";
        texfilterHeightStr = "filter_linear_mipmap_anisotropic";
        break;
    case TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC:
        texfilterStr = "filter_linear_mipmap_anisotropic";
        texfilterHeightStr = "filter_linear_mipmap_anisotropic";
        break;
    case TEXTURE_FILTER_MAX:
        break; // Internal value, skip.
    }

    if (m_Flags[FLAG_USE_TEXTURE_REPEAT]) {
        texfilterStr += ", repeat_enable";
        texfilterHeightStr += ", repeat_enable";
    } else {
        texfilterStr += ", repeat_disable";
        texfilterHeightStr += ", repeat_disable";
    }

    bool animationEnabled = m_Features[FEATURE_PARTICLES_ANIMATION];
    // DISABLE_DEPRECATED is off (Godot's default).
    animationEnabled = animationEnabled || m_BillboardMode == BILLBOARD_PARTICLES;

    // Add a comment to describe the shader origin (useful when converting to ShaderMaterial).
    // Godot names itself and its version (GODOT_VERSION_NAME and GODOT_VERSION_FULL_CONFIG); this names RunicEngine.
    std::string code = Vformat("// NOTE: Shader automatically converted from %s %s's %s.\n\n", kEngineName,
                               Core::EngineVersionNumber(), m_Orm ? kOrmMaterialClass : kStandardMaterialClass);

    // Define shader type and render mode based on property values.
    code += "shader_type spatial;\nrender_mode ";
    switch (m_BlendMode) {
    case BLEND_MODE_MIX:
        code += "blend_mix";
        break;
    case BLEND_MODE_ADD:
        code += "blend_add";
        break;
    case BLEND_MODE_SUB:
        code += "blend_sub";
        break;
    case BLEND_MODE_MUL:
        code += "blend_mul";
        break;
    case BLEND_MODE_PREMULT_ALPHA:
        code += "blend_premul_alpha";
        break;
    case BLEND_MODE_MAX:
        break; // Internal value, skip.
    }

    DepthDrawMode ddm = m_DepthDrawMode;
    if (m_Features[FEATURE_REFRACTION]) {
        ddm = DEPTH_DRAW_ALWAYS;
    }

    switch (ddm) {
    case DEPTH_DRAW_OPAQUE_ONLY:
        code += ", depth_draw_opaque";
        break;
    case DEPTH_DRAW_ALWAYS:
        code += ", depth_draw_always";
        break;
    case DEPTH_DRAW_DISABLED:
        code += ", depth_draw_never";
        break;
    case DEPTH_DRAW_MAX:
        break; // Internal value, skip.
    }

    switch (m_CullMode) {
    case CULL_BACK:
        code += ", cull_back";
        break;
    case CULL_FRONT:
        code += ", cull_front";
        break;
    case CULL_DISABLED:
        code += ", cull_disabled";
        break;
    case CULL_MAX:
        break; // Internal value, skip.
    }
    switch (m_DiffuseMode) {
    case DIFFUSE_BURLEY:
        code += ", diffuse_burley";
        break;
    case DIFFUSE_LAMBERT:
        code += ", diffuse_lambert";
        break;
    case DIFFUSE_LAMBERT_WRAP:
        code += ", diffuse_lambert_wrap";
        break;
    case DIFFUSE_TOON:
        code += ", diffuse_toon";
        break;
    case DIFFUSE_MAX:
        break; // Internal value, skip.
    }
    switch (m_SpecularMode) {
    case SPECULAR_SCHLICK_GGX:
        code += ", specular_schlick_ggx";
        break;
    case SPECULAR_TOON:
        code += ", specular_toon";
        break;
    case SPECULAR_DISABLED:
        code += ", specular_disabled";
        break;
    case SPECULAR_MAX:
        break; // Internal value, skip.
    }
    if (m_Features[FEATURE_SUBSURFACE_SCATTERING] && m_Flags[FLAG_SUBSURFACE_MODE_SKIN]) {
        code += ", sss_mode_skin";
    }

    if (m_ShadingMode == SHADING_MODE_UNSHADED) {
        code += ", unshaded";
    }
    if (m_Flags[FLAG_DISABLE_DEPTH_TEST]) {
        code += ", depth_test_disabled";
    } else {
        switch (m_DepthTest) {
        case DEPTH_TEST_DEFAULT:
            // depth_test_default is the default behavior, no need to emit it here.
            break;
        case DEPTH_TEST_INVERTED:
            code += ", depth_test_inverted";
            break;
        case DEPTH_TEST_MAX:
            break; // Internal value, skip.
        }
    }
    if (m_Flags[FLAG_PARTICLE_TRAILS_MODE]) {
        code += ", particle_trails";
    }
    if (m_ShadingMode == SHADING_MODE_PER_VERTEX) {
        code += ", vertex_lighting";
    }
    if (m_Flags[FLAG_DONT_RECEIVE_SHADOWS]) {
        code += ", shadows_disabled";
    }
    if (m_Flags[FLAG_DISABLE_AMBIENT_LIGHT]) {
        code += ", ambient_light_disabled";
    }
    if (m_Flags[FLAG_USE_SHADOW_TO_OPACITY]) {
        code += ", shadow_to_opacity";
    }
    if (m_Flags[FLAG_DISABLE_FOG]) {
        code += ", fog_disabled";
    }
    if (m_Flags[FLAG_DISABLE_SPECULAR_OCCLUSION]) {
        code += ", specular_occlusion_disabled";
    }
    if (m_Transparency == TRANSPARENCY_ALPHA_DEPTH_PRE_PASS) {
        code += ", depth_prepass_alpha";
    }

    // Although it's technically possible to do alpha antialiasing without using alpha hash or alpha scissor,
    // it is restricted in the base material because it has no use, and abusing it with regular Alpha blending can
    // saturate the MSAA mask.
    if (m_Transparency == TRANSPARENCY_ALPHA_HASH || m_Transparency == TRANSPARENCY_ALPHA_SCISSOR) {
        // Alpha antialiasing is only useful with ALPHA_HASH or ALPHA_SCISSOR.
        if (m_AlphaAntialiasingMode == ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE) {
            code += ", alpha_to_coverage";
        } else if (m_AlphaAntialiasingMode == ALPHA_ANTIALIASING_ALPHA_TO_COVERAGE_AND_TO_ONE) {
            code += ", alpha_to_coverage_and_one";
        }
    }

    code += ";\n";

    if (m_StencilMode != STENCIL_MODE_DISABLED && m_StencilFlags != 0) {
        code += "stencil_mode ";

        if (m_StencilFlags & STENCIL_FLAG_READ) {
            code += "read";
        }

        if (m_StencilFlags & STENCIL_FLAG_WRITE) {
            if (m_StencilFlags & STENCIL_FLAG_READ) {
                code += ", ";
            }
            code += "write";
        }

        if (m_StencilFlags & STENCIL_FLAG_WRITE_DEPTH_FAIL) {
            if (m_StencilFlags & (STENCIL_FLAG_READ | STENCIL_FLAG_WRITE)) {
                code += ", ";
            }
            code += "write_depth_fail";
        }

        switch (m_StencilCompare) {
        case STENCIL_COMPARE_ALWAYS:
            code += ", compare_always";
            break;
        case STENCIL_COMPARE_LESS:
            code += ", compare_less";
            break;
        case STENCIL_COMPARE_EQUAL:
            code += ", compare_equal";
            break;
        case STENCIL_COMPARE_LESS_OR_EQUAL:
            code += ", compare_less_or_equal";
            break;
        case STENCIL_COMPARE_GREATER:
            code += ", compare_greater";
            break;
        case STENCIL_COMPARE_NOT_EQUAL:
            code += ", compare_not_equal";
            break;
        case STENCIL_COMPARE_GREATER_OR_EQUAL:
            code += ", compare_greater_or_equal";
            break;
        case STENCIL_COMPARE_MAX:
            break;
        }

        code += Vformat(", %s;\n", m_StencilReference);
    }

    // Generate list of uniforms.
    code += Vformat(R"(
uniform vec4 albedo : source_color;
uniform sampler2D texture_albedo : source_color, %s;
)",
                    texfilterStr);

    if (m_GrowEnabled) {
        code += "uniform float grow : hint_range(-16.0, 16.0, 0.001);\n";
    }

    if (m_ProximityFadeEnabled) {
        code += "uniform float proximity_fade_distance : hint_range(0.0, 4096.0, 0.01);\n";
    }
    if (m_DistanceFade != DISTANCE_FADE_DISABLED) {
        code += R"(
uniform float distance_fade_min : hint_range(0.0, 4096.0, 0.01);
uniform float distance_fade_max : hint_range(0.0, 4096.0, 0.01);
)";
    }

    if (m_Flags[FLAG_ALBEDO_TEXTURE_MSDF] && m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        std::string msg = "MSDF is not supported on triplanar materials. Ignoring MSDF in favor of triplanar mapping.";
        if (m_Textures[TEXTURE_ALBEDO].IsValid()) {
            RUNIC_WARN_PRINT(Vformat("%s (albedo %s): " + msg, GetPath(),
                                     m_Server.textureStorage.TextureGetPath(m_Textures[TEXTURE_ALBEDO])));
        } else if (!GetPath().empty()) {
            RUNIC_WARN_PRINT(Vformat("%s: " + msg, GetPath()));
        } else {
            RUNIC_WARN_PRINT(msg);
        }
    }

    if (m_Flags[FLAG_ALBEDO_TEXTURE_MSDF] && !m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
uniform float msdf_pixel_range : hint_range(1.0, 100.0, 1.0);
uniform float msdf_outline_size : hint_range(0.0, 250.0, 1.0);
)";
    }

    // Alpha scissor is only valid if there is no antialiasing edge.
    // Alpha hash is valid whenever, but not with alpha scissor.
    if (m_Transparency == TRANSPARENCY_ALPHA_SCISSOR) {
        code += "uniform float alpha_scissor_threshold : hint_range(0.0, 1.0, 0.001);\n";
    } else if (m_Transparency == TRANSPARENCY_ALPHA_HASH) {
        code += "uniform float alpha_hash_scale : hint_range(0.0, 2.0, 0.01);\n";
    }
    // If alpha antialiasing isn't off, add in the edge variable.
    if (m_AlphaAntialiasingMode != ALPHA_ANTIALIASING_OFF &&
        (m_Transparency == TRANSPARENCY_ALPHA_SCISSOR || m_Transparency == TRANSPARENCY_ALPHA_HASH)) {
        code += "uniform float alpha_antialiasing_edge : hint_range(0.0, 1.0, 0.01);\n";
    }

    code += "uniform ivec2 albedo_texture_size;\n";
    code += "uniform float point_size : hint_range(0.1, 128.0, 0.1);\n";

    if (!m_Orm) {
        code += Vformat(R"(
uniform float roughness : hint_range(0.0, 1.0);
uniform sampler2D texture_metallic : hint_default_white, %s;
uniform vec4 metallic_texture_channel;
)",
                        texfilterStr);
        switch (m_RoughnessTextureChannel) {
        case TEXTURE_CHANNEL_RED: {
            code += Vformat("uniform sampler2D texture_roughness : hint_roughness_r, %s;\n", texfilterStr);
        } break;
        case TEXTURE_CHANNEL_GREEN: {
            code += Vformat("uniform sampler2D texture_roughness : hint_roughness_g, %s;\n", texfilterStr);
        } break;
        case TEXTURE_CHANNEL_BLUE: {
            code += Vformat("uniform sampler2D texture_roughness : hint_roughness_b, %s;\n", texfilterStr);
        } break;
        case TEXTURE_CHANNEL_ALPHA: {
            code += Vformat("uniform sampler2D texture_roughness : hint_roughness_a, %s;\n", texfilterStr);
        } break;
        case TEXTURE_CHANNEL_GRAYSCALE: {
            code += Vformat("uniform sampler2D texture_roughness : hint_roughness_gray, %s;\n", texfilterStr);
        } break;
        case TEXTURE_CHANNEL_MAX:
            break; // Internal value, skip.
        }

        code += R"(
uniform float specular : hint_range(0.0, 1.0, 0.01);
uniform float metallic : hint_range(0.0, 1.0, 0.01);
)";
    } else {
        code += "uniform sampler2D texture_orm : hint_roughness_g, " + texfilterStr + ";\n";
    }

    if (animationEnabled) {
        code += R"(
uniform int particles_anim_h_frames : hint_range(1, 128);
uniform int particles_anim_v_frames : hint_range(1, 128);
uniform bool particles_anim_loop;
)";
    }

    if (m_Features[FEATURE_EMISSION]) {
        code += Vformat(R"(
uniform sampler2D texture_emission : source_color, hint_default_black, %s;
uniform vec4 emission : source_color;
uniform float emission_energy : hint_range(0.0, 100.0, 0.01);
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_REFRACTION]) {
        code += Vformat(R"(
uniform sampler2D texture_refraction : %s;
uniform float refraction : hint_range(-1.0, 1.0, 0.001);
uniform vec4 refraction_texture_channel;
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_REFRACTION]) {
        code += "uniform sampler2D screen_texture : hint_screen_texture, repeat_disable, filter_linear_mipmap;\n";
    }

    if (m_Features[FEATURE_REFRACTION] || m_ProximityFadeEnabled) {
        code += "uniform sampler2D depth_texture : hint_depth_texture, repeat_disable, filter_nearest;\n";
    }

    if (m_Features[FEATURE_NORMAL_MAPPING]) {
        code += Vformat(R"(
uniform sampler2D texture_normal : hint_roughness_normal, %s;
uniform float normal_scale : hint_range(-16.0, 16.0);
)",
                        texfilterStr);
    }
    if (m_Features[FEATURE_BENT_NORMAL_MAPPING]) {
        code += Vformat(R"(
uniform sampler2D texture_bent_normal : hint_roughness_normal, %s;
)",
                        texfilterStr);
    }
    if (m_Features[FEATURE_RIM]) {
        code += Vformat(R"(
uniform float rim : hint_range(0.0, 1.0, 0.01);
uniform float rim_tint : hint_range(0.0, 1.0, 0.01);
uniform sampler2D texture_rim : hint_default_white, %s;
)",
                        texfilterStr);
    }
    if (m_Features[FEATURE_CLEARCOAT]) {
        code += Vformat(R"(
uniform float clearcoat : hint_range(0.0, 1.0, 0.01);
uniform float clearcoat_roughness : hint_range(0.0, 1.0, 0.01);
uniform sampler2D texture_clearcoat : hint_default_white, %s;
)",
                        texfilterStr);
    }
    if (m_Features[FEATURE_ANISOTROPY]) {
        code += Vformat(R"(
uniform float anisotropy_ratio : hint_range(0.0, 1.0, 0.01);
uniform sampler2D texture_flowmap : hint_anisotropy, %s;
)",
                        texfilterStr);
    }
    if (m_Features[FEATURE_AMBIENT_OCCLUSION]) {
        code += Vformat(R"(
uniform sampler2D texture_ambient_occlusion : hint_default_white, %s;
uniform vec4 ao_texture_channel;
uniform float ao_light_affect : hint_range(0.0, 1.0, 0.01);
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_DETAIL]) {
        code += Vformat(R"(
uniform sampler2D texture_detail_albedo : source_color, %s;
uniform sampler2D texture_detail_normal : hint_normal, %s;
uniform sampler2D texture_detail_mask : hint_default_white, %s;
)",
                        texfilterStr, texfilterStr, texfilterStr);
    }

    if (m_Features[FEATURE_SUBSURFACE_SCATTERING]) {
        code += Vformat(R"(
uniform float subsurface_scattering_strength : hint_range(0.0, 1.0, 0.01);
uniform sampler2D texture_subsurface_scattering : hint_default_white, %s;
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_SUBSURFACE_TRANSMITTANCE]) {
        code += Vformat(R"(
uniform vec4 transmittance_color : source_color;
uniform float transmittance_depth : hint_range(0.001, 8.0, 0.001);
uniform sampler2D texture_subsurface_transmittance : hint_default_white, %s;
uniform float transmittance_boost : hint_range(0.0, 1.0, 0.01);
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_BACKLIGHT]) {
        code += Vformat(R"(
uniform vec4 backlight : source_color;
uniform sampler2D texture_backlight : hint_default_black, %s;
)",
                        texfilterStr);
    }

    if (m_Features[FEATURE_HEIGHT_MAPPING]) {
        code += Vformat(R"(
uniform sampler2D texture_heightmap : hint_default_black, %s;
uniform float heightmap_scale : hint_range(-16.0, 16.0, 0.001);
uniform int heightmap_min_layers : hint_range(1, 64);
uniform int heightmap_max_layers : hint_range(1, 64);
uniform vec2 heightmap_flip;
)",
                        texfilterHeightStr);
    }
    if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += "varying vec3 uv1_triplanar_pos;\n";
    }
    if (m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        code += "varying vec3 uv2_triplanar_pos;\n";
    }
    if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
uniform float uv1_blend_sharpness : hint_range(0.0, 150.0, 0.001);
varying vec3 uv1_power_normal;
)";
    }

    if (m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        code += R"(uniform float uv2_blend_sharpness : hint_range(0.0, 150.0, 0.001);
varying vec3 uv2_power_normal;
)";
    }

    code += R"(
uniform vec3 uv1_scale;
uniform vec3 uv1_offset;
uniform vec3 uv2_scale;
uniform vec3 uv2_offset;
)";

    if (m_Flags[FLAG_USE_Z_CLIP_SCALE]) {
        code += "uniform float z_clip_scale : hint_range(0.01, 1.0, 0.01);\n";
    }

    if (m_Flags[FLAG_USE_FOV_OVERRIDE]) {
        code += "uniform float fov_override : hint_range(1.0, 179.0, 0.1);\n";
    }

    // Generate vertex shader.
    code += R"(
void vertex() {)";

    if (m_Flags[FLAG_SRGB_VERTEX_COLOR]) {
        code += R"(
	// Vertex Color is sRGB: Enabled
	if (!OUTPUT_IS_SRGB) {
		COLOR.rgb = mix(
				pow((COLOR.rgb + vec3(0.055)) * (1.0 / (1.0 + 0.055)), vec3(2.4)),
				COLOR.rgb * (1.0 / 12.92),
				lessThan(COLOR.rgb, vec3(0.04045)));
	}
)";
    }
    if (m_Flags[FLAG_USE_POINT_SIZE]) {
        code += R"(
	// Use Point Size: Enabled
	POINT_SIZE = point_size;
)";
    }

    if (m_ShadingMode == SHADING_MODE_PER_VERTEX) {
        code += R"(
	// Shading Mode: Per Vertex
	ROUGHNESS = roughness;
)";
    }

    if (!m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
	UV = UV * uv1_scale.xy + uv1_offset.xy;
)";
    }

    if (m_DetailUv == DETAIL_UV_2 && !m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        // Don't add a newline if the UV assignment above is already performed,
        // so that UV1 and UV2 are closer to each other.
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "\n";
        }
        code += R"(	// Detail UV Layer: UV2
	UV2 = UV2 * uv2_scale.xy + uv2_offset.xy;
)";
    }

    switch (m_BillboardMode) {
    case BILLBOARD_DISABLED: {
    } break;
    case BILLBOARD_ENABLED: {
        // `MAIN_CAM_INV_VIEW_MATRIX` is inverse of the camera, even on shadow passes.
        // This ensures the billboard faces the camera when casting shadows.
        code += R"(
	// Billboard Mode: Enabled
	MODELVIEW_MATRIX = VIEW_MATRIX * mat4(
			MAIN_CAM_INV_VIEW_MATRIX[0],
			MAIN_CAM_INV_VIEW_MATRIX[1],
			MAIN_CAM_INV_VIEW_MATRIX[2],
			MODEL_MATRIX[3]);
)";
        if (m_Flags[FLAG_BILLBOARD_KEEP_SCALE]) {
            code += R"(
	// Billboard Keep Scale: Enabled
	MODELVIEW_MATRIX = MODELVIEW_MATRIX * mat4(
			vec4(length(MODEL_MATRIX[0].xyz), 0.0, 0.0, 0.0),
			vec4(0.0, length(MODEL_MATRIX[1].xyz), 0.0, 0.0),
			vec4(0.0, 0.0, length(MODEL_MATRIX[2].xyz), 0.0),
			vec4(0.0, 0.0, 0.0, 1.0));
)";
        }
        code += "	MODELVIEW_NORMAL_MATRIX = mat3(MODELVIEW_MATRIX);\n";
    } break;
    case BILLBOARD_FIXED_Y: {
        // `MAIN_CAM_INV_VIEW_MATRIX` is inverse of the camera, even on shadow passes.
        // This ensures the billboard faces the camera when casting shadows.
        code += R"(
	// Billboard Mode: Y-Billboard
	MODELVIEW_MATRIX = VIEW_MATRIX * mat4(
			vec4(normalize(cross(vec3(0.0, 1.0, 0.0), MAIN_CAM_INV_VIEW_MATRIX[2].xyz)), 0.0),
			vec4(0.0, 1.0, 0.0, 0.0),
			vec4(normalize(cross(MAIN_CAM_INV_VIEW_MATRIX[0].xyz, vec3(0.0, 1.0, 0.0))), 0.0),
			MODEL_MATRIX[3]);
)";
        if (m_Flags[FLAG_BILLBOARD_KEEP_SCALE]) {
            code += R"(
	// Billboard Keep Scale: Enabled
	MODELVIEW_MATRIX = MODELVIEW_MATRIX * mat4(
			vec4(length(MODEL_MATRIX[0].xyz), 0.0, 0.0, 0.0),
			vec4(0.0, length(MODEL_MATRIX[1].xyz), 0.0, 0.0),
			vec4(0.0, 0.0, length(MODEL_MATRIX[2].xyz), 0.0),
			vec4(0.0, 0.0, 0.0, 1.0));
)";
        }
        code += "	MODELVIEW_NORMAL_MATRIX = mat3(MODELVIEW_MATRIX);\n";
    } break;
    case BILLBOARD_PARTICLES: {
        // Make billboard and rotated by rotation.
        code += R"(
	// Billboard Mode: Particles
	mat4 mat_world = mat4(
			normalize(INV_VIEW_MATRIX[0]),
			normalize(INV_VIEW_MATRIX[1]),
			normalize(INV_VIEW_MATRIX[2]),
			MODEL_MATRIX[3]);
	mat_world = mat_world * mat4(
			vec4(cos(INSTANCE_CUSTOM.x), -sin(INSTANCE_CUSTOM.x), 0.0, 0.0),
			vec4(sin(INSTANCE_CUSTOM.x), cos(INSTANCE_CUSTOM.x), 0.0, 0.0),
			vec4(0.0, 0.0, 1.0, 0.0),
			vec4(0.0, 0.0, 0.0, 1.0));
)";
        // Set modelview.
        code += "	MODELVIEW_MATRIX = VIEW_MATRIX * mat_world;\n";
        if (m_Flags[FLAG_BILLBOARD_KEEP_SCALE]) {
            code += R"(
	// Billboard Keep Scale: Enabled
	MODELVIEW_MATRIX = MODELVIEW_MATRIX * mat4(
			vec4(length(MODEL_MATRIX[0].xyz), 0.0, 0.0, 0.0),
			vec4(0.0, length(MODEL_MATRIX[1].xyz), 0.0, 0.0),
			vec4(0.0, 0.0, length(MODEL_MATRIX[2].xyz), 0.0),
			vec4(0.0, 0.0, 0.0, 1.0));
)";
        }
        // Set modelview normal.
        code += R"(
	MODELVIEW_NORMAL_MATRIX = mat3(MODELVIEW_MATRIX);
)";
    } break;
    case BILLBOARD_MAX:
        break; // Internal value, skip.
    }

    // Handle animation.
    if (animationEnabled) {
        code += R"(
		float h_frames = float(particles_anim_h_frames);
		float v_frames = float(particles_anim_v_frames);
		float particle_total_frames = float(particles_anim_h_frames * particles_anim_v_frames);
		float particle_frame = floor(INSTANCE_CUSTOM.z * float(particle_total_frames));
		if (!particles_anim_loop) {
			particle_frame = clamp(particle_frame, 0.0, particle_total_frames - 1.0);
		} else {
			particle_frame = mod(particle_frame, particle_total_frames);
		}
		UV /= vec2(h_frames, v_frames);
		UV += vec2(mod(particle_frame, h_frames) / h_frames, floor((particle_frame + 0.5) / h_frames) / v_frames);
)";
    }

    if (m_Flags[FLAG_FIXED_SIZE]) {
        code += R"(
	// Fixed Size: Enabled
	if (PROJECTION_MATRIX[3][3] != 0.0) {
		// Orthogonal matrix; try to do about the same with viewport size.
		float h = abs(1.0 / (2.0 * PROJECTION_MATRIX[1][1]));
		// Consistent with vertical FOV (Keep Height).
		float sc = (h * 2.0);
		MODELVIEW_MATRIX[0] *= sc;
		MODELVIEW_MATRIX[1] *= sc;
		MODELVIEW_MATRIX[2] *= sc;
	} else {
		// Scale by depth.
		float sc;
		if (IS_MULTIVIEW) {
			// Assuming stereo rendering.
			// Moving in the z-plane gives the illusion of the object growing/shrinking in size.
			// We need to take the full distance to camera to compensate.
			sc = length((MODELVIEW_MATRIX)[3].xyz);
		} else {
			sc = -(MODELVIEW_MATRIX)[3].z;
		}
		MODELVIEW_MATRIX[0] *= sc;
		MODELVIEW_MATRIX[1] *= sc;
		MODELVIEW_MATRIX[2] *= sc;
	}
)";
    }

    if (m_Flags[FLAG_UV1_USE_TRIPLANAR] || m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        // Generate tangent and binormal in world space.
        if (m_Flags[FLAG_UV1_USE_WORLD_TRIPLANAR]) {
            code += R"(
	vec3 normal = MODEL_NORMAL_MATRIX * NORMAL;
)";
        } else {
            code += R"(
	vec3 normal = NORMAL;
)";
        }
        code += R"(
	TANGENT = vec3(0.0, 0.0, -1.0) * abs(normal.x);
	TANGENT += vec3(1.0, 0.0, 0.0) * abs(normal.y);
	TANGENT += vec3(1.0, 0.0, 0.0) * abs(normal.z);
)";
        if (m_Flags[FLAG_UV1_USE_WORLD_TRIPLANAR]) {
            code += "	TANGENT = inverse(MODEL_NORMAL_MATRIX) * normalize(TANGENT);\n";
        } else {
            code += "	TANGENT = normalize(TANGENT);\n";
        }

        code += R"(
	BINORMAL = vec3(0.0, 1.0, 0.0) * abs(normal.x);
	BINORMAL += vec3(0.0, 0.0, -1.0) * abs(normal.y);
	BINORMAL += vec3(0.0, 1.0, 0.0) * abs(normal.z);
)";
        if (m_Flags[FLAG_UV1_USE_WORLD_TRIPLANAR]) {
            code += "	BINORMAL = inverse(MODEL_NORMAL_MATRIX) * normalize(BINORMAL);\n";
        } else {
            code += "	BINORMAL = normalize(BINORMAL);\n";
        }
    }

    if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        if (m_Flags[FLAG_UV1_USE_WORLD_TRIPLANAR]) {
            code += R"(
	// UV1 Triplanar: Enabled (with World Triplanar)
	uv1_power_normal = pow(abs(normal), vec3(uv1_blend_sharpness));
	uv1_triplanar_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz * uv1_scale + uv1_offset;
)";
        } else {
            code += R"(
	// UV1 Triplanar: Enabled
	uv1_power_normal = pow(abs(NORMAL), vec3(uv1_blend_sharpness));
	uv1_triplanar_pos = VERTEX * uv1_scale + uv1_offset;
)";
        }
        code += R"(	uv1_power_normal /= dot(uv1_power_normal, vec3(1.0));
	uv1_triplanar_pos *= vec3(1.0, -1.0, 1.0);
)";
    }

    if (m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        if (m_Flags[FLAG_UV2_USE_WORLD_TRIPLANAR]) {
            code += R"(
	// UV2 Triplanar: Enabled (with World Triplanar)
	uv2_power_normal = pow(abs(mat3(MODEL_MATRIX) * NORMAL), vec3(uv2_blend_sharpness));
	uv2_triplanar_pos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz * uv2_scale + uv2_offset;
)";
        } else {
            code += R"(
	// UV2 Triplanar: Enabled
	uv2_power_normal = pow(abs(NORMAL), vec3(uv2_blend_sharpness));
	uv2_triplanar_pos = VERTEX * uv2_scale + uv2_offset;
)";
        }
        code += R"(	uv2_power_normal /= dot(uv2_power_normal, vec3(1.0));
	uv2_triplanar_pos *= vec3(1.0, -1.0, 1.0);
)";
    }

    if (m_GrowEnabled) {
        code += R"(
	// Grow: Enabled
	VERTEX += NORMAL * grow;
)";
    }

    if (m_Flags[FLAG_USE_Z_CLIP_SCALE]) {
        code += R"(
	Z_CLIP_SCALE = z_clip_scale;
)";
    }

    if (m_Flags[FLAG_USE_FOV_OVERRIDE]) {
        code += R"(
	if (!IN_SHADOW_PASS) {
		float flip_y = sign(PROJECTION_MATRIX[1][1]);
		float aspect = PROJECTION_MATRIX[1][1] / PROJECTION_MATRIX[0][0];
		float f = flip_y / tan(fov_override * PI / 360.0);
		PROJECTION_MATRIX[0][0] = f / aspect;
		PROJECTION_MATRIX[1][1] = f;
	}
)";
    }

    // End of the vertex shader function.
    code += "}\n";

    if (m_Flags[FLAG_ALBEDO_TEXTURE_MSDF] && !m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
float msdf_median(float r, float g, float b) {
	return max(min(r, g), min(max(r, g), b));
}
)";
    }

    if (m_Flags[FLAG_UV1_USE_TRIPLANAR] || m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
        code += R"(
vec4 triplanar_texture(sampler2D p_sampler, vec3 p_weights, vec3 p_triplanar_pos) {
	vec4 samp = vec4(0.0);
	samp += texture(p_sampler, p_triplanar_pos.xy) * p_weights.z;
	samp += texture(p_sampler, p_triplanar_pos.xz) * p_weights.y;
	samp += texture(p_sampler, p_triplanar_pos.zy * vec2(-1.0, 1.0)) * p_weights.x;
	return samp;
}
)";
    }

    // Generate fragment shader.
    code += R"(
void fragment() {)";

    if (!m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
	vec2 base_uv = UV;
)";
    }

    if ((m_Features[FEATURE_DETAIL] && m_DetailUv == DETAIL_UV_2) ||
        (m_Features[FEATURE_AMBIENT_OCCLUSION] && m_Flags[FLAG_AO_ON_UV2]) ||
        (m_Features[FEATURE_EMISSION] && m_Flags[FLAG_EMISSION_ON_UV2])) {
        // Don't add a newline if the UV assignment above is already performed,
        // so that UV1 and UV2 are closer to each other.
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "\n";
        }
        code += R"(	vec2 base_uv2 = UV2;
)";
    }

    if (m_Features[FEATURE_HEIGHT_MAPPING] && m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        // Display both resource name and albedo texture name.
        // Materials are often built-in to scenes, so displaying the resource name alone may not be meaningful.
        // On the other hand, albedo textures are almost always external to the scene.
        if (m_Textures[TEXTURE_ALBEDO].IsValid()) {
            RUNIC_WARN_PRINT(Vformat("%s (albedo %s): Height mapping is not supported on triplanar materials. Ignoring "
                                     "height mapping in favor of triplanar mapping.",
                                     GetPath(), m_Server.textureStorage.TextureGetPath(m_Textures[TEXTURE_ALBEDO])));
        } else if (!GetPath().empty()) {
            RUNIC_WARN_PRINT(Vformat("%s: Height mapping is not supported on triplanar materials. Ignoring height "
                                     "mapping in favor of triplanar mapping.",
                                     GetPath()));
        } else {
            // Resource wasn't saved yet.
            RUNIC_WARN_PRINT("Height mapping is not supported on triplanar materials. Ignoring height mapping in favor "
                             "of triplanar mapping.");
        }
    }

    // Heightmapping isn't supported at the same time as triplanar mapping.
    if (m_Features[FEATURE_HEIGHT_MAPPING] && !m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        // Binormal is negative due to mikktspace. Flipping it "unflips" it.
        code += R"(
	{
		// Height: Enabled
		vec3 view_dir = normalize(normalize(-VERTEX + EYE_OFFSET) * mat3(TANGENT * heightmap_flip.x, -BINORMAL * heightmap_flip.y, NORMAL));
)";

        if (m_DeepParallax) {
            // Multiply the heightmap scale by 0.01 to improve heightmap scale usability.
            code += R"(
		// Height Deep Parallax: Enabled
		float num_layers = mix(float(heightmap_max_layers), float(heightmap_min_layers), abs(dot(vec3(0.0, 0.0, 1.0), view_dir)));
		float layer_depth = 1.0 / num_layers;
		float current_layer_depth = 0.0;
		vec2 p = view_dir.xy * heightmap_scale * 0.01;
		vec2 delta = p / num_layers;
		vec2 ofs = base_uv;
)";
            if (m_Flags[FLAG_INVERT_HEIGHTMAP]) {
                code += "		float depth = texture(texture_heightmap, ofs).r;\n";
            } else {
                code += "		float depth = 1.0 - texture(texture_heightmap, ofs).r;\n";
            }
            code += R"(
		float current_depth = 0.0;
		while (current_depth < depth) {
			ofs -= delta;
)";
            if (m_Flags[FLAG_INVERT_HEIGHTMAP]) {
                code += "			depth = texture(texture_heightmap, ofs).r;\n";
            } else {
                code += "			depth = 1.0 - texture(texture_heightmap, ofs).r;\n";
            }
            code += R"(
			current_depth += layer_depth;
		}

		vec2 prev_ofs = ofs + delta;
		float after_depth = depth - current_depth;
)";
            if (m_Flags[FLAG_INVERT_HEIGHTMAP]) {
                code += "		float before_depth = texture(texture_heightmap, prev_ofs).r - current_depth + "
                        "layer_depth;\n";
            } else {
                code += "		float before_depth = (1.0 - texture(texture_heightmap, prev_ofs).r) - "
                        "current_depth + layer_depth;\n";
            }
            code += R"(
		float weight = after_depth / (after_depth - before_depth);
		ofs = mix(ofs, prev_ofs, weight);
)";

        } else {
            if (m_Flags[FLAG_INVERT_HEIGHTMAP]) {
                code += "		float depth = texture(texture_heightmap, base_uv).r;\n";
            } else {
                code += "		float depth = 1.0 - texture(texture_heightmap, base_uv).r;\n";
            }
            // Use offset limiting to improve the appearance of non-deep parallax.
            // This reduces the impression of depth, but avoids visible warping in the distance.
            // Multiply the heightmap scale by 0.01 to improve heightmap scale usability.
            code += "		vec2 ofs = base_uv - view_dir.xy * depth * heightmap_scale * 0.01;\n";
        }

        code += "		base_uv = ofs;\n";
        if (m_Features[FEATURE_DETAIL] && m_DetailUv == DETAIL_UV_2) {
            code += "		base_uv2 -= ofs;\n";
        }

        code += "	}\n";
    }

    if (m_Flags[FLAG_USE_POINT_SIZE]) {
        code += R"(
	// Use Point Size: Enabled
	vec4 albedo_tex = texture(texture_albedo, POINT_COORD);
)";
    } else {
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += R"(
	vec4 albedo_tex = triplanar_texture(texture_albedo, uv1_power_normal, uv1_triplanar_pos);
)";
        } else {
            code += R"(
	vec4 albedo_tex = texture(texture_albedo, base_uv);
)";
        }
    }

    if (m_Flags[FLAG_ALBEDO_TEXTURE_MSDF] && !m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
	{
		// Albedo Texture MSDF: Enabled
		if (!OUTPUT_IS_SRGB) {
			albedo_tex.rgb = mix(
					vec3(1.0 + 0.055) * pow(albedo_tex.rgb, vec3(1.0 / 2.4)) - vec3(0.055),
					vec3(12.92) * albedo_tex.rgb,
					lessThan(albedo_tex.rgb, vec3(0.0031308)));
		}
		vec2 msdf_size = vec2(msdf_pixel_range) / vec2(albedo_texture_size);
)";
        if (m_Flags[FLAG_USE_POINT_SIZE]) {
            code += "		vec2 dest_size = vec2(1.0) / fwidth(POINT_COORD);\n";
        } else {
            code += "		vec2 dest_size = vec2(1.0) / fwidth(base_uv);\n";
        }
        code += R"(
		float px_size = max(0.5 * dot(msdf_size, dest_size), 1.0);
		float d = msdf_median(albedo_tex.r, albedo_tex.g, albedo_tex.b);
		if (msdf_outline_size > 0.0) {
			float cr = clamp(msdf_outline_size, 0.0, (msdf_pixel_range / 2.0) - 1.0) / msdf_pixel_range;
			d = min(d, albedo_tex.a);
			albedo_tex.a = clamp((d - 0.5 + cr) * px_size, 0.0, 1.0);
		} else {
			albedo_tex.a = clamp((d - 0.5) * px_size + 0.5, 0.0, 1.0);
		}
		albedo_tex.rgb = vec3(1.0);
	}
)";
    } else if (m_Flags[FLAG_ALBEDO_TEXTURE_FORCE_SRGB]) {
        code += R"(
	// Albedo Texture Force sRGB: Enabled
	albedo_tex.rgb = mix(
			pow((albedo_tex.rgb + vec3(0.055)) * (1.0 / (1.0 + 0.055)), vec3(2.4)),
			albedo_tex.rgb.rgb * (1.0 / 12.92),
			lessThan(albedo_tex.rgb, vec3(0.04045)));
)";
    }

    if (m_Flags[FLAG_ALBEDO_FROM_VERTEX_COLOR]) {
        code += R"(
	// Vertex Color Use as Albedo: Enabled
	albedo_tex *= COLOR;

)";
    }
    code += "	ALBEDO = albedo.rgb * albedo_tex.rgb;\n";

    if (!m_Orm) {
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += R"(
	float metallic_tex = dot(triplanar_texture(texture_metallic, uv1_power_normal, uv1_triplanar_pos), metallic_texture_channel);
)";
        } else {
            code += R"(
	float metallic_tex = dot(texture(texture_metallic, base_uv), metallic_texture_channel);
)";
        }

        code += R"(	METALLIC = metallic_tex * metallic;
	SPECULAR = specular;
)";
        switch (m_RoughnessTextureChannel) {
        case TEXTURE_CHANNEL_RED: {
            code += R"(
	vec4 roughness_texture_channel = vec4(1.0, 0.0, 0.0, 0.0);
)";
        } break;
        case TEXTURE_CHANNEL_GREEN: {
            code += R"(
	vec4 roughness_texture_channel = vec4(0.0, 1.0, 0.0, 0.0);
)";
        } break;
        case TEXTURE_CHANNEL_BLUE: {
            code += R"(
	vec4 roughness_texture_channel = vec4(0.0, 0.0, 1.0, 0.0);
)";
        } break;
        case TEXTURE_CHANNEL_ALPHA: {
            code += R"(
	vec4 roughness_texture_channel = vec4(0.0, 0.0, 0.0, 1.0);
)";
        } break;
        case TEXTURE_CHANNEL_GRAYSCALE: {
            code += R"(
	vec4 roughness_texture_channel = vec4(0.333333, 0.333333, 0.333333, 0.0);
)";
        } break;
        case TEXTURE_CHANNEL_MAX:
            break; // Internal value, skip.
        }

        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	float roughness_tex = dot(triplanar_texture(texture_roughness, uv1_power_normal, "
                    "uv1_triplanar_pos), roughness_texture_channel);\n";
        } else {
            code += "	float roughness_tex = dot(texture(texture_roughness, base_uv), roughness_texture_channel);\n";
        }
        code += R"(	ROUGHNESS = roughness_tex * roughness;
)";
    } else {
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += R"(
	vec4 orm_tex = triplanar_texture(texture_orm, uv1_power_normal, uv1_triplanar_pos);
)";
        } else {
            code += R"(
	vec4 orm_tex = texture(texture_orm, base_uv);
)";
        }

        code += R"(	ROUGHNESS = orm_tex.g;
 	METALLIC = orm_tex.b;
)";
    }

    if (m_Features[FEATURE_NORMAL_MAPPING]) {
        code += R"(
	// Normal Map: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	NORMAL_MAP = triplanar_texture(texture_normal, uv1_power_normal, uv1_triplanar_pos).rgb;\n";
        } else {
            code += "	NORMAL_MAP = texture(texture_normal, base_uv).rgb;\n";
        }
        code += "	NORMAL_MAP_DEPTH = normal_scale;\n";
    }

    if (m_Features[FEATURE_BENT_NORMAL_MAPPING]) {
        code += R"(
	// Bent Normal Map: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	BENT_NORMAL_MAP = triplanar_texture(texture_bent_normal, uv1_power_normal, "
                    "uv1_triplanar_pos).rgb;\n";
        } else {
            code += "	BENT_NORMAL_MAP = texture(texture_bent_normal, base_uv).rgb;\n";
        }
    }

    if (m_Features[FEATURE_EMISSION]) {
        code += R"(
	// Emission: Enabled
)";
        if (m_Flags[FLAG_EMISSION_ON_UV2]) {
            if (m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
                code += "	vec3 emission_tex = triplanar_texture(texture_emission, uv2_power_normal, "
                        "uv2_triplanar_pos).rgb;\n";
            } else {
                code += "	vec3 emission_tex = texture(texture_emission, base_uv2).rgb;\n";
            }
        } else {
            if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
                code += "	vec3 emission_tex = triplanar_texture(texture_emission, uv1_power_normal, "
                        "uv1_triplanar_pos).rgb;\n";
            } else {
                code += "	vec3 emission_tex = texture(texture_emission, base_uv).rgb;\n";
            }
        }

        if (m_EmissionOp == EMISSION_OP_ADD) {
            code += R"(	// Emission Operator: Add
	EMISSION = (emission.rgb + emission_tex) * emission_energy;
)";
        } else {
            code += R"(	// Emission Operator: Multiply
	EMISSION = (emission.rgb * emission_tex) * emission_energy;
)";
        }
    }

    if (m_Features[FEATURE_REFRACTION]) {
        if (m_Features[FEATURE_NORMAL_MAPPING]) {
            code += R"(
	// Refraction: Enabled (with normal map texture)
	vec3 unpacked_normal = NORMAL_MAP;
	unpacked_normal.xy = unpacked_normal.xy * 2.0 - 1.0;
	unpacked_normal.z = sqrt(max(0.0, 1.0 - dot(unpacked_normal.xy, unpacked_normal.xy)));
	vec3 ref_normal = normalize(mix(
			NORMAL,
			TANGENT * unpacked_normal.x + BINORMAL * unpacked_normal.y + NORMAL * unpacked_normal.z,
			NORMAL_MAP_DEPTH));
)";
        } else {
            code += R"(
	// Refraction: Enabled
	vec3 ref_normal = NORMAL;
)";
        }
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec2 ref_ofs = SCREEN_UV - ref_normal.xy * dot(triplanar_texture(texture_refraction, "
                    "uv1_power_normal, uv1_triplanar_pos), refraction_texture_channel) * refraction;\n";
        } else {
            code += "	vec2 ref_ofs = SCREEN_UV - ref_normal.xy * dot(texture(texture_refraction, base_uv), "
                    "refraction_texture_channel) * refraction;\n";
        }
        code += R"(
	float ref_amount = 1.0 - albedo.a * albedo_tex.a;

	float refraction_depth_tex = textureLod(depth_texture, ref_ofs, 0.0).r;
	vec4 refraction_ndc = OUTPUT_IS_SRGB ? vec4(vec3(SCREEN_UV, refraction_depth_tex) * 2.0 - 1.0, 1.0) : vec4(SCREEN_UV * 2.0 - 1.0, refraction_depth_tex, 1.0);
	vec4 refraction_view_pos = INV_PROJECTION_MATRIX * refraction_ndc;
	refraction_view_pos.xyz /= refraction_view_pos.w;

	// If the depth buffer is lower then the model's Z position, use the refracted UV, otherwise use the normal screen UV.
	// At low depth differences, decrease refraction intensity to avoid sudden discontinuities.
	EMISSION += textureLod(screen_texture, mix(SCREEN_UV, ref_ofs, smoothstep(0.0, 1.0, VERTEX.z - refraction_view_pos.z)), ROUGHNESS * 8.0).rgb * ref_amount * EXPOSURE;
	ALBEDO *= 1.0 - ref_amount;
	// Force transparency on the material (required for refraction).
	ALPHA = 1.0;
)";

    } else if (m_Transparency != TRANSPARENCY_DISABLED || m_Flags[FLAG_USE_SHADOW_TO_OPACITY] ||
               (m_DistanceFade == DISTANCE_FADE_PIXEL_ALPHA) || m_ProximityFadeEnabled) {
        code += "	ALPHA *= albedo.a * albedo_tex.a;\n";
    }
    if (m_Transparency == TRANSPARENCY_ALPHA_HASH) {
        code += "	ALPHA_HASH_SCALE = alpha_hash_scale;\n";
    } else if (m_Transparency == TRANSPARENCY_ALPHA_SCISSOR) {
        code += "	ALPHA_SCISSOR_THRESHOLD = alpha_scissor_threshold;\n";
    }
    if (m_AlphaAntialiasingMode != ALPHA_ANTIALIASING_OFF &&
        (m_Transparency == TRANSPARENCY_ALPHA_HASH || m_Transparency == TRANSPARENCY_ALPHA_SCISSOR)) {
        code += "	ALPHA_ANTIALIASING_EDGE = alpha_antialiasing_edge;\n";
        code += "	ALPHA_TEXTURE_COORDINATE = UV * vec2(albedo_texture_size);\n";
    }

    if (m_ProximityFadeEnabled) {
        // Invert proximity fade direction if using inverted depth. Otherwise, the material is never visible with
        // proximity fade enabled.
        code += Vformat(R"(
	// Proximity Fade: Enabled
	float proximity_depth_tex = textureLod(depth_texture, SCREEN_UV, 0.0).r;
	vec4 proximity_ndc = OUTPUT_IS_SRGB ? vec4(vec3(SCREEN_UV, proximity_depth_tex) * 2.0 - 1.0, 1.0) : vec4(SCREEN_UV * 2.0 - 1.0, proximity_depth_tex, 1.0);
	vec4 proximity_view_pos = INV_PROJECTION_MATRIX * proximity_ndc;
	proximity_view_pos.xyz /= proximity_view_pos.w;
	ALPHA *= clamp(1.0 - smoothstep(proximity_view_pos.z %s proximity_fade_distance, proximity_view_pos.z, VERTEX.z), 0.0, 1.0);
)",
                        m_DepthTest == DEPTH_TEST_INVERTED ? "-" : "+");
    }

    if (m_DistanceFade != DISTANCE_FADE_DISABLED) {
        // Use the slightly more expensive circular fade (distance to the object) instead of linear
        // (Z distance), so that the fade is always the same regardless of the camera angle.
        if ((m_DistanceFade == DISTANCE_FADE_OBJECT_DITHER || m_DistanceFade == DISTANCE_FADE_PIXEL_DITHER)) {
            code += "\n	{";

            if (m_DistanceFade == DISTANCE_FADE_OBJECT_DITHER) {
                code += R"(
		// Distance Fade: Object Dither
		float fade_distance = length((VIEW_MATRIX * MODEL_MATRIX[3]));
)";
            } else {
                code += R"(
		// Distance Fade: Pixel Dither
		float fade_distance = length(VERTEX);
)";
            }
            code += R"(
		// Use interleaved gradient noise, which is fast but still looks good.
		const vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
		float fade = clamp(smoothstep(distance_fade_min, distance_fade_max, fade_distance), 0.0, 1.0);
		// Use a hard cap to prevent a few stray pixels from remaining when past the fade-out distance.
		if (fade < 0.001 || fade < fract(magic.z * fract(dot(FRAGCOORD.xy, magic.xy)))) {
			discard;
		}
	}
)";
        } else {
            code += R"(
	// Distance Fade: Pixel Alpha
	ALPHA *= clamp(smoothstep(distance_fade_min, distance_fade_max, length(VERTEX)), 0.0, 1.0);
)";
        }
    }

    if (m_Features[FEATURE_RIM]) {
        code += R"(
	// Rim: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec2 rim_tex = triplanar_texture(texture_rim, uv1_power_normal, uv1_triplanar_pos).xy;\n";
        } else {
            code += "	vec2 rim_tex = texture(texture_rim, base_uv).xy;\n";
        }
        code += R"(	RIM = rim * rim_tex.x;
	RIM_TINT = rim_tint * rim_tex.y;
)";
    }

    if (m_Features[FEATURE_CLEARCOAT]) {
        code += R"(
	// Clearcoat: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec2 clearcoat_tex = triplanar_texture(texture_clearcoat, uv1_power_normal, "
                    "uv1_triplanar_pos).xy;\n";
        } else {
            code += "	vec2 clearcoat_tex = texture(texture_clearcoat, base_uv).xy;\n";
        }
        code += R"(	CLEARCOAT = clearcoat * clearcoat_tex.x;
	CLEARCOAT_ROUGHNESS = clearcoat_roughness * clearcoat_tex.y;
)";
    }

    if (m_Features[FEATURE_ANISOTROPY]) {
        code += R"(
	// Anisotropy: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec3 anisotropy_tex = triplanar_texture(texture_flowmap, uv1_power_normal, "
                    "uv1_triplanar_pos).rga;\n";
        } else {
            code += "	vec3 anisotropy_tex = texture(texture_flowmap, base_uv).rga;\n";
        }
        code += R"(	ANISOTROPY = anisotropy_ratio * anisotropy_tex.b;
	ANISOTROPY_FLOW = anisotropy_tex.rg * 2.0 - 1.0;
)";
    }

    if (m_Features[FEATURE_AMBIENT_OCCLUSION]) {
        code += R"(
	// Ambient Occlusion: Enabled
)";
        if (!m_Orm) {
            if (m_Flags[FLAG_AO_ON_UV2]) {
                if (m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
                    code += "	AO = dot(triplanar_texture(texture_ambient_occlusion, uv2_power_normal, "
                            "uv2_triplanar_pos), ao_texture_channel);\n";
                } else {
                    code += "	AO = dot(texture(texture_ambient_occlusion, base_uv2), ao_texture_channel);\n";
                }
            } else {
                if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
                    code += "	AO = dot(triplanar_texture(texture_ambient_occlusion, uv1_power_normal, "
                            "uv1_triplanar_pos), ao_texture_channel);\n";
                } else {
                    code += "	AO = dot(texture(texture_ambient_occlusion, base_uv), ao_texture_channel);\n";
                }
            }
        } else {
            code += "	AO = orm_tex.r;\n";
        }

        code += "	AO_LIGHT_AFFECT = ao_light_affect;\n";
    }

    if (m_Features[FEATURE_SUBSURFACE_SCATTERING]) {
        code += R"(
	// Subsurface Scattering: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	float sss_tex = triplanar_texture(texture_subsurface_scattering, uv1_power_normal, "
                    "uv1_triplanar_pos).r;\n";
        } else {
            code += "	float sss_tex = texture(texture_subsurface_scattering, base_uv).r;\n";
        }
        code += "	SSS_STRENGTH = subsurface_scattering_strength * sss_tex;\n";
    }

    if (m_Features[FEATURE_SUBSURFACE_TRANSMITTANCE]) {
        code += R"(
	// Subsurface Scattering Transmittance: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec4 trans_color_tex = triplanar_texture(texture_subsurface_transmittance, uv1_power_normal, "
                    "uv1_triplanar_pos);\n";
        } else {
            code += "	vec4 trans_color_tex = texture(texture_subsurface_transmittance, base_uv);\n";
        }
        code += "	SSS_TRANSMITTANCE_COLOR = transmittance_color * trans_color_tex;\n";

        code += R"(	SSS_TRANSMITTANCE_DEPTH = transmittance_depth;
	SSS_TRANSMITTANCE_BOOST = transmittance_boost;
)";
    }

    if (m_Features[FEATURE_BACKLIGHT]) {
        code += R"(
	// Backlight: Enabled
)";
        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec3 backlight_tex = triplanar_texture(texture_backlight, uv1_power_normal, "
                    "uv1_triplanar_pos).rgb;\n";
        } else {
            code += "	vec3 backlight_tex = texture(texture_backlight, base_uv).rgb;\n";
        }
        code += "	BACKLIGHT = (backlight.rgb + backlight_tex);\n";
    }

    if (m_Features[FEATURE_DETAIL]) {
        code += R"(
	// Detail: Enabled
)";
        const bool triplanar = (m_Flags[FLAG_UV1_USE_TRIPLANAR] && m_DetailUv == DETAIL_UV_1) ||
                               (m_Flags[FLAG_UV2_USE_TRIPLANAR] && m_DetailUv == DETAIL_UV_2);
        if (triplanar) {
            const std::string tpUv = m_DetailUv == DETAIL_UV_1 ? "uv1" : "uv2";
            code += Vformat(
                R"(	vec4 detail_tex = triplanar_texture(texture_detail_albedo, %s_power_normal, %s_triplanar_pos);
	vec4 detail_norm_tex = triplanar_texture(texture_detail_normal, %s_power_normal, %s_triplanar_pos);
)",
                tpUv, tpUv, tpUv, tpUv);
        } else {
            const std::string detUv = m_DetailUv == DETAIL_UV_1 ? "base_uv" : "base_uv2";
            code += Vformat(R"(	vec4 detail_tex = texture(texture_detail_albedo, %s);
	vec4 detail_norm_tex = texture(texture_detail_normal, %s);
)",
                            detUv, detUv);
        }

        if (m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            code += "	vec4 detail_mask_tex = triplanar_texture(texture_detail_mask, uv1_power_normal, "
                    "uv1_triplanar_pos);\n";
        } else {
            code += "	vec4 detail_mask_tex = texture(texture_detail_mask, base_uv);\n";
        }

        switch (m_DetailBlendMode) {
        case BLEND_MODE_MIX: {
            code += R"(
	// Detail Blend Mode: Mix
	vec3 detail = mix(ALBEDO.rgb, detail_tex.rgb, detail_tex.a);
)";
        } break;
        case BLEND_MODE_ADD: {
            code += R"(
	// Detail Blend Mode: Add
	vec3 detail = mix(ALBEDO.rgb, ALBEDO.rgb + detail_tex.rgb, detail_tex.a);
)";
        } break;
        case BLEND_MODE_SUB: {
            code += R"(
	// Detail Blend Mode: Subtract
	vec3 detail = mix(ALBEDO.rgb, ALBEDO.rgb - detail_tex.rgb, detail_tex.a);
)";
        } break;
        case BLEND_MODE_MUL: {
            code += R"(
	// Detail Blend Mode: Multiply
	vec3 detail = mix(ALBEDO.rgb, ALBEDO.rgb * detail_tex.rgb, detail_tex.a);
)";
        } break;
        case BLEND_MODE_PREMULT_ALPHA: {
            // This is unlikely to ever be used for detail textures, and in order for it to function in the editor,
            // another bit must be used in MaterialKey, but there are only 5 bits left, so I'm going to leave this
            // disabled unless it's actually requested.
            // code += "\tvec3 detail = (1.0-detail_tex.a)*ALBEDO.rgb+detail_tex.rgb;\n";
        } break;
        case BLEND_MODE_MAX:
            break; // Internal value, skip.
        }

        code += R"(	vec3 detail_norm = mix(NORMAL_MAP, detail_norm_tex.rgb, detail_tex.a);
	NORMAL_MAP = mix(NORMAL_MAP, detail_norm, detail_mask_tex.r);
	ALBEDO.rgb = mix(ALBEDO.rgb, detail, detail_mask_tex.r);
)";
    }

    // MODULE_TEXTURE_STREAMING_ENABLED reads rendering/textures/streaming/enabled: texture streaming comes with
    // checkpoint 6, so it stays off as Godot's build without the module.
    bool streamingEnabled = false;
    if (streamingEnabled && m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
        code += R"(
	// Texture streaming feedback for triplanar.
	// Keep in sync with visual shader.
	{
		vec3 pos_ddx = dFdx(uv1_triplanar_pos);
		vec3 pos_ddy = dFdy(uv1_triplanar_pos);
		vec2 uv_ddx;
		vec2 uv_ddy;
		if (uv1_power_normal.x >= uv1_power_normal.y && uv1_power_normal.x >= uv1_power_normal.z) {
			uv_ddx = pos_ddx.zy;
			uv_ddy = pos_ddy.zy;
		} else if (uv1_power_normal.y >= uv1_power_normal.z) {
			uv_ddx = pos_ddx.xz;
			uv_ddy = pos_ddy.xz;
		} else {
			uv_ddx = pos_ddx.xy;
			uv_ddy = pos_ddy.xy;
		}

		float uv_ddx_sq = dot(uv_ddx, uv_ddx);
		float uv_ddy_sq = dot(uv_ddy, uv_ddy);
		const float MAX_ANISOTROPY = 16.0;
		float footprint_sq = max(min(uv_ddx_sq, uv_ddy_sq), max(uv_ddx_sq, uv_ddy_sq) / (MAX_ANISOTROPY * MAX_ANISOTROPY));
		STREAMING_LOD = 0.5 * log2(max(footprint_sq, 1e-30)) + 12.0;
	}
)";
    }

    code += "}\n";

    // We must create the shader outside the shader_map_mutex to avoid potential deadlocks with
    // other tasks in the WorkerThreadPool simultaneously creating materials, which
    // may also hold the shared shader_map_mutex lock.
    Core::Rid newShader = m_Server.ShaderCreateFromCode(code);

    std::lock_guard lock(m_Shared.shaderMapMutex);

    auto found = m_Shared.shaderMap.find(mk);
    ShaderData *v = found != m_Shared.shaderMap.end() ? &found->second : nullptr;
    if (v) [[unlikely]] {
        // We raced and managed to create the same key concurrently, so we'll free the shader we just created,
        // given we know it isn't used, and use the winner.
        m_Server.FreeRid(newShader);
    } else {
        ShaderData shaderData;
        shaderData.shader = newShader;
        // ShaderData will be inserted with a users count of 0, but we
        // increment unconditionally outside this if block, whilst still under lock.
        v = &m_Shared.shaderMap.emplace(mk, shaderData).first->second;
    }

    m_ShaderRid = v->shader;
    v->users++;

    if (GetMaterial().IsValid()) {
        m_Server.materialStorage.MaterialSetShader(GetMaterial(), m_ShaderRid);
    }
}

void BaseMaterial3D::CheckMaterialRid() {
    std::lock_guard lock(m_MaterialRidMutex);
    if (GetMaterial().IsNull()) {
        Core::Rid nextPassRid;
        if (GetNextPass()) {
            nextPassRid = GetNextPass()->GetRid();
        }

        SetMaterial(m_Server.MaterialCreateFromShader(nextPassRid, GetRenderPriority(), m_ShaderRid));

        for (const auto &[key, value] : m_PendingParams) {
            m_Server.materialStorage.MaterialSetParam(GetMaterial(), key, value);
        }

        m_PendingParams.clear();
    }
}

void BaseMaterial3D::FlushChanges(Shared &shared) {
    SelfList<BaseMaterial3D>::List copy;
    {
        std::lock_guard lock(shared.materialMutex);
        while (SelfList<BaseMaterial3D> *e = shared.dirtyMaterials.First()) {
            shared.dirtyMaterials.Remove(e);
            copy.Add(e);
        }
    }

    while (SelfList<BaseMaterial3D> *e = copy.First()) {
        e->Self()->UpdateShader();
        copy.Remove(e);
    }
}

void BaseMaterial3D::QueueShaderChange() {
    if (!IsInitialized()) {
        return;
    }

    std::lock_guard lock(m_Shared.materialMutex);

    if (!m_Element.InList()) {
        m_Shared.dirtyMaterials.Add(&m_Element);
    }
}

void BaseMaterial3D::MaterialSetParam(const std::string &name, const ShaderValue &value) {
    if (GetMaterial().IsValid()) {
        m_Server.materialStorage.MaterialSetParam(GetMaterial(), name, value);
    } else {
        m_PendingParams[name] = value;
    }
}

void BaseMaterial3D::SetAlbedo(const Color &albedo) {
    m_Albedo = albedo;
    MaterialSetParam(m_Shared.shaderNames.albedo, albedo);
}

Color BaseMaterial3D::GetAlbedo() const { return m_Albedo; }

void BaseMaterial3D::SetSpecular(float specular) {
    m_Specular = specular;
    MaterialSetParam(m_Shared.shaderNames.specular, specular);
}

float BaseMaterial3D::GetSpecular() const { return m_Specular; }

void BaseMaterial3D::SetRoughness(float roughness) {
    m_Roughness = roughness;
    MaterialSetParam(m_Shared.shaderNames.roughness, roughness);
}

float BaseMaterial3D::GetRoughness() const { return m_Roughness; }

void BaseMaterial3D::SetMetallic(float metallic) {
    m_Metallic = metallic;
    MaterialSetParam(m_Shared.shaderNames.metallic, metallic);
}

float BaseMaterial3D::GetMetallic() const { return m_Metallic; }

void BaseMaterial3D::SetEmission(const Color &emission) {
    m_Emission = emission;
    MaterialSetParam(m_Shared.shaderNames.emission, emission);
}

Color BaseMaterial3D::GetEmission() const { return m_Emission; }

void BaseMaterial3D::SetEmissionEnergyMultiplier(float emissionEnergyMultiplier) {
    m_EmissionEnergyMultiplier = emissionEnergyMultiplier;

    if (m_Server.usePhysicalLightUnits) {
        MaterialSetParam(m_Shared.shaderNames.emissionEnergy, emissionEnergyMultiplier * m_EmissionIntensity);
    } else {
        MaterialSetParam(m_Shared.shaderNames.emissionEnergy, emissionEnergyMultiplier);
    }
}

float BaseMaterial3D::GetEmissionEnergyMultiplier() const { return m_EmissionEnergyMultiplier; }

void BaseMaterial3D::SetEmissionIntensity(float emissionIntensity) {
    RUNIC_ERR_FAIL_COND_MSG(!m_Server.usePhysicalLightUnits,
                            "Cannot set material emission intensity when Physical Light Units disabled.");
    m_EmissionIntensity = emissionIntensity;
    MaterialSetParam(m_Shared.shaderNames.emissionEnergy, m_EmissionEnergyMultiplier * m_EmissionIntensity);
}

float BaseMaterial3D::GetEmissionIntensity() const { return m_EmissionIntensity; }

void BaseMaterial3D::SetNormalScale(float normalScale) {
    m_NormalScale = normalScale;
    MaterialSetParam(m_Shared.shaderNames.normalScale, normalScale);
}

float BaseMaterial3D::GetNormalScale() const { return m_NormalScale; }

void BaseMaterial3D::SetRim(float rim) {
    m_Rim = rim;
    MaterialSetParam(m_Shared.shaderNames.rim, rim);
}

float BaseMaterial3D::GetRim() const { return m_Rim; }

void BaseMaterial3D::SetRimTint(float rimTint) {
    m_RimTint = rimTint;
    MaterialSetParam(m_Shared.shaderNames.rimTint, rimTint);
}

float BaseMaterial3D::GetRimTint() const { return m_RimTint; }

void BaseMaterial3D::SetAoLightAffect(float aoLightAffect) {
    m_AoLightAffect = aoLightAffect;
    MaterialSetParam(m_Shared.shaderNames.aoLightAffect, aoLightAffect);
}

float BaseMaterial3D::GetAoLightAffect() const { return m_AoLightAffect; }

void BaseMaterial3D::SetClearcoat(float clearcoat) {
    m_Clearcoat = clearcoat;
    MaterialSetParam(m_Shared.shaderNames.clearcoat, clearcoat);
}

float BaseMaterial3D::GetClearcoat() const { return m_Clearcoat; }

void BaseMaterial3D::SetClearcoatRoughness(float clearcoatRoughness) {
    m_ClearcoatRoughness = clearcoatRoughness;
    MaterialSetParam(m_Shared.shaderNames.clearcoatRoughness, clearcoatRoughness);
}

float BaseMaterial3D::GetClearcoatRoughness() const { return m_ClearcoatRoughness; }

void BaseMaterial3D::SetAnisotropy(float anisotropy) {
    m_Anisotropy = anisotropy;
    MaterialSetParam(m_Shared.shaderNames.anisotropy, anisotropy);
}

float BaseMaterial3D::GetAnisotropy() const { return m_Anisotropy; }

void BaseMaterial3D::SetHeightmapScale(float heightmapScale) {
    m_HeightmapScale = heightmapScale;
    MaterialSetParam(m_Shared.shaderNames.heightmapScale, heightmapScale);
}

float BaseMaterial3D::GetHeightmapScale() const { return m_HeightmapScale; }

void BaseMaterial3D::SetSubsurfaceScatteringStrength(float subsurfaceScatteringStrength) {
    m_SubsurfaceScatteringStrength = subsurfaceScatteringStrength;
    MaterialSetParam(m_Shared.shaderNames.subsurfaceScatteringStrength, m_SubsurfaceScatteringStrength);
}

float BaseMaterial3D::GetSubsurfaceScatteringStrength() const { return m_SubsurfaceScatteringStrength; }

void BaseMaterial3D::SetTransmittanceColor(const Color &color) {
    m_TransmittanceColor = color;
    MaterialSetParam(m_Shared.shaderNames.transmittanceColor, color);
}

Color BaseMaterial3D::GetTransmittanceColor() const { return m_TransmittanceColor; }

void BaseMaterial3D::SetTransmittanceDepth(float depth) {
    m_TransmittanceDepth = depth;
    MaterialSetParam(m_Shared.shaderNames.transmittanceDepth, depth);
}

float BaseMaterial3D::GetTransmittanceDepth() const { return m_TransmittanceDepth; }

void BaseMaterial3D::SetTransmittanceBoost(float boost) {
    m_TransmittanceBoost = boost;
    MaterialSetParam(m_Shared.shaderNames.transmittanceBoost, boost);
}

float BaseMaterial3D::GetTransmittanceBoost() const { return m_TransmittanceBoost; }

void BaseMaterial3D::SetBacklight(const Color &backlight) {
    m_Backlight = backlight;
    MaterialSetParam(m_Shared.shaderNames.backlight, m_Backlight);
}

Color BaseMaterial3D::GetBacklight() const { return m_Backlight; }

void BaseMaterial3D::SetRefraction(float refraction) {
    m_Refraction = refraction;
    MaterialSetParam(m_Shared.shaderNames.refraction, m_Refraction);
}

float BaseMaterial3D::GetRefraction() const { return m_Refraction; }

void BaseMaterial3D::SetDetailUv(DetailUV detailUv) {
    if (m_DetailUv == detailUv) {
        return;
    }

    m_DetailUv = detailUv;
    QueueShaderChange();
}

BaseMaterial3D::DetailUV BaseMaterial3D::GetDetailUv() const { return m_DetailUv; }

void BaseMaterial3D::SetBlendMode(BlendMode mode) {
    if (m_BlendMode == mode) {
        return;
    }

    m_BlendMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::BlendMode BaseMaterial3D::GetBlendMode() const { return m_BlendMode; }

void BaseMaterial3D::SetDetailBlendMode(BlendMode mode) {
    m_DetailBlendMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::BlendMode BaseMaterial3D::GetDetailBlendMode() const { return m_DetailBlendMode; }

void BaseMaterial3D::SetTransparency(Transparency transparency) {
    if (m_Transparency == transparency) {
        return;
    }

    m_Transparency = transparency;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::Transparency BaseMaterial3D::GetTransparency() const { return m_Transparency; }

void BaseMaterial3D::SetAlphaAntialiasing(AlphaAntiAliasing alphaAa) {
    if (m_AlphaAntialiasingMode == alphaAa) {
        return;
    }

    m_AlphaAntialiasingMode = alphaAa;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::AlphaAntiAliasing BaseMaterial3D::GetAlphaAntialiasing() const { return m_AlphaAntialiasingMode; }

void BaseMaterial3D::SetShadingMode(ShadingMode shadingMode) {
    if (m_ShadingMode == shadingMode) {
        return;
    }

    m_ShadingMode = shadingMode;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::ShadingMode BaseMaterial3D::GetShadingMode() const { return m_ShadingMode; }

void BaseMaterial3D::SetDepthDrawMode(DepthDrawMode mode) {
    if (m_DepthDrawMode == mode) {
        return;
    }

    m_DepthDrawMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::DepthDrawMode BaseMaterial3D::GetDepthDrawMode() const { return m_DepthDrawMode; }

void BaseMaterial3D::SetDepthTest(DepthTest func) {
    if (m_DepthTest == func) {
        return;
    }

    m_DepthTest = func;
    QueueShaderChange();
}

BaseMaterial3D::DepthTest BaseMaterial3D::GetDepthTest() const { return m_DepthTest; }

void BaseMaterial3D::SetCullMode(CullMode mode) {
    if (m_CullMode == mode) {
        return;
    }

    m_CullMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::CullMode BaseMaterial3D::GetCullMode() const { return m_CullMode; }

void BaseMaterial3D::SetDiffuseMode(DiffuseMode mode) {
    if (m_DiffuseMode == mode) {
        return;
    }

    m_DiffuseMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::DiffuseMode BaseMaterial3D::GetDiffuseMode() const { return m_DiffuseMode; }

void BaseMaterial3D::SetSpecularMode(SpecularMode mode) {
    if (m_SpecularMode == mode) {
        return;
    }

    m_SpecularMode = mode;
    QueueShaderChange();
}

BaseMaterial3D::SpecularMode BaseMaterial3D::GetSpecularMode() const { return m_SpecularMode; }

void BaseMaterial3D::SetFlag(Flags flag, bool enabled) {
    RUNIC_ERR_FAIL_INDEX(flag, FLAG_MAX);

    if (m_Flags[flag] == enabled) {
        return;
    }

    m_Flags[flag] = enabled;

    if (flag == FLAG_USE_SHADOW_TO_OPACITY || flag == FLAG_USE_TEXTURE_REPEAT || flag == FLAG_SUBSURFACE_MODE_SKIN ||
        flag == FLAG_USE_POINT_SIZE || flag == FLAG_UV1_USE_TRIPLANAR || flag == FLAG_UV2_USE_TRIPLANAR ||
        flag == FLAG_USE_Z_CLIP_SCALE || flag == FLAG_USE_FOV_OVERRIDE || flag == FLAG_DISABLE_DEPTH_TEST) {
        NotifyPropertyListChanged();
    }

    if (flag == FLAG_PARTICLE_TRAILS_MODE) {
        // Resource::update_configuration_warning: the editor's hook (slice 18), named in place.
    }

    QueueShaderChange();
}

bool BaseMaterial3D::GetFlag(Flags flag) const {
    RUNIC_ERR_FAIL_INDEX_V(flag, FLAG_MAX, false);
    return m_Flags[flag];
}

void BaseMaterial3D::SetFeature(Feature feature, bool enabled) {
    RUNIC_ERR_FAIL_INDEX(feature, FEATURE_MAX);
    if (m_Features[feature] == enabled) {
        return;
    }

    m_Features[feature] = enabled;
    QueueShaderChange();
}

bool BaseMaterial3D::GetFeature(Feature feature) const {
    RUNIC_ERR_FAIL_INDEX_V(feature, FEATURE_MAX, false);
    return m_Features[feature];
}

void BaseMaterial3D::SetTexture(TextureParam param, Core::Rid texture) {
    RUNIC_ERR_FAIL_INDEX(param, TEXTURE_MAX);

    m_Textures[param] = texture;
    ShaderValue rid = texture.IsValid() ? ShaderValue(texture) : ShaderValue();
    MaterialSetParam(m_Shared.shaderNames.textureNames[param], rid);

    if (texture.IsValid() && param == TEXTURE_ALBEDO) {
        // Texture2D's get_width and get_height: the texture storage's size of the texture.
        MaterialSetParam(m_Shared.shaderNames.albedoTextureSize, m_Server.textureStorage.Texture2dGetSize(texture));
    }

    NotifyPropertyListChanged();
    QueueShaderChange();
}

Core::Rid BaseMaterial3D::GetTexture(TextureParam param) const {
    RUNIC_ERR_FAIL_INDEX_V(param, TEXTURE_MAX, Core::Rid());
    return m_Textures[param];
}

Core::Rid BaseMaterial3D::GetTextureByName(const std::string &name) const {
    for (int i = 0; i < (int)BaseMaterial3D::TEXTURE_MAX; i++) {
        TextureParam param = TextureParam(i);
        if (name == m_Shared.shaderNames.textureNames[param]) {
            return m_Textures[param];
        }
    }
    return Core::Rid();
}

void BaseMaterial3D::SetTextureFilter(TextureFilter filter) {
    m_TextureFilter = filter;
    QueueShaderChange();
}

BaseMaterial3D::TextureFilter BaseMaterial3D::GetTextureFilter() const { return m_TextureFilter; }

void BaseMaterial3D::ValidateProperty(PropertyInfo &property) const {
    if (property.name == "emission_intensity" && !m_Server.usePhysicalLightUnits) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    // DISABLE_DEPRECATED is off (Godot's default).
    if (m_BillboardMode == BILLBOARD_PARTICLES) {
        if (property.name == "particles_anim_enabled") {
            property.hint = PROPERTY_HINT_NONE;
            property.usage = PROPERTY_USAGE_NONE;
        } else if (property.name.starts_with("particles_anim_")) {
            property.usage = PROPERTY_USAGE_DEFAULT;
        }
    }

    if (m_Server.editorHint) {
        if (property.name == "billboard_keep_scale" && m_BillboardMode == BILLBOARD_DISABLED) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "grow_amount" && !m_GrowEnabled) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "point_size" && !m_Flags[FLAG_USE_POINT_SIZE]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "proximity_fade_distance" && !m_ProximityFadeEnabled) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "msdf_pixel_range" && !m_Flags[FLAG_ALBEDO_TEXTURE_MSDF]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "msdf_outline_size" && !m_Flags[FLAG_ALBEDO_TEXTURE_MSDF]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if ((property.name == "distance_fade_max_distance" || property.name == "distance_fade_min_distance") &&
            m_DistanceFade == DISTANCE_FADE_DISABLED) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if ((property.name == "uv1_triplanar_sharpness" || property.name == "uv1_world_triplanar") &&
            !m_Flags[FLAG_UV1_USE_TRIPLANAR]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if ((property.name == "uv2_triplanar_sharpness" || property.name == "uv2_world_triplanar") &&
            !m_Flags[FLAG_UV2_USE_TRIPLANAR]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "z_clip_scale" && !m_Flags[FLAG_USE_Z_CLIP_SCALE]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "fov_override" && !m_Flags[FLAG_USE_FOV_OVERRIDE]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }
    }

    // you can only enable anti-aliasing (in materials) on alpha scissor and alpha hash
    const bool canSelectAa =
        (m_Transparency == TRANSPARENCY_ALPHA_SCISSOR || m_Transparency == TRANSPARENCY_ALPHA_HASH);
    // alpha anti aliasiasing is only enabled when you can select aa
    const bool alphaAaEnabled = (m_AlphaAntialiasingMode != ALPHA_ANTIALIASING_OFF) && canSelectAa;

    // alpha scissor slider isn't needed when alpha antialiasing is enabled
    if (property.name == "alpha_scissor_threshold" && m_Transparency != TRANSPARENCY_ALPHA_SCISSOR) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    // alpha hash scale slider is only needed if transparency is alpha hash
    if (property.name == "alpha_hash_scale" && m_Transparency != TRANSPARENCY_ALPHA_HASH) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    if (property.name == "alpha_antialiasing_mode" && !canSelectAa) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    // we can't choose an antialiasing mode if alpha isn't possible
    if (property.name == "alpha_antialiasing_edge" && !alphaAaEnabled) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    if (property.name == "blend_mode" && alphaAaEnabled) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    if ((property.name == "heightmap_min_layers" || property.name == "heightmap_max_layers") && !m_DeepParallax) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    if (m_Server.editorHint) {
        if (property.name == "depth_test" && m_Flags[FLAG_DISABLE_DEPTH_TEST]) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "stencil_reference" && m_StencilMode == STENCIL_MODE_DISABLED) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if ((property.name == "stencil_flags" || property.name == "stencil_compare") &&
            m_StencilMode != STENCIL_MODE_CUSTOM) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "stencil_color" && m_StencilMode != STENCIL_MODE_OUTLINE &&
            m_StencilMode != STENCIL_MODE_XRAY) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }

        if (property.name == "stencil_outline_thickness" && m_StencilMode != STENCIL_MODE_OUTLINE) {
            property.usage = PROPERTY_USAGE_NO_EDITOR;
        }
    }

    if (m_Flags[FLAG_SUBSURFACE_MODE_SKIN] && (property.name == "subsurf_scatter_transmittance_color" ||
                                               property.name == "subsurf_scatter_transmittance_texture")) {
        property.usage = PROPERTY_USAGE_NONE;
    }

    if (m_Orm) {
        if (property.name == "shading_mode") {
            // Vertex not supported in ORM mode, since no individual roughness.
            property.hintString = "Unshaded,Per-Pixel";
        }
        if (property.name.starts_with("roughness") || property.name.starts_with("metallic") ||
            property.name.starts_with("ao_texture")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

    } else {
        if (property.name == "orm_texture") {
            property.usage = PROPERTY_USAGE_NONE;
        }
    }

    if (m_ShadingMode != SHADING_MODE_PER_PIXEL) {
        if (m_ShadingMode != SHADING_MODE_PER_VERTEX) {
            // these may still work per vertex
            if (property.name.starts_with("ao")) {
                property.usage = PROPERTY_USAGE_NONE;
            }
            if (property.name.starts_with("emission")) {
                property.usage = PROPERTY_USAGE_NONE;
            }

            if (property.name.starts_with("metallic")) {
                property.usage = PROPERTY_USAGE_NONE;
            }
            if (property.name.starts_with("rim")) {
                property.usage = PROPERTY_USAGE_NONE;
            }

            if (property.name.starts_with("roughness")) {
                property.usage = PROPERTY_USAGE_NONE;
            }

            if (property.name.starts_with("subsurf_scatter")) {
                property.usage = PROPERTY_USAGE_NONE;
            }
        }

        // these definitely only need per pixel
        if (property.name.starts_with("anisotropy")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

        if (property.name.starts_with("clearcoat")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

        if (property.name.starts_with("normal")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

        if (property.name.starts_with("bent_normal")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

        if (property.name.starts_with("backlight")) {
            property.usage = PROPERTY_USAGE_NONE;
        }

        if (property.name.starts_with("transmittance")) {
            property.usage = PROPERTY_USAGE_NONE;
        }
    }
}

void BaseMaterial3D::SetPointSize(float pointSize) {
    m_PointSize = pointSize;
    MaterialSetParam(m_Shared.shaderNames.pointSize, pointSize);
}

float BaseMaterial3D::GetPointSize() const { return m_PointSize; }

void BaseMaterial3D::SetUv1Scale(const Math::Vec3 &scale) {
    m_Uv1Scale = scale;
    MaterialSetParam(m_Shared.shaderNames.uv1Scale, scale);
}

Math::Vec3 BaseMaterial3D::GetUv1Scale() const { return m_Uv1Scale; }

void BaseMaterial3D::SetUv1Offset(const Math::Vec3 &offset) {
    m_Uv1Offset = offset;
    MaterialSetParam(m_Shared.shaderNames.uv1Offset, offset);
}

Math::Vec3 BaseMaterial3D::GetUv1Offset() const { return m_Uv1Offset; }

void BaseMaterial3D::SetUv1TriplanarBlendSharpness(float sharpness) {
    // Negative values or values higher than 150 can result in NaNs, leading to broken rendering.
    m_Uv1TriplanarSharpness = std::clamp(sharpness, kTriplanarSharpnessMin, kTriplanarSharpnessMax);
    MaterialSetParam(m_Shared.shaderNames.uv1BlendSharpness, m_Uv1TriplanarSharpness);
}

float BaseMaterial3D::GetUv1TriplanarBlendSharpness() const { return m_Uv1TriplanarSharpness; }

void BaseMaterial3D::SetUv2Scale(const Math::Vec3 &scale) {
    m_Uv2Scale = scale;
    MaterialSetParam(m_Shared.shaderNames.uv2Scale, scale);
}

Math::Vec3 BaseMaterial3D::GetUv2Scale() const { return m_Uv2Scale; }

void BaseMaterial3D::SetUv2Offset(const Math::Vec3 &offset) {
    m_Uv2Offset = offset;
    MaterialSetParam(m_Shared.shaderNames.uv2Offset, offset);
}

Math::Vec3 BaseMaterial3D::GetUv2Offset() const { return m_Uv2Offset; }

void BaseMaterial3D::SetUv2TriplanarBlendSharpness(float sharpness) {
    // Negative values or values higher than 150 can result in NaNs, leading to broken rendering.
    m_Uv2TriplanarSharpness = std::clamp(sharpness, kTriplanarSharpnessMin, kTriplanarSharpnessMax);
    MaterialSetParam(m_Shared.shaderNames.uv2BlendSharpness, m_Uv2TriplanarSharpness);
}

float BaseMaterial3D::GetUv2TriplanarBlendSharpness() const { return m_Uv2TriplanarSharpness; }

void BaseMaterial3D::SetBillboardMode(BillboardMode mode) {
    m_BillboardMode = mode;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::BillboardMode BaseMaterial3D::GetBillboardMode() const { return m_BillboardMode; }

void BaseMaterial3D::SetParticlesAnimHFrames(int frames) {
    m_ParticlesAnimHFrames = frames;
    MaterialSetParam(m_Shared.shaderNames.particlesAnimHFrames, frames);
}

int BaseMaterial3D::GetParticlesAnimHFrames() const { return m_ParticlesAnimHFrames; }

void BaseMaterial3D::SetParticlesAnimVFrames(int frames) {
    m_ParticlesAnimVFrames = frames;
    MaterialSetParam(m_Shared.shaderNames.particlesAnimVFrames, frames);
}

int BaseMaterial3D::GetParticlesAnimVFrames() const { return m_ParticlesAnimVFrames; }

void BaseMaterial3D::SetParticlesAnimLoop(bool loop) {
    m_ParticlesAnimLoop = loop;
    MaterialSetParam(m_Shared.shaderNames.particlesAnimLoop, m_ParticlesAnimLoop);
}

bool BaseMaterial3D::GetParticlesAnimLoop() const { return m_ParticlesAnimLoop; }

void BaseMaterial3D::SetHeightmapDeepParallax(bool enable) {
    m_DeepParallax = enable;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

bool BaseMaterial3D::IsHeightmapDeepParallaxEnabled() const { return m_DeepParallax; }

void BaseMaterial3D::SetHeightmapDeepParallaxMinLayers(int layer) {
    m_DeepParallaxMinLayers = layer;
    MaterialSetParam(m_Shared.shaderNames.heightmapMinLayers, layer);
}

int BaseMaterial3D::GetHeightmapDeepParallaxMinLayers() const { return m_DeepParallaxMinLayers; }

void BaseMaterial3D::SetHeightmapDeepParallaxMaxLayers(int layer) {
    m_DeepParallaxMaxLayers = layer;
    MaterialSetParam(m_Shared.shaderNames.heightmapMaxLayers, layer);
}

int BaseMaterial3D::GetHeightmapDeepParallaxMaxLayers() const { return m_DeepParallaxMaxLayers; }

void BaseMaterial3D::SetHeightmapDeepParallaxFlipTangent(bool flip) {
    m_HeightmapParallaxFlipTangent = flip;
    MaterialSetParam(m_Shared.shaderNames.heightmapFlip,
                     Math::Vec2(m_HeightmapParallaxFlipTangent ? -1 : 1, m_HeightmapParallaxFlipBinormal ? -1 : 1));
}

bool BaseMaterial3D::GetHeightmapDeepParallaxFlipTangent() const { return m_HeightmapParallaxFlipTangent; }

void BaseMaterial3D::SetHeightmapDeepParallaxFlipBinormal(bool flip) {
    m_HeightmapParallaxFlipBinormal = flip;
    MaterialSetParam(m_Shared.shaderNames.heightmapFlip,
                     Math::Vec2(m_HeightmapParallaxFlipTangent ? -1 : 1, m_HeightmapParallaxFlipBinormal ? -1 : 1));
}

bool BaseMaterial3D::GetHeightmapDeepParallaxFlipBinormal() const { return m_HeightmapParallaxFlipBinormal; }

void BaseMaterial3D::SetGrowEnabled(bool enable) {
    m_GrowEnabled = enable;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

bool BaseMaterial3D::IsGrowEnabled() const { return m_GrowEnabled; }

void BaseMaterial3D::SetAlphaScissorThreshold(float threshold) {
    m_AlphaScissorThreshold = threshold;
    MaterialSetParam(m_Shared.shaderNames.alphaScissorThreshold, threshold);
}

float BaseMaterial3D::GetAlphaScissorThreshold() const { return m_AlphaScissorThreshold; }

void BaseMaterial3D::SetAlphaHashScale(float scale) {
    m_AlphaHashScale = scale;
    MaterialSetParam(m_Shared.shaderNames.alphaHashScale, scale);
}

float BaseMaterial3D::GetAlphaHashScale() const { return m_AlphaHashScale; }

void BaseMaterial3D::SetAlphaAntialiasingEdge(float edge) {
    m_AlphaAntialiasingEdge = edge;
    MaterialSetParam(m_Shared.shaderNames.alphaAntialiasingEdge, edge);
}

float BaseMaterial3D::GetAlphaAntialiasingEdge() const { return m_AlphaAntialiasingEdge; }

void BaseMaterial3D::SetGrow(float grow) {
    m_Grow = grow;
    MaterialSetParam(m_Shared.shaderNames.grow, grow);
}

float BaseMaterial3D::GetGrow() const { return m_Grow; }

void BaseMaterial3D::SetMetallicTextureChannel(TextureChannel channel) {
    RUNIC_ERR_FAIL_INDEX(channel, TEXTURE_CHANNEL_MAX);
    m_MetallicTextureChannel = channel;
    MaterialSetParam(m_Shared.shaderNames.metallicTextureChannel, GetTextureMask(channel));
}

BaseMaterial3D::TextureChannel BaseMaterial3D::GetMetallicTextureChannel() const { return m_MetallicTextureChannel; }

void BaseMaterial3D::SetRoughnessTextureChannel(TextureChannel channel) {
    RUNIC_ERR_FAIL_INDEX(channel, TEXTURE_CHANNEL_MAX);
    m_RoughnessTextureChannel = channel;
    QueueShaderChange();
}

BaseMaterial3D::TextureChannel BaseMaterial3D::GetRoughnessTextureChannel() const { return m_RoughnessTextureChannel; }

void BaseMaterial3D::SetAoTextureChannel(TextureChannel channel) {
    RUNIC_ERR_FAIL_INDEX(channel, TEXTURE_CHANNEL_MAX);
    m_AoTextureChannel = channel;
    MaterialSetParam(m_Shared.shaderNames.aoTextureChannel, GetTextureMask(channel));
}

BaseMaterial3D::TextureChannel BaseMaterial3D::GetAoTextureChannel() const { return m_AoTextureChannel; }

void BaseMaterial3D::SetRefractionTextureChannel(TextureChannel channel) {
    RUNIC_ERR_FAIL_INDEX(channel, TEXTURE_CHANNEL_MAX);
    m_RefractionTextureChannel = channel;
    MaterialSetParam(m_Shared.shaderNames.refractionTextureChannel, GetTextureMask(channel));
}

BaseMaterial3D::TextureChannel BaseMaterial3D::GetRefractionTextureChannel() const {
    return m_RefractionTextureChannel;
}

void BaseMaterial3D::SetZClipScale(float zClipScale) {
    m_ZClipScale = zClipScale;
    MaterialSetParam(m_Shared.shaderNames.zClipScale, zClipScale);
}

float BaseMaterial3D::GetZClipScale() const { return m_ZClipScale; }

void BaseMaterial3D::SetFovOverride(float fovOverride) {
    m_FovOverride = fovOverride;
    MaterialSetParam(m_Shared.shaderNames.fovOverride, fovOverride);
}

float BaseMaterial3D::GetFovOverride() const { return m_FovOverride; }

std::shared_ptr<Material> BaseMaterial3D::GetMaterialFor2d(Shared &shared, bool shaded, Transparency transparency,
                                                           bool doubleSided, bool billboard, bool billboardY, bool msdf,
                                                           bool noDepth, bool fixedSize, TextureFilter filter,
                                                           AlphaAntiAliasing alphaAntialiasingMode, bool textureRepeat,
                                                           Core::Rid *outShaderRid) {
    std::uint64_t key = 0;
    key |= ((std::int8_t)shaded & 0x01) << 0;
    key |= ((std::int8_t)transparency & 0x07) << 1; // Bits 1-3.
    key |= ((std::int8_t)doubleSided & 0x01) << 4;
    key |= ((std::int8_t)billboard & 0x01) << 5;
    key |= ((std::int8_t)billboardY & 0x01) << 6;
    key |= ((std::int8_t)msdf & 0x01) << 7;
    key |= ((std::int8_t)noDepth & 0x01) << 8;
    key |= ((std::int8_t)fixedSize & 0x01) << 9;
    key |= ((std::int8_t)filter & 0x07) << 10;                // Bits 10-12.
    key |= ((std::int8_t)alphaAntialiasingMode & 0x07) << 13; // Bits 13-15.
    key |= ((std::int8_t)textureRepeat & 0x01) << 16;

    if (shared.materialsFor2d.contains(key)) {
        if (outShaderRid) {
            *outShaderRid = shared.materialsFor2d[key]->GetShaderRid();
        }
        return shared.materialsFor2d[key];
    }

    std::shared_ptr<StandardMaterial3D> material = std::make_shared<StandardMaterial3D>(shared);

    material->SetShadingMode(shaded ? SHADING_MODE_PER_PIXEL : SHADING_MODE_UNSHADED);
    material->SetTransparency(transparency);
    material->SetCullMode(doubleSided ? CULL_DISABLED : CULL_BACK);
    material->SetFlag(FLAG_SRGB_VERTEX_COLOR, true);
    material->SetFlag(FLAG_ALBEDO_FROM_VERTEX_COLOR, true);
    material->SetFlag(FLAG_ALBEDO_TEXTURE_MSDF, msdf);
    material->SetFlag(FLAG_DISABLE_DEPTH_TEST, noDepth);
    material->SetFlag(FLAG_FIXED_SIZE, fixedSize);
    material->SetFlag(FLAG_USE_TEXTURE_REPEAT, textureRepeat);
    material->SetAlphaAntialiasing(alphaAntialiasingMode);
    material->SetTextureFilter(filter);
    if (billboard || billboardY) {
        material->SetFlag(FLAG_BILLBOARD_KEEP_SCALE, true);
        material->SetBillboardMode(billboardY ? BILLBOARD_FIXED_Y : BILLBOARD_ENABLED);
    }

    shared.materialsFor2d[key] = material;

    if (outShaderRid) {
        *outShaderRid = shared.materialsFor2d[key]->GetShaderRid();
    }

    return shared.materialsFor2d[key];
}

void BaseMaterial3D::SetOnTopOfAlpha() {
    SetTransparency(TRANSPARENCY_DISABLED);
    SetRenderPriority(RENDER_PRIORITY_MAX);
    SetFlag(FLAG_DISABLE_DEPTH_TEST, true);
}

void BaseMaterial3D::SetProximityFadeEnabled(bool enable) {
    m_ProximityFadeEnabled = enable;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

bool BaseMaterial3D::IsProximityFadeEnabled() const { return m_ProximityFadeEnabled; }

void BaseMaterial3D::SetProximityFadeDistance(float distance) {
    m_ProximityFadeDistance = std::max(distance, kProximityFadeDistanceMin);
    MaterialSetParam(m_Shared.shaderNames.proximityFadeDistance, m_ProximityFadeDistance);
}

float BaseMaterial3D::GetProximityFadeDistance() const { return m_ProximityFadeDistance; }

void BaseMaterial3D::SetMsdfPixelRange(float range) {
    m_MsdfPixelRange = range;
    MaterialSetParam(m_Shared.shaderNames.msdfPixelRange, range);
}

float BaseMaterial3D::GetMsdfPixelRange() const { return m_MsdfPixelRange; }

void BaseMaterial3D::SetMsdfOutlineSize(float size) {
    m_MsdfOutlineSize = size;
    MaterialSetParam(m_Shared.shaderNames.msdfOutlineSize, size);
}

float BaseMaterial3D::GetMsdfOutlineSize() const { return m_MsdfOutlineSize; }

void BaseMaterial3D::SetDistanceFade(DistanceFadeMode mode) {
    m_DistanceFade = mode;
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::DistanceFadeMode BaseMaterial3D::GetDistanceFade() const { return m_DistanceFade; }

void BaseMaterial3D::SetDistanceFadeMaxDistance(float distance) {
    m_DistanceFadeMaxDistance = distance;
    MaterialSetParam(m_Shared.shaderNames.distanceFadeMax, m_DistanceFadeMaxDistance);
}

float BaseMaterial3D::GetDistanceFadeMaxDistance() const { return m_DistanceFadeMaxDistance; }

void BaseMaterial3D::SetDistanceFadeMinDistance(float distance) {
    m_DistanceFadeMinDistance = distance;
    MaterialSetParam(m_Shared.shaderNames.distanceFadeMin, m_DistanceFadeMinDistance);
}

float BaseMaterial3D::GetDistanceFadeMinDistance() const { return m_DistanceFadeMinDistance; }

void BaseMaterial3D::SetEmissionOperator(EmissionOperator op) {
    if (m_EmissionOp == op) {
        return;
    }
    m_EmissionOp = op;
    QueueShaderChange();
}

BaseMaterial3D::EmissionOperator BaseMaterial3D::GetEmissionOperator() const { return m_EmissionOp; }

Core::Rid BaseMaterial3D::GetRid() const {
    const_cast<BaseMaterial3D *>(this)->UpdateShader();
    const_cast<BaseMaterial3D *>(this)->CheckMaterialRid();
    return GetMaterial();
}

void BaseMaterial3D::PrepareStencilEffect() {
    const std::shared_ptr<Material> currentNextPass = GetNextPass();

    if (m_StencilMode == STENCIL_MODE_DISABLED || m_StencilMode == STENCIL_MODE_CUSTOM) {
        if (currentNextPass && currentNextPass->IsStencilOwned()) {
            SetNextPass(currentNextPass->GetNextPass());
        }
        return;
    }

    std::shared_ptr<BaseMaterial3D> stencilNextPass;

    if (!currentNextPass || !currentNextPass->IsStencilOwned()) {
        stencilNextPass = std::make_shared<StandardMaterial3D>(m_Shared);
        stencilNextPass->SetStencilOwned(true);
        stencilNextPass->SetNextPass(currentNextPass);
        SetNextPass(stencilNextPass);
    } else {
        stencilNextPass = std::dynamic_pointer_cast<BaseMaterial3D>(currentNextPass);
    }

    switch (m_StencilMode) {
    case STENCIL_MODE_DISABLED:
        break;
    case STENCIL_MODE_OUTLINE:
        SetStencilFlags(STENCIL_FLAG_WRITE);
        SetStencilCompare(STENCIL_COMPARE_ALWAYS);
        stencilNextPass->SetRenderPriority(GetRenderPriority() + 1);
        stencilNextPass->SetShadingMode(SHADING_MODE_UNSHADED);
        stencilNextPass->SetTransparency(TRANSPARENCY_ALPHA);
        stencilNextPass->SetFlag(FLAG_DISABLE_DEPTH_TEST, false);
        stencilNextPass->SetGrowEnabled(true);
        stencilNextPass->SetGrow(m_StencilEffectOutlineThickness);
        stencilNextPass->SetAlbedo(m_StencilEffectColor);
        stencilNextPass->SetStencilMode(STENCIL_MODE_CUSTOM);
        stencilNextPass->SetStencilFlags(STENCIL_FLAG_READ);
        stencilNextPass->SetStencilCompare(STENCIL_COMPARE_NOT_EQUAL);
        stencilNextPass->SetStencilReference(m_StencilReference);
        break;
    case STENCIL_MODE_XRAY:
        SetStencilFlags(STENCIL_FLAG_WRITE);
        SetStencilCompare(STENCIL_COMPARE_ALWAYS);
        stencilNextPass->SetRenderPriority(GetRenderPriority() + 1);
        stencilNextPass->SetShadingMode(SHADING_MODE_UNSHADED);
        stencilNextPass->SetTransparency(TRANSPARENCY_ALPHA);
        stencilNextPass->SetFlag(FLAG_DISABLE_DEPTH_TEST, true);
        stencilNextPass->SetGrowEnabled(false);
        stencilNextPass->SetGrow(0);
        stencilNextPass->SetAlbedo(m_StencilEffectColor);
        stencilNextPass->SetStencilMode(STENCIL_MODE_CUSTOM);
        stencilNextPass->SetStencilFlags(STENCIL_FLAG_READ);
        stencilNextPass->SetStencilCompare(STENCIL_COMPARE_NOT_EQUAL);
        stencilNextPass->SetStencilReference(m_StencilReference);
        break;
    case STENCIL_MODE_CUSTOM:
        break;
    case STENCIL_MODE_MAX:
        break;
    }
}

std::shared_ptr<BaseMaterial3D> BaseMaterial3D::GetStencilNextPass() const {
    const std::shared_ptr<Material> currentNextPass = GetNextPass();
    std::shared_ptr<BaseMaterial3D> stencilNextPass;

    if (currentNextPass && currentNextPass->IsStencilOwned()) {
        stencilNextPass = std::dynamic_pointer_cast<BaseMaterial3D>(currentNextPass);
    }

    return stencilNextPass;
}

void BaseMaterial3D::SetStencilMode(StencilMode stencilMode) {
    if (m_StencilMode == stencilMode) {
        return;
    }

    if (stencilMode == StencilMode::STENCIL_MODE_OUTLINE || stencilMode == StencilMode::STENCIL_MODE_XRAY) {
        RUNIC_ERR_FAIL_COND_MSG(
            GetRenderPriority() >= RENDER_PRIORITY_MAX,
            Vformat("Cannot use stencil mode Outline or Xray, when render priority is RENDER_PRIORITY_MAX(%d).",
                    int(RENDER_PRIORITY_MAX)));
    }

    m_StencilMode = stencilMode;
    PrepareStencilEffect();
    QueueShaderChange();
    NotifyPropertyListChanged();
}

BaseMaterial3D::StencilMode BaseMaterial3D::GetStencilMode() const { return m_StencilMode; }

void BaseMaterial3D::SetStencilFlags(int stencilFlags) {
    if (m_StencilFlags == stencilFlags) {
        return;
    }

    // If enabling read while already writing, switch to read only.
    if ((stencilFlags & STENCIL_FLAG_READ) && (m_StencilFlags & (STENCIL_FLAG_WRITE | STENCIL_FLAG_WRITE_DEPTH_FAIL))) {
        stencilFlags = stencilFlags & STENCIL_FLAG_READ;
    }

    // If enabling write while already reading, switch to write or write_depth_fail.
    if ((stencilFlags & (STENCIL_FLAG_WRITE | STENCIL_FLAG_WRITE_DEPTH_FAIL)) && (m_StencilFlags & STENCIL_FLAG_READ)) {
        stencilFlags = stencilFlags & (STENCIL_FLAG_WRITE | STENCIL_FLAG_WRITE_DEPTH_FAIL);
    }

    // If enabling read+write while already doing neither, only allow read.
    if ((stencilFlags & STENCIL_FLAG_READ) && (stencilFlags & (STENCIL_FLAG_WRITE | STENCIL_FLAG_WRITE_DEPTH_FAIL))) {
        stencilFlags = stencilFlags & STENCIL_FLAG_READ;
    }

    m_StencilFlags = stencilFlags;
    QueueShaderChange();
}

int BaseMaterial3D::GetStencilFlags() const { return m_StencilFlags; }

void BaseMaterial3D::SetStencilCompare(BaseMaterial3D::StencilCompare op) {
    if (m_StencilCompare == op) {
        return;
    }

    m_StencilCompare = op;
    QueueShaderChange();
}

BaseMaterial3D::StencilCompare BaseMaterial3D::GetStencilCompare() const { return m_StencilCompare; }

void BaseMaterial3D::SetStencilReference(int reference) {
    if (m_StencilReference == reference) {
        return;
    }

    m_StencilReference = reference;
    QueueShaderChange();

    std::shared_ptr<BaseMaterial3D> stencilNextPass = GetStencilNextPass();
    if (stencilNextPass) {
        stencilNextPass->SetStencilReference(reference);
    }
}

int BaseMaterial3D::GetStencilReference() const { return m_StencilReference; }

void BaseMaterial3D::SetStencilEffectColor(const Color &color) {
    if (m_StencilEffectColor == color) {
        return;
    }

    m_StencilEffectColor = color;

    std::shared_ptr<BaseMaterial3D> stencilNextPass = GetStencilNextPass();
    if (stencilNextPass) {
        stencilNextPass->SetAlbedo(color);
    }
}

Color BaseMaterial3D::GetStencilEffectColor() const { return m_StencilEffectColor; }

void BaseMaterial3D::SetStencilEffectOutlineThickness(float outlineThickness) {
    if (m_StencilEffectOutlineThickness == outlineThickness) {
        return;
    }

    m_StencilEffectOutlineThickness = outlineThickness;

    std::shared_ptr<BaseMaterial3D> stencilNextPass = GetStencilNextPass();
    if (stencilNextPass) {
        stencilNextPass->SetGrow(outlineThickness);
    }
}

float BaseMaterial3D::GetStencilEffectOutlineThickness() const { return m_StencilEffectOutlineThickness; }

Core::Rid BaseMaterial3D::GetShaderRid() const {
    const_cast<BaseMaterial3D *>(this)->UpdateShader();
    return m_ShaderRid;
}

Shader::Mode BaseMaterial3D::GetShaderMode() const { return Shader::MODE_SPATIAL; }

const std::vector<MaterialProperty> &BaseMaterial3D::ClassProperties() {
    // Godot's _bind_methods' groups and properties, in its order.
    static const std::vector<MaterialProperty> properties = {
        Group("Transparency", ""),
        Property<&BaseMaterial3D::SetTransparency, &BaseMaterial3D::GetTransparency>(
            PropertyInfo(ShaderValue::INT, "transparency", PROPERTY_HINT_ENUM,
                         "Disabled,Alpha,Alpha Scissor,Alpha Hash,Depth Pre-Pass")),
        Property<&BaseMaterial3D::SetAlphaScissorThreshold, &BaseMaterial3D::GetAlphaScissorThreshold>(
            PropertyInfo(ShaderValue::FLOAT, "alpha_scissor_threshold", PROPERTY_HINT_RANGE, "0,1,0.001")),
        Property<&BaseMaterial3D::SetAlphaHashScale, &BaseMaterial3D::GetAlphaHashScale>(
            PropertyInfo(ShaderValue::FLOAT, "alpha_hash_scale", PROPERTY_HINT_RANGE, "0,2,0.01")),
        Property<&BaseMaterial3D::SetAlphaAntialiasing, &BaseMaterial3D::GetAlphaAntialiasing>(
            PropertyInfo(ShaderValue::INT, "alpha_antialiasing_mode", PROPERTY_HINT_ENUM,
                         "Disabled,Alpha Edge Blend,Alpha Edge Clip")),
        Property<&BaseMaterial3D::SetAlphaAntialiasingEdge, &BaseMaterial3D::GetAlphaAntialiasingEdge>(
            PropertyInfo(ShaderValue::FLOAT, "alpha_antialiasing_edge", PROPERTY_HINT_RANGE, "0,1,0.01")),
        Property<&BaseMaterial3D::SetBlendMode, &BaseMaterial3D::GetBlendMode>(PropertyInfo(
            ShaderValue::INT, "blend_mode", PROPERTY_HINT_ENUM, "Mix,Add,Subtract,Multiply,Premultiplied Alpha")),
        Property<&BaseMaterial3D::SetCullMode, &BaseMaterial3D::GetCullMode>(
            PropertyInfo(ShaderValue::INT, "cull_mode", PROPERTY_HINT_ENUM, "Back,Front,Disabled")),
        Property<&BaseMaterial3D::SetDepthDrawMode, &BaseMaterial3D::GetDepthDrawMode>(
            PropertyInfo(ShaderValue::INT, "depth_draw_mode", PROPERTY_HINT_ENUM, "Opaque Only,Always,Never")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "no_depth_test"),
                                                                      FLAG_DISABLE_DEPTH_TEST),
        Property<&BaseMaterial3D::SetDepthTest, &BaseMaterial3D::GetDepthTest>(
            PropertyInfo(ShaderValue::INT, "depth_test", PROPERTY_HINT_ENUM, "Default,Inverted")),
        Group("Shading", ""),
        Property<&BaseMaterial3D::SetShadingMode, &BaseMaterial3D::GetShadingMode>(
            PropertyInfo(ShaderValue::INT, "shading_mode", PROPERTY_HINT_ENUM, "Unshaded,Per-Pixel,Per-Vertex")),
        Property<&BaseMaterial3D::SetDiffuseMode, &BaseMaterial3D::GetDiffuseMode>(
            PropertyInfo(ShaderValue::INT, "diffuse_mode", PROPERTY_HINT_ENUM, "Burley,Lambert,Lambert Wrap,Toon")),
        Property<&BaseMaterial3D::SetSpecularMode, &BaseMaterial3D::GetSpecularMode>(
            PropertyInfo(ShaderValue::INT, "specular_mode", PROPERTY_HINT_ENUM, "SchlickGGX,Toon,Disabled")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "disable_ambient_light"), FLAG_DISABLE_AMBIENT_LIGHT),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "disable_fog"),
                                                                      FLAG_DISABLE_FOG),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "disable_specular_occlusion"), FLAG_DISABLE_SPECULAR_OCCLUSION),
        Group("Vertex Color", "vertex_color"),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "vertex_color_use_as_albedo"), FLAG_ALBEDO_FROM_VERTEX_COLOR),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "vertex_color_is_srgb"), FLAG_SRGB_VERTEX_COLOR),
        Group("Albedo", "albedo_"),
        Property<&BaseMaterial3D::SetAlbedo, &BaseMaterial3D::GetAlbedo>(
            PropertyInfo(ShaderValue::COLOR, "albedo_color")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "albedo_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_ALBEDO),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "albedo_texture_force_srgb"), FLAG_ALBEDO_TEXTURE_FORCE_SRGB),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "albedo_texture_msdf"), FLAG_ALBEDO_TEXTURE_MSDF),
        Group("ORM", "orm_"),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "orm_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_ORM),
        Group("Metallic", "metallic_"),
        Property<&BaseMaterial3D::SetMetallic, &BaseMaterial3D::GetMetallic>(
            PropertyInfo(ShaderValue::FLOAT, "metallic", PROPERTY_HINT_RANGE, "0,1,0.01")),
        Property<&BaseMaterial3D::SetSpecular, &BaseMaterial3D::GetSpecular>(
            PropertyInfo(ShaderValue::FLOAT, "metallic_specular", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "metallic_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_METALLIC),
        Property<&BaseMaterial3D::SetMetallicTextureChannel, &BaseMaterial3D::GetMetallicTextureChannel>(PropertyInfo(
            ShaderValue::INT, "metallic_texture_channel", PROPERTY_HINT_ENUM, "Red,Green,Blue,Alpha,Gray")),
        Group("Roughness", "roughness_"),
        Property<&BaseMaterial3D::SetRoughness, &BaseMaterial3D::GetRoughness>(
            PropertyInfo(ShaderValue::FLOAT, "roughness", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "roughness_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_ROUGHNESS),
        Property<&BaseMaterial3D::SetRoughnessTextureChannel, &BaseMaterial3D::GetRoughnessTextureChannel>(PropertyInfo(
            ShaderValue::INT, "roughness_texture_channel", PROPERTY_HINT_ENUM, "Red,Green,Blue,Alpha,Gray")),
        Group("Emission", "emission_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "emission_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_EMISSION),
        Property<&BaseMaterial3D::SetEmission, &BaseMaterial3D::GetEmission>(
            PropertyInfo(ShaderValue::COLOR, "emission", PROPERTY_HINT_COLOR_NO_ALPHA)),
        Property<&BaseMaterial3D::SetEmissionEnergyMultiplier, &BaseMaterial3D::GetEmissionEnergyMultiplier>(
            PropertyInfo(ShaderValue::FLOAT, "emission_energy_multiplier", PROPERTY_HINT_RANGE,
                         "0,16,0.01,or_greater")),
        Property<&BaseMaterial3D::SetEmissionIntensity, &BaseMaterial3D::GetEmissionIntensity>(PropertyInfo(
            ShaderValue::FLOAT, "emission_intensity", PROPERTY_HINT_RANGE, "0,100000.0,0.01,or_greater,suffix:nt")),
        Property<&BaseMaterial3D::SetEmissionOperator, &BaseMaterial3D::GetEmissionOperator>(
            PropertyInfo(ShaderValue::INT, "emission_operator", PROPERTY_HINT_ENUM, "Add,Multiply")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "emission_on_uv2"), FLAG_EMISSION_ON_UV2),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "emission_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_EMISSION),
        Group("Normal Map", "normal_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "normal_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_NORMAL_MAPPING),
        Property<&BaseMaterial3D::SetNormalScale, &BaseMaterial3D::GetNormalScale>(
            PropertyInfo(ShaderValue::FLOAT, "normal_scale", PROPERTY_HINT_RANGE, "-16,16,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "normal_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_NORMAL),
        Group("Bent Normal Map", "bent_normal_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "bent_normal_enabled", PROPERTY_HINT_GROUP_ENABLE),
            FEATURE_BENT_NORMAL_MAPPING),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "bent_normal_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_BENT_NORMAL),
        Group("Rim", "rim_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "rim_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_RIM),
        Property<&BaseMaterial3D::SetRim, &BaseMaterial3D::GetRim>(
            PropertyInfo(ShaderValue::FLOAT, "rim", PROPERTY_HINT_RANGE, "0,1,0.01")),
        Property<&BaseMaterial3D::SetRimTint, &BaseMaterial3D::GetRimTint>(
            PropertyInfo(ShaderValue::FLOAT, "rim_tint", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "rim_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_RIM),
        Group("Clearcoat", "clearcoat_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "clearcoat_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_CLEARCOAT),
        Property<&BaseMaterial3D::SetClearcoat, &BaseMaterial3D::GetClearcoat>(
            PropertyInfo(ShaderValue::FLOAT, "clearcoat", PROPERTY_HINT_RANGE, "0,1,0.01")),
        Property<&BaseMaterial3D::SetClearcoatRoughness, &BaseMaterial3D::GetClearcoatRoughness>(
            PropertyInfo(ShaderValue::FLOAT, "clearcoat_roughness", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "clearcoat_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_CLEARCOAT),
        Group("Anisotropy", "anisotropy_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "anisotropy_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_ANISOTROPY),
        Property<&BaseMaterial3D::SetAnisotropy, &BaseMaterial3D::GetAnisotropy>(
            PropertyInfo(ShaderValue::FLOAT, "anisotropy", PROPERTY_HINT_RANGE, "-1,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "anisotropy_flowmap", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_FLOWMAP),
        Group("Ambient Occlusion", "ao_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "ao_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_AMBIENT_OCCLUSION),
        Property<&BaseMaterial3D::SetAoLightAffect, &BaseMaterial3D::GetAoLightAffect>(
            PropertyInfo(ShaderValue::FLOAT, "ao_light_affect", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "ao_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_AMBIENT_OCCLUSION),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "ao_on_uv2"),
                                                                      FLAG_AO_ON_UV2),
        Property<&BaseMaterial3D::SetAoTextureChannel, &BaseMaterial3D::GetAoTextureChannel>(
            PropertyInfo(ShaderValue::INT, "ao_texture_channel", PROPERTY_HINT_ENUM, "Red,Green,Blue,Alpha,Gray")),
        Group("Height", "heightmap_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "heightmap_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_HEIGHT_MAPPING),
        Property<&BaseMaterial3D::SetHeightmapScale, &BaseMaterial3D::GetHeightmapScale>(
            PropertyInfo(ShaderValue::FLOAT, "heightmap_scale", PROPERTY_HINT_RANGE, "-16,16,0.001")),
        Property<&BaseMaterial3D::SetHeightmapDeepParallax, &BaseMaterial3D::IsHeightmapDeepParallaxEnabled>(
            PropertyInfo(ShaderValue::BOOL, "heightmap_deep_parallax")),
        Property<&BaseMaterial3D::SetHeightmapDeepParallaxMinLayers,
                 &BaseMaterial3D::GetHeightmapDeepParallaxMinLayers>(
            PropertyInfo(ShaderValue::INT, "heightmap_min_layers", PROPERTY_HINT_RANGE, "1,64,1")),
        Property<&BaseMaterial3D::SetHeightmapDeepParallaxMaxLayers,
                 &BaseMaterial3D::GetHeightmapDeepParallaxMaxLayers>(
            PropertyInfo(ShaderValue::INT, "heightmap_max_layers", PROPERTY_HINT_RANGE, "1,64,1")),
        Property<&BaseMaterial3D::SetHeightmapDeepParallaxFlipTangent,
                 &BaseMaterial3D::GetHeightmapDeepParallaxFlipTangent>(
            PropertyInfo(ShaderValue::BOOL, "heightmap_flip_tangent")),
        Property<&BaseMaterial3D::SetHeightmapDeepParallaxFlipBinormal,
                 &BaseMaterial3D::GetHeightmapDeepParallaxFlipBinormal>(
            PropertyInfo(ShaderValue::BOOL, "heightmap_flip_binormal")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "heightmap_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_HEIGHTMAP),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "heightmap_flip_texture"), FLAG_INVERT_HEIGHTMAP),
        Group("Subsurf Scatter", "subsurf_scatter_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "subsurf_scatter_enabled", PROPERTY_HINT_GROUP_ENABLE),
            FEATURE_SUBSURFACE_SCATTERING),
        Property<&BaseMaterial3D::SetSubsurfaceScatteringStrength, &BaseMaterial3D::GetSubsurfaceScatteringStrength>(
            PropertyInfo(ShaderValue::FLOAT, "subsurf_scatter_strength", PROPERTY_HINT_RANGE, "0,1,0.01")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "subsurf_scatter_skin_mode"), FLAG_SUBSURFACE_MODE_SKIN),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "subsurf_scatter_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_SUBSURFACE_SCATTERING),
        Subgroup("Transmittance", "subsurf_scatter_transmittance_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "subsurf_scatter_transmittance_enabled", PROPERTY_HINT_GROUP_ENABLE),
            FEATURE_SUBSURFACE_TRANSMITTANCE),
        Property<&BaseMaterial3D::SetTransmittanceColor, &BaseMaterial3D::GetTransmittanceColor>(
            PropertyInfo(ShaderValue::COLOR, "subsurf_scatter_transmittance_color")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "subsurf_scatter_transmittance_texture", PROPERTY_HINT_RESOURCE_TYPE,
                         kTexture2DClass),
            TEXTURE_SUBSURFACE_TRANSMITTANCE),
        Property<&BaseMaterial3D::SetTransmittanceDepth, &BaseMaterial3D::GetTransmittanceDepth>(
            PropertyInfo(ShaderValue::FLOAT, "subsurf_scatter_transmittance_depth", PROPERTY_HINT_RANGE,
                         "0.001,8,0.001,or_greater")),
        Property<&BaseMaterial3D::SetTransmittanceBoost, &BaseMaterial3D::GetTransmittanceBoost>(PropertyInfo(
            ShaderValue::FLOAT, "subsurf_scatter_transmittance_boost", PROPERTY_HINT_RANGE, "0.00,1.0,0.01")),
        Group("Back Lighting", "backlight_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "backlight_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_BACKLIGHT),
        Property<&BaseMaterial3D::SetBacklight, &BaseMaterial3D::GetBacklight>(
            PropertyInfo(ShaderValue::COLOR, "backlight", PROPERTY_HINT_COLOR_NO_ALPHA)),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "backlight_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_BACKLIGHT),
        Group("Refraction", "refraction_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "refraction_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_REFRACTION),
        Property<&BaseMaterial3D::SetRefraction, &BaseMaterial3D::GetRefraction>(
            PropertyInfo(ShaderValue::FLOAT, "refraction_scale", PROPERTY_HINT_RANGE, "-1,1,0.01")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "refraction_texture", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_REFRACTION),
        Property<&BaseMaterial3D::SetRefractionTextureChannel, &BaseMaterial3D::GetRefractionTextureChannel>(
            PropertyInfo(ShaderValue::INT, "refraction_texture_channel", PROPERTY_HINT_ENUM,
                         "Red,Green,Blue,Alpha,Gray")),
        Group("Detail", "detail_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "detail_enabled", PROPERTY_HINT_GROUP_ENABLE), FEATURE_DETAIL),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "detail_mask", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_DETAIL_MASK),
        Property<&BaseMaterial3D::SetDetailBlendMode, &BaseMaterial3D::GetDetailBlendMode>(
            PropertyInfo(ShaderValue::INT, "detail_blend_mode", PROPERTY_HINT_ENUM, "Mix,Add,Subtract,Multiply")),
        Property<&BaseMaterial3D::SetDetailUv, &BaseMaterial3D::GetDetailUv>(
            PropertyInfo(ShaderValue::INT, "detail_uv_layer", PROPERTY_HINT_ENUM, "UV1,UV2")),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "detail_albedo", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_DETAIL_ALBEDO),
        PropertyI<&BaseMaterial3D::SetTexture, &BaseMaterial3D::GetTexture>(
            PropertyInfo(ShaderValue::OBJECT, "detail_normal", PROPERTY_HINT_RESOURCE_TYPE, kTexture2DClass),
            TEXTURE_DETAIL_NORMAL),
        Group("UV1", "uv1_"),
        Property<&BaseMaterial3D::SetUv1Scale, &BaseMaterial3D::GetUv1Scale>(
            PropertyInfo(ShaderValue::VECTOR3, "uv1_scale", PROPERTY_HINT_LINK)),
        Property<&BaseMaterial3D::SetUv1Offset, &BaseMaterial3D::GetUv1Offset>(
            PropertyInfo(ShaderValue::VECTOR3, "uv1_offset")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "uv1_triplanar"),
                                                                      FLAG_UV1_USE_TRIPLANAR),
        Property<&BaseMaterial3D::SetUv1TriplanarBlendSharpness, &BaseMaterial3D::GetUv1TriplanarBlendSharpness>(
            PropertyInfo(ShaderValue::FLOAT, "uv1_triplanar_sharpness", PROPERTY_HINT_EXP_EASING)),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "uv1_world_triplanar"), FLAG_UV1_USE_WORLD_TRIPLANAR),
        Group("UV2", "uv2_"),
        Property<&BaseMaterial3D::SetUv2Scale, &BaseMaterial3D::GetUv2Scale>(
            PropertyInfo(ShaderValue::VECTOR3, "uv2_scale", PROPERTY_HINT_LINK)),
        Property<&BaseMaterial3D::SetUv2Offset, &BaseMaterial3D::GetUv2Offset>(
            PropertyInfo(ShaderValue::VECTOR3, "uv2_offset")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "uv2_triplanar"),
                                                                      FLAG_UV2_USE_TRIPLANAR),
        Property<&BaseMaterial3D::SetUv2TriplanarBlendSharpness, &BaseMaterial3D::GetUv2TriplanarBlendSharpness>(
            PropertyInfo(ShaderValue::FLOAT, "uv2_triplanar_sharpness", PROPERTY_HINT_EXP_EASING)),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "uv2_world_triplanar"), FLAG_UV2_USE_WORLD_TRIPLANAR),
        Group("Sampling", "texture_"),
        Property<&BaseMaterial3D::SetTextureFilter, &BaseMaterial3D::GetTextureFilter>(PropertyInfo(
            ShaderValue::INT, "texture_filter", PROPERTY_HINT_ENUM,
            "Nearest,Linear,Nearest Mipmap,Linear Mipmap,Nearest Mipmap Anisotropic,Linear Mipmap Anisotropic")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "texture_repeat"),
                                                                      FLAG_USE_TEXTURE_REPEAT),
        Group("Shadows", ""),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "disable_receive_shadows"), FLAG_DONT_RECEIVE_SHADOWS),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "shadow_to_opacity"), FLAG_USE_SHADOW_TO_OPACITY),
        Group("Billboard", "billboard_"),
        Property<&BaseMaterial3D::SetBillboardMode, &BaseMaterial3D::GetBillboardMode>(PropertyInfo(
            ShaderValue::INT, "billboard_mode", PROPERTY_HINT_ENUM, "Disabled,Enabled,Y-Billboard,Particle Billboard")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "billboard_keep_scale"), FLAG_BILLBOARD_KEEP_SCALE),
        Group("Particles Anim", "particles_anim_"),
        PropertyI<&BaseMaterial3D::SetFeature, &BaseMaterial3D::GetFeature>(
            PropertyInfo(ShaderValue::BOOL, "particles_anim_enabled", PROPERTY_HINT_GROUP_ENABLE),
            FEATURE_PARTICLES_ANIMATION),
        Property<&BaseMaterial3D::SetParticlesAnimHFrames, &BaseMaterial3D::GetParticlesAnimHFrames>(
            PropertyInfo(ShaderValue::INT, "particles_anim_h_frames", PROPERTY_HINT_RANGE, "1,128,1")),
        Property<&BaseMaterial3D::SetParticlesAnimVFrames, &BaseMaterial3D::GetParticlesAnimVFrames>(
            PropertyInfo(ShaderValue::INT, "particles_anim_v_frames", PROPERTY_HINT_RANGE, "1,128,1")),
        Property<&BaseMaterial3D::SetParticlesAnimLoop, &BaseMaterial3D::GetParticlesAnimLoop>(
            PropertyInfo(ShaderValue::BOOL, "particles_anim_loop")),
        Group("Grow", "grow_"),
        Property<&BaseMaterial3D::SetGrowEnabled, &BaseMaterial3D::IsGrowEnabled>(
            PropertyInfo(ShaderValue::BOOL, "grow", PROPERTY_HINT_GROUP_ENABLE)),
        Property<&BaseMaterial3D::SetGrow, &BaseMaterial3D::GetGrow>(
            PropertyInfo(ShaderValue::FLOAT, "grow_amount", PROPERTY_HINT_RANGE, "-16,16,0.001,suffix:m")),
        Group("Transform", ""),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "fixed_size"),
                                                                      FLAG_FIXED_SIZE),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(PropertyInfo(ShaderValue::BOOL, "use_point_size"),
                                                                      FLAG_USE_POINT_SIZE),
        Property<&BaseMaterial3D::SetPointSize, &BaseMaterial3D::GetPointSize>(
            PropertyInfo(ShaderValue::FLOAT, "point_size", PROPERTY_HINT_RANGE, "0.1,128,0.1,suffix:px")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "use_particle_trails"), FLAG_PARTICLE_TRAILS_MODE),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "use_z_clip_scale"), FLAG_USE_Z_CLIP_SCALE),
        Property<&BaseMaterial3D::SetZClipScale, &BaseMaterial3D::GetZClipScale>(
            PropertyInfo(ShaderValue::FLOAT, "z_clip_scale", PROPERTY_HINT_RANGE, "0.01,1.0,0.01")),
        PropertyI<&BaseMaterial3D::SetFlag, &BaseMaterial3D::GetFlag>(
            PropertyInfo(ShaderValue::BOOL, "use_fov_override"), FLAG_USE_FOV_OVERRIDE),
        Property<&BaseMaterial3D::SetFovOverride, &BaseMaterial3D::GetFovOverride>(
            PropertyInfo(ShaderValue::FLOAT, "fov_override", PROPERTY_HINT_RANGE, "1,179,0.1,degrees")),
        Group("Proximity Fade", "proximity_fade_"),
        Property<&BaseMaterial3D::SetProximityFadeEnabled, &BaseMaterial3D::IsProximityFadeEnabled>(
            PropertyInfo(ShaderValue::BOOL, "proximity_fade_enabled", PROPERTY_HINT_GROUP_ENABLE)),
        Property<&BaseMaterial3D::SetProximityFadeDistance, &BaseMaterial3D::GetProximityFadeDistance>(PropertyInfo(
            ShaderValue::FLOAT, "proximity_fade_distance", PROPERTY_HINT_RANGE, "0.01,4096,0.01,suffix:m")),
        Group("MSDF", "msdf_"),
        Property<&BaseMaterial3D::SetMsdfPixelRange, &BaseMaterial3D::GetMsdfPixelRange>(
            PropertyInfo(ShaderValue::FLOAT, "msdf_pixel_range", PROPERTY_HINT_RANGE, "1,100,1")),
        Property<&BaseMaterial3D::SetMsdfOutlineSize, &BaseMaterial3D::GetMsdfOutlineSize>(
            PropertyInfo(ShaderValue::FLOAT, "msdf_outline_size", PROPERTY_HINT_RANGE, "0,250,1")),
        Group("Distance Fade", "distance_fade_"),
        Property<&BaseMaterial3D::SetDistanceFade, &BaseMaterial3D::GetDistanceFade>(
            PropertyInfo(ShaderValue::INT, "distance_fade_mode", PROPERTY_HINT_ENUM,
                         "Disabled,PixelAlpha,PixelDither,ObjectDither")),
        Property<&BaseMaterial3D::SetDistanceFadeMinDistance, &BaseMaterial3D::GetDistanceFadeMinDistance>(PropertyInfo(
            ShaderValue::FLOAT, "distance_fade_min_distance", PROPERTY_HINT_RANGE, "0,4096,0.01,suffix:m")),
        Property<&BaseMaterial3D::SetDistanceFadeMaxDistance, &BaseMaterial3D::GetDistanceFadeMaxDistance>(PropertyInfo(
            ShaderValue::FLOAT, "distance_fade_max_distance", PROPERTY_HINT_RANGE, "0,4096,0.01,suffix:m")),
        Group("Stencil", "stencil_"),
        Property<&BaseMaterial3D::SetStencilMode, &BaseMaterial3D::GetStencilMode>(
            PropertyInfo(ShaderValue::INT, "stencil_mode", PROPERTY_HINT_ENUM, "Disabled,Outline,X-Ray,Custom")),
        Property<&BaseMaterial3D::SetStencilFlags, &BaseMaterial3D::GetStencilFlags>(
            PropertyInfo(ShaderValue::INT, "stencil_flags", PROPERTY_HINT_FLAGS, "Read,Write,Write Depth Fail")),
        Property<&BaseMaterial3D::SetStencilCompare, &BaseMaterial3D::GetStencilCompare>(
            PropertyInfo(ShaderValue::INT, "stencil_compare", PROPERTY_HINT_ENUM,
                         "Always,Less,Equal,Less Or Equal,Greater,Not Equal,Greater Or Equal")),
        Property<&BaseMaterial3D::SetStencilReference, &BaseMaterial3D::GetStencilReference>(
            PropertyInfo(ShaderValue::INT, "stencil_reference", PROPERTY_HINT_RANGE, "0,255,1")),
        Property<&BaseMaterial3D::SetStencilEffectColor, &BaseMaterial3D::GetStencilEffectColor>(
            PropertyInfo(ShaderValue::COLOR, "stencil_color", PROPERTY_HINT_NONE)),
        Property<&BaseMaterial3D::SetStencilEffectOutlineThickness, &BaseMaterial3D::GetStencilEffectOutlineThickness>(
            PropertyInfo(ShaderValue::FLOAT, "stencil_outline_thickness", PROPERTY_HINT_RANGE,
                         "0,1,0.001,or_greater,suffix:m")),
    };
    return properties;
}

void BaseMaterial3D::ValidatePropertyV(PropertyInfo &property) const {
    Material::ValidatePropertyV(property);
    ValidateProperty(property);
}

void BaseMaterial3D::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    Material::GetPropertyListV(list);
    GetPropertyListInner(list, kBaseMaterial3DClass, ClassProperties());
}

const MaterialProperty *BaseMaterial3D::FindProperty(const std::string &name) const {
    if (const MaterialProperty *property = FindIn(ClassProperties(), name)) {
        return property;
    }
    return Material::FindProperty(name);
}

BaseMaterial3D::BaseMaterial3D(Shared &shared, bool orm) : Material(shared.server), m_Shared(shared), m_Element(this) {
    m_Orm = orm;
    // Initialize to the same values as the shader
    SetAlbedo(Color(1.0f, 1.0f, 1.0f, 1.0f));
    SetSpecular(0.5f);
    SetRoughness(1.0f);
    SetMetallic(0.0f);
    SetEmission(Color(0, 0, 0));
    SetEmissionEnergyMultiplier(1.0f);
    SetNormalScale(1);
    SetRim(1.0f);
    SetRimTint(0.5f);
    SetClearcoat(1);
    SetClearcoatRoughness(0.5f);
    SetAnisotropy(0);
    SetHeightmapScale(5.0f);
    SetSubsurfaceScatteringStrength(0);
    SetBacklight(Color(0, 0, 0));
    SetTransmittanceColor(Color(1, 1, 1, 1));
    SetTransmittanceDepth(0.1f);
    SetTransmittanceBoost(0.0f);
    SetRefraction(0.05f);
    SetPointSize(1);
    SetUv1Offset(Math::Vec3(0, 0, 0));
    SetUv1Scale(Math::Vec3(1, 1, 1));
    SetUv1TriplanarBlendSharpness(1);
    SetUv2Offset(Math::Vec3(0, 0, 0));
    SetUv2Scale(Math::Vec3(1, 1, 1));
    SetUv2TriplanarBlendSharpness(1);
    SetBillboardMode(BILLBOARD_DISABLED);
    SetParticlesAnimHFrames(1);
    SetParticlesAnimVFrames(1);
    SetParticlesAnimLoop(false);

    SetTransparency(TRANSPARENCY_DISABLED);
    SetAlphaAntialiasing(ALPHA_ANTIALIASING_OFF);
    // Alpha scissor threshold of 0.5 matches the glTF specification and Label3D default.
    // <https://www.khronos.org/registry/glTF/specs/2.0/glTF-2.0.html#_material_alphacutoff>
    SetAlphaScissorThreshold(0.5f);
    SetAlphaHashScale(1.0f);
    SetAlphaAntialiasingEdge(0.3f);

    SetProximityFadeDistance(1);
    SetDistanceFadeMinDistance(0);
    SetDistanceFadeMaxDistance(10);

    SetAoLightAffect(0.0f);

    SetMetallicTextureChannel(TEXTURE_CHANNEL_RED);
    SetRoughnessTextureChannel(TEXTURE_CHANNEL_RED);
    SetAoTextureChannel(TEXTURE_CHANNEL_RED);
    SetRefractionTextureChannel(TEXTURE_CHANNEL_RED);

    SetGrow(0.0f);

    SetMsdfPixelRange(4.0f);
    SetMsdfOutlineSize(0.0f);

    SetHeightmapDeepParallaxMinLayers(8);
    SetHeightmapDeepParallaxMaxLayers(32);
    SetHeightmapDeepParallaxFlipTangent(false); // also sets binormal

    SetZClipScale(1.0f);
    SetFovOverride(75.0f);

    SetStencilMode(STENCIL_MODE_DISABLED);

    m_Flags[FLAG_ALBEDO_TEXTURE_MSDF] = false;
    m_Flags[FLAG_USE_TEXTURE_REPEAT] = true;

    m_CurrentKey.invalidKey = 1;
}

BaseMaterial3D::~BaseMaterial3D() {
    {
        std::lock_guard lock(m_Shared.shaderMapMutex);
        const auto found = m_Shared.shaderMap.find(m_CurrentKey);
        if (found != m_Shared.shaderMap.end()) {
            found->second.users--;
            if (found->second.users == 0) {
                // Deallocate shader which is no longer in use.
                m_Server.FreeRid(found->second.shader);
                m_Shared.shaderMap.erase(found);
            }
        }
    }

    if (GetMaterial().IsValid()) {
        m_Server.materialStorage.MaterialSetShader(GetMaterial(), Core::Rid());
    }
}

/* STANDARD MATERIAL 3D */

// Kept for compatibility from 3.x to 4.0 (DISABLE_DEPRECATED is off, Godot's default).
bool StandardMaterial3D::SetInternal(const std::string &name, const ShaderValue &value) {
    if (name == "flags_transparent") {
        bool transparent = value.ToBool();
        if (transparent) {
            SetTransparency(TRANSPARENCY_ALPHA);
        }
        return true;
    } else if (name == "flags_unshaded") {
        bool unshaded = value.ToBool();
        if (unshaded) {
            SetShadingMode(SHADING_MODE_UNSHADED);
        }
        return true;
    } else if (name == "flags_vertex_lighting") {
        bool vertexLit = value.ToBool();
        if (vertexLit && GetShadingMode() != SHADING_MODE_UNSHADED) {
            SetShadingMode(SHADING_MODE_PER_VERTEX);
        }
        return true;
    } else if (name == "params_use_alpha_scissor") {
        bool useScissor = value.ToBool();
        if (useScissor) {
            SetTransparency(TRANSPARENCY_ALPHA_SCISSOR);
        }
        return true;
    } else if (name == "params_use_alpha_hash") {
        bool useHash = value.ToBool();
        if (useHash) {
            SetTransparency(TRANSPARENCY_ALPHA_HASH);
        }
        return true;
    } else if (name == "params_depth_draw_mode") {
        int mode = value.ToInt<int>();
        if (mode == kGodot3DepthDrawAlphaOpaquePrepass) {
            SetTransparency(TRANSPARENCY_ALPHA_DEPTH_PRE_PASS);
        }
        return true;
    } else if (name == "depth_enabled") {
        bool enabled = value.ToBool();
        if (enabled) {
            SetFeature(FEATURE_HEIGHT_MAPPING, true);
            SetFlag(FLAG_INVERT_HEIGHTMAP, true);
        }
        return true;
    } else {
        static const std::pair<const char *, const char *> remaps[] = {
            {"flags_use_shadow_to_opacity", "shadow_to_opacity"},
            {"flags_use_shadow_to_opacity", "shadow_to_opacity"},
            {"flags_no_depth_test", "no_depth_test"},
            {"flags_use_point_size", "use_point_size"},
            {"flags_fixed_size", "fixed_size"},
            {"flags_albedo_tex_force_srgb", "albedo_texture_force_srgb"},
            {"flags_do_not_receive_shadows", "disable_receive_shadows"},
            {"flags_disable_ambient_light", "disable_ambient_light"},
            {"params_diffuse_mode", "diffuse_mode"},
            {"params_specular_mode", "specular_mode"},
            {"params_blend_mode", "blend_mode"},
            {"params_cull_mode", "cull_mode"},
            {"params_depth_draw_mode", "params_depth_draw_mode"},
            {"params_point_size", "point_size"},
            {"params_billboard_mode", "billboard_mode"},
            {"params_billboard_keep_scale", "billboard_keep_scale"},
            {"params_grow", "grow"},
            {"params_grow_amount", "grow_amount"},
            {"params_alpha_scissor_threshold", "alpha_scissor_threshold"},
            {"params_alpha_hash_scale", "alpha_hash_scale"},
            {"params_alpha_antialiasing_edge", "alpha_antialiasing_edge"},

            {"depth_scale", "heightmap_scale"},
            {"depth_deep_parallax", "heightmap_deep_parallax"},
            {"depth_min_layers", "heightmap_min_layers"},
            {"depth_max_layers", "heightmap_max_layers"},
            {"depth_flip_tangent", "heightmap_flip_tangent"},
            {"depth_flip_binormal", "heightmap_flip_binormal"},
            {"depth_texture", "heightmap_texture"},

            {"emission_energy", "emission_energy_multiplier"},

            {nullptr, nullptr},
        };

        int idx = 0;
        while (remaps[idx].first) {
            if (name == remaps[idx].first) {
                Set(remaps[idx].second, value);
                return true;
            }
            idx++;
        }

        // Godot's quirk, kept: a name that is neither a property nor a 3.x name is reported set (P87).
        RUNIC_WARN_PRINT("Godot 3.x SpatialMaterial remapped parameter not found: " + name);
        return true;
    }
}

bool StandardMaterial3D::SetV(const std::string &name, const ShaderValue &value) {
    if (BaseMaterial3D::SetV(name, value)) {
        return true;
    }
    return SetInternal(name, value);
}

void StandardMaterial3D::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    BaseMaterial3D::GetPropertyListV(list);
    GetPropertyListInner(list, kStandardMaterialClass.data(), {});
}

void ORMMaterial3D::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    BaseMaterial3D::GetPropertyListV(list);
    GetPropertyListInner(list, kOrmMaterialClass.data(), {});
}

void PlaceholderMaterial::GetPropertyListV(std::vector<PropertyInfo> *list) const {
    Material::GetPropertyListV(list);
    GetPropertyListInner(list, kPlaceholderMaterialClass, {});
}

} // namespace Runic::Renderer::Detail
