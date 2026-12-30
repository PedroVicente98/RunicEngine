/**************************************************************************/
/*  shader_preprocessor.cpp                                               */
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
// Runic: derived from Godot Engine 4.8-stable (6b1d992), servers/rendering/shader_preprocessor.cpp; rewritten in Runic types.
#include "Shaders/ShaderPreprocessor.hpp"

#include "Shaders/ShaderExpression.hpp"
#include "Shaders/ShaderStrings.hpp"
#include <algorithm>
#include <cmath>
#include <format>

namespace Runic::Renderer::Detail {

namespace {

// Where the editor's cursor is, for completion (Godot marks it with U+FFFF; in UTF-8 text the byte
// 0xFF never occurs).
constexpr char CURSOR = '\xFF';
// The runtime's preprocessing keeps no regions (only the editor asks for them).
constexpr bool kNoRegions = false;
#if RUNIC_DEVELOPMENT_BUILD
// The directives the editor completes: with the shader's keywords (else, if), without "defined".
constexpr bool kWithShaderKeywords = true;
constexpr bool kIgnoreContextKeywords = true;
#endif

} // namespace

// Tokenizer

void ShaderPreprocessor::Tokenizer::AddGenerated(const ShaderPreprocessor::Token &t) {
    generated.push_back(t);
}

char ShaderPreprocessor::Tokenizer::Next() {
    if (index < size) {
        return code[index++];
    }
    return 0;
}

int ShaderPreprocessor::Tokenizer::GetLine() const { return line; }

int ShaderPreprocessor::Tokenizer::GetIndex() const { return index; }

void ShaderPreprocessor::Tokenizer::GetAndClearGenerated(std::vector<char> *outOut) {
    for (std::uint32_t i = 0; i < std::ssize(generated); i++) {
        outOut->push_back(generated[i].text);
    }
    generated.clear();
}

void ShaderPreprocessor::Tokenizer::Backtrack(char what) {
    while (index >= 0) {
        char c = code[index];
        if (c == what) {
            break;
        }
        index--;
    }
}

char ShaderPreprocessor::Tokenizer::Peek() {
    if (index < size) {
        return code[index];
    }
    return 0;
}

int ShaderPreprocessor::Tokenizer::ConsumeLineContinuations() {
    int skips = 0;

    for (; index < size; index++) {
        char c = code[index];
        if (c != '\\') {
            break;
        }
        if (index + 1 < size && code[index + 1] == '\n') {
            AddGenerated(Token('\n', line));
            line++;
            skips++;
            index++;
        } else {
            break;
        }
    }
    return skips;
}

std::vector<ShaderPreprocessor::Token> ShaderPreprocessor::Tokenizer::Advance(char what) {
    std::vector<ShaderPreprocessor::Token> tokens;

    while (index < size) {
        char c = code[index];
        if (c == '\\' && ConsumeLineContinuations() > 0) {
            continue;
        }
        index++;

        if (c == '\n') {
            AddGenerated(ShaderPreprocessor::Token('\n', line));
            line++;
        }

        tokens.push_back(ShaderPreprocessor::Token(c, line));

        if (c == what || c == 0) {
            return tokens;
        }
    }
    return std::vector<ShaderPreprocessor::Token>();
}

void ShaderPreprocessor::Tokenizer::SkipWhitespace() {
    while (IsCharSpace(Peek())) {
        Next();
    }
}

bool ShaderPreprocessor::Tokenizer::ConsumeEmptyLine() {
    // Read until newline and return true if the content was all whitespace/empty.
    return StripEdges(TokensToString(Advance('\n'))).empty();
}

std::string ShaderPreprocessor::Tokenizer::GetIdentifier(bool *outIsCursor, bool started) {
    if (outIsCursor != nullptr) {
        *outIsCursor = false;
    }

    std::vector<char> text;

    while (true) {
        char c = Peek();
        if (c == '\\' && ConsumeLineContinuations() > 0) {
            continue;
        }

        if (IsCharEnd(c) || c == '(' || c == ')' || c == ',' || c == ';') {
            break;
        }

        if (IsWhitespace(c) && started) {
            break;
        }
        if (!IsWhitespace(c)) {
            started = true;
        }

        char n = Next();
        if (n == CURSOR) {
            if (outIsCursor != nullptr) {
                *outIsCursor = true;
            }
        } else {
            if (started) {
                text.push_back(n);
            }
        }
    }

    std::string id = VectorToString(text);
    if (!IsValidAsciiIdentifier(id)) {
        return "";
    }

    return id;
}

std::string ShaderPreprocessor::Tokenizer::PeekIdentifier() {
    const int original = index;
    const int originalLine = line;
    std::string id = GetIdentifier();
    index = original;
    line = originalLine;
    return id;
}

ShaderPreprocessor::Token ShaderPreprocessor::Tokenizer::GetToken() {
    while (index < size) {
        const char c = code[index++];
        const Token t = ShaderPreprocessor::Token(c, line);

        switch (c) {
        case ' ':
        case '\t':
            SkipWhitespace();
            return ShaderPreprocessor::Token(' ', line);
        case '\n':
            line++;
            return t;
        default:
            return t;
        }
    }
    return ShaderPreprocessor::Token(char(0), line);
}

ShaderPreprocessor::Tokenizer::Tokenizer(const std::string &inCode) {
    code = inCode;
    line = 0;
    index = 0;
    size = SizeWithTerminator(code); // Godot's String::size(), with the null
}

// ShaderPreprocessor::CommentRemover

std::string ShaderPreprocessor::CommentRemover::GetError() const {
    if (commentsOpen != 0) {
        return "Block comment mismatch";
    }
    return "";
}

int ShaderPreprocessor::CommentRemover::GetErrorLine() const {
    if (commentsOpen != 0) {
        return commentLineOpen;
    }
    return -1;
}

char ShaderPreprocessor::CommentRemover::Peek() const {
    if (index < SizeWithTerminator(code)) {
        return code[index];
    }
    return 0;
}

bool ShaderPreprocessor::CommentRemover::Advance(char what) {
    while (index < SizeWithTerminator(code)) {
        char c = code[index++];

        if (c == '\n') {
            line++;
            stripped.push_back('\n');
        }

        if (c == what) {
            return true;
        }
    }
    return false;
}

std::string ShaderPreprocessor::CommentRemover::Strip() {
    stripped.clear();
    index = 0;
    line = 0;
    commentLineOpen = 0;
    commentsOpen = 0;
    stringsOpen = 0;

    // Godot's String::size(): the null that ends the code goes to the stripped text too (P39).
    while (index < SizeWithTerminator(code)) {
        char c = code[index++];

        if (c == CURSOR) {
            // Cursor. Maintain.
            stripped.push_back(c);
        } else if (c == '"') {
            if (stringsOpen <= 0) {
                stringsOpen++;
            } else {
                stringsOpen--;
            }
            stripped.push_back(c);
        } else if (c == '/' && stringsOpen == 0) {
            char p = Peek();
            if (p == '/') { // Single line comment.
                Advance('\n');
            } else if (p == '*') { // Start of a block comment.
                index++;
                commentLineOpen = line;
                commentsOpen++;
                while (Advance('*')) {
                    if (Peek() == '/') { // End of a block comment.
                        commentsOpen--;
                        index++;
                        break;
                    }
                }
            } else {
                stripped.push_back(c);
            }
        } else if (c == '*' && stringsOpen == 0) {
            if (Peek() == '/') { // Unmatched end of a block comment.
                commentLineOpen = line;
                commentsOpen--;
            } else {
                stripped.push_back(c);
            }
        } else if (c == '\n') {
            line++;
            stripped.push_back(c);
        } else {
            stripped.push_back(c);
        }
    }
    return VectorToString(stripped);
}

ShaderPreprocessor::CommentRemover::CommentRemover(const std::string &inCode) {
    code = inCode;
    index = 0;
    line = 0;
    commentLineOpen = 0;
    commentsOpen = 0;
    stringsOpen = 0;
}

// ShaderPreprocessor::Token

ShaderPreprocessor::Token::Token() {
    text = 0;
    line = -1;
}

ShaderPreprocessor::Token::Token(char inText, int inLine) {
    text = inText;
    line = inLine;
}

// ShaderPreprocessor

bool ShaderPreprocessor::IsCharWord(char inChar) {
    if ((inChar >= '0' && inChar <= '9') || (inChar >= 'a' && inChar <= 'z') ||
        (inChar >= 'A' && inChar <= 'Z') || inChar == '_') {
        return true;
    }

    return false;
}

bool ShaderPreprocessor::IsCharSpace(char inChar) { return inChar == ' ' || inChar == '\t'; }

bool ShaderPreprocessor::IsCharEnd(char inChar) { return inChar == '\n' || inChar == 0; }

std::string ShaderPreprocessor::VectorToString(const std::vector<char> &v, int start, int end) {
    const int stop = (end == -1) ? v.size() : end;
    const int count = stop - start;

    return std::string(v.begin() + start, v.begin() + start + count);
}

std::string ShaderPreprocessor::TokensToString(const std::vector<Token> &tokens) {
    std::vector<char> result;
    for (const Token &token : tokens) {
        result.push_back(token.text);
    }
    return VectorToString(result);
}

void ShaderPreprocessor::ProcessDirective(Tokenizer *tokenizer) {
    bool isCursor;
    std::string directive = tokenizer->GetIdentifier(&isCursor, true);
    if (isCursor) {
        m_State->completionType = COMPLETION_TYPE_DIRECTIVE;
    }

    if (directive == "if") {
        ProcessIf(tokenizer);
    } else if (directive == "ifdef") {
        ProcessIfdef(tokenizer);
    } else if (directive == "ifndef") {
        ProcessIfndef(tokenizer);
    } else if (directive == "elif") {
        ProcessElif(tokenizer);
    } else if (directive == "else") {
        ProcessElse(tokenizer);
    } else if (directive == "endif") {
        ProcessEndif(tokenizer);
    } else if (directive == "error") {
        ProcessError(tokenizer);
    } else if (directive == "define") {
        ProcessDefine(tokenizer);
    } else if (directive == "undef") {
        ProcessUndef(tokenizer);
    } else if (directive == "include") {
        ProcessInclude(tokenizer);
    } else if (directive == "pragma") {
        ProcessPragma(tokenizer);
    } else {
        SetError("Unknown directive.", tokenizer->GetLine());
    }
}

void ShaderPreprocessor::ProcessDefine(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    std::string label = tokenizer->GetIdentifier();
    if (label.empty()) {
        SetError("Invalid macro name.", line);
        return;
    }

    if (m_State->defines.contains(label)) {
        SetError("Macro redefinition.", line);
        return;
    }

    std::vector<std::string> args;
    if (tokenizer->Peek() == '(') {
        // Macro has arguments.
        tokenizer->GetToken();

        while (true) {
            std::string name = tokenizer->GetIdentifier();
            if (name.empty()) {
                SetError("Invalid argument name.", line);
                return;
            }
            args.push_back(name);

            tokenizer->SkipWhitespace();
            char next = tokenizer->GetToken().text;
            if (next == ')') {
                break;
            } else if (next != ',') {
                SetError("Expected a comma in the macro argument list.", line);
                return;
            }
        }
    }

    std::string body = StripEdges(TokensToString(tokenizer->Advance('\n')));
    if (body.starts_with("##")) {
        SetError("'##' must not appear at beginning of macro expansion.", line);
        return;
    }
    if (body.ends_with("##")) {
        SetError("'##' must not appear at end of macro expansion.", line);
        return;
    }

    Define define;
    define.arguments = args;
    define.body = body;
    m_State->defines[label] = std::move(define);
}

void ShaderPreprocessor::ProcessElif(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    if (m_State->currentBranch == nullptr || m_State->currentBranch->elseDefined) {
        SetError(std::format("Unmatched '{}' directive.", "elif"), line);
        return;
    }
    if (m_State->previousRegion != nullptr) {
        m_State->previousRegion->toLine = line - 1;
    }

    std::string body = StripEdges(TokensToString(tokenizer->Advance('\n')));
    if (body.empty()) {
        SetError("Missing condition.", line);
        return;
    }

    ShaderStatus error = ExpandCondition(body, line, body);
    if (error != ShaderStatus::Ok) {
        return;
    }

    error = ExpandMacros(body, line, body);
    if (error != ShaderStatus::Ok) {
        return;
    }

    ShaderExpression expression;
    std::vector<std::string> names;
    error = expression.Parse(body, names);
    if (error != ShaderStatus::Ok) {
        SetError(expression.GetErrorText(), line);
        return;
    }

    const ExpressionValue v = expression.Execute({}, false);
    if (v.GetType() == ShaderValue::NIL) {
        SetError("Condition evaluation error.", line);
        return;
    }

    bool skip = false;
    for (int i = 0; i < std::ssize(m_State->currentBranch->conditions); i++) {
        if (m_State->currentBranch->conditions[i]) {
            skip = true;
            break;
        }
    }

    bool success = !skip && v.Booleanize();
    StartBranchCondition(tokenizer, success, true);

    if (m_State->saveRegions) {
        AddRegion(line + 1, success, m_State->previousRegion->parent);
    }
}

void ShaderPreprocessor::ProcessElse(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    if (m_State->currentBranch == nullptr || m_State->currentBranch->elseDefined) {
        SetError(std::format("Unmatched '{}' directive.", "else"), line);
        return;
    }
    if (m_State->previousRegion != nullptr) {
        m_State->previousRegion->toLine = line - 1;
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "else"), line);
    }

    bool skip = false;
    for (int i = 0; i < std::ssize(m_State->currentBranch->conditions); i++) {
        if (m_State->currentBranch->conditions[i]) {
            skip = true;
            break;
        }
    }
    m_State->currentBranch->elseDefined = true;

    if (m_State->saveRegions) {
        AddRegion(line + 1, !skip, m_State->previousRegion->parent);
    }

    if (skip) {
        std::vector<std::string> ends;
        ends.push_back("endif");
        // Legacy return value.
        static_cast<void>(NextDirective(tokenizer, ends));
    }
}

