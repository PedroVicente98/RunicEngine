#pragma once

/**************************************************************************/
/*  editor_language.h                                                     */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), core/object/editor_language.h (CompletionKind, CompletionLocation, TextEdit, CompletionOption); rewritten in Runic types.

// The completion types of Godot's EditorLanguage, the interface its script editor asks a language through (REN-6
// checkpoint 1, step 4): what the shading language's and the preprocessor's completion return. Godot compiles the file
// only in editor builds (TOOLS_ENABLED); Runic, in development builds (RUNIC_DEVELOPMENT_BUILD, decision D84). The rest
// of Godot's class (complete_code, lookup_code, find_function, format_code and the warnings, which a script language
// implements for Godot's script editor) comes with the editor's script support; an option's default_value (a Variant
// that only GDScript fills) is not taken: Runic has no Variant, and the shader code never sets it (D86).

#if RUNIC_DEVELOPMENT_BUILD

#include <string>

namespace Runic::Renderer::Detail {

class EditorLanguage {
  public:
    // Keep enums in sync with:
    // scene/gui/code_edit.h - CodeEdit::CodeCompletionKind
    enum class CompletionKind {
        CLASS,
        FUNCTION,
        SIGNAL,
        VARIABLE,
        MEMBER_VARIABLE,
        ENUM,
        CONSTANT,
        NODE_PATH,
        FILE_PATH,
        PLAIN_TEXT,
        KEYWORD,
    };

    // scene/gui/code_edit.h - CodeEdit::CodeCompletionLocation
    // Can't bundle in namespace since namespaces are not allowed inside of class :/
    struct CompletionLocation {
        static constexpr int LOCAL = 0;
        static constexpr int PARENT_MASK = 1 << 8;
        static constexpr int OTHER_USER_CODE = 1 << 9;
        static constexpr int OTHER = 1 << 10;

        CompletionLocation() = delete;
    };

    struct TextEdit {
        static constexpr int kUnset = -1; // Godot's -1: no edit

        std::string newText;
        int startLine = kUnset;
        int startColumn = kUnset;
        int endLine = kUnset;
        int endColumn = kUnset;

        bool IsSet() const { return startLine != kUnset; }
    };

    struct CompletionOption {
        EditorLanguage::CompletionKind kind = EditorLanguage::CompletionKind::PLAIN_TEXT;
        std::string display;
        std::string insertText;
        /**
         * Optional server side calculated insertion.
         *
         * In contrast to `insert_text`, the editor must not do matching of preexisting text on `text_edit`.
         * Note: This is used by the language server, there is no support in the builtin editor for this property at
         * the moment.
         */
        TextEdit textEdit;
        int location = CompletionLocation::OTHER;
        std::string themeColorName;

        CompletionOption() = default;

        CompletionOption(const std::string &text, EditorLanguage::CompletionKind optionKind,
                         int optionLocation = CompletionLocation::OTHER,
                         const std::string &optionThemeColorName = std::string()) {
            display = text;
            insertText = text;
            kind = optionKind;
            location = optionLocation;
            themeColorName = optionThemeColorName;
        }
    };
};

} // namespace Runic::Renderer::Detail

#endif // RUNIC_DEVELOPMENT_BUILD
