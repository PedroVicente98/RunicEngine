#pragma once
/**************************************************************************/
/*  shader_preprocessor.h                                                 */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_preprocessor.h; rewritten in Runic types.

#include "Shaders/ShaderCommon.hpp"
#if RUNIC_DEVELOPMENT_BUILD
#include "Shaders/EditorLanguage.hpp"
#endif
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Runic::Renderer::Detail {

class ShaderPreprocessor {
  public:
    enum CompletionType {
        COMPLETION_TYPE_NONE,
        COMPLETION_TYPE_DIRECTIVE,
        COMPLETION_TYPE_PRAGMA_DIRECTIVE,
        COMPLETION_TYPE_PRAGMA,
        COMPLETION_TYPE_CONDITION,
        COMPLETION_TYPE_INCLUDE_PATH,
    };

    struct FilePosition {
        std::string file;
        int line = 0;
    };

    struct Region {
        std::string file;
        int fromLine = -1;
        int toLine = -1;
        bool enabled = false;
        Region *parent = nullptr;
    };

  private:
    struct Token {
        char text;
        int line;

        Token();
        Token(char inText, int inLine);
    };

    // The real preprocessor that understands basic shader and preprocessor language syntax.
    class Tokenizer {
      public:
        std::string code;
        int line;
        int index;
        int size;
        std::vector<Token> generated;

      private:
        void AddGenerated(const Token &t);
        char Next();

      public:
        int GetLine() const;
        int GetIndex() const;
        char Peek();
        int ConsumeLineContinuations();

        void GetAndClearGenerated(std::vector<char> *outOut);
        void Backtrack(char what);
        std::vector<Token> Advance(char what);
        void SkipWhitespace();
        bool ConsumeEmptyLine();
        std::string GetIdentifier(bool *outIsCursor = nullptr, bool started = false);
        std::string PeekIdentifier();
        Token GetToken();

        Tokenizer(const std::string &inCode);
    };

    class CommentRemover {
      private:
        std::vector<char> stripped;
        std::string code;
        int index;
        int line;
        int commentLineOpen;
        int commentsOpen;
        int stringsOpen;

      public:
        std::string GetError() const;
        int GetErrorLine() const;
        char Peek() const;

        bool Advance(char what);
        std::string Strip();

        CommentRemover(const std::string &inCode);
    };

    struct Define {
        std::vector<std::string> arguments;
        std::string body;
        bool isBuiltin = false;
    };

    struct Branch {
        std::vector<bool> conditions;
        Branch *parent = nullptr;
        bool elseDefined = false;

        Branch() {}

        Branch(bool condition, Branch *inParent) : parent(inParent) {
            conditions.push_back(condition);
        }
    };

    struct State {
        std::map<std::string, Define> defines;
        std::list<Branch> branches;
        Branch *currentBranch = nullptr;
        int conditionDepth = 0;
        std::set<std::string> includes;
        std::list<std::uint64_t> cyclicIncludeHashes; // Holds code hash of includes.
        int includeDepth = 0;
        std::string currentFilename;
        std::string currentShaderType;
        std::string error;
        std::list<FilePosition> includePositions;
        bool saveRegions = false;
        std::map<std::string, std::list<Region>> regions;
        Region *previousRegion = nullptr;
        bool disabled = false;
        CompletionType completionType = COMPLETION_TYPE_NONE;
        std::set<std::string> includePaths;
        ShaderIncludeLoader includeLoader;
        bool completionShowDefines = false;
    };

  private:
    ShaderIncludeLoader m_IncludeLoader;
    std::vector<char> m_Output;
    State *m_State = nullptr;

  private:
    static bool IsCharWord(char inChar);
    static bool IsCharSpace(char inChar);
    static bool IsCharEnd(char inChar);
    static std::string VectorToString(const std::vector<char> &v, int start = 0, int end = -1);
    static std::string TokensToString(const std::vector<Token> &tokens);

    void SetExpectedError(const std::string &what, int line) {
        SetError(std::format(("Expected a '{}'."), what), line);
    }

    void SetUnexpectedTokenError(const std::string &what, int line) {
        SetError(std::format(("Unexpected token: '{}'."), what), line);
    }

    void ProcessDirective(Tokenizer *tokenizer);
    void ProcessDefine(Tokenizer *tokenizer);
    void ProcessElif(Tokenizer *tokenizer);
    void ProcessElse(Tokenizer *tokenizer);
    void ProcessEndif(Tokenizer *tokenizer);
    void ProcessError(Tokenizer *tokenizer);
    void ProcessIf(Tokenizer *tokenizer);
    void ProcessIfdef(Tokenizer *tokenizer);
    void ProcessIfndef(Tokenizer *tokenizer);
    void ProcessInclude(Tokenizer *tokenizer);
    void ProcessPragma(Tokenizer *tokenizer);
    void ProcessUndef(Tokenizer *tokenizer);

    void AddRegion(int line, bool enabled, Region *parentRegion);
    void StartBranchCondition(Tokenizer *tokenizer, bool success, bool continuing = false);

    ShaderStatus ExpandCondition(const std::string &inString, int line, std::string &outResult);
    void ExpandOutputMacros(int start, int line);
    ShaderStatus ExpandMacros(const std::string &inString, int line, std::string &outResult);
    bool ExpandMacrosOnce(const std::string &line, int lineNumber,
                          const std::pair<const std::string, Define> &definePair,
                          std::string &outExpanded);
    bool FindMatch(const std::string &inString, const std::string &value, int &outIndex,
                   int &outIndexStart);
    void ConcatenateMacroBody(std::string &outBody);

    std::string NextDirective(Tokenizer *tokenizer, const std::vector<std::string> &directives);
    void AddToOutput(const std::string &str);
    void SetError(const std::string &error, int line);

    static Define CreateDefine(const std::string &body);
    static void InsertBuiltinDefine(const std::string &name, const std::string &value,
                                    State &state);

    void ClearState();

    ShaderStatus Preprocess(State *state, const std::string &code, std::string &outResult);

    void PrepareState(ShaderPreprocessor::State &state, const std::string &filename, bool saveRegions);

  public:
    // Preprocesses code, the text of the file filename (empty for code given directly), resolving its #include
    // directives through the loader; outIncludes receives the paths of the files it included. On an error outResult is
    // left as it was (Godot's Shader::set_code then gives the shading language the code as written).
    ShaderStatus Preprocess(const std::string &code, const std::string &filename, std::string &outResult,
                            std::set<std::string> *outIncludes = nullptr);

#if RUNIC_DEVELOPMENT_BUILD
    // Godot's function pointer, a std::function here: it lists the include paths the editor offers after #include.
    using IncludeCompletionFunction = std::function<void(std::list<EditorLanguage::CompletionOption> *)>;

    // The editor's preprocessing (Godot's preprocess_for_editor, TOOLS_ENABLED; here development builds, D84): the
    // error with its include positions, the regions of code the conditions disable, and the completion at the cursor
    // (the byte 0xFF in code).
    ShaderStatus PreprocessForEditor(const std::string &code, const std::string &filename, std::string &outResult,
                                     std::string *outErrorText = nullptr,
                                     std::list<FilePosition> *outErrorPosition = nullptr,
                                     std::list<Region> *outRegions = nullptr,
                                     std::list<EditorLanguage::CompletionOption> *outCompletionOptions = nullptr,
                                     std::list<EditorLanguage::CompletionOption> *outCompletionDefines = nullptr,
                                     const IncludeCompletionFunction &includeCompletionFunc = nullptr);
#endif

    static void GetKeywordList(std::list<std::string> *outKeywords, bool includeShaderKeywords,
                               bool ignoreContextKeywords = false);
    static void GetPragmaList(std::list<std::string> *outPragmas);

    explicit ShaderPreprocessor(ShaderIncludeLoader includeLoader = {});
    ~ShaderPreprocessor();
};

} // namespace Runic::Renderer::Detail