void ShaderPreprocessor::ProcessEndif(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    m_State->conditionDepth--;
    if (m_State->conditionDepth < 0) {
        SetError(std::format("Unmatched '{}' directive.", "endif"), line);
        return;
    }
    if (m_State->previousRegion != nullptr) {
        m_State->previousRegion->toLine = line - 1;
        m_State->previousRegion = m_State->previousRegion->parent;
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "endif"), line);
    }

    m_State->currentBranch = m_State->currentBranch->parent;
    m_State->branches.pop_back();
}

void ShaderPreprocessor::ProcessError(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    const std::string body = StripEdges(TokensToString(tokenizer->Advance('\n')));
    if (body.empty()) {
        SetError(" ", line);
    } else {
        SetError(body, line);
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "error"), line);
    }
}

void ShaderPreprocessor::ProcessIf(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    std::string body = StripEdges(TokensToString(tokenizer->Advance('\n')));
    if (body.empty()) {
        SetError("Missing condition.", line);
        return;
    }

    ShaderStatus error = ExpandCondition(body, line, body);
    if (error != ShaderStatus::Ok) {
        return;
    }

    error = ExpandMacros(body, line, body);
    if (error != ShaderStatus::Ok) {
        return;
    }

    ShaderExpression expression;
    std::vector<std::string> names;
    error = expression.Parse(body, names);
    if (error != ShaderStatus::Ok) {
        SetError(expression.GetErrorText(), line);
        return;
    }

    const ExpressionValue v = expression.Execute({}, false);
    if (v.GetType() == ShaderValue::NIL) {
        SetError("Condition evaluation error.", line);
        return;
    }

    bool success = v.Booleanize();
    StartBranchCondition(tokenizer, success);

    if (m_State->saveRegions) {
        AddRegion(line + 1, success, m_State->previousRegion);
    }
}

