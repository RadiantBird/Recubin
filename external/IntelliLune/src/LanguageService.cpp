#include "intellilune/LanguageService.hpp"

#include <luau/Ast.h>
#include <luau/AstQuery.h>
#include <luau/Autocomplete.h>
#include <luau/BuiltinDefinitions.h>
#include <luau/Error.h>
#include <luau/FileResolver.h>
#include <luau/Frontend.h>
#include <luau/Lexer.h>
#include <luau/Module.h>
#include <luau/Parser.h>
#include <luau/ScopedSeenSet.h>
#include <luau/ToString.h>
#include <luau/Type.h>
#include <luau/TypePack.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace intellilune {

namespace {

using json = nlohmann::json;

constexpr std::array<std::string_view, 24> kLuauKeywords = {
    "and",    "break", "continue", "do",   "else",     "elseif", "end",    "export",
    "false",  "for",   "function", "if",   "in",       "local",  "nil",    "not",
    "or",     "repeat","return",   "then", "true",     "type",   "until",  "while",
};

constexpr int kCompletionKindMethod = 2;
constexpr int kCompletionKindFunction = 3;
constexpr int kCompletionKindField = 5;
constexpr int kCompletionKindVariable = 6;
constexpr int kCompletionKindClass = 7;
constexpr int kCompletionKindModule = 9;
constexpr int kCompletionKindKeyword = 14;

constexpr std::string_view kSceneDefName = "@engine/scene";
constexpr std::string_view kScriptDefName = "@engine/script";
constexpr std::string_view kMainModuleName = "main.luau";

[[nodiscard]] bool isIdentifierChar(char c) noexcept {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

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

[[nodiscard]] Luau::Position offsetToPosition(std::string_view source, std::size_t offset) noexcept {
    Luau::Position pos{0, 0};
    const std::size_t end = std::min(offset, source.size());
    for (std::size_t i = 0; i < end; ++i) {
        if (source[i] == '\n') {
            ++pos.line;
            pos.column = 0;
        } else {
            ++pos.column;
        }
    }
    return pos;
}

[[nodiscard]] bool locationContains(const Luau::Location& loc, Luau::Position pos) noexcept {
    if (pos.line < loc.begin.line || pos.line > loc.end.line) {
        return false;
    }
    if (pos.line == loc.begin.line && pos.column < loc.begin.column) {
        return false;
    }
    if (pos.line == loc.end.line && pos.column > loc.end.column) {
        return false;
    }
    return true;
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

[[nodiscard]] bool isTypeAnnotationContext(std::string_view source, std::size_t cursorOffset) noexcept {
    std::size_t pos = std::min(cursorOffset, source.size());
    while (pos > 0 && isIdentifierChar(source[pos - 1])) {
        --pos;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != ':') {
        return false;
    }
    --pos;
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos > 0 && source[pos - 1] == ')') {
        return true;
    }

    const std::size_t nameEnd = pos;
    while (pos > 0 && isIdentifierChar(source[pos - 1])) {
        --pos;
    }
    if (pos == nameEnd) {
        return false;
    }
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos > 0 && (source[pos - 1] == '(' || source[pos - 1] == ',')) {
        return true;
    }

    const std::size_t wordEnd = pos;
    while (pos > 0 && isIdentifierChar(source[pos - 1])) {
        --pos;
    }
    const std::string_view previous = source.substr(pos, wordEnd - pos);
    return previous == "local" || previous == "for";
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

class InMemoryFileResolver final : public Luau::FileResolver {
public:
    explicit InMemoryFileResolver(std::string source) : source_(std::move(source)) {}

    std::optional<Luau::SourceCode> readSource(const Luau::ModuleName& name) override {
        if (name != kMainModuleName) {
            return std::nullopt;
        }
        return Luau::SourceCode{source_, Luau::SourceCode::Script};
    }

    std::string getHumanReadableModuleName(const Luau::ModuleName& name) const override {
        return name;
    }

    std::optional<std::string> getEnvironmentForModule(
        const Luau::ModuleName& /*name*/) const override {
        return std::nullopt;
    }

private:
    std::string source_;
};

[[nodiscard]] std::string withoutGenericScriptDeclare(const std::string& source) {
    std::string out;
    out.reserve(source.size());
    std::size_t begin = 0;
    bool removed = false;
    while (begin <= source.size()) {
        const std::size_t end = source.find('\n', begin);
        const std::size_t lineEnd = end == std::string::npos ? source.size() : end;
        std::string_view line(source.data() + begin, lineEnd - begin);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        std::size_t lead = 0;
        while (lead < line.size() && (line[lead] == ' ' || line[lead] == '\t')) {
            ++lead;
        }
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (!removed && line.substr(lead) == "declare script: Script") {
            removed = true;
        } else {
            out.append(source, begin, lineEnd - begin);
            if (end != std::string::npos) {
                out.push_back('\n');
            }
        }
        if (end == std::string::npos) {
            break;
        }
        begin = end + 1;
    }
    return out;
}

[[nodiscard]] std::string definitionTextForLoad(
    const std::string& defName,
    const std::string& defSource,
    bool replaceGenericScript) {
    if (!replaceGenericScript || defName == kScriptDefName || defName == kSceneDefName) {
        return defSource;
    }
    return withoutGenericScriptDeclare(defSource);
}

void loadDefinitionFiles(
    Luau::Frontend& frontend,
    Luau::GlobalTypes& globals,
    bool typeCheckForAutocomplete,
    const std::map<std::string, std::string>& definitions) {
    const bool replaceGenericScript = definitions.contains(std::string(kScriptDefName));
    auto loadDef = [&](const std::string& defName, const std::string& defSource) {
        frontend.loadDefinitionFile(
            globals,
            globals.globalScope,
            definitionTextForLoad(defName, defSource, replaceGenericScript),
            defName,
            false,
            typeCheckForAutocomplete);
    };

    for (const auto& [defName, defSource] : definitions) {
        if (defName == kSceneDefName || defName == kScriptDefName) {
            continue;
        }
        loadDef(defName, defSource);
    }
    if (const auto scriptIt = definitions.find(std::string(kScriptDefName));
        scriptIt != definitions.end()) {
        loadDef(scriptIt->first, scriptIt->second);
    }
    if (const auto sceneIt = definitions.find(std::string(kSceneDefName));
        sceneIt != definitions.end()) {
        loadDef(sceneIt->first, sceneIt->second);
    }
}

void loadDefinitionsIntoFrontend(
    Luau::Frontend& frontend,
    bool enableBuiltins,
    bool forAutocomplete,
    const std::map<std::string, std::string>& definitions) {
    // Definition files are always typechecked against frontend.globals, even when
    // the persisted types are stored in globalsForAutocomplete.
    if (enableBuiltins) {
        Luau::registerBuiltinGlobals(frontend, frontend.globals, false);
        if (forAutocomplete) {
            Luau::registerBuiltinGlobals(frontend, frontend.globalsForAutocomplete, true);
        }
    }

    loadDefinitionFiles(frontend, frontend.globals, false, definitions);
    if (forAutocomplete) {
        loadDefinitionFiles(frontend, frontend.globalsForAutocomplete, true, definitions);
    }
}

struct CheckedModule {
    InMemoryFileResolver fileResolver;
    Luau::NullConfigResolver configResolver;
    Luau::Frontend frontend;
    Luau::ModulePtr module;

    CheckedModule(
        std::string source,
        bool enableBuiltins,
        bool forAutocomplete,
        const std::map<std::string, std::string>& definitions)
        : fileResolver(std::move(source))
        , frontend(&fileResolver, &configResolver, makeOptions(forAutocomplete)) {
        frontend.setLuauSolverMode(Luau::SolverMode::Old);
        loadDefinitionsIntoFrontend(frontend, enableBuiltins, forAutocomplete, definitions);
        Luau::freeze(frontend.globals.globalTypes);
        if (forAutocomplete) {
            Luau::freeze(frontend.globalsForAutocomplete.globalTypes);
        }
        frontend.check(std::string(kMainModuleName));
        if (forAutocomplete) {
            module = frontend.moduleResolverForAutocomplete.getModule(std::string(kMainModuleName));
        } else {
            module = frontend.moduleResolver.getModule(std::string(kMainModuleName));
        }
    }

    static Luau::FrontendOptions makeOptions(bool forAutocomplete) {
        Luau::FrontendOptions options;
        options.retainFullTypeGraphs = forAutocomplete;
        options.forAutocomplete = forAutocomplete;
        return options;
    }
};

[[nodiscard]] std::vector<std::string> splitScenePath(std::string_view path) {
    std::vector<std::string> parts;
    std::string current;
    for (const char ch : path) {
        if (ch == '\\' || ch == '/') {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
            continue;
        }
        current.push_back(ch);
    }
    if (!current.empty()) {
        parts.push_back(current);
    }
    return parts;
}

[[nodiscard]] const SceneNode* findChildNode(const SceneNode& node, std::string_view name) noexcept {
    for (const SceneNode& child : node.children) {
        if (child.name == name) {
            return &child;
        }
    }
    return nullptr;
}

[[nodiscard]] const SceneNode* findSceneNodeByPath(
    const SceneNode* root,
    std::string_view path) noexcept {
    if (root == nullptr) {
        return nullptr;
    }
    const std::vector<std::string> parts = splitScenePath(path);
    if (parts.empty()) {
        return nullptr;
    }
    std::size_t index = 0;
    if (parts[0] == root->name) {
        if (parts.size() == 1) {
            return root;
        }
        index = 1;
    }
    const SceneNode* current = root;
    for (; index < parts.size(); ++index) {
        current = findChildNode(*current, parts[index]);
        if (current == nullptr) {
            return nullptr;
        }
    }
    return current;
}

[[nodiscard]] const SceneNode* findParentNode(
    const SceneNode* root,
    const SceneNode* target) noexcept {
    if (root == nullptr || target == nullptr || root == target) {
        return nullptr;
    }
    for (const SceneNode& child : root->children) {
        if (&child == target) {
            return root;
        }
        if (const SceneNode* found = findParentNode(&child, target)) {
            return found;
        }
    }
    return nullptr;
}

[[nodiscard]] std::string sceneNodePath(const SceneNode* root, const SceneNode* target) {
    if (root == nullptr || target == nullptr) {
        return {};
    }
    if (root == target) {
        return root->name;
    }
    std::vector<std::string> parts;
    const SceneNode* current = target;
    while (current != nullptr && current != root) {
        parts.push_back(current->name);
        current = findParentNode(root, current);
    }
    if (current != root) {
        return {};
    }
    std::reverse(parts.begin(), parts.end());
    std::string path;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) {
            path += '\\';
        }
        path += parts[i];
    }
    return path;
}

