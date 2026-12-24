#include "intellilune/LanguageService.hpp"

#include <luau/Ast.h>
#include <luau/BuiltinDefinitions.h>
#include <luau/Error.h>
#include <luau/FileResolver.h>
#include <luau/Frontend.h>
#include <luau/Lexer.h>
#include <luau/Parser.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

namespace {

using json = nlohmann::json;

constexpr std::array<std::string_view, 24> kLuauKeywords = {
    "and",    "break", "continue", "do",   "else",     "elseif", "end",    "export",
    "false",  "for",   "function", "if",   "in",       "local",  "nil",    "not",
    "or",     "repeat","return",   "then", "true",     "type",   "until",  "while",
};

// LSP CompletionItemKind subset
constexpr int kCompletionKindKeyword = 14;
constexpr int kCompletionKindVariable = 6;

[[nodiscard]] bool isIdentifierChar(char c) noexcept {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

[[nodiscard]] SemanticTokenType classifyTokenType(
    const Luau::Lexeme& lexeme,
    Luau::Lexeme::Type prevSignificantType,
    const std::set<std::string>& knownGlobals) noexcept {
    const Luau::Lexeme::Type type = lexeme.type;
    // 1. Comments
    if (type == Luau::Lexeme::Comment || type == Luau::Lexeme::BlockComment) {
        return SemanticTokenType::Comment;
    }
    // 2. Strings (including raw and interpolated strings)
    if (type == Luau::Lexeme::QuotedString ||
        type == Luau::Lexeme::RawString ||
        type == Luau::Lexeme::InterpStringSimple ||
        type == Luau::Lexeme::InterpStringBegin ||
        type == Luau::Lexeme::InterpStringMid ||
        type == Luau::Lexeme::InterpStringEnd) {
        return SemanticTokenType::String;
    }
    // 3. Numbers & boolean literals (checked before general reserved keywords)
    if (type == Luau::Lexeme::Number) {
        return SemanticTokenType::Number;
    }
    if (type == Luau::Lexeme::ReservedTrue || type == Luau::Lexeme::ReservedFalse) {
        return SemanticTokenType::Literal;
    }
    // 4. Reserved keywords
    if (type >= Luau::Lexeme::Reserved_BEGIN && type < Luau::Lexeme::Reserved_END) {
        return SemanticTokenType::Keyword;
    }
    // 5. Identifiers (globals except immediately after '.' / ':')
    if (type == Luau::Lexeme::Name) {
        const bool afterMemberAccess =
            (prevSignificantType == '.' || prevSignificantType == ':');
        if (lexeme.name != nullptr && !afterMemberAccess && knownGlobals.contains(lexeme.name)) {
            return SemanticTokenType::Global;
        }
        return SemanticTokenType::Variable;
    }
    // 6. Punctuation
    switch (type) {
    case '(':
    case ')':
    case '{':
    case '}':
    case '[':
    case ']':
    case ',':
    case ';':
    case ':':
    case '.':
    case Luau::Lexeme::Dot2:
    case Luau::Lexeme::Dot3:
    case Luau::Lexeme::DoubleColon:
    case Luau::Lexeme::SkinnyArrow:
        return SemanticTokenType::Punctuation;
    default:
        return SemanticTokenType::Operator;
    }
}

[[nodiscard]] std::size_t lineColToOffset(
    std::string_view source,
    std::size_t targetLine,
    std::size_t targetChar) noexcept {
    std::size_t line = 0;
    std::size_t i = 0;
    while (i < source.size() && line < targetLine) {
        if (source[i] == '\n') {
            ++line;
        }
        ++i;
    }
    return std::min(i + targetChar, source.size());
}

[[nodiscard]] std::string_view extractPrefixBefore(
    std::string_view source,
    std::size_t cursorOffset) noexcept {
    const std::size_t end = std::min(cursorOffset, source.size());
    std::size_t start = end;
    while (start > 0 && isIdentifierChar(source[start - 1])) {
        --start;
    }
    return source.substr(start, end - start);
}

[[nodiscard]] bool startsWithIgnoreCase(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.size() > text.size()) {
        return false;
    }
    for (std::size_t i = 0; i < prefix.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(text[i]);
        const unsigned char b = static_cast<unsigned char>(prefix[i]);
        if (std::tolower(a) != std::tolower(b)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] json makeErrorResponse(const json& id, int code, std::string_view message) {
    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"error", {{"code", code}, {"message", message}}},
    };
}

[[nodiscard]] json makeSemanticTokensResponse(
    const json& id,
    std::string_view source,
    const std::set<std::string>& knownGlobals) {
    namespace layout = semantic_token_layout;
    json data = json::array();

    if (!source.empty()) {
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::Lexer lexer(source.data(), source.size(), names);
        lexer.setSkipComments(false);

        std::size_t prevLine = 0;
        std::size_t prevCol = 0;
        Luau::Lexeme::Type prevSignificantType = Luau::Lexeme::Eof;

        while (true) {
            const Luau::Lexeme lexeme = lexer.next();
            if (lexeme.type == Luau::Lexeme::Eof) {
                break;
            }
            if (lexeme.type == Luau::Lexeme::BrokenString ||
                lexeme.type == Luau::Lexeme::BrokenComment ||
                lexeme.type == Luau::Lexeme::BrokenUnicode ||
                lexeme.type == Luau::Lexeme::BrokenInterpDoubleBrace) {
                continue;
            }

            const std::size_t line = lexeme.location.begin.line;
            const std::size_t col = lexeme.location.begin.column;
            const std::size_t len =
                (lexeme.location.end.line == line && lexeme.location.end.column > col)
                    ? static_cast<std::size_t>(lexeme.location.end.column - col)
                    : static_cast<std::size_t>(lexeme.getLength());
            if (len == 0) {
                continue;
            }

            const SemanticTokenType tokenType =
                classifyTokenType(lexeme, prevSignificantType, knownGlobals);

            std::array<std::size_t, layout::Stride> entry{};
            entry[layout::DeltaLine] = line - prevLine;
            entry[layout::DeltaStart] = (entry[layout::DeltaLine] == 0) ? (col - prevCol) : col;
            entry[layout::Length] = len;
            entry[layout::TokenType] = static_cast<std::size_t>(tokenType);
            entry[layout::TokenModifiers] = 0;
            for (const std::size_t value : entry) {
                data.push_back(value);
            }

            prevLine = line;
            prevCol = col;
            if (tokenType != SemanticTokenType::Comment) {
                prevSignificantType = lexeme.type;
            }
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {{"data", std::move(data)}}},
    };
}

class InMemoryFileResolver final : public Luau::FileResolver {
public:
    explicit InMemoryFileResolver(std::string_view source) : source_(source) {}