void ShaderPreprocessor::ProcessIfdef(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();
    bool isCursor = false;

    std::string label = tokenizer->GetIdentifier(&isCursor);
    if (label.empty()) {
        SetError("Invalid macro name.", line);
        return;
    }

    if (isCursor) {
        m_State->completionShowDefines = true;
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "ifdef"), line);
        return;
    }

    bool success = m_State->defines.contains(label);
    StartBranchCondition(tokenizer, success);

    if (m_State->saveRegions) {
        AddRegion(line + 1, success, m_State->previousRegion);
    }
}

void ShaderPreprocessor::ProcessIfndef(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    std::string label = tokenizer->GetIdentifier();
    if (label.empty()) {
        SetError("Invalid macro name.", line);
        return;
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "ifndef"), line);
        return;
    }

    bool success = !m_State->defines.contains(label);
    StartBranchCondition(tokenizer, success);

    if (m_State->saveRegions) {
        AddRegion(line + 1, success, m_State->previousRegion);
    }
}

void ShaderPreprocessor::ProcessInclude(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    tokenizer->Advance('"');
    std::string path = TokensToString(tokenizer->Advance('"'));
    for (int i = 0; i < std::ssize(path); i++) {
        if (path[i] == '\n') {
            break; // stop parsing
        }
        if (path[i] == CURSOR) {
            m_State->completionType = COMPLETION_TYPE_INCLUDE_PATH;
            break;
        }
    }
    path = path.substr(0, path.length() - 1);

    if (path.empty() || !tokenizer->ConsumeEmptyLine()) {
        SetError("Invalid path.", line);
        return;
    }

    std::optional<ShaderSource> source;
    if (m_State->includeLoader) {
        source = m_State->includeLoader(path, m_State->currentFilename);
    }
    if (!source) {
        SetError(std::format("Shader include file does not exist: {}", path), line);
        return;
    }

    const std::string &included = source->code;
    if (!included.empty()) {
        const std::uint64_t codeHash = Hash64(included);
        if (std::ranges::find(m_State->cyclicIncludeHashes, codeHash) !=
            m_State->cyclicIncludeHashes.end()) {
            SetError(std::format("Cyclic include found: {}", path), line);
            return;
        }
    }

    m_State->includePaths.insert(source->path);

    const std::string realPath = source->path;
    if (m_State->includes.contains(realPath)) {
        // Already included, skip.
        // This is a valid check because 2 separate include paths could use some
        // of the same shared functions from a common shader include.
        return;
    }

    // Mark as included.
    m_State->includes.insert(realPath);

    m_State->includeDepth++;
    if (m_State->includeDepth > kMaxIncludeDepth) {
        SetError("Shader max include depth exceeded.", line);
        return;
    }

    std::string oldFilename = m_State->currentFilename;
    m_State->currentFilename = realPath;
    ShaderPreprocessor processor(m_State->includeLoader);

    int prevConditionDepth = m_State->conditionDepth;
    m_State->conditionDepth = 0;

    FilePosition fp;
    fp.file = m_State->currentFilename;
    fp.line = line + 1;
    m_State->includePositions.push_back(fp);

    std::string result;
    processor.Preprocess(m_State, included, result);
    AddToOutput("@@>" + realPath + "\n"); // Add token for enter include path
    AddToOutput(result);
    AddToOutput("\n@@<" + realPath + "\n"); // Add token for exit include path.

    // Reset to last include if there are no errors. We want to use this as context.
    if (m_State->error.empty()) {
        m_State->currentFilename = oldFilename;
        m_State->includePositions.pop_back();
    } else {
        return;
    }

    m_State->includeDepth--;
    m_State->conditionDepth = prevConditionDepth;
}

