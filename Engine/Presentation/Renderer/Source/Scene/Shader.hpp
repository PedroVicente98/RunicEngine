#pragma once

/**************************************************************************/
/*  shader.h                                                              */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), scene/resources/shader.h, servers/rendering/rendering_server_default.h (shader_create_from_code, material_create_from_shader, free_rid); rewritten in Runic types.

// Godot's Shader resource (REN-6 checkpoint 1, step 6, part 6): a shader's code in Godot's shading language, the mode
// its shader_type gives, the preprocessor run at the scene's level so the files it includes are known, the server's
// shader made when first asked for, the default textures of its sampler uniforms and the list of its parameters.
// ShaderMaterial draws with it (Scene/Material.hpp). Godot's scene resources reach the server through its singleton;
// here they are given a ResourceServer (D142): the material storage (RSG::material_storage), the texture storage (what
// Godot's Texture resources know of themselves: their size, type and path), the utilities that free (free_rid) and
// the loader of the #include files (Godot's ResourceLoader), with the project settings and Engine::is_editor_hint the
// resources read. Godot's Resource is not taken (D143): its path is the shader's own (set_path, which the shader gives
// the server as its path hint), emit_changed is a revision that counts the changes, and a ShaderInclude resource is a
// path the loader resolves: the shader keeps the paths its code includes (include_dependencies), and whoever watches
// those files calls DependencyChanged, as Godot's ShaderInclude's changed signal does. A texture is the texture
// storage's RID (Godot's Ref<Texture>, D143). inspect_native_shader_code calls the editor's shader source visualizer
// through the scene tree; it comes with the material editor (slice 18), named in place. Godot's _update_shader and
// is_text_shader are virtual for VisualShader, which is excluded (the parity table's VisualShader row): they are
// Godot's base ones here. The class documentation the editor's help builds from a uniform's comment (TOOLS_ENABLED)
// comes with the editor too. The ClassDB bindings and their compatibility methods (shader.compat.inc) are not taken.
// Contract: ARCHITECTURE.md.

#include "Rid.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderCommon.hpp"

#include <cstdint>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class RendererMaterialStorage;
class RendererUtilities;
class TextureStorage;

// What Godot's scene resources reach through RenderingServer::get_singleton() and the engine's globals (D142). The
// facade gives it, on the server's thread (D139), so the server's calls go straight to the storages as they do on
// Godot's server thread.
struct ResourceServer {
    RendererMaterialStorage &materialStorage; // RSG::material_storage: the shader and material calls
    TextureStorage &textureStorage;           // a texture's size, type and path, which Godot's Texture resources know
    RendererUtilities &utilities;             // RSG::utilities: free_rid
    ShaderIncludeLoader includeLoader;        // the preprocessor's #include files (Godot's ResourceLoader)
    bool editorHint = false;                  // Engine::is_editor_hint()
    bool usePhysicalLightUnits = false;       // rendering/lights_and_shadows/use_physical_light_units

    // Godot's RenderingServerDefault::shader_create_from_code: a shader allocated, initialized, given its path hint and
    // its code.
    Core::Rid ShaderCreateFromCode(const std::string &code, const std::string &pathHint = {});
    // Godot's RenderingServerDefault::material_create_from_shader: a material allocated, initialized, given its next
    // pass, render priority and shader.
    Core::Rid MaterialCreateFromShader(Core::Rid nextPass, int renderPriority, Core::Rid shader);
    // Godot's RenderingServerDefault::free_rid for a shader or a material (the utilities find its storage).
    void FreeRid(Core::Rid rid);
};

class Shader {
  public:
    // Must be kept in sync with the List<String> of shader types in `servers/rendering/shader_types.cpp`.
    enum Mode { MODE_SPATIAL, MODE_CANVAS_ITEM, MODE_PARTICLES, MODE_SKY, MODE_FOG, MODE_TEXTURE_BLIT, MODE_MAX };

  private:
    ResourceServer &m_Server;
    mutable Core::Rid m_ShaderRid;
    mutable std::string m_PreprocessedCode;
    mutable std::mutex m_ShaderRidMutex;
    Mode m_Mode = MODE_SPATIAL;

    std::set<std::string> m_IncludeDependencies; // Godot's HashSet<Ref<ShaderInclude>>: the included files' paths
    std::string m_Code;
    std::string m_IncludePath;
    // Godot's HashMap<StringName, HashMap<int, Ref<Texture>>>, with the names in the order Godot's map lists them.
    std::unordered_map<std::string, std::map<int, Core::Rid>> m_DefaultTextures;
    std::vector<std::string> m_DefaultTextureOrder;

    std::string m_Path;                  // Resource::get_path
    std::uint64_t m_ChangedRevision = 0; // Resource::emit_changed

    void CheckShaderRid() const;
    void Recompile();
    void UpdateShader() const; // used for visual shader

  public:
    explicit Shader(ResourceServer &server);
    ~Shader();
    Shader(const Shader &) = delete;
    Shader &operator=(const Shader &) = delete;

    // void set_mode(Mode p_mode);
    Mode GetMode() const;

    // Resource::set_path, which the shader gives the server as its path hint.
    void SetPath(const std::string &path);
    const std::string &GetPath() const { return m_Path; }
    void SetIncludePath(const std::string &path);
    void SetCode(const std::string &code);
    std::string GetCode() const;

    // inspect_native_shader_code: the editor's (slice 18), named in place.

    void GetShaderUniformList(std::vector<PropertyInfo> *params, bool getGroups = false) const;

    void SetDefaultTextureParameter(const std::string &name, Core::Rid texture, int index = 0);
    Core::Rid GetDefaultTextureParameter(const std::string &name, int index = 0) const;
    void GetDefaultTextureParameterList(std::vector<std::string> *outTextures) const;

    bool IsTextShader() const;

    Core::Rid GetRid() const;

    // Runic's: the paths of the files the code includes (Godot's include_dependencies), and what Godot's
    // ShaderInclude::changed calls (_dependency_changed): preprocess and compile the code again. Whoever watches the
    // files calls it.
    const std::set<std::string> &GetIncludeDependencies() const { return m_IncludeDependencies; }
    void DependencyChanged();

    // How many times the resource emitted changed (Resource::emit_changed).
    std::uint64_t GetChangedRevision() const { return m_ChangedRevision; }
};

} // namespace Runic::Renderer::Detail