    std::optional<Luau::SourceCode> readSource(const Luau::ModuleName& name) override {
        if (name != "main.luau") {
            return std::nullopt;
        }
        return Luau::SourceCode{std::string(source_), Luau::SourceCode::Script};
    }

    std::string getHumanReadableModuleName(const Luau::ModuleName& name) const override {
        return name;
    }

    std::optional<std::string> getEnvironmentForModule(
        const Luau::ModuleName& /*name*/) const override {
        return std::nullopt;
    }

private:
    std::string_view source_;
};

[[nodiscard]] json makeDiagnosticEntry(
    const Luau::Location& loc,
    DiagnosticSeverity severity,
    std::string_view source,
    std::string_view message) {
    return json{
        {"range",
         {
             {"start", {{"line", loc.begin.line}, {"character", loc.begin.column}}},
             {"end", {{"line", loc.end.line}, {"character", loc.end.column}}},
         }},
        {"severity", static_cast<int>(severity)},
        {"source", source},
        {"message", message},
    };
}

[[nodiscard]] json makeDiagnosticsResponse(
    const json& id,
    std::string_view source,
    bool enableBuiltins,
    const std::map<std::string, std::string>& definitions) {
    json items = json::array();

    if (!source.empty()) {
        // 1. Syntax diagnostics via Luau::Parser
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        const Luau::ParseResult parseResult =
            Luau::Parser::parse(source.data(), source.size(), names, allocator);

        for (const Luau::ParseError& error : parseResult.errors) {
            items.push_back(makeDiagnosticEntry(
                error.getLocation(), DiagnosticSeverity::Error, "luau-parse", error.getMessage()));
        }

        // 2. Static diagnostics (type errors & lint warnings) via Luau::Frontend
        if (parseResult.errors.empty()) {
            InMemoryFileResolver fileResolver(source);
            Luau::NullConfigResolver configResolver;
            Luau::FrontendOptions options;
            options.retainFullTypeGraphs = false;
            Luau::Frontend frontend(&fileResolver, &configResolver, options);
            frontend.setLuauSolverMode(Luau::SolverMode::Old);

            if (enableBuiltins) {
                Luau::registerBuiltinGlobals(frontend, frontend.globals, false);
            }

            auto loadDef = [&](const std::string& defName, const std::string& defSource) {
                const Luau::LoadDefinitionFileResult defResult = frontend.loadDefinitionFile(
                    frontend.globals,
                    frontend.globals.globalScope,
                    defSource,
                    defName,
                    false);
                if (!defResult.success) {
                    for (const Luau::ParseError& error : defResult.parseResult.errors) {
                        items.push_back(makeDiagnosticEntry(
                            error.getLocation(),
                            DiagnosticSeverity::Error,
                            "luau-def",
                            defName + ": " + error.getMessage()));
                    }
                }
            };

            constexpr std::string_view kSceneDefName = "@engine/scene";
            for (const auto& [defName, defSource] : definitions) {
                if (defName == kSceneDefName) {
                    continue;
                }
                loadDef(defName, defSource);
            }
            if (const auto sceneIt = definitions.find(std::string(kSceneDefName));
                sceneIt != definitions.end()) {
                loadDef(sceneIt->first, sceneIt->second);
            }

            Luau::freeze(frontend.globals.globalTypes);

            const Luau::CheckResult checkResult = frontend.check("main.luau");
            for (const Luau::TypeError& error : checkResult.errors) {
                items.push_back(makeDiagnosticEntry(
                    error.location, DiagnosticSeverity::Error, "luau-type", Luau::toString(error)));
            }
            for (const Luau::LintWarning& warn : checkResult.lintResult.warnings) {
                items.push_back(makeDiagnosticEntry(
                    warn.location, DiagnosticSeverity::Warning, "luau-lint", warn.text));
            }
            for (const Luau::LintWarning& err : checkResult.lintResult.errors) {
                items.push_back(makeDiagnosticEntry(
                    err.location, DiagnosticSeverity::Error, "luau-lint", err.text));
            }
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {{"kind", "full"}, {"items", std::move(items)}}},
    };
}

constexpr int kCompletionKindClass = 7;
constexpr int kCompletionKindField = 5;

[[nodiscard]] bool isLuauIdentifier(std::string_view name) noexcept {
    if (name.empty()) {
        return false;
    }
    const unsigned char first = static_cast<unsigned char>(name.front());
    if (!(std::isalpha(first) || first == '_')) {
        return false;
    }
    for (const char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!(std::isalnum(c) || c == '_')) {
            return false;
        }
    }
    return true;
}