void ShaderPreprocessor::ProcessPragma(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();

    bool isCursor;
    const std::string label = tokenizer->GetIdentifier(&isCursor);
    if (isCursor) {
        m_State->completionType = COMPLETION_TYPE_PRAGMA;
    }

    if (label.empty()) {
        SetError(std::format("Invalid '{}' directive.", "pragma"), line);
        return;
    }

    // Explicitly handle pragma values here.
    // If more pragma options are created, then refactor into a more defined structure.
    if (label == "disable_preprocessor") {
        m_State->disabled = true;
    } else {
        SetError(std::format("Invalid '{}' directive.", "pragma"), line);
        return;
    }

    if (!tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "pragma"), line);
        return;
    }
}

void ShaderPreprocessor::ProcessUndef(Tokenizer *tokenizer) {
    const int line = tokenizer->GetLine();
    const std::string label = tokenizer->GetIdentifier();
    if (label.empty() || !tokenizer->ConsumeEmptyLine()) {
        SetError(std::format("Invalid '{}' directive.", "undef"), line);
        return;
    }

    if (m_State->defines.contains(label)) {
        if (m_State->defines.at(label).isBuiltin) {
            SetError(std::format("Cannot use '{}' on built-in define.", "undef"), line);
            return;
        }

        m_State->defines.erase(label);
    }
}