[[nodiscard]] std::string sceneNodeExpr(const SceneNode* root, const SceneNode* target) {
    if (root == nullptr || target == nullptr) {
        return {};
    }
    if (root == target) {
        return root->name;
    }
    std::vector<std::string> parts;
    const SceneNode* current = target;
    while (current != nullptr && current != root) {
        if (!isLuauIdentifier(current->name)) {
            return {};
        }
        parts.push_back(current->name);
        current = findParentNode(root, current);
    }
    if (current != root || !isLuauIdentifier(root->name)) {
        return {};
    }
    std::reverse(parts.begin(), parts.end());
    std::string expr = root->name;
    for (const std::string& part : parts) {
        expr += '.';
        expr += part;
    }
    return expr;
}

void collectModuleScripts(
    const SceneNode* root,
    const SceneNode* node,
    std::vector<const SceneNode*>& out) {
    if (node == nullptr) {
        return;
    }
    if (node != root && node->typeName == "ModuleScript") {
        out.push_back(node);
    }
    for (const SceneNode& child : node->children) {
        collectModuleScripts(root, &child, out);
    }
}

struct LocalBinding {
    std::string name;
    const Luau::AstExpr* init = nullptr;
    Luau::Position declaredAt{0, 0};
};

void collectLocalsFromStat(
    Luau::AstStat* stat,
    Luau::Position cursor,
    std::vector<LocalBinding>& locals);

void collectLocalsFromBlock(
    Luau::AstStatBlock* block,
    Luau::Position cursor,
    std::vector<LocalBinding>& locals) {
    if (block == nullptr) {
        return;
    }
    for (Luau::AstStat* stat : block->body) {
        collectLocalsFromStat(stat, cursor, locals);
    }
}

void collectLocalsFromStat(
    Luau::AstStat* stat,
    Luau::Position cursor,
    std::vector<LocalBinding>& locals) {
    if (stat == nullptr) {
        return;
    }
    if (stat->location.begin.line > cursor.line ||
        (stat->location.begin.line == cursor.line && stat->location.begin.column > cursor.column)) {
        return;
    }

    if (auto* block = stat->as<Luau::AstStatBlock>()) {
        collectLocalsFromBlock(block, cursor, locals);
        return;
    }
    if (auto* local = stat->as<Luau::AstStatLocal>()) {
        for (std::size_t i = 0; i < local->vars.size; ++i) {
            Luau::AstLocal* var = local->vars.data[i];
            if (var == nullptr || var->name.value == nullptr) {
                continue;
            }
            if (var->location.begin.line > cursor.line ||
                (var->location.begin.line == cursor.line &&
                 var->location.begin.column >= cursor.column)) {
                continue;
            }
            LocalBinding binding;
            binding.name = var->name.value;
            binding.declaredAt = var->location.begin;
            if (i < local->values.size) {
                binding.init = local->values.data[i];
            }
            locals.push_back(std::move(binding));
        }
        return;
    }
    if (auto* ifStat = stat->as<Luau::AstStatIf>()) {
        collectLocalsFromBlock(ifStat->thenbody, cursor, locals);
        collectLocalsFromStat(ifStat->elsebody, cursor, locals);
        return;
    }
    if (auto* whileStat = stat->as<Luau::AstStatWhile>()) {
        collectLocalsFromBlock(whileStat->body, cursor, locals);
        return;
    }
    if (auto* repeatStat = stat->as<Luau::AstStatRepeat>()) {
        collectLocalsFromBlock(repeatStat->body, cursor, locals);
        return;
    }
    if (auto* forStat = stat->as<Luau::AstStatFor>()) {
        collectLocalsFromBlock(forStat->body, cursor, locals);
        return;
    }
    if (auto* forIn = stat->as<Luau::AstStatForIn>()) {
        collectLocalsFromBlock(forIn->body, cursor, locals);
        return;
    }
    if (auto* func = stat->as<Luau::AstStatFunction>()) {
        if (func->func != nullptr) {
            collectLocalsFromBlock(func->func->body, cursor, locals);
        }
        return;
    }
    if (auto* localFunc = stat->as<Luau::AstStatLocalFunction>()) {
        if (localFunc->func != nullptr) {
            collectLocalsFromBlock(localFunc->func->body, cursor, locals);
        }
    }
}

