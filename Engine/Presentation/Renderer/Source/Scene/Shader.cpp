/**************************************************************************/
/*  shader.cpp                                                            */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/shader.cpp, servers/rendering/rendering_server_default.h (shader_create_from_code, material_create_from_shader), servers/rendering/rendering_server_default.cpp (_free); rewritten in Runic types.

// Godot's Shader resource, and the server's calls the scene's resources make: see Shader.hpp.

#include "Scene/Shader.hpp"

#include "Shaders/ShaderLanguage.hpp"
#include "Shaders/ShaderPreprocessor.hpp"
#include "Shaders/ShaderTypes.hpp"
#include "Storage/RendererMaterialStorage.hpp"
#include "Storage/RendererUtilities.hpp"

#include <algorithm>

namespace Runic::Renderer::Detail {

namespace {

// A shader made for a scene resource is not one of the server's embedded shaders.
constexpr bool kNotEmbedded = false;

} // namespace

Core::Rid ResourceServer::ShaderCreateFromCode(const std::string &code, const std::string &pathHint) {
    // The caller is on the server's thread (D139): Godot's command queue has nothing to flush.
    Core::Rid shader = materialStorage.ShaderAllocate();
    materialStorage.ShaderInitialize(shader, kNotEmbedded);
    materialStorage.ShaderSetPathHint(shader, pathHint);
    materialStorage.ShaderSetCode(shader, code);
    return shader;
}

Core::Rid ResourceServer::MaterialCreateFromShader(Core::Rid nextPass, int renderPriority, Core::Rid shader) {
    Core::Rid material = materialStorage.MaterialAllocate();
    materialStorage.MaterialInitialize(material);
    materialStorage.MaterialSetNextPass(material, nextPass);
    materialStorage.MaterialSetRenderPriority(material, renderPriority);
    materialStorage.MaterialSetShader(material, shader);
    return material;
}

void ResourceServer::FreeRid(Core::Rid rid) {
    if (rid.IsNull()) [[unlikely]] {
        return;
    }
    // A shader or a material is the utilities' to free; the canvas, viewport and scene frees that follow in Godot's
    // _free find neither.
    if (utilities.Free(rid)) {
        return;
    }
}

Shader::Mode Shader::GetMode() const { return m_Mode; }

void Shader::CheckShaderRid() const {
    std::lock_guard lock(m_ShaderRidMutex);
    if (m_ShaderRid.IsNull() && !m_PreprocessedCode.empty()) {
        m_ShaderRid = m_Server.ShaderCreateFromCode(m_PreprocessedCode, GetPath());
        m_PreprocessedCode = std::string();
    }
}

void Shader::DependencyChanged() {
    // Preprocess and compile the code again because a dependency has changed. It also calls emit_changed() for us.
    Recompile();
}

void Shader::Recompile() { SetCode(GetCode()); }

void Shader::SetPath(const std::string &path) {
    m_Path = path;

    if (m_ShaderRid.IsValid()) {
        m_Server.materialStorage.ShaderSetPathHint(m_ShaderRid, path);
    }
}

void Shader::SetIncludePath(const std::string &path) {
    // Used only if the shader does not have a resource path set,
    // for example during loading stage or when created by code.
    m_IncludePath = path;
}

void Shader::SetCode(const std::string &code) {
    // (Godot disconnects from its include resources' changed signal here: the paths need no disconnecting.)

    m_Code = code;
    m_PreprocessedCode = code;

    {
        std::string path = GetPath();
        if (path.empty()) {
            path = m_IncludePath;
        }
        // Preprocessor must run here and not in the server because:
        // 1) Need to keep track of include dependencies at resource level
        // 2) Server does not do interaction with Resource filetypes, this is a scene level feature.
        std::set<std::string> newIncludeDependencies;
        ShaderPreprocessor preprocessor(m_Server.includeLoader);
        ShaderStatus result = preprocessor.Preprocess(code, path, m_PreprocessedCode, &newIncludeDependencies);
        if (result == ShaderStatus::Ok) {
            // This ensures previous include resources are not freed and then re-loaded during parse (which would make
            // compiling slower)
            m_IncludeDependencies = newIncludeDependencies;
        }
    }

    // Try to get the shader type from the final, fully preprocessed shader code.
    std::string type = ShaderLanguage::GetShaderType(m_PreprocessedCode);

    // Godot compares the type with canvas_item, particles, sky, fog and texture_blit, the names of shader_types.cpp's
    // list, which Mode follows; any other type is spatial.
    const std::list<std::string> &types = ShaderTypes::Get().GetTypesList();
    const auto found = std::find(types.begin(), types.end(), type);
    if (found != types.end()) {
        m_Mode = Mode(std::distance(types.begin(), found));
    } else {
        m_Mode = MODE_SPATIAL;
    }

    // (Godot connects to the include resources' changed signal here: DependencyChanged stands for it.)

    if (m_ShaderRid.IsValid()) {
        m_Server.materialStorage.ShaderSetCode(m_ShaderRid, m_PreprocessedCode);
        m_PreprocessedCode = std::string();
    }

    m_ChangedRevision++; // emit_changed()
}

std::string Shader::GetCode() const {
    UpdateShader();
    return m_Code;
}

void Shader::GetShaderUniformList(std::vector<PropertyInfo> *params, bool getGroups) const {
    UpdateShader();
    CheckShaderRid();

    std::vector<PropertyInfo> local;
    m_Server.materialStorage.GetShaderParameterList(m_ShaderRid, &local);

    // (TOOLS_ENABLED: the editor's help documents each uniform from its comment; it comes with the editor.)

    for (PropertyInfo &pi : local) {
        bool isGroup = pi.usage == PROPERTY_USAGE_GROUP || pi.usage == PROPERTY_USAGE_SUBGROUP;
        if (!getGroups && isGroup) {
            continue;
        }
        if (!isGroup) {
            if (m_DefaultTextures.contains(pi.name)) { // do not show default textures
                continue;
            }
        }
        if (params) {
            // small little hack
            if (pi.type == ShaderValue::RID) {
                pi.type = ShaderValue::OBJECT;
            }
            params->push_back(pi);
        }
    }
}

Core::Rid Shader::GetRid() const {
    UpdateShader();
    CheckShaderRid();

    return m_ShaderRid;
}

void Shader::SetDefaultTextureParameter(const std::string &name, Core::Rid texture, int index) {
    CheckShaderRid();

    if (texture.IsValid()) {
        if (!m_DefaultTextures.contains(name)) {
            m_DefaultTextures[name] = std::map<int, Core::Rid>();
            m_DefaultTextureOrder.push_back(name);
        }
        m_DefaultTextures[name][index] = texture;
        m_Server.materialStorage.ShaderSetDefaultTextureParameter(m_ShaderRid, name, texture, index);
    } else {
        if (m_DefaultTextures.contains(name) && m_DefaultTextures[name].contains(index)) {
            m_DefaultTextures[name].erase(index);

            if (m_DefaultTextures[name].empty()) {
                m_DefaultTextures.erase(name);
                std::erase(m_DefaultTextureOrder, name);
            }
        }
        m_Server.materialStorage.ShaderSetDefaultTextureParameter(m_ShaderRid, name, Core::Rid(), index);
    }

    m_ChangedRevision++; // emit_changed()
}

Core::Rid Shader::GetDefaultTextureParameter(const std::string &name, int index) const {
    const auto textures = m_DefaultTextures.find(name);
    if (textures != m_DefaultTextures.end() && textures->second.contains(index)) {
        return textures->second.at(index);
    }
    return Core::Rid();
}

void Shader::GetDefaultTextureParameterList(std::vector<std::string> *outTextures) const {
    for (const std::string &name : m_DefaultTextureOrder) {
        outTextures->push_back(name);
    }
}

bool Shader::IsTextShader() const { return true; }

void Shader::UpdateShader() const {
    // Base implementation does nothing.
}

Shader::Shader(ResourceServer &server) : m_Server(server) {
    // Shader RID will be empty until it is required.
}

Shader::~Shader() {
    if (m_ShaderRid.IsValid()) {
        m_Server.FreeRid(m_ShaderRid);
    }
}

} // namespace Runic::Renderer::Detail
