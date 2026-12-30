/**************************************************************************/
/*  shader_expression.h                                                   */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_expression.h; rewritten in Runic types.
#pragma once

// The condition of a preprocessor #if or #elif (REN-2; REN-6 checkpoint 1, step 7, part 3): Godot's Expression with
// Godot's ShaderExpression tokenizer, which reads integers (decimal, 0x hexadecimal and 0b binary), true and false,
// identifiers, parentheses and the operators, and refuses floating-point numbers. Godot's bug is kept (P96): the
// tokenizer reads on past '^' and '~', so they are lost. The text is UTF-8 bytes: an identifier is ASCII, and any
// other byte an unexpected character (D154).

#include "Shaders/Expression.hpp"

namespace Runic::Renderer::Detail {

class ShaderExpression : public Expression {
  protected:
    ShaderStatus GetToken(Token &outToken) override;
};

} // namespace Runic::Renderer::Detail