void writeSceneNodeType(std::string& out, const SceneNode& node, std::size_t indentLevel) {
    const std::string baseType = node.typeName.empty() ? "Instance" : node.typeName;
    out += baseType;
    bool wroteChild = false;
    const std::string indent(indentLevel * 4, ' ');
    for (const SceneNode& child : node.children) {
        if (!isLuauIdentifier(child.name)) {
            continue;
        }
        if (!wroteChild) {
            out += " & {\n";
            wroteChild = true;
        }
        out += indent;
        out += child.name;
        out += ": ";
        writeSceneNodeType(out, child, indentLevel + 1);
        out += ",\n";
    }
    if (wroteChild) {
        out.append((indentLevel - 1) * 4, ' ');
        out += '}';
    }
}

[[nodiscard]] std::vector<std::string_view> extractIdentifierChainEndingAt(
    std::string_view source,
    std::size_t end) noexcept {
    std::vector<std::string_view> chain;
    std::size_t pos = end;
    while (pos > 0) {
        std::size_t start = pos;
        while (start > 0 && isIdentifierChar(source[start - 1])) {
            --start;
        }
        if (start == pos) {
            break;
        }
        chain.push_back(source.substr(start, pos - start));
        if (start > 0 && (source[start - 1] == '.' || source[start - 1] == ':')) {
            pos = start - 1;
        } else {
            break;
        }
    }
    std::reverse(chain.begin(), chain.end());
    return chain;
}

[[nodiscard]] const SceneNode* findSceneNode(
    const SceneNode* root,
    const std::vector<std::string_view>& chain) noexcept {
    if (root == nullptr || chain.empty() || root->name != chain[0]) {
        return nullptr;
    }
    const SceneNode* current = root;
    for (std::size_t i = 1; i < chain.size(); ++i) {
        const SceneNode* next = nullptr;
        for (const SceneNode& child : current->children) {
            if (child.name == chain[i]) {
                next = &child;
                break;
            }
        }
        if (next == nullptr) {
            return nullptr;
        }
        current = next;
    }
    return current;
}

