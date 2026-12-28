#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace intellilune {

/// Standard LSP-compatible JSON-RPC 2.0 message interface.
/// Decouples the editor UI from language analysis backends so an in-process
/// Luau provider, a Recubin API provider, or an external LSP server can be swapped
/// behind the same JSON contract.
///
/// Supported LSP methods in LuauLanguageService:
/// - "textDocument/semanticTokens/full"
/// - "textDocument/diagnostic"
/// - "textDocument/completion"
/// - "textDocument/hover"
/// - "textDocument/signatureHelp"
class ILanguageService {
public:
    virtual ~ILanguageService() = default;

    /// Handles a single JSON-RPC 2.0 request and returns the JSON-RPC 2.0 response.
    /// Returns an empty string for notifications (messages without an "id").
    [[nodiscard]] virtual std::string handleJsonRpc(std::string_view requestJson) const = 0;
};

/// Semantic token type indices stored in the LSP semanticTokens/full "data" array.
///
/// Data flow:
/// 1. LanguageService (classifyTokenType) assigns a SemanticTokenType per Luau lexeme
///    and serializes it as semantic_token_layout::TokenType in the 5-integer LSP array.
/// 2. Highlighter::updateFromJsonResponse decodes that integer back into SemanticTokenType.
/// 3. Highlighter::colorForTokenType maps SemanticTokenType to an ImU32 color for TextField::render.
enum class SemanticTokenType : int {
    Keyword = 0,
    Variable = 1,
    String = 2,
    Number = 3,
    Comment = 4,
    Operator = 5,
    Punctuation = 6,
    Global = 7,
    Literal = 8,
    Type = 9,
    Function = 10,
    Property = 11,
};

/// Element offsets inside each 5-integer entry of the LSP semanticTokens/full "data" array.
namespace semantic_token_layout {
inline constexpr std::size_t DeltaLine = 0;
inline constexpr std::size_t DeltaStart = 1;
inline constexpr std::size_t Length = 2;
inline constexpr std::size_t TokenType = 3;
inline constexpr std::size_t TokenModifiers = 4;
inline constexpr std::size_t Stride = 5;
} // namespace semantic_token_layout

/// LSP DiagnosticSeverity values.
enum class DiagnosticSeverity : int {
    Error = 1,
    Warning = 2,
    Information = 3,
    Hint = 4,
};

/// Lightweight engine scene hierarchy node used to generate a virtual .d.luau
/// definition file and power nested member / FindChild string completion.
struct SceneNode {
    std::string name;
    std::string typeName;
    std::vector<SceneNode> children;
};

/// Default in-process Luau LSP implementation backed by Luau::Lexer, Luau::Parser,
/// and Luau::Frontend with builtin globals and virtual .d.luau definition files.
class LuauLanguageService final : public ILanguageService {
public:
    [[nodiscard]] std::string handleJsonRpc(std::string_view requestJson) const override;

    /// Enables or disables Luau built-in globals (print, ipairs, math, string, table, etc.).
    void setBuiltinGlobalsEnabled(bool enabled) noexcept;
    [[nodiscard]] bool builtinGlobalsEnabled() const noexcept { return builtinGlobalsEnabled_; }

    /// Registers or replaces a named virtual .d.luau definition file (e.g. "@recubin/api", "@engine/scene").
    void setDefinition(std::string name, std::string dluauContent);

    /// Removes a previously registered virtual definition file.
    void removeDefinition(std::string_view name);

    /// Removes all registered virtual definition files.
    void clearDefinitions() noexcept;

    /// Registers the engine scene hierarchy (e.g. root "workspace") and regenerates
    /// the virtual "@engine/scene" .d.luau declaration.
    void setSceneTree(SceneNode root);

    /// Clears the registered scene hierarchy and removes "@engine/scene".
    void clearSceneTree() noexcept;

    /// Records the workspace-relative path of the script currently being edited
    /// (for example "Cube\\Logic"). Used to resolve `script` and `script.Parent`.
    void setCurrentScriptPath(std::string path);

    /// Clears the current script path used for scene-instance completion.
    void clearCurrentScriptPath() noexcept;

    [[nodiscard]] const std::optional<std::string>& currentScriptPath() const noexcept {
        return currentScriptPath_;
    }

    /// Generates a virtual .d.luau declaration string for a scene hierarchy.
    [[nodiscard]] static std::string buildSceneDefinition(const SceneNode& root);

    [[nodiscard]] const std::map<std::string, std::string>& definitions() const noexcept {
        return definitions_;
    }

    /// Monotonically increasing counter incremented whenever definitions or builtin settings change.
    [[nodiscard]] std::uint64_t definitionRevision() const noexcept { return definitionRevision_; }

private:
    struct SymbolCache {
        bool valid = false;
        std::uint64_t revision = 0;
        std::set<std::string> globals;
        std::set<std::string> types;
        std::map<std::string, std::set<std::string>> tableMembers;
        std::map<std::string, std::set<std::string>> typeMembers;
        std::map<std::string, std::map<std::string, std::string>> typeMemberTypes;
    };

    void ensureSymbolCache() const;
    void refreshSceneDefinitions();

    std::map<std::string, std::string> definitions_;
    std::optional<SceneNode> sceneTree_;
    std::optional<std::string> currentScriptPath_;
    bool builtinGlobalsEnabled_ = true;
    std::uint64_t definitionRevision_ = 0;
    mutable SymbolCache symbolCache_;
};

} // namespace intellilune
