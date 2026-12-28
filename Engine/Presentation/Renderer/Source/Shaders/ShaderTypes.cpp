/**************************************************************************/
/*  shader_types.cpp                                                      */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/shader_types.cpp; rewritten in Runic types.
#include "Shaders/ShaderTypes.hpp"
#include <numbers>

namespace Runic::Renderer::Detail {

const std::unordered_map<std::string, ShaderLanguage::FunctionInfo> &
ShaderTypes::GetFunctions(ShaderMode mode) const {
    return m_ShaderModes.at(mode).functions;
}

const std::vector<ShaderLanguage::ModeInfo> &ShaderTypes::GetModes(ShaderMode mode) const {
    return m_ShaderModes.at(mode).modes;
}

const std::vector<ShaderLanguage::ModeInfo> &ShaderTypes::GetStencilModes(ShaderMode mode) const {
    return m_ShaderModes.at(mode).stencilModes;
}

const std::unordered_set<std::string> &ShaderTypes::GetTypes() const { return m_ShaderTypes; }

const std::list<std::string> &ShaderTypes::GetTypesList() const { return m_ShaderTypesList; }

const ShaderTypes &ShaderTypes::Get() {
    static const ShaderTypes kTypes;
    return kTypes;
}

// A full turn in radians, the TAU built-in.
constexpr float kTau = 2.0F * std::numbers::pi_v<float>;

static ShaderLanguage::BuiltInInfo constt(ShaderLanguage::DataType type) {
    return ShaderLanguage::BuiltInInfo(type, true);
}

static ShaderLanguage::BuiltInInfo constvt(ShaderLanguage::DataType type,
                                           const std::vector<ShaderLanguage::Scalar> &values) {
    return ShaderLanguage::BuiltInInfo(type, true, values);
}

ShaderTypes::ShaderTypes() {
    /*************** SPATIAL ***********************/

    ShaderLanguage::Scalar piScalar;
    piScalar.real = std::numbers::pi_v<float>;

    ShaderLanguage::Scalar tauScalar;
    tauScalar.real = kTau;

    ShaderLanguage::Scalar eScalar;
    eScalar.real = std::numbers::e_v<float>;

    m_ShaderModes[SHADER_SPATIAL].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["global"].builtIns["EXPOSURE"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["global"].builtIns["IN_SHADOW_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["PI"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["TAU"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["E"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["OUTPUT_IS_SRGB"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["CLIP_SPACE_FAR"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["constants"].builtIns["IS_MULTIVIEW"] =
        constt(ShaderLanguage::TYPE_BOOL);

    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VERTEX"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["NORMAL"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["TANGENT"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["BINORMAL"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["POSITION"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["UV"] = ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["UV2"] = ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["COLOR"] = ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["POINT_SIZE"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["Z_CLIP_SCALE"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["INSTANCE_ID"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["INSTANCE_CUSTOM"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VERTEX_ID"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["ROUGHNESS"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["BONE_INDICES"] =
        constt(ShaderLanguage::TYPE_UVEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["BONE_WEIGHTS"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CUSTOM0"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CUSTOM1"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CUSTOM2"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CUSTOM3"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].canDiscard = false;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].mainFunction = true;

    // builtins
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["MODEL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["MODEL_NORMAL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT3);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["INV_VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["PROJECTION_MATRIX"] =
        ShaderLanguage::TYPE_MAT4;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["INV_PROJECTION_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["MODELVIEW_MATRIX"] =
        ShaderLanguage::TYPE_MAT4;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["MODELVIEW_NORMAL_MATRIX"] =
        ShaderLanguage::TYPE_MAT3;
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VIEWPORT_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["MAIN_CAM_INV_VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);

    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["NODE_POSITION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CAMERA_POSITION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CAMERA_DIRECTION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["CAMERA_VISIBLE_LAYERS"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["NODE_POSITION_VIEW"] =
        constt(ShaderLanguage::TYPE_VEC3);

    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VIEW_INDEX"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VIEW_MONO_LEFT"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["VIEW_RIGHT"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["vertex"].builtIns["EYE_OFFSET"] =
        constt(ShaderLanguage::TYPE_VEC3);

    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VERTEX"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["LIGHT_VERTEX"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["FRONT_FACING"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["NORMAL"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["TANGENT"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["BINORMAL"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEW"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["NORMAL_MAP"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["NORMAL_MAP_DEPTH"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["BENT_NORMAL_MAP"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["UV2"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["COLOR"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALBEDO"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["PREMUL_ALPHA_FACTOR"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALPHA"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["METALLIC"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SPECULAR"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ROUGHNESS"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["RIM"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["RIM_TINT"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["CLEARCOAT"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["CLEARCOAT_ROUGHNESS"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ANISOTROPY"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ANISOTROPY_FLOW"] =
        ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SSS_STRENGTH"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SSS_TRANSMITTANCE_COLOR"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SSS_TRANSMITTANCE_DEPTH"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SSS_TRANSMITTANCE_BOOST"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["BACKLIGHT"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["AO"] = ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["AO_LIGHT_AFFECT"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["EMISSION"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["DEPTH"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["SCREEN_UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["POINT_COORD"] =
        constt(ShaderLanguage::TYPE_VEC2);

    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["NODE_POSITION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["CAMERA_POSITION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["CAMERA_DIRECTION_WORLD"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["CAMERA_VISIBLE_LAYERS"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["NODE_POSITION_VIEW"] =
        constt(ShaderLanguage::TYPE_VEC3);

    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEW_INDEX"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEW_MONO_LEFT"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEW_RIGHT"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["EYE_OFFSET"] =
        constt(ShaderLanguage::TYPE_VEC3);

    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["MODEL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["MODEL_NORMAL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT3);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["INV_VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["PROJECTION_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["INV_PROJECTION_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["VIEWPORT_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["FOG"] =
        ShaderLanguage::TYPE_VEC4; // TODO consider adding to light shader
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["RADIANCE"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["IRRADIANCE"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].canDiscard = true;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].mainFunction = true;

    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALPHA_SCISSOR_THRESHOLD"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALPHA_HASH_SCALE"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALPHA_ANTIALIASING_EDGE"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["ALPHA_TEXTURE_COORDINATE"] =
        ShaderLanguage::TYPE_VEC2;

    // texture streaming
    m_ShaderModes[SHADER_SPATIAL].functions["fragment"].builtIns["STREAMING_LOD"] = ShaderLanguage::TYPE_FLOAT;

    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["MODEL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["INV_VIEW_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["PROJECTION_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["INV_PROJECTION_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["VIEWPORT_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);

    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["NORMAL"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["UV2"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["VIEW"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["SPECULAR_AMOUNT"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT_IS_DIRECTIONAL"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT_IS_AREA"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT_AREA_DIFFUSE_MULTIPLIER"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["LIGHT_AREA_SPECULAR_MULTIPLIER"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["ATTENUATION"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["ALBEDO"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["BACKLIGHT"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["METALLIC"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["ROUGHNESS"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["DIFFUSE_LIGHT"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["SPECULAR_LIGHT"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["ALPHA"] = ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SPATIAL].functions["light"].builtIns["SCREEN_UV"] =
        constt(ShaderLanguage::TYPE_VEC2);

    m_ShaderModes[SHADER_SPATIAL].functions["light"].canDiscard = true;
    m_ShaderModes[SHADER_SPATIAL].functions["light"].mainFunction = true;

    // spatial render modes
    {
        m_ShaderModes[SHADER_SPATIAL].modes.push_back(
            {"blend", "mix", "add", "sub", "mul", "premul_alpha"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back(
            {"depth_draw", "opaque", "always", "never"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"depth_prepass_alpha"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back(
            {"depth_test", {"default", "disabled", "inverted"}});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"sss_mode_skin"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"cull", "back", "front", "disabled"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"unshaded"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"wireframe"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back(
            {"diffuse", "lambert", "lambert_wrap", "burley", "toon"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back(
            {"specular", "schlick_ggx", "toon", "disabled"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"skip_vertex_transform"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"world_vertex_coords"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"ensure_correct_normals"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"shadows_disabled"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"ambient_light_disabled"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"shadow_to_opacity"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"vertex_lighting"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"particle_trails"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"alpha_to_coverage"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"alpha_to_coverage_and_one"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"debug_shadow_splits"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"fog_disabled"});
        m_ShaderModes[SHADER_SPATIAL].modes.push_back({"specular_occlusion_disabled"});
        m_ShaderModes[SHADER_SPATIAL].stencilModes.push_back({"read"});
        m_ShaderModes[SHADER_SPATIAL].stencilModes.push_back({"write"});
        m_ShaderModes[SHADER_SPATIAL].stencilModes.push_back({"write_depth_fail"});
        m_ShaderModes[SHADER_SPATIAL].stencilModes.push_back(
            {"compare",
             {"always", "less", "equal", "less_or_equal", "greater", "not_equal",
              "greater_or_equal"}});
    }

    /************ CANVAS ITEM **************************/

    m_ShaderModes[SHADER_CANVAS_ITEM].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["constants"].builtIns["PI"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["constants"].builtIns["TAU"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["constants"].builtIns["E"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});

    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["VERTEX"] =
        ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["UV"] =
        ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["COLOR"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["POINT_SIZE"] =
        ShaderLanguage::TYPE_FLOAT;

    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["MODEL_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["CANVAS_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["SCREEN_MATRIX"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["INSTANCE_CUSTOM"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["INSTANCE_ID"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["VERTEX_ID"] =
        constt(ShaderLanguage::TYPE_INT);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["AT_LIGHT_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["TEXTURE_PIXEL_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["CUSTOM0"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].builtIns["CUSTOM1"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].canDiscard = false;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["vertex"].mainFunction = true;

    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["VERTEX"] =
        ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["SHADOW_VERTEX"] =
        ShaderLanguage::TYPE_VEC2;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["LIGHT_VERTEX"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["NORMAL"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["NORMAL_MAP"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["NORMAL_MAP_DEPTH"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["COLOR"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["TEXTURE"] =
        constt(ShaderLanguage::TYPE_SAMPLER2D);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["TEXTURE_PIXEL_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["NORMAL_TEXTURE"] =
        constt(ShaderLanguage::TYPE_SAMPLER2D);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["SPECULAR_SHININESS_TEXTURE"] =
        constt(ShaderLanguage::TYPE_SAMPLER2D);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["SPECULAR_SHININESS"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["SCREEN_UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["REGION_RECT"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["SCREEN_PIXEL_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["POINT_COORD"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].builtIns["AT_LIGHT_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].canDiscard = true;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].mainFunction = true;

    {
        ShaderLanguage::StageFunctionInfo func;
        func.skipFunction = "vertex";
        func.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("sdf_pos", ShaderLanguage::TYPE_VEC2));
        func.returnType = ShaderLanguage::TYPE_FLOAT; // whether it could emit
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].stageFunctions["texture_sdf"] =
            func;
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].stageFunctions["texture_sdf"] = func;
        func.returnType = ShaderLanguage::TYPE_VEC2; // whether it could emit
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].stageFunctions["sdf_to_screen_uv"] =
            func;
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].stageFunctions["sdf_to_screen_uv"] =
            func;
        m_ShaderModes[SHADER_CANVAS_ITEM]
            .functions["fragment"]
            .stageFunctions["texture_sdf_normal"] = func;
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].stageFunctions["texture_sdf_normal"] =
            func;
    }

    {
        ShaderLanguage::StageFunctionInfo func;
        func.skipFunction = "vertex";
        func.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("uv", ShaderLanguage::TYPE_VEC2));
        func.returnType = ShaderLanguage::TYPE_VEC2; // whether it could emit
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["fragment"].stageFunctions["screen_uv_to_sdf"] =
            func;
        m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].stageFunctions["screen_uv_to_sdf"] =
            func;
    }

    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["NORMAL"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["COLOR"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["SPECULAR_SHININESS"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_POSITION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_DIRECTION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_ENERGY"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_IS_DIRECTIONAL"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT_VERTEX"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["LIGHT"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["SHADOW_MODULATE"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["SCREEN_UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["TEXTURE"] =
        constt(ShaderLanguage::TYPE_SAMPLER2D);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["TEXTURE_PIXEL_SIZE"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].builtIns["POINT_COORD"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].canDiscard = true;
    m_ShaderModes[SHADER_CANVAS_ITEM].functions["light"].mainFunction = true;

    // canvasitem render modes
    {
        m_ShaderModes[SHADER_CANVAS_ITEM].modes.push_back({"skip_vertex_transform"});
        m_ShaderModes[SHADER_CANVAS_ITEM].modes.push_back(
            {"blend", "mix", "add", "sub", "mul", "premul_alpha", "disabled"});
        m_ShaderModes[SHADER_CANVAS_ITEM].modes.push_back({"unshaded"});
        m_ShaderModes[SHADER_CANVAS_ITEM].modes.push_back({"light_only"});
        m_ShaderModes[SHADER_CANVAS_ITEM].modes.push_back({"world_vertex_coords"});
    }

    /************ PARTICLES **************************/

    m_ShaderModes[SHADER_PARTICLES].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["constants"].builtIns["PI"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_PARTICLES].functions["constants"].builtIns["TAU"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_PARTICLES].functions["constants"].builtIns["E"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});

    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["COLOR"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["VELOCITY"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["MASS"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["ACTIVE"] =
        ShaderLanguage::TYPE_BOOL;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["CUSTOM"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA1"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA2"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA3"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA4"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA5"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["USERDATA6"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["TRANSFORM"] =
        ShaderLanguage::TYPE_MAT4;
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["LIFETIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["DELTA"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["NUMBER"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["INDEX"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["EMISSION_TRANSFORM"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["EMITTER_VELOCITY"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["INTERPOLATE_TO_END"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RANDOM_SEED"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["FLAG_EMIT_POSITION"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["FLAG_EMIT_ROT_SCALE"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["FLAG_EMIT_VELOCITY"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["FLAG_EMIT_COLOR"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["FLAG_EMIT_CUSTOM"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RESTART_POSITION"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RESTART_ROT_SCALE"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RESTART_VELOCITY"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RESTART_COLOR"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["RESTART_CUSTOM"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].builtIns["AMOUNT_RATIO"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["start"].mainFunction = true;

    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["COLOR"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["VELOCITY"] =
        ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["MASS"] =
        ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["ACTIVE"] =
        ShaderLanguage::TYPE_BOOL;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["RESTART"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["CUSTOM"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA1"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA2"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA3"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA4"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA5"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["USERDATA6"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["TRANSFORM"] =
        ShaderLanguage::TYPE_MAT4;
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["LIFETIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["DELTA"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["NUMBER"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["INDEX"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["EMISSION_TRANSFORM"] =
        constt(ShaderLanguage::TYPE_MAT4);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["EMITTER_VELOCITY"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["INTERPOLATE_TO_END"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["RANDOM_SEED"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["FLAG_EMIT_POSITION"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["FLAG_EMIT_ROT_SCALE"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["FLAG_EMIT_VELOCITY"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["FLAG_EMIT_COLOR"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["FLAG_EMIT_CUSTOM"] =
        constt(ShaderLanguage::TYPE_UINT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["COLLIDED"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["COLLISION_NORMAL"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["COLLISION_DEPTH"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["ATTRACTOR_FORCE"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].builtIns["AMOUNT_RATIO"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_PARTICLES].functions["process"].mainFunction = true;

    {
        ShaderLanguage::StageFunctionInfo emitVertexFunc;
        emitVertexFunc.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("xform", ShaderLanguage::TYPE_MAT4));
        emitVertexFunc.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("velocity", ShaderLanguage::TYPE_VEC3));
        emitVertexFunc.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("color", ShaderLanguage::TYPE_VEC4));
        emitVertexFunc.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("custom", ShaderLanguage::TYPE_VEC4));
        emitVertexFunc.arguments.push_back(
            ShaderLanguage::StageFunctionInfo::Argument("flags", ShaderLanguage::TYPE_UINT));
        emitVertexFunc.returnType = ShaderLanguage::TYPE_BOOL; // whether it could emit
        m_ShaderModes[SHADER_PARTICLES].functions["start"].stageFunctions["emit_subparticle"] =
            emitVertexFunc;
        m_ShaderModes[SHADER_PARTICLES].functions["process"].stageFunctions["emit_subparticle"] =
            emitVertexFunc;
    }

    // particles render modes
    {
        m_ShaderModes[SHADER_PARTICLES].modes.push_back({"collision_use_scale"});
        m_ShaderModes[SHADER_PARTICLES].modes.push_back({"disable_force"});
        m_ShaderModes[SHADER_PARTICLES].modes.push_back({"disable_velocity"});
        m_ShaderModes[SHADER_PARTICLES].modes.push_back({"keep_data"});
    }

    /************ SKY **************************/

    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["constants"].builtIns["PI"] = constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_SKY].functions["constants"].builtIns["TAU"] = constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_SKY].functions["constants"].builtIns["E"] = constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["POSITION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["RADIANCE"] =
        constt(ShaderLanguage::TYPE_SAMPLERCUBE);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["AT_HALF_RES_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["AT_QUARTER_RES_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["AT_CUBEMAP_PASS"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT0_ENABLED"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT0_DIRECTION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT0_ENERGY"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT0_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT0_SIZE"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT1_ENABLED"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT1_DIRECTION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT1_ENERGY"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT1_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT1_SIZE"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT2_ENABLED"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT2_DIRECTION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT2_ENERGY"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT2_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT2_SIZE"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT3_ENABLED"] =
        constt(ShaderLanguage::TYPE_BOOL);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT3_DIRECTION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT3_ENERGY"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT3_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["global"].builtIns["LIGHT3_SIZE"] =
        constt(ShaderLanguage::TYPE_FLOAT);

    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["COLOR"] = ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["ALPHA"] = ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["EYEDIR"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["SCREEN_UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["SKY_COORDS"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["HALF_RES_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["QUARTER_RES_COLOR"] =
        constt(ShaderLanguage::TYPE_VEC4);
    m_ShaderModes[SHADER_SKY].functions["sky"].builtIns["FOG"] = ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_SKY].functions["sky"].mainFunction = true;

    // sky render modes
    {
        m_ShaderModes[SHADER_SKY].modes.push_back({"use_half_res_pass"});
        m_ShaderModes[SHADER_SKY].modes.push_back({"use_quarter_res_pass"});
        m_ShaderModes[SHADER_SKY].modes.push_back({"disable_fog"});
        m_ShaderModes[SHADER_SKY].modes.push_back({"use_debanding"});
    }

    /************ FOG **************************/

    m_ShaderModes[SHADER_FOG].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_FOG].functions["constants"].builtIns["PI"] = constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_FOG].functions["constants"].builtIns["TAU"] = constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_FOG].functions["constants"].builtIns["E"] = constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});

    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["WORLD_POSITION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["OBJECT_POSITION"] =
        constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["UVW"] = constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["SIZE"] = constt(ShaderLanguage::TYPE_VEC3);
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["SDF"] = constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["ALBEDO"] = ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["DENSITY"] = ShaderLanguage::TYPE_FLOAT;
    m_ShaderModes[SHADER_FOG].functions["fog"].builtIns["EMISSION"] = ShaderLanguage::TYPE_VEC3;
    m_ShaderModes[SHADER_FOG].functions["fog"].mainFunction = true;

    /************ TEXTURE_BLIT **************************/

    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["global"].builtIns["TIME"] =
        constt(ShaderLanguage::TYPE_FLOAT);
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["constants"].builtIns["PI"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {piScalar});
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["constants"].builtIns["TAU"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {tauScalar});
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["constants"].builtIns["E"] =
        constvt(ShaderLanguage::TYPE_FLOAT, {eScalar});

    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["FRAGCOORD"] =
        constt(ShaderLanguage::TYPE_VEC4);

    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["UV"] =
        constt(ShaderLanguage::TYPE_VEC2);
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["MODULATE"] =
        constt(ShaderLanguage::TYPE_VEC4);

    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["COLOR0"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["COLOR1"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["COLOR2"] =
        ShaderLanguage::TYPE_VEC4;
    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].builtIns["COLOR3"] =
        ShaderLanguage::TYPE_VEC4;

    m_ShaderModes[SHADER_TEXTURE_BLIT].functions["blit"].mainFunction = true;

    // Texture Blit Modes
    {
        m_ShaderModes[SHADER_TEXTURE_BLIT].modes.push_back(
            {"blend", "mix", "add", "sub", "mul", "disabled", "premul_alpha"});
    }

    // In the order of ShaderMode.
    m_ShaderTypesList.push_back("spatial");
    m_ShaderTypesList.push_back("canvas_item");
    m_ShaderTypesList.push_back("particles");
    m_ShaderTypesList.push_back("sky");
    m_ShaderTypesList.push_back("fog");
    m_ShaderTypesList.push_back("texture_blit");
    RUNIC_SHADER_FAIL_COND(m_ShaderTypesList.size() != SHADER_MAX);

    for (const std::string &type : m_ShaderTypesList) {
        m_ShaderTypes.insert(type);
    }
}

} // namespace Runic::Renderer::Detail