void ShaderPreprocessor::AddRegion(int line, bool enabled, Region *parentRegion) {
    Region region;
    region.file = m_State->currentFilename;
    region.enabled = enabled;
    region.fromLine = line;
    region.parent = parentRegion;
    m_State->previousRegion = &m_State->regions[region.file].emplace_back(region);
}

void ShaderPreprocessor::StartBranchCondition(Tokenizer *tokenizer, bool success,
                                              bool continuing) {
    if (!continuing) {
        m_State->conditionDepth++;
        m_State->currentBranch =
            &m_State->branches.emplace_back(success, m_State->currentBranch);
    } else {
        m_State->currentBranch->conditions.push_back(success);
    }
    if (!success) {
        std::vector<std::string> ends;
        ends.push_back("elif");
        ends.push_back("else");
        ends.push_back("endif");
        // Legacy return value.
        static_cast<void>(NextDirective(tokenizer, ends));
    }
}

void ShaderPreprocessor::ExpandOutputMacros(int start, int lineNumber) {
    std::string line = VectorToString(m_Output, start, m_Output.size());

    ShaderStatus error =
        ExpandMacros(line, lineNumber - 1, line); // We are already on next line, so -1.
    if (error != ShaderStatus::Ok) {
        return;
    }

    m_Output.resize(start);

    AddToOutput(line);
}

ShaderStatus ShaderPreprocessor::ExpandCondition(const std::string &inString, int line,
                                                 std::string &outExpanded) {
    // Checks bracket count to be even + check the cursor position.
    {
        int bracketStartCount = 0;
        int bracketEndCount = 0;

        for (int i = 0; i < SizeWithTerminator(inString); i++) {
            switch (inString[i]) {
            case CURSOR:
                m_State->completionType = COMPLETION_TYPE_CONDITION;
                m_State->completionShowDefines = true;
                break;
            case '(':
                bracketStartCount++;
                break;
            case ')':
                bracketEndCount++;
                break;
            }
        }
        if (bracketStartCount > bracketEndCount) {
            SetExpectedError(")", line);
            return ShaderStatus::Failed;
        }
        if (bracketEndCount > bracketStartCount) {
            SetExpectedError("(", line);
            return ShaderStatus::Failed;
        }
    }

    std::string result = inString;

    int index = 0;
    int indexStart = 0;
    int indexEnd = 0;

    while (FindMatch(result, "defined", index, indexStart)) {
        bool openBracket = false;
        bool foundWord = false;
        bool wordCompleted = false;

        std::vector<char> text;
        int postBracketIndex = -1;
        int size = SizeWithTerminator(result); // the null completes a word at the end (P39)

        for (int i = (indexStart - 1); i < size; i++) {
            char c = result[i];
            if (c == 0) {
                if (foundWord) {
                    wordCompleted = true;
                }
                break;
            }
            char cs[] = {c, '\0'};
            std::string s = std::string(cs);
            bool isSpace = IsCharSpace(c);

            if (wordCompleted) {
                if (c == ')') {
                    continue;
                }
                if (c == '|' || c == '&') {
                    if (openBracket) {
                        SetUnexpectedTokenError(s, line);
                        return ShaderStatus::Failed;
                    }
                    break;
                } else if (!isSpace) {
                    SetUnexpectedTokenError(s, line);
                    return ShaderStatus::Failed;
                }
            } else if (isSpace) {
                if (foundWord && !openBracket) {
                    indexEnd = i;
                    wordCompleted = true;
                }
            } else if (c == '(') {
                if (openBracket) {
                    SetUnexpectedTokenError(s, line);
                    return ShaderStatus::Failed;
                }
                openBracket = true;
            } else if (c == ')') {
                if (openBracket) {
                    if (!foundWord) {
                        SetUnexpectedTokenError(s, line);
                        return ShaderStatus::Failed;
                    }
                    openBracket = false;
                    postBracketIndex = i + 1;
                } else {
                    indexEnd = i;
                }
                wordCompleted = true;
            } else if (IsCharWord(c)) {
                text.push_back(c);
                foundWord = true;
            } else {
                SetUnexpectedTokenError(s, line);
                return ShaderStatus::Failed;
            }
        }

        if (wordCompleted) {
            if (openBracket) {
                SetExpectedError(")", line);
                return ShaderStatus::Failed;
            }
            if (postBracketIndex != -1) {
                indexEnd = postBracketIndex;
            }

            std::string body = m_State->defines.contains(VectorToString(text)) ? "true" : "false";
            std::string temp = result;

            result = result.substr(0, index) + body;
            indexStart = result.length();
            if (indexEnd > 0) {
                result += temp.substr(indexEnd);
            }
        } else {
            SetError("Invalid macro name.", line);
            return ShaderStatus::Failed;
        }
    }
    outExpanded = result;
    return ShaderStatus::Ok;
}

