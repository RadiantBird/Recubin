#include "intellilune/intellilune.hpp"
#include "intellilune/Completion.hpp"
#include "intellilune/Diagnostics.hpp"
#include "intellilune/EditorConfig.hpp"
#include "intellilune/EditorTheme.hpp"
#include "intellilune/FileManager.hpp"
#include "intellilune/Highlighter.hpp"
#include "intellilune/LanguageService.hpp"
#include "intellilune/TextField.hpp"

#include <imgui.h>
#include <luau/Ast.h>
#include <luau/Lexer.h>
#include <luau/Parser.h>

#include <cassert>
#include <filesystem>
#include <string_view>
#include <vector>

int main() {
    assert(intellilune::version() == "0.1.0");

    Luau::Allocator allocator;
    Luau::AstNameTable names(allocator);
    constexpr std::string_view source = "local x: number = 42\nreturn x\n";
    Luau::ParseResult result = Luau::Parser::parse(source.data(), source.size(), names, allocator);
    assert(result.errors.empty());

    ImGuiContext* ctx = ImGui::CreateContext();
    assert(ctx != nullptr);

    // TextField shortcut & selection checks
    {
        intellilune::TextField field("hello_world foo");
        assert(!field.hasSelection());

        // Ctrl+Left moves one word back ("foo")
        assert(field.handleKey(ImGuiKey_LeftArrow, false, true));
        assert(field.cursorPos() == 12);

        // Ctrl+Left again moves to start of "hello_world"
        assert(field.handleKey(ImGuiKey_LeftArrow, false, true));
        assert(field.cursorPos() == 0);

        // Ctrl+Right skips "hello_world" and trailing space
        assert(field.handleKey(ImGuiKey_RightArrow, false, true));
        assert(field.cursorPos() == 12);

        // Shift+Right extends selection by one char
        assert(field.handleKey(ImGuiKey_RightArrow, true, false));
        assert(field.hasSelection());
        assert(field.selectedText() == "f");

        // Shift+End extends selection to line end
        assert(field.handleKey(ImGuiKey_End, true, false));
        assert(field.selectedText() == "foo");

        // Shift+Ctrl+Left extends selection backwards across "foo"
        assert(field.handleKey(ImGuiKey_LeftArrow, true, true));
        assert(!field.hasSelection());

        // Left without Shift clears selection and moves from anchor
        assert(field.handleKey(ImGuiKey_LeftArrow, true, false));
        assert(field.selectedText() == " ");
        assert(field.handleKey(ImGuiKey_LeftArrow, false, false));
        assert(!field.hasSelection());
        assert(field.cursorPos() == 11);

        // Ctrl+A selects all
        assert(field.handleKey(ImGuiKey_A, false, true));
        assert(field.hasSelection());
        assert(field.selectedText() == "hello_world foo");

        // Ctrl+C copies selection, Ctrl+V pastes with CRLF -> LF normalization
        assert(field.handleKey(ImGuiKey_C, false, true));
        assert(std::string_view(ImGui::GetClipboardText()) == "hello_world foo");

        ImGui::SetClipboardText("line1\r\nline2\rline3");
        assert(field.handleKey(ImGuiKey_V, false, true));
        assert(!field.hasSelection());
        assert(field.getSource() == "line1\nline2\nline3");

        // Ctrl+Shift+Up / Down extends selection across lines
        assert(field.handleKey(ImGuiKey_UpArrow, true, true));
        assert(field.hasSelection());
        assert(field.selectedText() == "\nline3");
        assert(field.handleKey(ImGuiKey_DownArrow, true, true));
        assert(!field.hasSelection());

        // Ctrl+Z / Ctrl+Shift+Z undo & redo (paste replacement, typing, backspace)
        assert(field.canUndo());
        assert(!field.canRedo());
        assert(field.handleKey(ImGuiKey_Z, false, true));
        assert(field.getSource() == "hello_world foo");
        assert(field.hasSelection());
        assert(field.selectedText() == "hello_world foo");
        assert(field.canRedo());

        assert(field.handleKey(ImGuiKey_Z, true, true));
        assert(field.getSource() == "line1\nline2\nline3");
        assert(!field.hasSelection());
        assert(!field.canRedo());

        // New edit clears redo stack
        assert(field.handleKey(ImGuiKey_Z, false, true));
        assert(field.canRedo());
        field.insertText("replaced");
        assert(!field.canRedo());
        assert(field.getSource() == "replaced");

        // Undo / redo single backspace
        assert(field.handleKey(ImGuiKey_Backspace, false, false));
        assert(field.getSource() == "replace");
        assert(field.handleKey(ImGuiKey_Z, false, true));
        assert(field.getSource() == "replaced");
        assert(field.handleKey(ImGuiKey_Z, true, true));
        assert(field.getSource() == "replace");

        // Ctrl+X cuts selection to clipboard and supports undo / redo
        assert(field.handleKey(ImGuiKey_A, false, true));
        assert(field.handleKey(ImGuiKey_X, false, true));
        assert(field.getSource().empty());
        assert(std::string_view(ImGui::GetClipboardText()) == "replace");
        assert(field.handleKey(ImGuiKey_Z, false, true));
        assert(field.getSource() == "replace");
        assert(field.hasSelection());
        assert(field.selectedText() == "replace");
        assert(field.handleKey(ImGuiKey_Z, true, true));
        assert(field.getSource().empty());

        // Ctrl+Equal / Ctrl+Minus / Ctrl+0 zoom controls
        assert(field.fontScale() == 1.0f);
        assert(field.handleKey(ImGuiKey_Equal, false, true));
        assert(field.fontScale() > 1.0f);
        assert(field.handleKey(ImGuiKey_Minus, false, true));
        assert(field.handleKey(ImGuiKey_0, false, true));
        assert(field.fontScale() == 1.0f);
        field.setFontScale(10.0f);
        assert(field.fontScale() == 3.0f);
        field.setFontScale(0.1f);
        assert(field.fontScale() == 0.5f);
    }

    // UTF-8 cursor movement, deletion, theme/font setters, and find/replace
    {
        intellilune::TextField field("aあb");
        assert(field.getSource() == "aあb");
        assert(field.cursorPos() == 5);
        assert(field.handleKey(ImGuiKey_LeftArrow, false, false));
        assert(field.cursorPos() == 4);
        assert(field.handleKey(ImGuiKey_LeftArrow, false, false));
        assert(field.cursorPos() == 1);
        assert(field.handleKey(ImGuiKey_RightArrow, false, false));
        assert(field.cursorPos() == 4);
        assert(field.handleKey(ImGuiKey_Backspace, false, false));
        assert(field.getSource() == "ab");
        assert(field.cursorPos() == 1);

        intellilune::EditorTheme theme;
        theme.keyword = IM_COL32(1, 2, 3, 255);
        field.setTheme(theme);
        assert(field.theme().keyword == IM_COL32(1, 2, 3, 255));
        field.setFont(nullptr);
        assert(field.font() == nullptr);

        field.setSource("alpha beta alpha");
        field.openFind(true);
        field.setFindQuery("alpha");
        assert(field.findMatchCount() == 2);
        field.findNext();
        assert(field.selectedText() == "alpha");
        field.setReplaceText("gamma");
        field.replaceCurrent();
        assert(field.getSource() == "gamma beta alpha");
        field.replaceAll();
        assert(field.getSource() == "gamma beta gamma");
        field.closeFind();
        assert(!field.isFindOpen());
    }

    // LuauLanguageService JSON-RPC 2.0 smoke checks
    {
        const intellilune::LuauLanguageService service;

        const std::string tokensRes = service.handleJsonRpc(
            R"({"jsonrpc":"2.0","id":1,"method":"textDocument/semanticTokens/full","params":{"textDocument":{"text":"local x = 42"}}})");
        assert(tokensRes.find(R"("id":1)") != std::string::npos);
        assert(tokensRes.find(R"("data":[0,0,5,0,0)") != std::string::npos);

        const std::string okDiagRes = service.handleJsonRpc(
            R"({"jsonrpc":"2.0","id":2,"method":"textDocument/diagnostic","params":{"textDocument":{"text":"local x = 42\nreturn x"}}})");
        assert(okDiagRes.find(R"("items":[]})") != std::string::npos);

        const std::string errDiagRes = service.handleJsonRpc(
            R"({"jsonrpc":"2.0","id":3,"method":"textDocument/diagnostic","params":{"textDocument":{"text":"local ="}}})");
        assert(errDiagRes.find(R"("severity":1)") != std::string::npos);

        const std::string compRes = service.handleJsonRpc(
            R"({"jsonrpc":"2.0","id":4,"method":"textDocument/completion","params":{"textDocument":{"text":"local x = 1"},"position":{"line":0,"character":11}}})");
        assert(compRes.find(R"("isIncomplete":false)") != std::string::npos);

        const std::string notFoundRes = service.handleJsonRpc(
            R"({"jsonrpc":"2.0","id":5,"method":"unknown/method"})");
        assert(notFoundRes.find("-32601") != std::string::npos);

        // Notification without "id" returns empty string
        assert(service.handleJsonRpc(R"({"jsonrpc":"2.0","method":"textDocument/didChange"})").empty());

        // Highlighter decodes semanticTokens/full JSON response
        intellilune::Highlighter highlighter;
        highlighter.update(service, "local x = 42\nreturn \"ok\"");
        assert(!highlighter.empty());
        assert(highlighter.tokens().front().line == 0);
        assert(highlighter.tokens().front().column == 0);
        assert(highlighter.tokens().front().length == 5);
        assert(highlighter.tokens().front().tokenType == intellilune::SemanticTokenType::Keyword);
        assert(highlighter.tokens().back().line == 1);
        assert(highlighter.tokens().back().tokenType == intellilune::SemanticTokenType::String);

        // Completion decodes keyword & identifier suggestions
        intellilune::Completion completion;
        completion.request(service, "local playerCount = 1\npl", 1, 2);
        assert(completion.isOpen());
        assert(completion.selectedItem() != nullptr);
        assert(completion.selectedItem()->label == "playerCount");

        // Diagnostics detects syntax errors and static type errors
        intellilune::Diagnostics diagnostics;
        diagnostics.update(service, "local =");
        assert(!diagnostics.empty());
        assert(diagnostics.hasErrorOnLine(0));
        assert(diagnostics.items().front().source == "luau-parse");

        diagnostics.update(service, "local x: number = \"not a number\"\nreturn x");
        assert(!diagnostics.empty());
        assert(diagnostics.hasErrorOnLine(0));
        assert(diagnostics.itemAt(0, 18) != nullptr);

        // Built-in globals & qualified libraries (print, ipairs, math) pass without errors
        diagnostics.update(service, "local n = math.abs(-1)\nfor i, v in ipairs({1, 2}) do\n    print(i, v, n)\nend");
        assert(diagnostics.empty());

        // Virtual .d.luau definition file resolves custom globals and types
        intellilune::LuauLanguageService customService;
        customService.setDefinition(
            "@recubin/api",
            "declare extern type Part with\n"
            "    Name: string\n"
            "end\n"
            "declare workspace: { MyPart: Part }\n");
        diagnostics.update(customService, "local name: string = workspace.MyPart.Name\nprint(name)");
        assert(diagnostics.empty());

        // Global symbols are highlighted as SemanticTokenType::Global (except after '.' or ':')
        highlighter.update(service, "print(math.abs(-1))");
        assert(!highlighter.empty());
        assert(highlighter.tokens()[0].tokenType == intellilune::SemanticTokenType::Global);
        assert(highlighter.tokens()[2].tokenType == intellilune::SemanticTokenType::Global);
        assert(highlighter.tokens()[4].tokenType == intellilune::SemanticTokenType::Function);

        highlighter.update(customService, "local part: Part = workspace.MyPart\nprint(part.Name)");
        bool foundTypeToken = false;
        bool foundPropertyToken = false;
        for (const auto& token : highlighter.tokens()) {
            if (token.tokenType == intellilune::SemanticTokenType::Type) {
                foundTypeToken = true;
            }
            if (token.tokenType == intellilune::SemanticTokenType::Property) {
                foundPropertyToken = true;
            }
        }
        assert(foundTypeToken);
        assert(foundPropertyToken);

        // Global and member completion (math., workspace.)
        completion.request(service, "pri", 0, 3);
        assert(completion.isOpen());
        bool foundPrint = false;
        for (const auto& item : completion.items()) {
            if (item.label == "print") {
                foundPrint = true;
                break;
            }
        }
        assert(foundPrint);

        completion.request(service, "math.ab", 0, 7);
        assert(completion.isOpen());
        assert(completion.selectedItem() != nullptr);
        assert(completion.selectedItem()->label == "abs");

        completion.request(customService, "workspace.", 0, 10);
        assert(completion.isOpen());
        assert(completion.selectedItem() != nullptr);
        assert(completion.selectedItem()->label == "MyPart");

        // Definitions that use setmetatable must still load, otherwise workspace/types vanish.
        intellilune::LuauLanguageService recubinLikeService;
        recubinLikeService.setDefinition(
            "@recubin/api",
            "export type Instance = { Name: string }\n"
            "export type BaseCube = Instance & { Anchored: boolean }\n"
            "export type Cube = BaseCube & {}\n"
            "export type Boxed = typeof(setmetatable({} :: { Value: number }, {} :: {}))\n"
            "declare workspace: { Cube: Cube }\n");
        recubinLikeService.setSceneTree(intellilune::SceneNode{
            .name = "workspace",
            .typeName = "Workspace",
            .children = {
                intellilune::SceneNode{.name = "Cube", .typeName = "Cube", .children = {}},
            },
        });

        completion.request(recubinLikeService, "wor", 0, 3);
        assert(completion.isOpen());
        bool foundWorkspace = false;
        for (const auto& item : completion.items()) {
            if (item.label == "workspace") {
                foundWorkspace = true;
            }
        }
        assert(foundWorkspace);

        completion.request(recubinLikeService, "workspace.Cube.", 0, 15);
        assert(completion.isOpen());
        bool foundCubeAnchored = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Anchored") {
                foundCubeAnchored = true;
            }
        }
        assert(foundCubeAnchored);

        completion.request(recubinLikeService, "local c: ", 0, 9);
        assert(completion.isOpen());
        bool foundCubeType = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Cube") {
                foundCubeType = true;
            }
        }
        assert(foundCubeType);

        {
            intellilune::TextField field("local c:");
            field.setLanguageService(&recubinLikeService);
            assert(field.handleKey(ImGuiKey_Space, false, false));
            assert(field.getSource() == "local c: ");
            assert(field.isCompletionOpen());
        }

        // Scene tree (Phase 3): minimal Recubin API + nested workspace.Cube.Cube2 + FindChild( completion
        intellilune::LuauLanguageService sceneService;
        sceneService.setDefinition(
            "@recubin/api-mini",
            "export type InstanceBase = {\n"
            "    Name: string,\n"
            "    FindChild: <T>(Instance, string) -> T?,\n"
            "    WaitChild: <T>(Instance, string, number?) -> T?,\n"
            "    GetParent: <T>(Instance) -> T?,\n"
            "}\n"
            "export type Instance = InstanceBase & {\n"
            "    Parent: any,\n"
            "}\n"
            "export type Vector3 = { x: number, y: number, z: number }\n"
            "export type Color4 = { r: number, g: number, b: number, a: number }\n"
            "export type Cube = Instance & {\n"
            "    Anchored: boolean,\n"
            "    WorldPosition: Vector3,\n"
            "    Color: Color4,\n"
            "}\n"
            "export type ScriptBody = {\n"
            "    Source: string,\n"
            "}\n"
            "export type Script = Instance & ScriptBody\n"
            "export type ModuleScript = Script & {}\n"
            "export type Workspace = Instance & {\n"
            "    PhysicsEnabled: boolean,\n"
            "}\n"
            "declare script: Script\n"
            "declare require: <T>(moduleScript: ModuleScript) -> T\n");
        sceneService.setSceneTree(intellilune::SceneNode{
            .name = "workspace",
            .typeName = "Workspace",
            .children = {
                intellilune::SceneNode{
                    .name = "Cube",
                    .typeName = "Cube",
                    .children = {
                        intellilune::SceneNode{.name = "Cube2", .typeName = "Cube", .children = {}},
                        intellilune::SceneNode{
                            .name = "Logic",
                            .typeName = "Script",
                            .children = {
                                intellilune::SceneNode{
                                    .name = "Helper",
                                    .typeName = "Cube",
                                    .children = {},
                                },
                            },
                        },
                    },
                },
                intellilune::SceneNode{.name = "Lib", .typeName = "ModuleScript", .children = {}},
            },
        });
        sceneService.setCurrentScriptPath("Cube\\Logic");

        diagnostics.update(
            sceneService,
            "local c2: boolean = workspace.Cube.Cube2.Anchored\n"
            "local found = workspace:FindChild(\"Cube\")\n"
            "print(c2, found)");
        assert(diagnostics.empty());

        // Nested member completion: workspace.Cube. -> Cube2 (+ Cube members)
        completion.request(sceneService, "workspace.Cube.", 0, 15);
        assert(completion.isOpen());
        bool foundCube2 = false;
        bool foundAnchored = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Cube2") {
                foundCube2 = true;
            }
            if (item.label == "Anchored") {
                foundAnchored = true;
            }
        }
        assert(foundCube2);
        assert(foundAnchored);

        // FindChild( completion without opening quote inserts quoted child name
        completion.request(sceneService, "workspace:FindChild(", 0, 20);
        assert(completion.isOpen());
        assert(completion.selectedItem() != nullptr);
        assert(completion.selectedItem()->label == "Cube");
        assert(completion.selectedItem()->insertText == "\"Cube\"");

        // FindChild(" completion on nested node inserts unquoted child name
        completion.request(sceneService, "workspace.Cube:FindChild(\"", 0, 26);
        assert(completion.isOpen());
        assert(completion.selectedItem() != nullptr);
        assert(completion.selectedItem()->label == "Cube2");
        assert(completion.selectedItem()->insertText == "Cube2");

        completion.request(sceneService, "script.Parent.", 0, 14);
        assert(completion.isOpen());
        bool foundParentChild = false;
        bool foundLogic = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Cube2") {
                foundParentChild = true;
            }
            if (item.label == "Logic") {
                foundLogic = true;
            }
        }
        assert(foundParentChild);
        assert(foundLogic);

        const std::string parentLocal = "local cube = script.Parent\ncube.";
        completion.request(sceneService, parentLocal, 1, 5);
        assert(completion.isOpen());
        bool foundWorldPosition = false;
        bool foundColor = false;
        bool foundParentCubeChild = false;
        for (const auto& item : completion.items()) {
            if (item.label == "WorldPosition") {
                foundWorldPosition = true;
            }
            if (item.label == "Color") {
                foundColor = true;
            }
            if (item.label == "Cube2") {
                foundParentCubeChild = true;
            }
        }
        assert(foundWorldPosition);
        assert(foundColor);
        assert(foundParentCubeChild);

        const std::string hoverMember = sceneService.handleJsonRpc(
            R"json({"jsonrpc":"2.0","id":8,"method":"textDocument/hover","params":{"textDocument":{"text":"local cube = script.Parent\nlocal cwp: Vector3 = cube.WorldPosition\nlocal color = cube.Color\n"},"position":{"line":1,"character":26}}})json");
        assert(hoverMember.find("Vector3") != std::string::npos);
        assert(hoverMember.find("& any") == std::string::npos);
        const std::string hoverColor = sceneService.handleJsonRpc(
            R"json({"jsonrpc":"2.0","id":9,"method":"textDocument/hover","params":{"textDocument":{"text":"local cube = script.Parent\nlocal cwp: Vector3 = cube.WorldPosition\nlocal color = cube.Color\n"},"position":{"line":2,"character":19}}})json");
        assert(hoverColor.find("Color4") != std::string::npos);

        intellilune::LuauLanguageService genericParent;
        genericParent.setDefinition(
            "@recubin/api-mini",
            "export type InstanceBase = {\n"
            "    GetParent: <T>(Instance) -> T?,\n"
            "}\n"
            "export type Instance = InstanceBase & { Parent: any }\n"
            "export type Vector3 = { x: number, y: number, z: number }\n"
            "export type Cube = Instance & { WorldPosition: Vector3 }\n"
            "export type ScriptBody = { Source: string }\n"
            "export type Script = Instance & ScriptBody\n"
            "declare script: Script\n");
        const std::string genericHover = genericParent.handleJsonRpc(
            R"json({"jsonrpc":"2.0","id":10,"method":"textDocument/hover","params":{"textDocument":{"text":"local cube: Cube = script:GetParent()\nlocal cwp = cube.WorldPosition\n"},"position":{"line":1,"character":18}}})json");
        assert(genericHover.find("Vector3") != std::string::npos);

        const std::string localSource = "local c: Cube = workspace.Cube\nc.";
        completion.request(sceneService, localSource, 1, 2);
        assert(completion.isOpen());
        bool foundLocalChild = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Cube2") {
                foundLocalChild = true;
            }
        }
        assert(foundLocalChild);

        completion.request(
            sceneService,
            "local c: Cube = workspace.Cube\nc:FindChild(\"",
            1,
            13);
        assert(completion.isOpen());
        bool foundFindChildLocal = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Cube2") {
                foundFindChildLocal = true;
            }
        }
        assert(foundFindChildLocal);

        completion.request(sceneService, "script:FindChild(\"", 0, 18);
        assert(completion.isOpen());
        bool foundScriptChild = false;
        for (const auto& item : completion.items()) {
            if (item.label == "Helper") {
                foundScriptChild = true;
            }
        }
        assert(foundScriptChild);

        completion.request(sceneService, "require(", 0, 8);
        assert(completion.isOpen());
        bool foundRequireModule = false;
        for (const auto& item : completion.items()) {
            if (item.label == "workspace.Lib") {
                foundRequireModule = true;
            }
        }
        assert(foundRequireModule);

        const std::string hoverRes = sceneService.handleJsonRpc(
            R"json({"jsonrpc":"2.0","id":6,"method":"textDocument/hover","params":{"textDocument":{"text":"print(workspace.Cube)"},"position":{"line":0,"character":16}}})json");
        assert(hoverRes.find("Cube") != std::string::npos);

        const std::string signatureRes = sceneService.handleJsonRpc(
            R"json({"jsonrpc":"2.0","id":7,"method":"textDocument/signatureHelp","params":{"textDocument":{"text":"print("},"position":{"line":0,"character":6}}})json");
        assert(signatureRes.find("signatures") != std::string::npos);
        assert(signatureRes.find("\"result\":null") == std::string::npos);

        // Backspace dismisses auto-completion once the typed prefix is gone.
        {
            intellilune::TextField field("");
            field.setLanguageService(&service);
            assert(field.handleKey(ImGuiKey_P, false, false));
            assert(field.getSource() == "p");
            assert(field.isCompletionOpen());
            assert(field.handleKey(ImGuiKey_R, false, false));
            assert(field.getSource() == "pr");
            assert(field.isCompletionOpen());
            assert(field.handleKey(ImGuiKey_Backspace, false, false));
            assert(field.getSource() == "p");
            assert(field.isCompletionOpen());
            assert(field.handleKey(ImGuiKey_Backspace, false, false));
            assert(field.getSource().empty());
            assert(!field.isCompletionOpen());

            assert(field.handleKey(ImGuiKey_P, false, false));
            assert(field.isCompletionOpen());
            assert(field.handleKey(ImGuiKey_LeftArrow, false, false));
            assert(!field.isCompletionOpen());
        }
    }

    // EditorConfig TOML round-trip
    {
        intellilune::EditorConfig cfg;
        cfg.autoCloseBlocks = false;
        cfg.autoCloseBrackets = false;
        cfg.indentSize = 2;
        cfg.useSpaces = true;
        cfg.fontScale = 1.25f;

        const std::string toml = cfg.toToml();
        const auto parsed = intellilune::EditorConfig::fromToml(toml);
        assert(parsed.has_value());
        assert(parsed->autoCloseBlocks == false);
        assert(parsed->autoCloseBrackets == false);
        assert(parsed->indentSize == 2);
        assert(parsed->useSpaces == true);
        assert(parsed->fontScale == 1.25f);
    }

    // Auto block close (then/end, do/end, function/end), auto-indent, and auto-quotes
    {
        intellilune::TextField field("if true then");
        assert(field.handleKey(ImGuiKey_Enter, false, false));
        assert(field.getSource() == "if true then\n    \nend");
        assert(field.cursorPos() == 17);

        field.setSource("for i = 1, 10 do");
        assert(field.handleKey(ImGuiKey_Enter, false, false));
        assert(field.getSource() == "for i = 1, 10 do\n    \nend");

        field.setSource("function foo()");
        assert(field.handleKey(ImGuiKey_Enter, false, false));
        assert(field.getSource() == "function foo()\n    \nend");

        // Auto-quote pairing for ", ', `
        field.setSource("");
        assert(field.handleKey(ImGuiKey_Apostrophe, true, false)); // '"'
        assert(field.getSource() == "\"\"");
        assert(field.cursorPos() == 1);
        assert(field.handleKey(ImGuiKey_Apostrophe, true, false)); // skip closing '"'
        assert(field.getSource() == "\"\"");
        assert(field.cursorPos() == 2);

        field.setSource("");
        assert(field.handleKey(ImGuiKey_GraveAccent, false, false)); // '`'
        assert(field.getSource() == "``");
        assert(field.cursorPos() == 1);

        field.setSource("");
        assert(field.handleKey(ImGuiKey_LeftBracket, true, false)); // '{'
        assert(field.getSource() == "{}");
        assert(field.cursorPos() == 1);
        assert(field.handleKey(ImGuiKey_RightBracket, true, false)); // skip '}'
        assert(field.getSource() == "{}");
        assert(field.cursorPos() == 2);

        field.setSource("print(1)");
        assert(field.handleKey(ImGuiKey_Slash, false, true));
        assert(field.getSource() == "-- print(1)");
        assert(field.handleKey(ImGuiKey_Slash, false, true));
        assert(field.getSource() == "print(1)");
    }

    // IntelliLune facade: multi-instance, file I/O, Ctrl+S, definition loading, before-close hook
    {
        const std::filesystem::path tempDir =
            std::filesystem::temp_directory_path() / "intellilune_smoke_test";
        std::filesystem::create_directories(tempDir);
        const std::filesystem::path scriptPath = tempDir / "tab1.luau";
        const std::filesystem::path defPath = tempDir / "api.d.luau";

        std::vector<intellilune::IntelliLune> tabs;
        tabs.emplace_back("local a = 1\n");
        tabs.emplace_back("local b = 2\n");
        assert(tabs.size() == 2);
        assert(tabs[0].source() == "local a = 1\n");
        assert(tabs[1].source() == "local b = 2\n");

        // Save without filePath fails and records lastSaveError
        assert(!tabs[0].save().has_value());
        assert(tabs[0].lastSaveError().has_value());

        // saveAs writes to disk and clears dirty
        tabs[0].textField().insertText("-- comment\n");
        assert(tabs[0].isDirty());
        assert(tabs[0].saveAs(scriptPath).has_value());
        assert(!tabs[0].isDirty());
        assert(!tabs[0].lastSaveError().has_value());
        assert(tabs[0].filePath() == scriptPath);

        // Before-close hook blocks close when dirty, allows when clean
        int closePrompts = 0;
        tabs[0].setBeforeCloseCallback([&](intellilune::IntelliLune& ed) {
            if (ed.isDirty()) {
                ++closePrompts;
                return false;
            }
            return true;
        });
        assert(tabs[0].requestClose());
        assert(closePrompts == 0);

        // Edit and save via Ctrl+S
        tabs[0].textField().insertText("local c = 3\n");
        assert(tabs[0].isDirty());
        assert(!tabs[0].requestClose());
        assert(closePrompts == 1);

        assert(tabs[0].textField().handleKey(ImGuiKey_S, false, true));
        assert(!tabs[0].isDirty());
        assert(!tabs[0].lastSaveError().has_value());
        assert(tabs[0].requestClose());

        // Re-open in another instance and verify contents
        intellilune::IntelliLune reopened;
        assert(reopened.open(scriptPath).has_value());
        assert(!reopened.isDirty());
        assert(reopened.source() == tabs[0].source());

        // Load .d.luau definition file from disk
        assert(intellilune::FileManager::writeText(defPath, "declare MyGlobal: number\n")
                   .has_value());
        assert(reopened.loadDefinitionFile("@test/api", defPath).has_value());
        assert(reopened.languageService().definitions().contains("@test/api"));

        std::error_code ec;
        std::filesystem::remove_all(tempDir, ec);
    }

    ImGui::DestroyContext(ctx);

    return 0;
}
