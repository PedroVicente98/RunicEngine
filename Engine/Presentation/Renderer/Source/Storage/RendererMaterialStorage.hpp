#pragma once
/**************************************************************************/
/*  material_storage.h                                                    */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/storage/material_storage.h; rewritten in Runic types.
// Godot's RendererMaterialStorage, the interface the material storage implements (MaterialStorage.hpp): the global
// shader parameters and the instance parameters' slots in their buffer, the shaders and the materials. Godot's
// StringName is a std::string, its Variant the typed shader value (ShaderValue.hpp), its List a std::vector, its
// HashSet a std::unordered_set, its PropertyInfo Shaders/PropertyInfo.hpp's. Contract: ARCHITECTURE.md.

#include "RenderingServerEnums.hpp"
#include "Rid.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Shaders/ShaderRd.hpp"
#include "Storage/RendererUtilities.hpp"

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class RendererMaterialStorage {
  public:
    virtual ~RendererMaterialStorage() {}

    /* GLOBAL SHADER UNIFORM API */
    virtual void GlobalShaderParameterAdd(const std::string &name, RSE::GlobalShaderParameterType type,
                                          const ShaderValue &value) = 0;
    virtual void GlobalShaderParameterRemove(const std::string &name) = 0;
    virtual std::vector<std::string> GlobalShaderParameterGetList() const = 0;

    virtual void GlobalShaderParameterSet(const std::string &name, const ShaderValue &value) = 0;
    virtual void GlobalShaderParameterSetOverride(const std::string &name, const ShaderValue &value) = 0;
    virtual ShaderValue GlobalShaderParameterGet(const std::string &name) const = 0;
    virtual RSE::GlobalShaderParameterType GlobalShaderParameterGetType(const std::string &name) const = 0;

    virtual void GlobalShaderParametersLoadSettings(bool loadTextures = true) = 0;
    virtual void GlobalShaderParametersClear() = 0;

    virtual std::int32_t GlobalShaderParametersInstanceAllocate(Core::Rid instance) = 0;
    virtual void GlobalShaderParametersInstanceFree(Core::Rid instance) = 0;
    virtual void GlobalShaderParametersInstanceUpdate(Core::Rid instance, int index, const ShaderValue &value,
                                                      int flagsCount = 0) = 0;

    /* SHADER API */
    virtual Core::Rid ShaderAllocate() = 0;
    virtual void ShaderInitialize(Core::Rid rid, bool embedded = true) = 0;
    virtual void ShaderFree(Core::Rid rid) = 0;

    virtual void ShaderSetCode(Core::Rid shader, const std::string &code) = 0;
    virtual void ShaderSetPathHint(Core::Rid shader, const std::string &path) = 0;
    virtual std::string ShaderGetCode(Core::Rid shader) const = 0;
    virtual void GetShaderParameterList(Core::Rid shader, std::vector<PropertyInfo> *paramList) const = 0;

    virtual void ShaderSetDefaultTextureParameter(Core::Rid shader, const std::string &name, Core::Rid texture,
                                                  int index) = 0;
    virtual Core::Rid ShaderGetDefaultTextureParameter(Core::Rid shader, const std::string &name, int index) const = 0;
    virtual ShaderValue ShaderGetParameterDefault(Core::Rid material, const std::string &param) const = 0;

    virtual ShaderNativeSourceCode ShaderGetNativeSourceCode(Core::Rid shader) const = 0;
    virtual void ShaderEmbeddedSetLock() = 0;
    virtual const std::unordered_set<Core::Rid> &ShaderEmbeddedSetGet() const = 0;
    virtual void ShaderEmbeddedSetUnlock() = 0;

    /* MATERIAL API */

    virtual Core::Rid MaterialAllocate() = 0;
    virtual void MaterialInitialize(Core::Rid rid) = 0;
    virtual void MaterialFree(Core::Rid rid) = 0;

    virtual void MaterialSetRenderPriority(Core::Rid material, int priority) = 0;
    virtual void MaterialSetShader(Core::Rid shaderMaterial, Core::Rid shader) = 0;

    virtual void MaterialSetParam(Core::Rid material, const std::string &param, const ShaderValue &value) = 0;
    virtual ShaderValue MaterialGetParam(Core::Rid material, const std::string &param) const = 0;

    virtual void MaterialSetNextPass(Core::Rid material, Core::Rid nextMaterial) = 0;

    virtual bool MaterialIsAnimated(Core::Rid material) = 0;
    virtual bool MaterialCastsShadows(Core::Rid material) = 0;
    virtual RSE::CullMode MaterialGetCullMode(Core::Rid material) const = 0;

    struct InstanceShaderParam {
        PropertyInfo info;
        int index;
        ShaderValue defaultValue;
    };

    virtual void MaterialGetInstanceShaderParameters(Core::Rid material,
                                                     std::vector<InstanceShaderParam> *parameters) = 0;

    virtual void MaterialUpdateDependency(Core::Rid material, DependencyTracker *instance) = 0;
};

} // namespace Runic::Renderer::Detail