ShaderStatus ShaderPreprocessor::ExpandMacros(const std::string &inString, int line,
                                              std::string &outExpanded) {
    std::string iterative = inString;
    int passCount = 0;
    bool expanded = true;

    while (expanded) {
        expanded = false;

        // As long as we find something to expand, keep going.
        for (const auto &definePair : m_State->defines) {
            if (ExpandMacrosOnce(iterative, line, definePair, iterative)) {
                expanded = true;
            }
        }

        passCount++;
        if (passCount > 50) {
            SetError("Macro expansion limit exceeded.", line);
            break;
        }
    }

    outExpanded = iterative;

    if (!m_State->error.empty()) {
        return ShaderStatus::Failed;
    }
    return ShaderStatus::Ok;
}

bool ShaderPreprocessor::ExpandMacrosOnce(
    const std::string &line, int lineNumber,
    const std::pair<const std::string, Define> &definePair, std::string &outExpanded) {
    std::string result = line;

    const std::string &key = definePair.first;
    const Define *define = &definePair.second;

    int indexStart = 0;
    int index = 0;
    if (FindMatch(result, key, index, indexStart)) {
        std::string body = define->body;
        if (std::ssize(define->arguments) > 0) {
            // Complex macro with arguments.

            int argsStart = -1;
            int argsEnd = -1;
            int bracketsOpen = 0;
            std::vector<std::string> args;
            for (int i = indexStart - 1; i < std::ssize(line); i++) {
                bool addArgument = false;
                bool reachedEnd = false;
                char c = line[i];

                if (c == '(') {
                    bracketsOpen++;
                    if (bracketsOpen == 1) {
                        argsStart = i + 1;
                        argsEnd = -1;
                    }
                } else if (c == ')') {
                    bracketsOpen--;
                    if (bracketsOpen == 0) {
                        argsEnd = i;
                        addArgument = true;
                        reachedEnd = true;
                    }
                } else if (c == ',') {
                    if (bracketsOpen == 1) {
                        argsEnd = i;
                        addArgument = true;
                    }
                }

                if (addArgument) {
                    if (argsStart == -1 || argsEnd == -1) {
                        SetError("Invalid macro argument list.", lineNumber);
                        return false;
                    }

                    std::string arg = StripEdges(line.substr(argsStart, argsEnd - argsStart));
                    if (arg.empty()) {
                        SetError("Invalid macro argument.", lineNumber);
                        return false;
                    }
                    args.push_back(arg);

                    argsStart = argsEnd + 1;
                }

                if (reachedEnd) {
                    break;
                }
            }

            if (std::ssize(args) != std::ssize(define->arguments)) {
                SetError("Invalid macro argument count.", lineNumber);
                return false;
            }

            // Insert macro arguments into the body.
            for (int i = 0; i < std::ssize(args); i++) {
                std::string argName = define->arguments[i];
                int argIndexStart = 0;
                int argIndex = 0;
                while (FindMatch(body, argName, argIndex, argIndexStart)) {
                    body = body.substr(0, argIndex) + args[i] +
                           body.substr(argIndex + argName.length());
                    // Manually reset arg_index_start to where the arg value of the define finishes.
                    // This ensures we don't skip the other args of this macro in the string.
                    argIndexStart = argIndex + args[i].length() + 1;
                }
            }

            ConcatenateMacroBody(body);

            result = result.substr(0, index) + " " + body + " " + result.substr(argsEnd + 1);
        } else {
            ConcatenateMacroBody(body);

            result =
                result.substr(0, index) + " " + body + " " + result.substr(index + key.length());
        }

        outExpanded = result;
        return true;
    }

    return false;
}

bool ShaderPreprocessor::FindMatch(const std::string &inString, const std::string &value,
                                   int &outIndex, int &outIndexStart) {
    // Looks for value in string and then determines if the boundaries
    // are non-word characters. This method semi-emulates \b in regex.
    outIndex = inString.find(value, outIndexStart);
    while (outIndex > -1) {
        if (outIndex > 0) {
            if (IsCharWord(inString[outIndex - 1])) {
                outIndexStart = outIndex + 1;
                outIndex = inString.find(value, outIndexStart);
                continue;
            }
        }

        if (outIndex + std::ssize(value) < std::ssize(inString)) {
            if (IsCharWord(inString[outIndex + value.length()])) {
                outIndexStart = outIndex + value.length() + 1;
                outIndex = inString.find(value, outIndexStart);
                continue;
            }
        }

        // Return and shift index start automatically for next call.
        outIndexStart = outIndex + value.length() + 1;
        return true;
    }

    return false;
}

void ShaderPreprocessor::ConcatenateMacroBody(std::string &outBody) {
    int indexStart = outBody.find("##");
    while (indexStart > -1) {
        int indexEnd = indexStart + 2; // First character after ##.
        // The macro was checked during creation so this should never happen.
        RUNIC_SHADER_FAIL_INDEX(indexEnd, SizeWithTerminator(outBody));

        // If there more than two # in a row, then it's not a concatenation.
        bool isConcat = true;
        while (indexEnd <= std::ssize(outBody) && outBody[indexEnd] == '#') {
            indexEnd++;
            isConcat = false;
        }
        if (!isConcat) {
            indexStart = outBody.find("##", indexEnd);
            continue;
        }

        // Skip whitespace after ##.
        while (indexEnd < std::ssize(outBody) && IsCharSpace(outBody[indexEnd])) {
            indexEnd++;
        }

        // Skip whitespace before ##.
        while (indexStart >= 1 && IsCharSpace(outBody[indexStart - 1])) {
            indexStart--;
        }

        outBody = outBody.substr(0, indexStart) + outBody.substr(indexEnd);

        indexStart = outBody.find("##", indexStart);
    }
}