struct ChildStringQuery {
    std::vector<std::string_view> parentChain;
    std::string_view prefix;
    bool hasOpeningQuote = false;
};

// Matches: <chain>:FindChild(  or  <chain>:FindChild("prefix  (and WaitChild)
[[nodiscard]] std::optional<ChildStringQuery> extractChildStringQuery(
    std::string_view source,
    std::size_t cursorOffset) noexcept {
    const std::size_t end = std::min(cursorOffset, source.size());
    std::size_t pos = end;
    while (pos > 0 && isIdentifierChar(source[pos - 1])) {
        --pos;
    }
    const std::string_view prefix = source.substr(pos, end - pos);

    bool hasQuote = false;
    if (pos > 0 && (source[pos - 1] == '"' || source[pos - 1] == '\'')) {
        hasQuote = true;
        --pos;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != '(') {
        return std::nullopt;
    }
    --pos;

    std::size_t methodStart = pos;
    while (methodStart > 0 && isIdentifierChar(source[methodStart - 1])) {
        --methodStart;
    }
    const std::string_view method = source.substr(methodStart, pos - methodStart);
    if (method != "FindChild" && method != "WaitChild") {
        return std::nullopt;
    }
    if (methodStart == 0 || (source[methodStart - 1] != ':' && source[methodStart - 1] != '.')) {
        return std::nullopt;
    }

    std::vector<std::string_view> chain =
        extractIdentifierChainEndingAt(source, methodStart - 1);
    if (chain.empty()) {
        return std::nullopt;
    }
    return ChildStringQuery{
        .parentChain = std::move(chain),
        .prefix = prefix,
        .hasOpeningQuote = hasQuote,
    };
}

void collectTypeMembers(
    Luau::TypeId typeId,
    std::set<std::string>& out,
    std::set<Luau::TypeId>& visited) {
    const Luau::TypeId ty = Luau::follow(typeId);
    if (!visited.insert(ty).second) {
        return;
    }
    if (const auto* table = Luau::get<Luau::TableType>(ty)) {
        for (const auto& [propName, _] : table->props) {
            out.insert(propName);
        }
    } else if (const auto* externTy = Luau::get<Luau::ExternType>(ty)) {
        for (const auto& [propName, _] : externTy->props) {
            out.insert(propName);
        }
        if (externTy->parent.has_value()) {
            collectTypeMembers(*externTy->parent, out, visited);
        }
    } else if (const auto* intersection = Luau::get<Luau::IntersectionType>(ty)) {
        for (const Luau::TypeId part : intersection->parts) {
            collectTypeMembers(part, out, visited);
        }
    }
}

