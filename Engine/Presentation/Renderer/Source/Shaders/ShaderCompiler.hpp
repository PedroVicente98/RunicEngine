#pragma once
/**************************************************************************/
/*  shader_compiler.h                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_compiler.h; rewritten in Runic types.

#include "Shaders/ShaderLanguage.hpp"
#include <cstdint>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class MaterialStorage;

class ShaderCompiler {
  public:
    enum Stage {
        STAGE_VERTEX,
        STAGE_FRAGMENT,
        STAGE_COMPUTE,
        STAGE_RAYGEN,
        STAGE_ANY_HIT,
        STAGE_CLOSEST_HIT,
        STAGE_MISS,
        STAGE_INTERSECTION,
        STAGE_MAX
    };

    struct IdentifierActions {
        std::unordered_map<std::string, Stage> entryPointStages;

        std::unordered_map<std::string, std::pair<int *, int>> renderModeValues;
        std::unordered_map<std::string, bool *> renderModeFlags;
        std::unordered_map<std::string, bool *> usageFlagPointers;
        std::unordered_map<std::string, bool *> writeFlagPointers;
        std::unordered_map<std::string, std::pair<int *, int>> stencilModeValues;
        int *stencilReference = nullptr;

        std::unordered_map<std::string, ShaderLanguage::ShaderNode::Uniform> *uniforms = nullptr;
    };

    struct GeneratedCode {
        std::vector<std::string> defines;
        struct Texture {
            std::string name;
            ShaderLanguage::DataType type = ShaderLanguage::DataType::TYPE_VOID;
            ShaderLanguage::ShaderNode::Uniform::Hint hint =
                ShaderLanguage::ShaderNode::Uniform::Hint::HINT_NONE;
            bool useColor = false;
            ShaderLanguage::TextureFilter filter = ShaderLanguage::TextureFilter::FILTER_DEFAULT;
            ShaderLanguage::TextureRepeat repeat = ShaderLanguage::TextureRepeat::REPEAT_DEFAULT;
            bool global = false;
            int arraySize = 0;
        };

        std::vector<Texture> textureUniforms;

        std::vector<std::uint32_t> uniformOffsets;
        std::uint32_t uniformTotalSize = 0;
        std::string uniforms;
        std::string stageGlobals[STAGE_MAX];

        std::unordered_map<std::string, std::string> code;

        bool usesGlobalTextures = false;
        bool usesFragmentTime = false;
        bool usesVertexTime = false;
        bool usesScreenTextureMipmaps = false;
        bool usesScreenTexture = false;
        bool usesDepthTexture = false;
        bool usesNormalRoughnessTexture = false;
    };

    struct DefaultIdentifierActions {
        std::unordered_map<std::string, std::string> renames;
        std::unordered_map<std::string, std::string> renderModeDefines;
        std::unordered_map<std::string, std::string> stencilModeDefines;
        std::unordered_map<std::string, std::string> usageDefines;
        std::unordered_map<std::string, std::string> customSamplers;
        ShaderLanguage::TextureFilter defaultFilter = ShaderLanguage::TextureFilter::FILTER_NEAREST;
        ShaderLanguage::TextureRepeat defaultRepeat = ShaderLanguage::TextureRepeat::REPEAT_DISABLE;
        int baseTextureBindingIndex = 0;
        int textureLayoutSet = 0;
        std::string baseUniformString;
        std::string globalBufferArrayVariable;
        bool globalBufferArrayIsTexture = false; // 4.8: read the global table through a function, buffer(index)
        std::string instanceUniformIndexVariable;
        std::uint32_t baseVaryingIndex = 0;
        bool applyLuminanceMultiplier = false;
        bool checkMultiviewSamplers = false;
    };

  private:
    ShaderLanguage m_Parser;

    std::string GetSamplerName(ShaderLanguage::TextureFilter filter,
                               ShaderLanguage::TextureRepeat repeat);

    void DumpFunctionDeps(const ShaderLanguage::ShaderNode *node, const std::string &forFunc,
                          const std::unordered_map<std::string, std::string> &funcCode,
                          std::string &outToAdd, std::unordered_set<std::string> &added);
    std::string DumpNodeCode(const ShaderLanguage::Node *node, int level, GeneratedCode &outGenCode,
                             IdentifierActions &actions,
                             const DefaultIdentifierActions &defaultActions, bool assigning,
                             bool scope = true);

    const ShaderLanguage::ShaderNode *m_Shader = nullptr;
    const ShaderLanguage::FunctionNode *m_Function = nullptr;
    std::string m_CurrentFuncName;
    std::string m_TimeName;
    std::unordered_set<std::string> m_TextureFunctions;

    std::unordered_set<std::string> m_UsedNameDefines;
    std::unordered_set<std::string> m_UsedFlagPointers;
    std::unordered_set<std::string> m_UsedRmodeDefines;
    std::unordered_set<std::string> m_UsedSmodeDefines;
    std::unordered_set<std::string> m_InternalFunctions;
    std::unordered_set<std::string> m_FragmentVaryings;

    DefaultIdentifierActions m_Actions;
    ShaderDiagnostic m_Diagnostic;

    // Godot's RSG::material_storage, whose global shader parameters the parser checks a global uniform against (in
    // the editor only); none until the renderer gives it (D110).
    MaterialStorage *m_MaterialStorage = nullptr;

    // Godot's _get_global_shader_uniform_type: a global shader parameter's type in the shading language.
    ShaderLanguage::DataType GetGlobalShaderUniformType(const std::string &name);

  public:
    ShaderStatus Compile(ShaderMode mode, const std::string &code, IdentifierActions *actions,
                         const std::string &path, GeneratedCode &outGenCode);

    // Where and why the last Compile failed (empty after a success).
    const ShaderDiagnostic &GetDiagnostic() const { return m_Diagnostic; }
    const std::list<ShaderWarning> &GetWarnings() const { return m_Parser.GetWarnings(); }

    void Initialize(DefaultIdentifierActions actions);
    // The material storage whose global shader parameters Compile checks global uniforms against, in the editor.
    void SetMaterialStorage(MaterialStorage *materialStorage) { m_MaterialStorage = materialStorage; }
    ShaderCompiler();
};

} // namespace Runic::Renderer::Detail
