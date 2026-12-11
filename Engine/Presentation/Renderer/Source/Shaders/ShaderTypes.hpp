#pragma once
/**************************************************************************/
/*  shader_types.h                                                        */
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
// Runic: derived from Godot Engine 4.7.2-stable (ed1daf0b), servers/rendering/shader_types.h;
// rewritten in Runic types.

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

class ShaderTypes {
    struct Type {
        std::unordered_map<std::string, ShaderLanguage::FunctionInfo> functions;
        std::vector<ShaderLanguage::ModeInfo> modes;
        std::vector<ShaderLanguage::ModeInfo> stencilModes;
    };

    std::unordered_map<ShaderMode, Type> m_ShaderModes;

    std::unordered_set<std::string> m_ShaderTypes;
    std::list<std::string> m_ShaderTypesList;

  public:
    // The built-ins of every shader mode, built once on first use and never changed (Godot keeps a
    // singleton the RenderingServer creates).
    static const ShaderTypes &Get();

    const std::unordered_map<std::string, ShaderLanguage::FunctionInfo> &
    GetFunctions(ShaderMode mode) const;
    const std::vector<ShaderLanguage::ModeInfo> &GetModes(ShaderMode mode) const;
    const std::vector<ShaderLanguage::ModeInfo> &GetStencilModes(ShaderMode mode) const;
    const std::unordered_set<std::string> &GetTypes() const;
    const std::list<std::string> &GetTypesList() const;

  private:
    ShaderTypes();
};

} // namespace Runic::Renderer::Detail