[[nodiscard]] json makeCompletionResponse(
    const json& id,
    std::string_view source,
    std::size_t cursorOffset,
    const std::set<std::string>& knownGlobals,
    const std::set<std::string>& knownTypes,
    const std::map<std::string, std::set<std::string>>& tableMembers,
    const std::map<std::string, std::set<std::string>>& typeMembers,
    const SceneNode* sceneRoot) {
    const std::string_view prefix = extractPrefixBefore(source, cursorOffset);
    std::set<std::string> seen;
    json items = json::array();

    auto addItemWithText =
        [&](std::string_view label, std::string_view insertText, int kind, std::string_view detail, std::string_view filterPrefix) {
            if (!filterPrefix.empty() && !startsWithIgnoreCase(label, filterPrefix)) {
                return;
            }
            std::string key(label);
            if (!seen.insert(key).second) {
                return;
            }
            items.push_back(json{
                {"label", key},
                {"insertText", std::string(insertText)},
                {"kind", kind},
                {"detail", detail},
            });
        };

    auto addItem = [&](std::string_view label, int kind, std::string_view detail) {
        addItemWithText(label, label, kind, detail, prefix);
    };

    // 1. FindChild( / WaitChild( child-instance string completion
    if (const auto childQuery = extractChildStringQuery(source, cursorOffset); childQuery.has_value()) {
        if (const SceneNode* node = findSceneNode(sceneRoot, childQuery->parentChain)) {
            for (const SceneNode& child : node->children) {
                const std::string insertText =
                    childQuery->hasOpeningQuote ? child.name : ("\"" + child.name + "\"");
                const std::string detail =
                    (child.typeName.empty() ? "Instance" : child.typeName) + " (child)";
                addItemWithText(
                    child.name, insertText, kCompletionKindField, detail, childQuery->prefix);
            }
        }
        return json{
            {"jsonrpc", "2.0"},
            {"id", id},
            {"result", {{"isIncomplete", false}, {"items", std::move(items)}}},
        };
    }

    // 2. Member chain completion: workspace.Cube.  or  math.
    const std::size_t end = std::min(cursorOffset, source.size());
    std::size_t prefixStart = end;
    while (prefixStart > 0 && isIdentifierChar(source[prefixStart - 1])) {
        --prefixStart;
    }
    if (prefixStart > 0 && (source[prefixStart - 1] == '.' || source[prefixStart - 1] == ':')) {
        const std::vector<std::string_view> chain =
            extractIdentifierChainEndingAt(source, prefixStart - 1);
        if (!chain.empty()) {
            if (const SceneNode* node = findSceneNode(sceneRoot, chain)) {
                for (const SceneNode& child : node->children) {
                    const std::string detail =
                        (child.typeName.empty() ? "Instance" : child.typeName) + " (child)";
                    addItem(child.name, kCompletionKindField, detail);
                }
                const std::string typeName = node->typeName.empty() ? "Instance" : node->typeName;
                if (const auto it = typeMembers.find(typeName); it != typeMembers.end()) {
                    for (const std::string& member : it->second) {
                        addItem(member, kCompletionKindField, typeName + " member");
                    }
                }
            } else if (chain.size() == 1) {
                if (const auto it = tableMembers.find(std::string(chain[0]));
                    it != tableMembers.end()) {
                    for (const std::string& member : it->second) {
                        addItem(member, kCompletionKindField, std::string(chain[0]) + " member");
                    }
                }
            }
            return json{
                {"jsonrpc", "2.0"},
                {"id", id},
                {"result", {{"isIncomplete", false}, {"items", std::move(items)}}},
            };
        }
    }

    for (const std::string_view keyword : kLuauKeywords) {
        addItem(keyword, kCompletionKindKeyword, "keyword");
    }
    for (const std::string& globalName : knownGlobals) {
        addItem(globalName, kCompletionKindVariable, "global");
    }
    for (const std::string& typeName : knownTypes) {
        addItem(typeName, kCompletionKindClass, "type");
    }

    if (!source.empty()) {
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::Lexer lexer(source.data(), source.size(), names);
        lexer.setSkipComments(true);

        while (true) {
            const Luau::Lexeme lexeme = lexer.next();
            if (lexeme.type == Luau::Lexeme::Eof) {
                break;
            }
            if (lexeme.type != Luau::Lexeme::Name || lexeme.name == nullptr) {
                continue;
            }
            const std::string_view name(lexeme.name);
            if (!prefix.empty() && name == prefix) {
                continue;
            }
            addItem(name, kCompletionKindVariable, "identifier");
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {{"isIncomplete", false}, {"items", std::move(items)}}},
    };
}

} // namespace

void LuauLanguageService::ensureSymbolCache() const {
    if (symbolCache_.valid && symbolCache_.revision == definitionRevision_) {
        return;
    }

    symbolCache_.globals.clear();
    symbolCache_.types.clear();
    symbolCache_.tableMembers.clear();
    symbolCache_.typeMembers.clear();

    InMemoryFileResolver fileResolver("");
    Luau::NullConfigResolver configResolver;
    Luau::FrontendOptions options;
    options.retainFullTypeGraphs = false;
    Luau::Frontend frontend(&fileResolver, &configResolver, options);
    frontend.setLuauSolverMode(Luau::SolverMode::Old);

    if (builtinGlobalsEnabled_) {
        Luau::registerBuiltinGlobals(frontend, frontend.globals, true);
    }

    constexpr std::string_view kSceneDefName = "@engine/scene";
    for (const auto& [defName, defSource] : definitions_) {
        if (defName == kSceneDefName) {
            continue;
        }
        frontend.loadDefinitionFile(
            frontend.globals,
            frontend.globals.globalScope,
            defSource,
            defName,
            false);
    }
    if (const auto sceneIt = definitions_.find(std::string(kSceneDefName));
        sceneIt != definitions_.end()) {
        frontend.loadDefinitionFile(
            frontend.globals,
            frontend.globals.globalScope,
            sceneIt->second,
            sceneIt->first,
            false);
    }

    if (frontend.globals.globalScope != nullptr) {
        for (const auto& [name, binding] : frontend.globals.globalScope->bindings) {
            if (name.c_str() == nullptr) {
                continue;
            }
            std::string globalName(name.c_str());
            symbolCache_.globals.insert(globalName);

            std::set<Luau::TypeId> visited;
            collectTypeMembers(binding.typeId, symbolCache_.tableMembers[globalName], visited);
        }

        for (const auto& [typeName, typeFun] : frontend.globals.globalScope->exportedTypeBindings) {
            symbolCache_.types.insert(typeName);
            std::set<Luau::TypeId> visited;
            collectTypeMembers(typeFun.type, symbolCache_.typeMembers[typeName], visited);
        }
    }

    symbolCache_.revision = definitionRevision_;
    symbolCache_.valid = true;
}