[[nodiscard]] const LocalBinding* findLocalBinding(
    const std::vector<LocalBinding>& locals,
    std::string_view name) noexcept {
    for (auto it = locals.rbegin(); it != locals.rend(); ++it) {
        if (it->name == name) {
            return &(*it);
        }
    }
    return nullptr;
}

struct SceneResolveContext {
    const SceneNode* root = nullptr;
    const SceneNode* currentScript = nullptr;
    const std::vector<LocalBinding>* locals = nullptr;
};

[[nodiscard]] const SceneNode* resolveSceneExpr(
    const Luau::AstExpr* expr,
    const SceneResolveContext& ctx);

[[nodiscard]] const SceneNode* resolveFindChildCall(
    const Luau::AstExprCall* call,
    const SceneResolveContext& ctx) {
    if (call == nullptr || call->func == nullptr || call->args.size == 0) {
        return nullptr;
    }
    const auto* index = call->func->as<Luau::AstExprIndexName>();
    if (index == nullptr || index->index.value == nullptr) {
        return nullptr;
    }
    const std::string_view method = index->index.value;
    if (method != "FindChild" && method != "WaitChild") {
        return nullptr;
    }
    const SceneNode* parent = resolveSceneExpr(index->expr, ctx);
    if (parent == nullptr) {
        return nullptr;
    }
    const auto* nameExpr = call->args.data[0]->as<Luau::AstExprConstantString>();
    if (nameExpr == nullptr) {
        return nullptr;
    }
    const std::string_view childName(nameExpr->value.data, nameExpr->value.size);
    return findChildNode(*parent, childName);
}

[[nodiscard]] const SceneNode* resolveSceneExpr(
    const Luau::AstExpr* expr,
    const SceneResolveContext& ctx) {
    if (expr == nullptr || ctx.root == nullptr) {
        return nullptr;
    }
    if (const auto* group = expr->as<Luau::AstExprGroup>()) {
        return resolveSceneExpr(group->expr, ctx);
    }
    if (const auto* global = expr->as<Luau::AstExprGlobal>()) {
        if (global->name.value == nullptr) {
            return nullptr;
        }
        const std::string_view name = global->name.value;
        if (name == ctx.root->name) {
            return ctx.root;
        }
        if (name == "script") {
            return ctx.currentScript;
        }
        return nullptr;
    }
    if (const auto* local = expr->as<Luau::AstExprLocal>()) {
        if (local->local == nullptr || local->local->name.value == nullptr || ctx.locals == nullptr) {
            return nullptr;
        }
        const LocalBinding* binding = findLocalBinding(*ctx.locals, local->local->name.value);
        if (binding == nullptr || binding->init == nullptr) {
            return nullptr;
        }
        return resolveSceneExpr(binding->init, ctx);
    }
    if (const auto* index = expr->as<Luau::AstExprIndexName>()) {
        if (index->index.value == nullptr) {
            return nullptr;
        }
        const SceneNode* parent = resolveSceneExpr(index->expr, ctx);
        if (parent == nullptr) {
            return nullptr;
        }
        const std::string_view member = index->index.value;
        if (member == "Parent") {
            return findParentNode(ctx.root, parent);
        }
        return findChildNode(*parent, member);
    }
    if (const auto* call = expr->as<Luau::AstExprCall>()) {
        return resolveFindChildCall(call, ctx);
    }
    return nullptr;
}

