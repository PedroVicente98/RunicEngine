#pragma once
/**************************************************************************/
/*  instance_uniforms.h                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/instance_uniforms.h; rewritten in Runic types.

// Godot's InstanceUniforms: an instance's shader uniforms (`instance uniform`), which its materials export, and its
// slots in the material storage's global buffer. Godot reaches the material storage through its singleton
// (RSG::material_storage); the calls that use it are given the storage here (no singletons, D109). Godot's StringName
// is a std::string, its Variant the typed shader value and its HashMap a std::unordered_map. Contract:
// ARCHITECTURE.md.

#include "Rid.hpp"
#include "ShaderValue.hpp"
#include "Shaders/PropertyInfo.hpp"
#include "Storage/RendererMaterialStorage.hpp"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class InstanceUniforms {
  public:
    void Free(RendererMaterialStorage &materialStorage, Core::Rid self);

    void MaterialsStart();
    void MaterialsAppend(RendererMaterialStorage &materialStorage, Core::Rid material);
    // Assign location() to instance offset if materials_finish returns true.
    bool MaterialsFinish(RendererMaterialStorage &materialStorage, Core::Rid self);

    ShaderValue Get(const std::string &name) const;
    void Set(RendererMaterialStorage &materialStorage, Core::Rid self, const std::string &name,
             const ShaderValue &value);
    ShaderValue GetDefault(const std::string &name) const;
    void GetPropertyList(std::vector<PropertyInfo> &parameters) const;

    std::int32_t Location() const { return m_Location; }
    bool IsAllocated() const { return m_Location != kUnallocated; }

  private:
    // No slots in the global buffer, and an item no material exports (yet).
    static constexpr std::int32_t kUnallocated = -1;
    static constexpr std::int32_t kNoIndex = -1;

    struct Item {
        std::int32_t index = kNoIndex;
        std::int32_t flags = 0;
        ShaderValue value;
        ShaderValue defaultValue;
        PropertyInfo info;

        bool IsValid() const { return index != kNoIndex; }
    };

    std::int32_t m_Location = kUnallocated;
    std::unordered_map<std::string, Item> m_Parameters;

    void InitParam(Item &item, const RendererMaterialStorage::InstanceShaderParam &param) const;
    void InvalidateItems();
};

} // namespace Runic::Renderer::Detail