std::string LuauLanguageService::handleJsonRpc(std::string_view requestJson) const {
    const json req = json::parse(requestJson, nullptr, false);
    if (req.is_discarded() || !req.is_object()) {
        return makeErrorResponse(nullptr, -32700, "Parse error").dump();
    }

    if (!req.contains("id")) {
        // JSON-RPC 2.0 notifications do not expect a response.
        return {};
    }
    const json& id = req["id"];

    if (!req.contains("method") || !req["method"].is_string()) {
        return makeErrorResponse(id, -32700, "Parse error: missing method").dump();
    }
    const std::string method = req["method"].get<std::string>();

    std::string source;
    std::size_t line = 0;
    std::size_t character = 0;
    if (req.contains("params") && req["params"].is_object()) {
        const json& params = req["params"];
        if (params.contains("textDocument") && params["textDocument"].is_object()) {
            const json& doc = params["textDocument"];
            if (doc.contains("text") && doc["text"].is_string()) {
                source = doc["text"].get<std::string>();
            }
        }
        if (params.contains("position") && params["position"].is_object()) {
            const json& pos = params["position"];
            if (pos.contains("line") && pos["line"].is_number_unsigned()) {
                line = pos["line"].get<std::size_t>();
            }
            if (pos.contains("character") && pos["character"].is_number_unsigned()) {
                character = pos["character"].get<std::size_t>();
            }
        }
    }

    if (method == "textDocument/semanticTokens/full") {
        ensureSymbolCache();
        return makeSemanticTokensResponse(id, source, symbolCache_.globals).dump();
    }
    if (method == "textDocument/diagnostic") {
        return makeDiagnosticsResponse(id, source, builtinGlobalsEnabled_, definitions_).dump();
    }
    if (method == "textDocument/completion") {
        ensureSymbolCache();
        const std::size_t cursorOffset = lineColToOffset(source, line, character);
        const SceneNode* sceneRoot = sceneTree_.has_value() ? &(*sceneTree_) : nullptr;
        return makeCompletionResponse(
                   id,
                   source,
                   cursorOffset,
                   symbolCache_.globals,
                   symbolCache_.types,
                   symbolCache_.tableMembers,
                   symbolCache_.typeMembers,
                   sceneRoot)
            .dump();
    }

    return makeErrorResponse(id, -32601, "Method not found").dump();
}

void LuauLanguageService::setBuiltinGlobalsEnabled(bool enabled) noexcept {
    if (builtinGlobalsEnabled_ != enabled) {
        builtinGlobalsEnabled_ = enabled;
        ++definitionRevision_;
    }
}

void LuauLanguageService::setDefinition(std::string name, std::string dluauContent) {
    definitions_.insert_or_assign(std::move(name), std::move(dluauContent));
    ++definitionRevision_;
}

void LuauLanguageService::removeDefinition(std::string_view name) {
    if (const auto it = definitions_.find(std::string(name)); it != definitions_.end()) {
        definitions_.erase(it);
        ++definitionRevision_;
    }
}

void LuauLanguageService::clearDefinitions() noexcept {
    if (!definitions_.empty()) {
        definitions_.clear();
        ++definitionRevision_;
    }
}

std::string LuauLanguageService::buildSceneDefinition(const SceneNode& root) {
    std::string out = "declare " + root.name + ": ";
    writeSceneNodeType(out, root, 1);
    out += '\n';
    return out;
}

void LuauLanguageService::setSceneTree(SceneNode root) {
    std::string def = buildSceneDefinition(root);
    sceneTree_ = std::move(root);
    setDefinition("@engine/scene", std::move(def));
}

void LuauLanguageService::clearSceneTree() noexcept {
    if (sceneTree_.has_value()) {
        sceneTree_.reset();
        removeDefinition("@engine/scene");
    }
}

} // namespace intellilune