std::string ShaderPreprocessor::NextDirective(Tokenizer *tokenizer,
                                              const std::vector<std::string> &directives) {
    const int line = tokenizer->GetLine();
    int nesting = 0;

    while (true) {
        tokenizer->Advance('#');

        std::string id = tokenizer->PeekIdentifier();
        if (id.empty()) {
            break;
        }

        if (nesting == 0) {
            for (int i = 0; i < std::ssize(directives); i++) {
                if (directives[i] == id) {
                    tokenizer->Backtrack('#');
                    return id;
                }
            }
        }

        if (id == "ifdef" || id == "ifndef" || id == "if") {
            nesting++;
        } else if (id == "endif") {
            nesting--;
        }
    }

    SetError("Can't find matching branch directive.", line);
    return "";
}

void ShaderPreprocessor::AddToOutput(const std::string &str) {
    for (int i = 0; i < std::ssize(str); i++) {
        m_Output.push_back(str[i]);
    }
}

void ShaderPreprocessor::SetError(const std::string &error, int line) {
    if (m_State->error.empty()) {
        m_State->error = error;
        FilePosition fp;
        fp.file = m_State->currentFilename;
        fp.line = line + 1;
        m_State->includePositions.push_back(fp);
    }
}

ShaderPreprocessor::Define ShaderPreprocessor::CreateDefine(const std::string &body) {
    // Godot's create_define, which nothing in Godot calls (P38).
    Define define;
    define.body = body;
    return define;
}

void ShaderPreprocessor::InsertBuiltinDefine(const std::string &name, const std::string &value,
                                             State &state) {
    Define define;
    define.isBuiltin = true;
    define.body = value;
    state.defines[name] = std::move(define);
}

void ShaderPreprocessor::ClearState() {
    if (m_State != nullptr) {
        m_State->defines.clear();
    }
    m_State = nullptr;
}

ShaderStatus ShaderPreprocessor::Preprocess(State *state, const std::string &code,
                                            std::string &outResult) {
    m_Output.clear();

    m_State = state;

    CommentRemover remover(code);
    std::string stripped = remover.Strip();
    std::string error = remover.GetError();
    if (!error.empty()) {
        SetError(error, remover.GetErrorLine());
        return ShaderStatus::Failed;
    }

    // Track code hashes to prevent cyclic include.
    const std::uint64_t codeHash = Hash64(code);
    m_State->cyclicIncludeHashes.push_back(codeHash);

    Tokenizer tokenizer(stripped);
    int lastSize = 0;
    bool hasSymbolsBeforeDirective = false;

    while (true) {
        const Token &t = tokenizer.GetToken();

        if (t.text == 0) {
            break;
        }

        // Add autogenerated tokens if there are any.
        tokenizer.GetAndClearGenerated(&m_Output);

        if (m_State->disabled) {
            // Preprocessor was disabled.
            // Read the rest of the file into the output.
            m_Output.push_back(t.text);
            continue;
        }

        if (t.text == '#') {
            if (hasSymbolsBeforeDirective) {
                SetError("Invalid symbols placed before directive.", tokenizer.GetLine());
                std::erase(m_State->cyclicIncludeHashes, codeHash); // Remove this hash.
                return ShaderStatus::Failed;
            }
            ProcessDirective(&tokenizer);
        } else {
            if (IsCharEnd(t.text)) {
                ExpandOutputMacros(lastSize, tokenizer.GetLine());
                lastSize = m_Output.size();
                hasSymbolsBeforeDirective = false;
            } else if (!IsCharSpace(t.text)) {
                hasSymbolsBeforeDirective = true;
            }
            m_Output.push_back(t.text);
        }

        if (!m_State->error.empty()) {
            std::erase(m_State->cyclicIncludeHashes, codeHash); // Remove this hash.
            return ShaderStatus::Failed;
        }
    }
    std::erase(m_State->cyclicIncludeHashes, codeHash); // Remove this hash.

    if (!m_State->disabled) {
        if (m_State->conditionDepth != 0) {
            SetError("Unmatched conditional statement.", tokenizer.line);
            return ShaderStatus::Failed;
        }

        ExpandOutputMacros(lastSize, tokenizer.GetLine());
    }

    outResult = VectorToString(m_Output);

    return ShaderStatus::Ok;
}

