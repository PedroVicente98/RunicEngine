/**************************************************************************/
/*  shader_include_db.h                                                   */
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

// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_include_db.h; rewritten in Runic types.
#pragma once

// Godot's ShaderIncludeDB: the built-in include files a shader's "#include" names, filled by the renderer's shaders and
// read when a device compiles GLSL from source. One registry for the process, as Godot's static map (D57,
// provisional; the alternative is a registry each device owns). Godot's _bind_methods is a script binding: left out.

#include <string>
#include <unordered_map>
#include <vector>

namespace Runic::Renderer::Detail {

class ShaderIncludeDb {
  private:
    static std::unordered_map<std::string, std::string> s_BuiltInIncludes;

  public:
    static void RegisterBuiltInIncludeFile(const std::string &filename, const std::string &shaderCode);
    static std::vector<std::string> ListBuiltInIncludeFiles();
    static bool HasBuiltInIncludeFile(const std::string &filename);
    static std::string GetBuiltInIncludeFile(const std::string &filename);
    static std::string ParseIncludeFiles(const std::string &code);
};

} // namespace Runic::Renderer::Detail