[[nodiscard]] const SceneNode* resolveSceneChain(
    const std::vector<std::string_view>& chain,
    const SceneResolveContext& ctx) {
    if (chain.empty() || ctx.root == nullptr) {
        return nullptr;
    }
    const SceneNode* current = nullptr;
    const std::string_view first = chain[0];
    if (first == ctx.root->name) {
        current = ctx.root;
    } else if (first == "script") {
        current = ctx.currentScript;
    } else if (ctx.locals != nullptr) {
        if (const LocalBinding* binding = findLocalBinding(*ctx.locals, first)) {
            current = resolveSceneExpr(binding->init, ctx);
        }
    }
    if (current == nullptr) {
        return nullptr;
    }
    for (std::size_t i = 1; i < chain.size(); ++i) {
        if (chain[i] == "Parent") {
            current = findParentNode(ctx.root, current);
        } else {
            current = findChildNode(*current, chain[i]);
        }
        if (current == nullptr) {
            return nullptr;
        }
    }
    return current;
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

struct ChildStringQuery {
    std::vector<std::string_view> parentChain;
    std::string_view prefix;
    bool hasOpeningQuote = false;
};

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

struct RequireQuery {
    std::string_view prefix;
};

[[nodiscard]] std::optional<RequireQuery> extractRequireQuery(
    std::string_view source,
    std::size_t cursorOffset) noexcept {
    const std::size_t end = std::min(cursorOffset, source.size());
    std::size_t pos = end;
    while (pos > 0 && isIdentifierChar(source[pos - 1])) {
        --pos;
    }
    const std::string_view prefix = source.substr(pos, end - pos);
    while (pos > 0 && (source[pos - 1] == ' ' || source[pos - 1] == '\t')) {
        --pos;
    }
    if (pos == 0 || source[pos - 1] != '(') {
        return std::nullopt;
    }
    --pos;
    std::size_t nameStart = pos;
    while (nameStart > 0 && isIdentifierChar(source[nameStart - 1])) {
        --nameStart;
    }
    if (source.substr(nameStart, pos - nameStart) != "require") {
        return std::nullopt;
    }
    return RequireQuery{.prefix = prefix};
}

void rememberMemberType(
    std::map<std::string, std::string>* memberTypes,
    const std::string& propName,
    const Luau::Property& prop);

void collectTypeMembers(
    Luau::TypeId typeId,
    std::set<std::string>& out,
    std::set<Luau::TypeId>& visited,
    std::map<std::string, std::string>* memberTypes = nullptr) {
    const Luau::TypeId ty = Luau::follow(typeId);
    if (!visited.insert(ty).second) {
        return;
    }
    if (const auto* table = Luau::get<Luau::TableType>(ty)) {
        for (const auto& [propName, prop] : table->props) {
            out.insert(propName);
            rememberMemberType(memberTypes, propName, prop);
        }
    } else if (const auto* externTy = Luau::get<Luau::ExternType>(ty)) {
        for (const auto& [propName, prop] : externTy->props) {
            out.insert(propName);
            rememberMemberType(memberTypes, propName, prop);
        }
        if (externTy->parent.has_value()) {
            collectTypeMembers(*externTy->parent, out, visited, memberTypes);
        }
    } else if (const auto* intersection = Luau::get<Luau::IntersectionType>(ty)) {
        for (const Luau::TypeId part : intersection->parts) {
            collectTypeMembers(part, out, visited, memberTypes);
        }
    }
}

[[nodiscard]] std::string typeToString(Luau::TypeId typeId);

void rememberMemberType(
    std::map<std::string, std::string>* memberTypes,
    const std::string& propName,
    const Luau::Property& prop) {
    if (memberTypes == nullptr || propName.empty()) {
        return;
    }
    std::optional<Luau::TypeId> typeId = prop.readTy;
    if (!typeId.has_value()) {
        typeId = prop.writeTy;
    }
    if (!typeId.has_value()) {
        return;
    }
    std::string text = typeToString(*typeId);
    if (text.empty()) {
        return;
    }
    const auto existing = memberTypes->find(propName);
    const bool incomingIsAny = text == "any";
    const bool existingIsAny = existing != memberTypes->end() &&
        (existing->second == "any" || existing->second.find("& any") != std::string::npos ||
         existing->second.find("any &") != std::string::npos);
    if (existing == memberTypes->end() || (existingIsAny && !incomingIsAny)) {
        (*memberTypes)[propName] = std::move(text);
    }
}

[[nodiscard]] std::string typeToString(Luau::TypeId typeId) {
    if (typeId == nullptr) {
        return {};
    }
    return Luau::toString(typeId);
}

[[nodiscard]] int completionKindFromAutocomplete(Luau::AutocompleteEntryKind kind) noexcept {
    switch (kind) {
    case Luau::AutocompleteEntryKind::Property:
        return kCompletionKindField;
    case Luau::AutocompleteEntryKind::Binding:
        return kCompletionKindVariable;
    case Luau::AutocompleteEntryKind::Keyword:
        return kCompletionKindKeyword;
    case Luau::AutocompleteEntryKind::Type:
        return kCompletionKindClass;
    case Luau::AutocompleteEntryKind::Module:
    case Luau::AutocompleteEntryKind::RequirePath:
        return kCompletionKindModule;
    case Luau::AutocompleteEntryKind::GeneratedFunction:
        return kCompletionKindFunction;
    default:
        return kCompletionKindVariable;
    }
}

[[nodiscard]] std::string autocompleteDetail(const Luau::AutocompleteEntry& entry) {
    if (entry.type.has_value()) {
        return typeToString(*entry.type);
    }
    switch (entry.kind) {
    case Luau::AutocompleteEntryKind::Keyword:
        return "keyword";
    case Luau::AutocompleteEntryKind::Type:
        return "type";
    case Luau::AutocompleteEntryKind::Binding:
        return "local";
    case Luau::AutocompleteEntryKind::Property:
        return "member";
    default:
        return {};
    }
}

struct ParseBundle {
    Luau::Allocator allocator;
    Luau::AstNameTable names;
    Luau::ParseResult parseResult;

    explicit ParseBundle(std::string_view source)
        : names(allocator)
        , parseResult(Luau::Parser::parse(source.data(), source.size(), names, allocator)) {}
};

[[nodiscard]] SceneResolveContext makeSceneContext(
    const SceneNode* sceneRoot,
    const std::optional<std::string>& currentScriptPath,
    const std::vector<LocalBinding>& locals) {
    SceneResolveContext ctx;
    ctx.root = sceneRoot;
    ctx.locals = &locals;
    if (sceneRoot != nullptr && currentScriptPath.has_value()) {
        ctx.currentScript = findSceneNodeByPath(sceneRoot, *currentScriptPath);
    }
    return ctx;
}

void collectLocalsBeforeCursor(
    std::string_view source,
    std::size_t cursorOffset,
    ParseBundle& parsed,
    std::vector<LocalBinding>& locals) {
    if (parsed.parseResult.root == nullptr) {
        return;
    }
    collectLocalsFromBlock(parsed.parseResult.root, offsetToPosition(source, cursorOffset), locals);
}

[[nodiscard]] json makeCompletionResponse(
    const json& id,
    std::string_view source,
    std::size_t cursorOffset,
    std::size_t line,
    std::size_t character,
    const std::set<std::string>& knownGlobals,
    const std::set<std::string>& knownTypes,
    const std::map<std::string, std::set<std::string>>& tableMembers,
    const std::map<std::string, std::set<std::string>>& typeMembers,
    const SceneNode* sceneRoot,
    const std::optional<std::string>& currentScriptPath,
    bool enableBuiltins,
    const std::map<std::string, std::string>& definitions) {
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

    ParseBundle parsed(source);
    std::vector<LocalBinding> locals;
    collectLocalsBeforeCursor(source, cursorOffset, parsed, locals);
    const SceneResolveContext sceneCtx = makeSceneContext(sceneRoot, currentScriptPath, locals);

    if (const auto requireQuery = extractRequireQuery(source, cursorOffset); requireQuery.has_value()) {
        std::vector<const SceneNode*> modules;
        collectModuleScripts(sceneRoot, sceneRoot, modules);
        for (const SceneNode* moduleNode : modules) {
            const std::string expr = sceneNodeExpr(sceneRoot, moduleNode);
            if (expr.empty()) {
                continue;
            }
            addItemWithText(
                expr,
                expr,
                kCompletionKindModule,
                "ModuleScript",
                requireQuery->prefix);
        }
        if (!items.empty()) {
            return json{
                {"jsonrpc", "2.0"},
                {"id", id},
                {"result", {{"isIncomplete", false}, {"items", std::move(items)}}},
            };
        }
    }

    if (const auto childQuery = extractChildStringQuery(source, cursorOffset); childQuery.has_value()) {
        if (const SceneNode* node = resolveSceneChain(childQuery->parentChain, sceneCtx)) {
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

    const std::size_t end = std::min(cursorOffset, source.size());
    std::size_t prefixStart = end;
    while (prefixStart > 0 && isIdentifierChar(source[prefixStart - 1])) {
        --prefixStart;
    }
    const bool typeAnnotation = isTypeAnnotationContext(source, cursorOffset);
    const bool memberAccess =
        !typeAnnotation && prefixStart > 0 &&
        (source[prefixStart - 1] == '.' || source[prefixStart - 1] == ':');
    const bool methodAccess = memberAccess && source[prefixStart - 1] == ':';

    auto addSceneMembers = [&](const SceneNode* node) {
        if (node == nullptr) {
            return;
        }
        if (!methodAccess) {
            for (const SceneNode& child : node->children) {
                if (!isLuauIdentifier(child.name)) {
                    continue;
                }
                const std::string detail =
                    (child.typeName.empty() ? "Instance" : child.typeName) + " (child)";
                addItem(child.name, kCompletionKindField, detail);
            }
            if (findParentNode(sceneRoot, node) != nullptr) {
                addItem("Parent", kCompletionKindField, "Instance (parent)");
            }
        }
        const std::string typeName = node->typeName.empty() ? "Instance" : node->typeName;
        if (const auto it = typeMembers.find(typeName); it != typeMembers.end()) {
            for (const std::string& member : it->second) {
                addItem(member, methodAccess ? kCompletionKindMethod : kCompletionKindField, typeName + " member");
            }
        }
    };

    if (memberAccess) {
        const std::vector<std::string_view> chain =
            extractIdentifierChainEndingAt(source, prefixStart - 1);
        if (const SceneNode* node = resolveSceneChain(chain, sceneCtx)) {
            addSceneMembers(node);
        }
    }

    bool usedAutocomplete = false;
    if (!source.empty()) {
        CheckedModule checked(std::string(source), enableBuiltins, true, definitions);
        const Luau::Position position{static_cast<unsigned>(line), static_cast<unsigned>(character)};
        const Luau::AutocompleteResult ac =
            Luau::autocomplete(checked.frontend, std::string(kMainModuleName), position, nullptr);
        usedAutocomplete = !ac.entryMap.empty();
        for (const auto& [name, entry] : ac.entryMap) {
            if (typeAnnotation && entry.kind != Luau::AutocompleteEntryKind::Type) {
                continue;
            }
            if (methodAccess && entry.kind == Luau::AutocompleteEntryKind::Property &&
                !entry.indexedWithSelf) {
                continue;
            }
            if (!methodAccess && memberAccess && entry.indexedWithSelf) {
                continue;
            }
            std::string insertText = name;
            if (entry.insertText.has_value()) {
                insertText = *entry.insertText;
            }
            addItemWithText(
                name,
                insertText,
                completionKindFromAutocomplete(entry.kind),
                autocompleteDetail(entry),
                prefix);
        }
    }

    if (memberAccess) {
        if (!usedAutocomplete) {
            const std::vector<std::string_view> chain =
                extractIdentifierChainEndingAt(source, prefixStart - 1);
            if (chain.size() == 1) {
                if (const auto it = tableMembers.find(std::string(chain[0]));
                    it != tableMembers.end()) {
                    for (const std::string& member : it->second) {
                        addItem(member, kCompletionKindField, std::string(chain[0]) + " member");
                    }
                }
            }
        }
    } else if (typeAnnotation) {
        for (const std::string& typeName : knownTypes) {
            addItem(typeName, kCompletionKindClass, "type");
        }
    } else {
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
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {{"isIncomplete", false}, {"items", std::move(items)}}},
    };
}

[[nodiscard]] SemanticTokenType classifyTokenType(
    const Luau::Lexeme& lexeme,
    Luau::Lexeme::Type prevSignificantType,
    Luau::Lexeme::Type nextSignificantType,
    std::string_view prevName,
    const std::set<std::string>& knownGlobals,
    const std::set<std::string>& knownTypes) noexcept {
    const Luau::Lexeme::Type type = lexeme.type;
    if (type == Luau::Lexeme::Comment || type == Luau::Lexeme::BlockComment) {
        return SemanticTokenType::Comment;
    }
    if (type == Luau::Lexeme::QuotedString ||
        type == Luau::Lexeme::RawString ||
        type == Luau::Lexeme::InterpStringSimple ||
        type == Luau::Lexeme::InterpStringBegin ||
        type == Luau::Lexeme::InterpStringMid ||
        type == Luau::Lexeme::InterpStringEnd) {
        return SemanticTokenType::String;
    }
    if (type == Luau::Lexeme::Number) {
        return SemanticTokenType::Number;
    }
    if (type == Luau::Lexeme::ReservedTrue || type == Luau::Lexeme::ReservedFalse) {
        return SemanticTokenType::Literal;
    }
    if (type >= Luau::Lexeme::Reserved_BEGIN && type < Luau::Lexeme::Reserved_END) {
        return SemanticTokenType::Keyword;
    }
    if (type == Luau::Lexeme::Name) {
        const bool afterMemberAccess =
            (prevSignificantType == '.' || prevSignificantType == ':');
        const bool afterTypeAnnotation = prevSignificantType == ':';
        const bool isCall = nextSignificantType == '(';
        if (lexeme.name != nullptr && knownTypes.contains(lexeme.name) &&
            (!afterMemberAccess || afterTypeAnnotation)) {
            if (!(afterMemberAccess && prevSignificantType == '.')) {
                return SemanticTokenType::Type;
            }
        }
        if (afterMemberAccess) {
            return isCall ? SemanticTokenType::Function : SemanticTokenType::Property;
        }
        if (prevName == "function" || isCall) {
            return SemanticTokenType::Function;
        }
        if (lexeme.name != nullptr && knownGlobals.contains(lexeme.name)) {
            return SemanticTokenType::Global;
        }
        return SemanticTokenType::Variable;
    }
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

[[nodiscard]] json makeSemanticTokensResponse(
    const json& id,
    std::string_view source,
    const std::set<std::string>& knownGlobals,
    const std::set<std::string>& knownTypes) {
    namespace layout = semantic_token_layout;
    json data = json::array();

    if (!source.empty()) {
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        Luau::Lexer lexer(source.data(), source.size(), names);
        lexer.setSkipComments(false);

        std::vector<Luau::Lexeme> lexemes;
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
            lexemes.push_back(lexeme);
        }

        std::size_t prevLine = 0;
        std::size_t prevCol = 0;
        Luau::Lexeme::Type prevSignificantType = Luau::Lexeme::Eof;
        std::string prevName;

        for (std::size_t i = 0; i < lexemes.size(); ++i) {
            const Luau::Lexeme& lexeme = lexemes[i];
            const std::size_t line = lexeme.location.begin.line;
            const std::size_t col = lexeme.location.begin.column;
            const std::size_t len =
                (lexeme.location.end.line == line && lexeme.location.end.column > col)
                    ? static_cast<std::size_t>(lexeme.location.end.column - col)
                    : static_cast<std::size_t>(lexeme.getLength());
            if (len == 0) {
                continue;
            }

            Luau::Lexeme::Type nextSignificantType = Luau::Lexeme::Eof;
            for (std::size_t j = i + 1; j < lexemes.size(); ++j) {
                if (lexemes[j].type != Luau::Lexeme::Comment &&
                    lexemes[j].type != Luau::Lexeme::BlockComment) {
                    nextSignificantType = lexemes[j].type;
                    break;
                }
            }

            const SemanticTokenType tokenType = classifyTokenType(
                lexeme,
                prevSignificantType,
                nextSignificantType,
                prevName,
                knownGlobals,
                knownTypes);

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
                if (lexeme.type == Luau::Lexeme::Name && lexeme.name != nullptr) {
                    prevName = lexeme.name;
                } else if (lexeme.type == Luau::Lexeme::ReservedFunction) {
                    prevName = "function";
                } else {
                    prevName.clear();
                }
            }
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", {{"data", std::move(data)}}},
    };
}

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
        Luau::Allocator allocator;
        Luau::AstNameTable names(allocator);
        const Luau::ParseResult parseResult =
            Luau::Parser::parse(source.data(), source.size(), names, allocator);

        for (const Luau::ParseError& error : parseResult.errors) {
            items.push_back(makeDiagnosticEntry(
                error.getLocation(), DiagnosticSeverity::Error, "luau-parse", error.getMessage()));
        }

        if (parseResult.errors.empty()) {
            InMemoryFileResolver fileResolver{std::string(source)};
            Luau::NullConfigResolver configResolver;
            Luau::FrontendOptions options;
            options.retainFullTypeGraphs = false;
            Luau::Frontend frontend(&fileResolver, &configResolver, options);
            frontend.setLuauSolverMode(Luau::SolverMode::Old);

            if (enableBuiltins) {
                Luau::registerBuiltinGlobals(frontend, frontend.globals, false);
            }

            const bool replaceGenericScript = definitions.contains(std::string(kScriptDefName));
            auto loadDef = [&](const std::string& defName, const std::string& defSource) {
                const Luau::LoadDefinitionFileResult defResult = frontend.loadDefinitionFile(
                    frontend.globals,
                    frontend.globals.globalScope,
                    definitionTextForLoad(defName, defSource, replaceGenericScript),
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

            for (const auto& [defName, defSource] : definitions) {
                if (defName == kSceneDefName || defName == kScriptDefName) {
                    continue;
                }
                loadDef(defName, defSource);
            }
            if (const auto scriptIt = definitions.find(std::string(kScriptDefName));
                scriptIt != definitions.end()) {
                loadDef(scriptIt->first, scriptIt->second);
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

const Luau::AstExpr* findSmallestExpr(Luau::AstStat* stat, Luau::Position pos);

const Luau::AstExpr* findSmallestExprInExpr(Luau::AstExpr* expr, Luau::Position pos) {
    if (expr == nullptr || !locationContains(expr->location, pos)) {
        return nullptr;
    }
    const Luau::AstExpr* best = expr;
    auto consider = [&](Luau::AstExpr* child) {
        if (const Luau::AstExpr* found = findSmallestExprInExpr(child, pos)) {
            best = found;
        }
    };
    if (auto* group = expr->as<Luau::AstExprGroup>()) {
        consider(group->expr);
    } else if (auto* call = expr->as<Luau::AstExprCall>()) {
        consider(call->func);
        for (Luau::AstExpr* arg : call->args) {
            consider(arg);
        }
    } else if (auto* index = expr->as<Luau::AstExprIndexName>()) {
        consider(index->expr);
    } else if (auto* indexExpr = expr->as<Luau::AstExprIndexExpr>()) {
        consider(indexExpr->expr);
        consider(indexExpr->index);
    }
    return best;
}

const Luau::AstExpr* findSmallestExprInBlock(Luau::AstStatBlock* block, Luau::Position pos) {
    if (block == nullptr) {
        return nullptr;
    }
    const Luau::AstExpr* best = nullptr;
    for (Luau::AstStat* stat : block->body) {
        if (const Luau::AstExpr* found = findSmallestExpr(stat, pos)) {
            best = found;
        }
    }
    return best;
}

const Luau::AstExpr* findSmallestExpr(Luau::AstStat* stat, Luau::Position pos) {
    if (stat == nullptr || !locationContains(stat->location, pos)) {
        return nullptr;
    }
    if (auto* block = stat->as<Luau::AstStatBlock>()) {
        return findSmallestExprInBlock(block, pos);
    }
    if (auto* exprStat = stat->as<Luau::AstStatExpr>()) {
        return findSmallestExprInExpr(exprStat->expr, pos);
    }
    if (auto* local = stat->as<Luau::AstStatLocal>()) {
        const Luau::AstExpr* best = nullptr;
        for (Luau::AstExpr* value : local->values) {
            if (const Luau::AstExpr* found = findSmallestExprInExpr(value, pos)) {
                best = found;
            }
        }
        return best;
    }
    if (auto* assign = stat->as<Luau::AstStatAssign>()) {
        const Luau::AstExpr* best = nullptr;
        for (Luau::AstExpr* var : assign->vars) {
            if (const Luau::AstExpr* found = findSmallestExprInExpr(var, pos)) {
                best = found;
            }
        }
        for (Luau::AstExpr* value : assign->values) {
            if (const Luau::AstExpr* found = findSmallestExprInExpr(value, pos)) {
                best = found;
            }
        }
        return best;
    }
    if (auto* ret = stat->as<Luau::AstStatReturn>()) {
        const Luau::AstExpr* best = nullptr;
        for (Luau::AstExpr* value : ret->list) {
            if (const Luau::AstExpr* found = findSmallestExprInExpr(value, pos)) {
                best = found;
            }
        }
        return best;
    }
    if (auto* ifStat = stat->as<Luau::AstStatIf>()) {
        if (const Luau::AstExpr* found = findSmallestExprInExpr(ifStat->condition, pos)) {
            return found;
        }
        if (const Luau::AstExpr* found = findSmallestExprInBlock(ifStat->thenbody, pos)) {
            return found;
        }
        return findSmallestExpr(ifStat->elsebody, pos);
    }
    if (auto* whileStat = stat->as<Luau::AstStatWhile>()) {
        if (const Luau::AstExpr* found = findSmallestExprInExpr(whileStat->condition, pos)) {
            return found;
        }
        return findSmallestExprInBlock(whileStat->body, pos);
    }
    if (auto* repeatStat = stat->as<Luau::AstStatRepeat>()) {
        if (const Luau::AstExpr* found = findSmallestExprInBlock(repeatStat->body, pos)) {
            return found;
        }
        return findSmallestExprInExpr(repeatStat->condition, pos);
    }
    if (auto* func = stat->as<Luau::AstStatFunction>()) {
        if (const Luau::AstExpr* found = findSmallestExprInExpr(func->name, pos)) {
            return found;
        }
        if (func->func != nullptr) {
            return findSmallestExprInBlock(func->func->body, pos);
        }
    }
    if (auto* localFunc = stat->as<Luau::AstStatLocalFunction>()) {
        if (localFunc->func != nullptr) {
            return findSmallestExprInBlock(localFunc->func->body, pos);
        }
    }
    return nullptr;
}

const Luau::AstExprCall* findEnclosingCall(Luau::AstStat* stat, Luau::Position pos);

const Luau::AstExprCall* findEnclosingCallInExpr(Luau::AstExpr* expr, Luau::Position pos) {
    if (expr == nullptr || !locationContains(expr->location, pos)) {
        return nullptr;
    }
    const Luau::AstExprCall* best = nullptr;
    auto considerExpr = [&](Luau::AstExpr* child) {
        if (const Luau::AstExprCall* found = findEnclosingCallInExpr(child, pos)) {
            best = found;
        }
    };
    if (auto* call = expr->as<Luau::AstExprCall>()) {
        if (locationContains(call->argLocation, pos) ||
            (pos.line > call->argLocation.begin.line ||
             (pos.line == call->argLocation.begin.line &&
              pos.column >= call->argLocation.begin.column))) {
            best = call;
        }
        considerExpr(call->func);
        for (Luau::AstExpr* arg : call->args) {
            considerExpr(arg);
        }
        return best;
    }
    if (auto* group = expr->as<Luau::AstExprGroup>()) {
        return findEnclosingCallInExpr(group->expr, pos);
    }
    if (auto* index = expr->as<Luau::AstExprIndexName>()) {
        return findEnclosingCallInExpr(index->expr, pos);
    }
    return nullptr;
}

const Luau::AstExprCall* findEnclosingCallInBlock(Luau::AstStatBlock* block, Luau::Position pos) {
    if (block == nullptr) {
        return nullptr;
    }
    const Luau::AstExprCall* best = nullptr;
    for (Luau::AstStat* stat : block->body) {
        if (const Luau::AstExprCall* found = findEnclosingCall(stat, pos)) {
            best = found;
        }
    }
    return best;
}

const Luau::AstExprCall* findEnclosingCall(Luau::AstStat* stat, Luau::Position pos) {
    if (stat == nullptr || !locationContains(stat->location, pos)) {
        return nullptr;
    }
    if (auto* block = stat->as<Luau::AstStatBlock>()) {
        return findEnclosingCallInBlock(block, pos);
    }
    if (auto* exprStat = stat->as<Luau::AstStatExpr>()) {
        return findEnclosingCallInExpr(exprStat->expr, pos);
    }
    if (auto* local = stat->as<Luau::AstStatLocal>()) {
        const Luau::AstExprCall* best = nullptr;
        for (Luau::AstExpr* value : local->values) {
            if (const Luau::AstExprCall* found = findEnclosingCallInExpr(value, pos)) {
                best = found;
            }
        }
        return best;
    }
    if (auto* ret = stat->as<Luau::AstStatReturn>()) {
        const Luau::AstExprCall* best = nullptr;
        for (Luau::AstExpr* value : ret->list) {
            if (const Luau::AstExprCall* found = findEnclosingCallInExpr(value, pos)) {
                best = found;
            }
        }
        return best;
    }
    if (auto* ifStat = stat->as<Luau::AstStatIf>()) {
        if (const Luau::AstExprCall* found = findEnclosingCallInExpr(ifStat->condition, pos)) {
            return found;
        }
        if (const Luau::AstExprCall* found = findEnclosingCallInBlock(ifStat->thenbody, pos)) {
            return found;
        }
        return findEnclosingCall(ifStat->elsebody, pos);
    }
    return findEnclosingCallInBlock(stat->as<Luau::AstStatBlock>(), pos);
}

[[nodiscard]] std::string functionSignature(Luau::TypeId typeId) {
    const Luau::TypeId followed = Luau::follow(typeId);
    const auto* fn = Luau::get<Luau::FunctionType>(followed);
    if (fn == nullptr) {
        if (const auto* intersection = Luau::get<Luau::IntersectionType>(followed)) {
            for (const Luau::TypeId part : intersection->parts) {
                const std::string sig = functionSignature(part);
                if (!sig.empty()) {
                    return sig;
                }
            }
        }
        return typeToString(typeId);
    }

    std::string text = "(";
    std::size_t index = 0;
    for (Luau::TypePackIterator it = Luau::begin(fn->argTypes); it != Luau::end(fn->argTypes); ++it) {
        if (index > 0) {
            text += ", ";
        }
        if (index < fn->argNames.size() && fn->argNames[index].has_value()) {
            text += fn->argNames[index]->name;
            text += ": ";
        }
        text += typeToString(*it);
        ++index;
    }
    text += ")";
    return text;
}

[[nodiscard]] std::string sceneNodeHoverLabel(const SceneNode* root, const SceneNode* node) {
    const std::string typeName = node->typeName.empty() ? "Instance" : node->typeName;
    const std::string path = sceneNodePath(root, node);
    if (path.empty()) {
        return typeName;
    }
    return typeName + " @ " + path;
}

[[nodiscard]] std::string hoverSceneMember(
    const Luau::AstExpr* expr,
    const SceneResolveContext& ctx,
    const std::map<std::string, std::map<std::string, std::string>>& memberTypes) {
    if (expr == nullptr || ctx.root == nullptr) {
        return {};
    }
    const auto* index = expr->as<Luau::AstExprIndexName>();
    if (index == nullptr || index->index.value == nullptr) {
        return {};
    }
    const SceneNode* base = resolveSceneExpr(index->expr, ctx);
    if (base == nullptr) {
        return {};
    }
    const std::string member(index->index.value);
    const std::string typeName = base->typeName.empty() ? "Instance" : base->typeName;
    if (member == "Parent") {
        const SceneNode* parent = findParentNode(ctx.root, base);
        if (parent == nullptr) {
            return "Parent: no parent";
        }
        return sceneNodeHoverLabel(ctx.root, parent);
    }
    if (const SceneNode* child = findChildNode(*base, member)) {
        return sceneNodeHoverLabel(ctx.root, child);
    }
    if (const auto typeIt = memberTypes.find(typeName); typeIt != memberTypes.end()) {
        if (const auto memberIt = typeIt->second.find(member); memberIt != typeIt->second.end()) {
            return memberIt->second;
        }
    }
    return member + ": unknown member of " + typeName;
}

// An intersection may contribute the field through just one part. Every non-nil
// union alternative must provide it, and all declarations must agree on writes.
[[nodiscard]] bool resolveWriteType(
    Luau::TypeId owner,
    const Luau::Name& name,
    std::set<Luau::TypeId>& path,
    Luau::TypeId& result
) {
    owner = Luau::follow(owner);
    if (path.contains(owner)) {
        return false;
    }
    Luau::ScopedSeenSet guard(path, owner);
    auto mergeCandidate = [&result](Luau::TypeId candidate) {
        if (result && result != candidate) {
            return false;
        }
        result = candidate;
        return true;
    };
    const Luau::Property* property = nullptr;
    if (const auto* table = Luau::get<Luau::TableType>(owner)) {
        const auto it = table->props.find(name);
        if (it != table->props.end()) {
            property = &it->second;
        }
    }
    else if (const auto* external = Luau::get<Luau::ExternType>(owner)) {
        property = Luau::lookupExternTypeProp(external, name);
    }
    else if (const auto* intersection = Luau::get<Luau::IntersectionType>(owner)) {
        for (Luau::TypeId part : intersection->parts) {
            if (!resolveWriteType(part, name, path, result)) {
                return false;
            }
        }
        return true;
    }
    else if (const auto* alternatives = Luau::get<Luau::UnionType>(owner)) {
        for (Luau::TypeId option : alternatives->options) {
            if (Luau::isNil(Luau::follow(option))) {
                continue;
            }
            Luau::TypeId candidate = nullptr;
            if (!resolveWriteType(option, name, path, candidate) || !candidate) {
                return false;
            }
            if (!mergeCandidate(candidate)) {
                return false;
            }
        }
        return true;
    }
    else {
        return false;
    }

    if (!property) {
        return true;
    }
    if (!property->writeTy) {
        return false;
    }
    return mergeCandidate(Luau::follow(*property->writeTy));
}

[[nodiscard]] Luau::TypeId assignmentMemberType(
    const Luau::Module& module,
    const Luau::SourceModule& source,
    const Luau::AstExpr& expr,
    Luau::Position position
) {
    const auto* index = expr.as<Luau::AstExprIndexName>();
    if (!index || !locationContains(index->indexLocation, position)) {
        return nullptr;
    }
    const auto* owner = module.astTypes.find(index->expr);
    if (!owner) {
        return nullptr;
    }
    for (auto* node : Luau::findAstAncestryOfPosition(source, position)) {
        const auto* assign = node->as<Luau::AstStatAssign>();
        if (!assign || std::find(assign->vars.begin(), assign->vars.end(), index) == assign->vars.end()) {
            continue;
        }
        std::set<Luau::TypeId> path;
        Luau::TypeId result = nullptr;
        if (resolveWriteType(*owner, index->index.value, path, result)) {
            return result;
        }
    }
    return nullptr;
}

[[nodiscard]] json makeHoverResponse(
    const json& id,
    std::string_view source,
    std::size_t line,
    std::size_t character,
    const SceneNode* sceneRoot,
    const std::optional<std::string>& currentScriptPath,
    bool enableBuiltins,
    const std::map<std::string, std::string>& definitions,
    const std::map<std::string, std::map<std::string, std::string>>& memberTypes) {
    json result = nullptr;
    if (!source.empty()) {
        const std::size_t cursorOffset = lineColToOffset(source, line, character);
        const Luau::Position position{static_cast<unsigned>(line), static_cast<unsigned>(character)};
        ParseBundle parsed(source);
        std::vector<LocalBinding> locals;
        collectLocalsBeforeCursor(source, cursorOffset, parsed, locals);
        const SceneResolveContext sceneCtx = makeSceneContext(sceneRoot, currentScriptPath, locals);

        std::string contents;
        if (parsed.parseResult.root != nullptr) {
            if (const Luau::AstExpr* expr = findSmallestExprInBlock(parsed.parseResult.root, position)) {
                contents = hoverSceneMember(expr, sceneCtx, memberTypes);
                if (contents.empty()) {
                    if (const SceneNode* node = resolveSceneExpr(expr, sceneCtx)) {
                        contents = sceneNodeHoverLabel(sceneRoot, node);
                    }
                }
            }
        }

        if (contents.empty()) {
            CheckedModule checked(std::string(source), enableBuiltins, true, definitions);
            if (checked.module != nullptr && parsed.parseResult.root != nullptr) {
                Luau::SourceModule* sourceModule =
                    checked.frontend.getSourceModule(std::string(kMainModuleName));
                const Luau::AstStatBlock* root =
                    sourceModule != nullptr ? sourceModule->root : parsed.parseResult.root;
                if (const Luau::AstExpr* expr = findSmallestExprInBlock(
                        const_cast<Luau::AstStatBlock*>(root), position)) {
                    if (const Luau::TypeId* ty = checked.module->astTypes.find(expr)) {
                        contents = typeToString(*ty);
                    }
                    else if (sourceModule) {
                        contents = typeToString(assignmentMemberType(*checked.module, *sourceModule, *expr, position));
                    }
                }
            }
        }

        if (!contents.empty()) {
            result = json{
                {"contents", {{"kind", "plaintext"}, {"value", contents}}},
            };
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result},
    };
}

[[nodiscard]] json makeSignatureHelpResponse(
    const json& id,
    std::string_view source,
    std::size_t line,
    std::size_t character,
    bool enableBuiltins,
    const std::map<std::string, std::string>& definitions) {
    json result = nullptr;
    if (!source.empty()) {
        const Luau::Position position{static_cast<unsigned>(line), static_cast<unsigned>(character)};
        CheckedModule checked(std::string(source), enableBuiltins, true, definitions);
        Luau::SourceModule* sourceModule =
            checked.frontend.getSourceModule(std::string(kMainModuleName));
        if (checked.module != nullptr && sourceModule != nullptr && sourceModule->root != nullptr) {
            if (const Luau::AstExprCall* call = findEnclosingCallInBlock(sourceModule->root, position)) {
                std::string label;
                if (const Luau::TypeId* ty = checked.module->astTypes.find(call->func)) {
                    label = functionSignature(*ty);
                } else if (const Luau::TypeId* original =
                               checked.module->astOriginalCallTypes.find(call)) {
                    label = functionSignature(*original);
                }
                if (!label.empty()) {
                    int activeParameter = 0;
                    for (Luau::AstExpr* arg : call->args) {
                        if (arg != nullptr &&
                            (arg->location.end.line < position.line ||
                             (arg->location.end.line == position.line &&
                              arg->location.end.column < position.column))) {
                            ++activeParameter;
                        }
                    }
                    result = json{
                        {"signatures", json::array({json{{"label", label}}})},
                        {"activeSignature", 0},
                        {"activeParameter", activeParameter},
                    };
                }
            }
        }
    }

    return json{
        {"jsonrpc", "2.0"},
        {"id", id},
        {"result", result},
    };
}

void writeSceneNodeType(std::string& out, const SceneNode& node, std::size_t indentLevel);

[[nodiscard]] std::string buildCurrentScriptDefinition(
    const SceneNode& root,
    const std::optional<std::string>& currentScriptPath) {
    if (!currentScriptPath.has_value()) {
        return {};
    }
    const SceneNode* script = findSceneNodeByPath(&root, *currentScriptPath);
    if (script == nullptr) {
        return {};
    }
    const SceneNode* parent = findParentNode(&root, script);
    // InstanceBase and ScriptBody omit Parent: any, so this Parent is only the
    // concrete parent type.
    std::string out = "declare script: InstanceBase & ScriptBody & {\n";
    for (const SceneNode& child : script->children) {
        if (!isLuauIdentifier(child.name)) {
            continue;
        }
        out += "    ";
        out += child.name;
        out += ": ";
        writeSceneNodeType(out, child, 2);
        out += ",\n";
    }
    out += "    Parent: ";
    if (parent == nullptr) {
        out += "nil";
    } else {
        writeSceneNodeType(out, *parent, 2);
    }
    out += ",\n}\n";
    return out;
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

} // namespace

void LuauLanguageService::ensureSymbolCache() const {
    if (symbolCache_.valid && symbolCache_.revision == definitionRevision_) {
        return;
    }

    symbolCache_.globals.clear();
    symbolCache_.types.clear();
    symbolCache_.tableMembers.clear();
    symbolCache_.typeMembers.clear();
    symbolCache_.typeMemberTypes.clear();

    InMemoryFileResolver fileResolver{std::string()};
    Luau::NullConfigResolver configResolver;
    Luau::FrontendOptions options;
    options.retainFullTypeGraphs = false;
    Luau::Frontend frontend(&fileResolver, &configResolver, options);
    frontend.setLuauSolverMode(Luau::SolverMode::Old);

    loadDefinitionsIntoFrontend(frontend, builtinGlobalsEnabled_, true, definitions_);

    if (frontend.globalsForAutocomplete.globalScope != nullptr) {
        for (const auto& [name, binding] : frontend.globalsForAutocomplete.globalScope->bindings) {
            if (name.c_str() == nullptr) {
                continue;
            }
            std::string globalName(name.c_str());
            symbolCache_.globals.insert(globalName);

            std::set<Luau::TypeId> visited;
            collectTypeMembers(binding.typeId, symbolCache_.tableMembers[globalName], visited);
        }

        for (const auto& [typeName, typeFun] :
             frontend.globalsForAutocomplete.globalScope->exportedTypeBindings) {
            symbolCache_.types.insert(typeName);
            std::set<Luau::TypeId> visited;
            collectTypeMembers(
                typeFun.type,
                symbolCache_.typeMembers[typeName],
                visited,
                &symbolCache_.typeMemberTypes[typeName]);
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
            if (pos.contains("line") && pos["line"].is_number_integer()) {
                const long long value = pos["line"].get<long long>();
                if (value >= 0) {
                    line = static_cast<std::size_t>(value);
                }
            }
            if (pos.contains("character") && pos["character"].is_number_integer()) {
                const long long value = pos["character"].get<long long>();
                if (value >= 0) {
                    character = static_cast<std::size_t>(value);
                }
            }
        }
    }

    if (method == "textDocument/semanticTokens/full") {
        ensureSymbolCache();
        return makeSemanticTokensResponse(id, source, symbolCache_.globals, symbolCache_.types).dump();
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
                   line,
                   character,
                   symbolCache_.globals,
                   symbolCache_.types,
                   symbolCache_.tableMembers,
                   symbolCache_.typeMembers,
                   sceneRoot,
                   currentScriptPath_,
                   builtinGlobalsEnabled_,
                   definitions_)
            .dump();
    }
    if (method == "textDocument/hover") {
        ensureSymbolCache();
        const SceneNode* sceneRoot = sceneTree_.has_value() ? &(*sceneTree_) : nullptr;
        return makeHoverResponse(
                   id,
                   source,
                   line,
                   character,
                   sceneRoot,
                   currentScriptPath_,
                   builtinGlobalsEnabled_,
                   definitions_,
                   symbolCache_.typeMemberTypes)
            .dump();
    }
    if (method == "textDocument/signatureHelp") {
        return makeSignatureHelpResponse(
                   id, source, line, character, builtinGlobalsEnabled_, definitions_)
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

void LuauLanguageService::refreshSceneDefinitions() {
    if (!sceneTree_.has_value()) {
        removeDefinition(kSceneDefName);
        removeDefinition(kScriptDefName);
        return;
    }
    setDefinition(std::string(kSceneDefName), buildSceneDefinition(*sceneTree_));
    const std::string scriptDef = buildCurrentScriptDefinition(*sceneTree_, currentScriptPath_);
    if (scriptDef.empty()) {
        removeDefinition(kScriptDefName);
    } else {
        setDefinition(std::string(kScriptDefName), scriptDef);
    }
}

void LuauLanguageService::setSceneTree(SceneNode root) {
    sceneTree_ = std::move(root);
    refreshSceneDefinitions();
}

void LuauLanguageService::clearSceneTree() noexcept {
    if (sceneTree_.has_value()) {
        sceneTree_.reset();
        removeDefinition(kSceneDefName);
        removeDefinition(kScriptDefName);
    }
}

void LuauLanguageService::setCurrentScriptPath(std::string path) {
    if (currentScriptPath_.has_value() && *currentScriptPath_ == path) {
        return;
    }
    currentScriptPath_ = std::move(path);
    if (sceneTree_.has_value()) {
        refreshSceneDefinitions();
    }
}

void LuauLanguageService::clearCurrentScriptPath() noexcept {
    if (!currentScriptPath_.has_value()) {
        return;
    }
    currentScriptPath_.reset();
    if (sceneTree_.has_value()) {
        removeDefinition(kScriptDefName);
    }
}

} // namespace intellilune
