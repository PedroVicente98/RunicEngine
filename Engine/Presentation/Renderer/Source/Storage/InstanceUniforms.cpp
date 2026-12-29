/**************************************************************************/
/*  instance_uniforms.cpp                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/instance_uniforms.cpp; rewritten in Runic types.
#include "Storage/InstanceUniforms.hpp"

#include "Device/ErrorChecks.hpp"

#include <algorithm>
#include <string_view>

namespace Runic::Renderer::Detail {

namespace {

constexpr std::string_view kErrorArea = "instance uniforms";

// _init_param's flags: the length of a PROPERTY_HINT_FLAGS hint string ("x,y", "x,y,z", "x,y,z,w") and the bvec flags
// count each one gives (the material storage's instance update reads 1, 2 and 3 as bvec2, bvec3 and bvec4).
constexpr std::size_t kTwoFlagsHintLength = 3;
constexpr std::size_t kThreeFlagsHintLength = 5;
constexpr std::size_t kFourFlagsHintLength = 7;
constexpr std::int32_t kBvec2Flags = 1;
constexpr std::int32_t kBvec3Flags = 2;
constexpr std::int32_t kBvec4Flags = 3;

} // namespace

void InstanceUniforms::Free(RendererMaterialStorage &materialStorage, Core::Rid self) {
    RUNIC_ERR_FAIL_COND(self.IsNull());

    if (IsAllocated()) {
        materialStorage.GlobalShaderParametersInstanceFree(self);
        m_Location = kUnallocated;
    }

    InvalidateItems();
}

void InstanceUniforms::MaterialsStart() { InvalidateItems(); }

void InstanceUniforms::MaterialsAppend(RendererMaterialStorage &materialStorage, Core::Rid material) {
    RUNIC_ERR_FAIL_COND(material.IsNull());

    std::vector<RendererMaterialStorage::InstanceShaderParam> params;
    materialStorage.MaterialGetInstanceShaderParameters(material, &params);

    for (const RendererMaterialStorage::InstanceShaderParam &srcp : params) {
        const std::string name = srcp.info.name;
        if (const auto ptr = m_Parameters.find(name); ptr != m_Parameters.end()) {
            if (!ptr->second.IsValid()) {
                InitParam(ptr->second, srcp);
            } else if (ptr->second.index != srcp.index) {
                RUNIC_WARN_PRINT("More than one material in instance export the same instance shader uniform '" +
                                 srcp.info.name +
                                 "', but they do it with different indices. Only the first one (in order) will "
                                 "display correctly.");
            } else if (ptr->second.info.type != srcp.info.type) {
                RUNIC_WARN_PRINT("More than one material in instance export the same instance shader uniform '" +
                                 srcp.info.name +
                                 "', but they do it with different data types. Only the first one (in order) will "
                                 "display correctly.");
            }
        } else {
            Item i;
            InitParam(i, srcp);
            m_Parameters[name] = i;
        }
    }
}

bool InstanceUniforms::MaterialsFinish(RendererMaterialStorage &materialStorage, Core::Rid self) {
    RUNIC_ERR_FAIL_COND_V(self.IsNull(), false);

    if (m_Parameters.empty()) {
        if (IsAllocated()) {
            Free(materialStorage, self);
            return true;
        }
        return false;
    }

    const bool shouldAlloc = !IsAllocated();
    if (shouldAlloc) {
        m_Location = materialStorage.GlobalShaderParametersInstanceAllocate(self);
    }

    for (auto &[name, i] : m_Parameters) {
        if (i.IsValid()) {
            materialStorage.GlobalShaderParametersInstanceUpdate(self, i.index, i.value, i.flags);
        }
    }

    return shouldAlloc;
}

ShaderValue InstanceUniforms::Get(const std::string &name) const {
    if (const auto ptr = m_Parameters.find(name); ptr != m_Parameters.end()) {
        return ptr->second.value;
    }
    return ShaderValue();
}

void InstanceUniforms::Set(RendererMaterialStorage &materialStorage, Core::Rid self, const std::string &name,
                           const ShaderValue &value) {
    RUNIC_ERR_FAIL_COND(self.IsNull());
    RUNIC_ERR_FAIL_COND(value.GetType() == ShaderValue::OBJECT);

    if (const auto ptr = m_Parameters.find(name); ptr != m_Parameters.end()) {
        ptr->second.value = value;
        if (ptr->second.IsValid()) {
            materialStorage.GlobalShaderParametersInstanceUpdate(self, ptr->second.index, ptr->second.value,
                                                                 ptr->second.flags);
        }
    } else {
        Item i; // Initialize in materials_finish.
        i.value = value;
        m_Parameters[name] = i;
    }
}

ShaderValue InstanceUniforms::GetDefault(const std::string &name) const {
    if (const auto ptr = m_Parameters.find(name); ptr != m_Parameters.end()) {
        return ptr->second.defaultValue;
    }
    return ShaderValue();
}

void InstanceUniforms::GetPropertyList(std::vector<PropertyInfo> &parameters) const {
    std::vector<std::string> names;
    // Invalid items won't be saved, but will remain in memory in case of shader compilation failure.
    for (const auto &[name, item] : m_Parameters) {
        if (item.IsValid()) {
            names.push_back(name);
        }
    }

    std::sort(names.begin(), names.end());

    for (const std::string &n : names) {
        const PropertyInfo pinfo = m_Parameters.at(n).info;
        parameters.push_back(pinfo);
    }
}

void InstanceUniforms::InitParam(Item &item, const RendererMaterialStorage::InstanceShaderParam &param) const {
    item.index = param.index;
    item.flags = 0;
    item.info = param.info;
    item.defaultValue = param.defaultValue;

    if (item.defaultValue.GetType() == ShaderValue::NIL) {
        item.defaultValue = ShaderValue::Construct(item.info.type);
    }

    if (item.value.GetType() == ShaderValue::NIL) {
        item.value = item.defaultValue;
    }

    if (item.info.hint == PROPERTY_HINT_FLAGS) {
        // HACK: Detect boolean flags count and prevent overhead.
        switch (item.info.hintString.length()) {
        case kTwoFlagsHintLength: // "x,y"
            item.flags = kBvec2Flags;
            break;
        case kThreeFlagsHintLength: // "x,y,z"
            item.flags = kBvec3Flags;
            break;
        case kFourFlagsHintLength: // "x,y,z,w"
            item.flags = kBvec4Flags;
            break;
        }
    }
}

void InstanceUniforms::InvalidateItems() {
    for (auto &[name, item] : m_Parameters) {
        item.index = kNoIndex;
    }
}

} // namespace Runic::Renderer::Detail