void ShaderPreprocessor::PrepareState(ShaderPreprocessor::State &state, const std::string &filename, bool saveRegions) {
    // Runic: the loader the includes are read through (Godot's ResourceLoader).
    state.includeLoader = m_IncludeLoader;
    if (!filename.empty()) {
        state.currentFilename = filename;
        state.saveRegions = saveRegions;
    }

    // Built-in defines.
    {
        // Godot asks the OS for the current rendering method ("forward_plus" is 2, "mobile" 1, the rest 0): Runic's
        // renderer is Forward+.
        InsertBuiltinDefine("CURRENT_RENDERER", kCurrentRendererDefine, state);

        InsertBuiltinDefine("RENDERER_COMPATIBILITY", kCompatibilityRendererDefine, state);
        InsertBuiltinDefine("RENDERER_MOBILE", kMobileRendererDefine, state);
        InsertBuiltinDefine("RENDERER_FORWARD_PLUS", kForwardPlusRendererDefine, state);
    }
}

ShaderStatus ShaderPreprocessor::Preprocess(const std::string &code, const std::string &filename,
                                            std::string &outResult, std::set<std::string> *outIncludes) {
    State ppState;
    PrepareState(ppState, filename, kNoRegions);
    ShaderStatus err = Preprocess(&ppState, code, outResult);
    if (outIncludes) {
        *outIncludes = ppState.includePaths;
    }
    ClearState();
    return err;
}

#if RUNIC_DEVELOPMENT_BUILD
ShaderStatus ShaderPreprocessor::PreprocessForEditor(const std::string &code, const std::string &filename,
                                                     std::string &outResult, std::string *outErrorText,
                                                     std::list<FilePosition> *outErrorPosition,
                                                     std::list<Region> *outRegions,
                                                     std::list<EditorLanguage::CompletionOption> *outCompletionOptions,
                                                     std::list<EditorLanguage::CompletionOption> *outCompletionDefines,
                                                     const IncludeCompletionFunction &includeCompletionFunc) {
    State ppState;
    PrepareState(ppState, filename, outRegions != nullptr);
    ShaderStatus err = Preprocess(&ppState, code, outResult);

    if (err != ShaderStatus::Ok) {
        if (outErrorText) {
            *outErrorText = ppState.error;
        }
        if (outErrorPosition) {
            *outErrorPosition = ppState.includePositions;
        }
    }
    if (outRegions) {
        *outRegions = ppState.regions[filename];
    }

    if (outCompletionDefines) {
        for (const auto &E : m_State->defines) {
            EditorLanguage::CompletionOption option(E.first, EditorLanguage::CompletionKind::CONSTANT);
            outCompletionDefines->push_back(option);
        }
    }

    if (outCompletionOptions) {
        switch (ppState.completionType) {
        case COMPLETION_TYPE_DIRECTIVE: {
            std::list<std::string> options;
            GetKeywordList(&options, kWithShaderKeywords, kIgnoreContextKeywords);

            for (const std::string &E : options) {
                EditorLanguage::CompletionOption option(E, EditorLanguage::CompletionKind::PLAIN_TEXT);
                outCompletionOptions->push_back(option);
            }

        } break;
        case COMPLETION_TYPE_PRAGMA: {
            std::list<std::string> options;
            ShaderPreprocessor::GetPragmaList(&options);

            for (const std::string &E : options) {
                EditorLanguage::CompletionOption option(E, EditorLanguage::CompletionKind::PLAIN_TEXT);
                outCompletionOptions->push_back(option);
            }

        } break;
        case COMPLETION_TYPE_CONDITION: {
            EditorLanguage::CompletionOption option("defined", EditorLanguage::CompletionKind::PLAIN_TEXT);
            outCompletionOptions->push_back(option);

        } break;
        case COMPLETION_TYPE_INCLUDE_PATH: {
            if (includeCompletionFunc && outCompletionOptions) {
                includeCompletionFunc(outCompletionOptions);
            }

        } break;
        default: {
        }
        }
    }

    // Godot's: outCompletionOptions is not checked here; only code with the editor's cursor sets the flag, and the
    // editor asks for the options with it (P38).
    if (m_State->completionShowDefines) {
        for (const auto &E : m_State->defines) {
            EditorLanguage::CompletionOption option(E.first, EditorLanguage::CompletionKind::CONSTANT);
            outCompletionOptions->push_back(option);
        }
    }

    ClearState();

    return err;
}
#endif // RUNIC_DEVELOPMENT_BUILD

void ShaderPreprocessor::GetKeywordList(std::list<std::string> *outKeywords,
                                        bool includeShaderKeywords, bool ignoreContextKeywords) {
    outKeywords->push_back("define");
    if (!ignoreContextKeywords) {
        outKeywords->push_back("defined");
    }
    outKeywords->push_back("elif");
    if (includeShaderKeywords) {
        outKeywords->push_back("else");
    }
    outKeywords->push_back("endif");
    outKeywords->push_back("error");
    if (includeShaderKeywords) {
        outKeywords->push_back("if");
    }
    outKeywords->push_back("ifdef");
    outKeywords->push_back("ifndef");
    outKeywords->push_back("include");
    outKeywords->push_back("pragma");
    outKeywords->push_back("undef");
}

void ShaderPreprocessor::GetPragmaList(std::list<std::string> *outPragmas) {
    outPragmas->push_back("disable_preprocessor");
}

ShaderPreprocessor::ShaderPreprocessor(ShaderIncludeLoader includeLoader)
    : m_IncludeLoader(std::move(includeLoader)) {}

ShaderPreprocessor::~ShaderPreprocessor() {}

} // namespace Runic::Renderer::Detail
