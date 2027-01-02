#include "tests/test_helpers.hpp"
#include "tests/test_api.hpp"

int runScriptExtensionRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[ScriptExtension] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    // ---- Pathからの導出 / スキーマ / YAML ----
    expect(scriptExtensionFromPath("a/b.luar") == ScriptExtension::Luar &&
               scriptExtensionFromPath("A.LUAR") == ScriptExtension::Luar &&
               scriptExtensionFromPath("a.luau") == ScriptExtension::Luau &&
               scriptExtensionFromPath("a.lua") == ScriptExtension::Luau &&
               scriptExtensionFromPath("a.luauc") == ScriptExtension::Luau &&
               scriptExtensionFromPath("dir.luar/a") == ScriptExtension::Luau,
           "scriptExtensionFromPath maps .luar to Luar and everything else to Luau");
    expect(std::string(scriptExtensionSuffix(ScriptExtension::Luau)) == ".luau" &&
               std::string(scriptExtensionSuffix(ScriptExtension::Luar)) == ".luar",
           "scriptExtensionSuffix returns the creation suffix");

    const auto dir = std::filesystem::temp_directory_path() / "recubin_script_extension_regression";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const auto luarPath = dir / "probe.luar";
    const auto luauPath = dir / "probe.luau";
    {
        std::ofstream luarFile(luarPath, std::ios::binary | std::ios::trunc);
        luarFile << "class Probe is\n    public is\n        static function run()\n"
                 "            print('[ScriptExtensionProbe] ' .. 42)\n        end\n    end\nend\nProbe.run()\n";
        std::ofstream luauFile(luauPath, std::ios::binary | std::ios::trunc);
        luauFile << "print('[ScriptExtensionProbe] luau')\n";
    }

    {
        Script defaultScript;
        Script luarScript(luarPath.string());
        Script luauScript(luauPath.string());
        expect(defaultScript.ScriptExt == ScriptExtension::Luau &&
                   luarScript.ScriptExt == ScriptExtension::Luar &&
                   luauScript.ScriptExt == ScriptExtension::Luau,
               "Script(path) follows the path extension; default is Luau");
    }

    {
        auto script = std::dynamic_pointer_cast<Script>(SceneLoader::createInstance("Script"));
        expect(script != nullptr, "SceneLoader creates Script");
        if (!script) return 1;
        script->setProperty("ContentPath", YAML::Node(luarPath.string()));
        expect(script->ScriptExt == ScriptExtension::Luar, "setting ContentPath to .luar switches to Luar");
        script->setProperty("ContentPath", YAML::Node(luauPath.string()));
        expect(script->ScriptExt == ScriptExtension::Luau, "setting ContentPath to .luau switches back to Luau");
        script->setProperty("ScriptExtension", YAML::Node("Luar"));
        expect(script->ScriptExt == ScriptExtension::Luar,
               "explicit ScriptExtension overrides the value derived from Path");

        YAML::Emitter out;
        SceneLoader::emitNode(out, script.get());
        const std::string emitted = out.c_str();
        const auto pathPos = emitted.find("ContentPath");
        const auto extPos = emitted.find("ScriptExtension: Luar");
        expect(pathPos != std::string::npos && extPos != std::string::npos && pathPos < extPos,
               "YAML saves ScriptExtension as a name after ContentPath");

        // 旧シーン(項目なし)はPathから決まる
        auto legacy = std::dynamic_pointer_cast<Script>(SceneLoader::createInstance("Script"));
        legacy->setProperty("ContentPath", YAML::Node(luarPath.string()));
        expect(legacy->ScriptExt == ScriptExtension::Luar,
               "scene without ScriptExtension derives it from ContentPath");

        // .luauc(コンパイル済み)は言語を変えない
        script->setProperty("ContentPath", YAML::Node((dir / "missing.luauc").string()));
        expect(script->ScriptExt == ScriptExtension::Luar, "a .luauc Path keeps the current ScriptExtension");
    }

    // ---- 3クラスのschema / clone ----
    {
        const std::array<std::shared_ptr<Script>, 3> scripts = {{
            std::make_shared<Script>(), std::make_shared<LocalScript>(), std::make_shared<ModuleScript>()}};
        for (const auto& script : scripts) {
            const auto schema = PropertyRegistry::collectApplicableSchema(script.get());
            const auto it = std::find_if(schema.begin(), schema.end(), [](const PropertyDesc* d) {
                return d && d->name == "ScriptExtension";
            });
            expect(it != schema.end() && (*it)->type == PropType::Enum && (*it)->enumNames.size() == 2,
                   script->getClassName() + " exposes ScriptExtension as a 2-value Enum");
            script->ScriptExt = ScriptExtension::Luar;
            script->Enabled = false;
            auto copy = std::dynamic_pointer_cast<Script>(script->clone());
            expect(copy && copy->ScriptExt == ScriptExtension::Luar && !copy->Enabled,
                   script->getClassName() + ".clone() copies ScriptExtension and Enabled");
        }
    }

    // ---- 実行経路 ----
    {
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        system->addChild(workspace);
        const auto runProbe = [&](const std::filesystem::path& path, ScriptExtension extension,
                                  std::string& captured) {
            auto script = std::make_shared<Script>(path.string());
            script->Name = "ScriptExtensionProbe";
            script->ScriptExt = extension;
            workspace->addChild(script);
            LuauEngine engine;
            engine.setWorkspace(workspace);
            engine.setSystem(system.get());
            const auto oldLogHook = g_luauLogHook;
            g_luauLogHook = [&](const std::string& message) {
                if (message.find("[ScriptExtensionProbe]") != std::string::npos) captured = message;
            };
            const bool started = engine.execute(*script);
            g_luauLogHook = oldLogHook;
            workspace->removeChild(script->Name);
            return started;
        };

        std::string captured;
        const bool luarRan = runProbe(luarPath, ScriptExtension::Luar, captured);
        expect(luarRan && captured.find("42") != std::string::npos,
               "Luar script runs through LuarCompiler (needs luar_compiler.dll)");

        captured.clear();
        const bool luarAsLuau = runProbe(luarPath, ScriptExtension::Luau, captured);
        expect(!luarAsLuau && captured.empty(),
               "a Luar-only source does not run when ScriptExtension is Luau");

        captured.clear();
        const bool luauRan = runProbe(luauPath, ScriptExtension::Luau, captured);
        expect(luauRan && captured.find("luau") != std::string::npos, "Luau script still runs unchanged");

        captured.clear();
        const bool luauAsLuar = runProbe(luauPath, ScriptExtension::Luar, captured);
        expect(luauAsLuar && captured.find("luau") != std::string::npos,
               "plain Luau source is valid Luar and runs when ScriptExtension is Luar");
    }

    std::filesystem::remove_all(dir, ec);
    return failures == 0 ? 0 : 1;
}

int runEmbeddedScriptRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[EmbeddedScript] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    const auto testRoot = std::filesystem::temp_directory_path() /
        ("recubin_embedded_script_regression_" + std::to_string(std::rand()));
    const auto storageRoot = testRoot / "storage";
    std::error_code ec;
    std::filesystem::create_directories(testRoot, ec);
    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    system->addChild(workspace);

    const std::array<std::shared_ptr<Script>, 3> scripts = {{
        std::make_shared<Script>(), std::make_shared<LocalScript>(),
        std::make_shared<ModuleScript>()}};
    const std::array<std::string, 3> sources = {{
        "print('Script inline')\n", "print('LocalScript inline')\n",
        "local M = {}\nreturn M\n"}};
    for (std::size_t index = 0; index < scripts.size(); ++index) {
        scripts[index]->Name = "Embedded" + std::to_string(index);
        scripts[index]->IsEmbedded = true;
        scripts[index]->ScriptExt = index == 2 ? ScriptExtension::Luar : ScriptExtension::Luau;
        scripts[index]->Source = sources[index];
        workspace->addChild(scripts[index]);
    }

    EmbeddedScriptWorkspace embedded(storageRoot);
    std::vector<std::filesystem::path> workingFiles;
    for (const auto& script : scripts) {
        std::string error;
        const bool created = embedded.ensureWorkingFile(script, error);
        expect(created, "creates a generated working file: " + error);
        if (created) workingFiles.emplace_back(script->Path);
    }
    expect(workingFiles.size() == scripts.size() &&
               std::filesystem::exists(storageRoot / "temp" / "embedded-scripts"),
           "working files are located under storageRoot/temp/embedded-scripts");
    if (workingFiles.size() == scripts.size()) {
        expect(workingFiles[0].filename().string().rfind("__Recubin_", 0) == 0 &&
                   workingFiles[0].extension() == ".luau" &&
                   workingFiles[2].extension() == ".luar",
               "generated files use the reserved prefix and source-language extension");
        const std::string firstFileContents = FileLoader::readText(scripts[0]->Path);
        auto duplicate = std::make_shared<Script>();
        duplicate->IsEmbedded = true;
        duplicate->Source = "duplicate must not overwrite";
        duplicate->Path = scripts[0]->Path;
        std::string error;
        expect(embedded.ensureWorkingFile(duplicate, error) &&
                   duplicate->Path != scripts[0]->Path &&
                   FileLoader::readText(scripts[0]->Path) == firstFileContents,
               "stale Path values do not overwrite an existing working file");
        if (!error.empty()) expect(false, error);
    }

    const auto scenePath = testRoot / "embedded.rcbn";
    expect(SceneLoader::saveSceneResult(system.get(), scenePath.string()),
           "saves embedded source to a Scene");
    const std::string sceneYaml = FileLoader::readText(scenePath.string());
    expect(sceneYaml.find("EmbeddedSource:") != std::string::npos &&
               sceneYaml.find("__Recubin_") == std::string::npos,
           "Scene stores inline source and never stores a working-file path");
    auto loaded = SceneLoader::loadSceneResult(scenePath.string());
    expect(loaded && loaded.root != nullptr, "loads embedded Scene data");
    if (loaded.root) {
        for (std::size_t index = 0; index < scripts.size(); ++index) {
            std::shared_ptr<Script> found;
            auto visit = [&](auto&& self, Instance* current) -> void {
                if (!current) return;
                if (current->Name == scripts[index]->Name && current->IsA("Script"))
                    found = std::static_pointer_cast<Script>(current->shared_from_this());
                for (const auto& [name, child] : current->children) {
                    (void)name;
                    if (child) self(self, child.get());
                }
            };
            visit(visit, loaded.root.get());
            expect(found && found->IsEmbedded && found->Source == sources[index] &&
                       found->Path.empty(),
                   scripts[index]->getClassName() +
                       " round-trips embedded source without a Path");
        }
    }

    if (!workingFiles.empty()) {
        {
            std::ofstream externalEdit(workingFiles[0], std::ios::binary | std::ios::trunc);
            externalEdit << "print('external edit')\n";
        }
        bool externalChangesDetected = false;
        std::string detectionError;
        expect(embedded.hasExternalChanges(system.get(), externalChangesDetected,
                                           detectionError) &&
                   externalChangesDetected,
               "detects external file changes so Autosave can mark the Scene dirty");
        bool changed = false;
        std::string error;
        const bool synchronized = embedded.synchronize(
            system.get(), {}, changed, error);
        expect(synchronized && changed &&
                   scripts[0]->Source == "print('external edit')\n",
               "imports external edits before Scene serialization");
        detectionError.clear();
        expect(embedded.hasExternalChanges(system.get(), externalChangesDetected,
                                           detectionError) &&
                   !externalChangesDetected,
               "clears external-change detection after synchronization");

        const std::string editorSource = "print('editor-side update')\n";
        error.clear();
        expect(embedded.saveEditorBuffer(scripts[1], editorSource, error) &&
                   scripts[1]->Source == editorSource &&
                   FileLoader::readText(workingFiles[1].string()) == editorSource,
               "Code Editor saves update both Source and the working file");

        const std::string externalVersion = "print('external side')\n";
        const std::string internalVersion = "print('internal side')\n";
        {
            std::ofstream externalEdit(workingFiles[2], std::ios::binary | std::ios::trunc);
            externalEdit << externalVersion;
        }
        scripts[2]->Source = internalVersion;
        error.clear();
        expect(!embedded.saveEditorBuffer(scripts[2], internalVersion, error) &&
                   error.find("conflict") != std::string::npos &&
                   FileLoader::readText(workingFiles[2].string()) == externalVersion,
               "Code Editor save reports a conflict without overwriting the external file");
        error.clear();
        expect(!embedded.synchronize(system.get(), {}, changed, error) &&
                   error.find("conflict") != std::string::npos &&
                   scripts[2]->Source == internalVersion &&
                   FileLoader::readText(workingFiles[2].string()) == externalVersion,
               "reports conflicting internal and external edits without discarding either");
        scripts[2]->Source = externalVersion;
        error.clear();
        expect(embedded.synchronize(system.get(), {}, changed, error) &&
                   scripts[2]->Source == externalVersion,
               "allows an explicit conflict resolution to the external version");

        AutosaveManager::Config config;
        config.recoveryDebounce = std::chrono::milliseconds(0);
        config.snapshotInterval = std::chrono::hours(1);
        config.retryBackoff = std::chrono::seconds(0);
        AutosaveManager autosave(storageRoot / "autosave", config);
        const bool autosaveStarted = autosave.beginSession(system.get(), scenePath.string());
        autosave.markSceneChanged();
        const auto recoveryPath = autosave.autosaveDirectory() / "recovery.rcbn";
        const bool staleAutosaveBlocked = !autosave.update([] { return false; }) &&
            !std::filesystem::exists(recoveryPath);
        bool synchronizationCalled = false;
        const bool autosaveWritten = autosave.update([&] {
            std::string syncError;
            synchronizationCalled = embedded.synchronize(
                system.get(), {}, changed, syncError);
            return synchronizationCalled;
        });
        expect(autosaveStarted, "Autosave session starts for embedded source");
        expect(staleAutosaveBlocked,
               "Autosave does not write recovery when pre-save synchronization fails");
        expect(synchronizationCalled && autosaveWritten,
               "Autosave invokes synchronization before writing recovery");
        expect(FileLoader::readText(recoveryPath.string()).find("print('external side')") !=
                   std::string::npos,
               "Autosave recovery contains the synchronized external source");
        autosave.endSessionNormally();

        std::filesystem::remove(workingFiles[0], ec);
        error.clear();
        expect(!embedded.synchronize(system.get(), {}, changed, error) &&
                   !error.empty() && !std::filesystem::exists(workingFiles[0]),
               "a missing work file is reported and is not silently recreated");
        {
            std::ofstream restore(workingFiles[0], std::ios::binary | std::ios::trunc);
            restore << scripts[0]->Source;
        }

        error.clear();
        expect(embedded.cleanupAfterNormalExit(error) &&
                   std::filesystem::exists(workingFiles[0]),
               "does not delete work files before a successful Scene save");
        expect(SceneLoader::saveSceneResult(system.get(), scenePath.string()),
               "saves synchronized external and internal edits to the Scene");
        embedded.markSceneSaved(system.get());
        expect(embedded.cleanupAfterNormalExit(error) &&
                   std::none_of(workingFiles.begin(), workingFiles.end(),
                                [](const auto& path) { return std::filesystem::exists(path); }),
               "deletes only current-session work files after a successful Scene save");
    }

    EmbeddedScriptWorkspace removedScriptWorkspace(storageRoot / "removed-script");
    auto removedScript = std::make_shared<Script>();
    removedScript->IsEmbedded = true;
    removedScript->Source = "print('not in saved Scene')\n";
    std::string removedScriptError;
    const bool removedScriptFileCreated =
        removedScriptWorkspace.ensureWorkingFile(removedScript, removedScriptError);
    const auto removedScriptPath = std::filesystem::path(removedScript->Path);
    removedScriptWorkspace.markSceneSaved(system.get());
    expect(removedScriptFileCreated &&
               removedScriptWorkspace.cleanupAfterNormalExit(removedScriptError) &&
               std::filesystem::exists(removedScriptPath),
           "retains work files for scripts omitted from the saved Scene");

    EmbeddedScriptWorkspace reboundWorkspace(storageRoot / "rebound");
    auto prePlaySystem = std::make_shared<System>();
    auto prePlayWorkspace = std::make_shared<Workspace>();
    auto prePlayScript = std::make_shared<Script>();
    prePlayScript->Name = "RestoredEmbedded";
    prePlayScript->IsEmbedded = true;
    prePlayScript->Source = "print('before play')\n";
    prePlayWorkspace->addChild(prePlayScript);
    prePlaySystem->addChild(prePlayWorkspace);
    std::string reboundError;
    const bool prePlayFileCreated =
        reboundWorkspace.ensureWorkingFile(prePlayScript, reboundError);

    auto restoredSystem = std::make_shared<System>();
    auto restoredWorkspace = std::make_shared<Workspace>();
    auto restoredScript = std::make_shared<Script>();
    restoredScript->Name = prePlayScript->Name;
    restoredScript->IsEmbedded = true;
    restoredScript->Source = prePlayScript->Source;
    restoredWorkspace->addChild(restoredScript);
    restoredSystem->addChild(restoredWorkspace);
    const std::string restoredPath = prePlayScript->Path;
    reboundWorkspace.rebindAfterSceneReload(restoredSystem.get());
    const std::string restoredSource = "print('after play')\n";
    expect(prePlayFileCreated &&
               reboundWorkspace.ensureWorkingFile(restoredScript, reboundError) &&
               restoredScript->Path == restoredPath &&
               reboundWorkspace.saveEditorBuffer(
                   restoredScript, restoredSource, reboundError) &&
               FileLoader::readText(restoredPath) == restoredSource,
           "rebinds embedded Script work files after Scene restoration");

    std::filesystem::remove_all(testRoot, ec);
    return failures == 0 ? 0 : 1;
}

int runLuauOptimizeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[LuauOptimize] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "Arena";
    LuauEngine engine;
    engine.setWorkspace(workspace);
    engine.setGlobalInstance("Arena", workspace);

    auto runSource = [&](const std::string& name, const std::string& source, bool precompiled) {
        auto script = std::make_shared<Script>();
        script->Name = name;
        script->Source = source;
        script->isPrecompiled = precompiled;
        workspace->addChild(script);
        const bool started = engine.execute(*script);
        expect(started && script->Completed && !script->Aborted, name);
    };

    runSource(
        "Vector3ZeroIndependent",
        "local a = Vector3.zero "
        "local b = Vector3.zero "
        "assert(not rawequal(a, b), 'Vector3.zero must return independent userdata') "
        "a:set(1, 2, 3) "
        "assert(b.x == 0 and b.y == 0 and b.z == 0, 'mutating one Vector3.zero must not change another')",
        false);
    runSource(
        "Vector3ZeroOptimize0",
        "--!optimize 0\n"
        "local a = Vector3.zero "
        "local b = Vector3.zero "
        "assert(not rawequal(a, b), 'Vector3.zero must stay independent at optimize 0') "
        "a:set(4, 5, 6) "
        "assert(b.x == 0 and b.y == 0 and b.z == 0, 'optimize 0 must keep Vector3.zero independent')",
        false);
    runSource(
        "WorkspaceGravityLiveRead",
        "workspace.Gravity = Vector3.new(0, -20, 0) "
        "assert(math.abs(workspace.Gravity.y + 20) < 0.01, 'workspace.Gravity must observe the latest value')",
        false);
    runSource(
        "TableTostringOverride",
        "local nested = { label = 'outer', nested = { count = 2 } } "
        "local text = tostring(nested) "
        "assert(string.find(text, 'outer', 1, true) ~= nil, 'tostring must use the Recubin table formatter') "
        "assert(string.find(text, 'count', 1, true) ~= nil, 'tostring must include nested table fields')",
        false);

    const auto root = std::filesystem::temp_directory_path() /
        ("recubin_luau_optimize_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    engine.setRuntimeFileSystem(std::make_shared<RuntimeFileSystem>(true, root));
    const auto seedPath = root / "seed.txt";
    {
        std::ofstream seed(seedPath, std::ios::binary);
        seed << "seed";
    }
    auto textFile = std::make_shared<TextFile>();
    textFile->Path = seedPath.string();
    textFile->Name = "SaveData";
    workspace->addChild(textFile);
    engine.setGlobalInstance("SaveData", textFile);
    runSource(
        "SaveDataContentLiveRead",
        "assert(SaveData.Content == 'seed', 'SaveData.Content must read the seed') "
        "SaveData.Content = 'overlay' "
        "assert(SaveData.Content == 'overlay', 'SaveData.Content must observe the overlay')",
        false);

    const std::string packagedSource =
        "Arena.Gravity = Vector3.new(0, -9, 0) "
        "assert(math.abs(Arena.Gravity.y + 9) < 0.01, 'Workspace name global must observe the latest Gravity')";
    size_t bytecodeSize = 0;
    char* bytecode = LuauCompile::compile(packagedSource, bytecodeSize, {"Arena"});
    const bool compiled = bytecode && bytecodeSize > 0 && static_cast<unsigned char>(bytecode[0]) != 0;
    expect(compiled, "Packager-equivalent compile accepts the Workspace name global");
    if (compiled) {
        runSource(
            "PackagedWorkspaceNameLiveRead",
            std::string(bytecode, bytecodeSize),
            true);
    } else if (bytecode && bytecodeSize > 1) {
        std::cout << "[LuauOptimize] compile error: " << std::string(bytecode + 1, bytecodeSize - 1) << '\n';
    }
    if (bytecode) {
        free(bytecode);
    }

    std::filesystem::remove_all(root, ec);
    return failures == 0 ? 0 : 1;
}

int runSystemExtensionRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const std::string& message) {
        std::cout << "[SystemExtension] " << (condition ? "PASS: " : "FAIL: ")
                  << message << '\n';
        if (!condition) ++failures;
    };
    const auto root = std::filesystem::temp_directory_path() /
        ("recubin_system_extension_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    std::filesystem::remove_all(root, ec);
    RuntimeFileSystem fs(false, root);
    expect(static_cast<bool>(fs.write("a.bin", std::string("a\0b", 3))), "binary write succeeds");
    expect(std::filesystem::exists(root / "a.bin"),
           "relative I/O writes directly below the explicit root");
    auto bytes = fs.read("a.bin");
    expect(static_cast<bool>(bytes) && bytes.value.size() == 3 && bytes.value[1] == '\0', "binary NUL round-trip");
    expect(static_cast<bool>(fs.append("a.bin", "c")), "append succeeds");
    expect(fs.isFile("a.bin").isFile && !fs.isDirectory("a.bin").isDirectory,
           "typed file/directory results");
    expect(static_cast<bool>(fs.createDirectory("dir")), "directory creation succeeds");
    expect(static_cast<bool>(fs.copy("a.bin", "dir/copy.bin")), "copy succeeds");
    std::vector<RuntimeFileEntry> entries;
    expect(static_cast<bool>(fs.list("dir", entries)) && entries.size() == 1 && entries.front().name == "copy.bin",
           "deterministic directory listing");
    expect(!static_cast<bool>(fs.read("../escape")), "parent traversal rejected");
    expect(!static_cast<bool>(fs.removeTree(".")), "runtime root cannot be removed");
    TextFile file;
    file.Path = "seed.txt";
    expect(static_cast<bool>(fs.writeTextFile(file.StorageId, "persisted")), "TextFile overlay write succeeds");
    expect(std::filesystem::exists(root / "textfiles" / (file.StorageId + ".txt")),
           "TextFile overlay is stored below root/textfiles");
    auto persisted = fs.readTextFile(file.Path, file.StorageId);
    expect(static_cast<bool>(persisted) && persisted.value == "persisted", "TextFile overlay read succeeds");
    RuntimeFileSystem editorFs(false, root);
    expect(editorFs.root() == fs.root(), "explicit roots are shared directly");
    expect(!static_cast<bool>(fs.write("oversize.bin", std::string(128u * 1024u * 1024u + 1u, 'x'))),
           "files over 128 MiB are rejected");
    expect(!static_cast<bool>(fs.copy("a.bin", "dir/copy.bin")) &&
               static_cast<bool>(fs.copy("a.bin", "dir/copy.bin", true)),
           "copy overwrite policy is enforced");
    expect(static_cast<bool>(fs.removeTree("dir")), "recursive removal succeeds");
    RuntimeFileSystem externalFs(true, root / "external-base");
    const auto absoluteTarget = root / "absolute.bin";
    expect(!static_cast<bool>(fs.write(absoluteTarget.string(), "denied")),
           "external-disabled file system rejects absolute paths");
    expect(static_cast<bool>(externalFs.write(absoluteTarget.string(), "external")) &&
               externalFs.isFile(absoluteTarget.string()).isFile,
           "external access permits absolute paths");
    auto system = std::make_shared<System>();
    expect(!system->EnableIOAPI && !system->EnableIPCAPI &&
               !system->EnableExternalFileAccess,
           "System extension defaults are disabled");
    expect(system->ProcessWatchdogTimeoutSeconds == 2.0f,
           "Process watchdog timeout defaults to two seconds");
    system->setProperty("ProcessWatchdogTimeoutSeconds", YAML::Node(-1.0f));
    expect(system->ProcessWatchdogTimeoutSeconds == 2.0f,
           "invalid Process watchdog timeout is rejected");
    system->setProperty("ProcessWatchdogTimeoutSeconds", YAML::Node(0.25f));
    expect(system->ProcessWatchdogTimeoutSeconds == 0.25f,
           "positive Process watchdog timeout is accepted");
    const auto systemProperties = PropertyRegistry::collectSchema("System");
    const auto watchdogProperty = std::ranges::find_if(
        systemProperties, [](const PropertyDesc* property) {
            return property && property->name == "ProcessWatchdogTimeoutSeconds";
        });
    expect(watchdogProperty != systemProperties.end(),
           "System watchdog timeout property is registered");
    if (watchdogProperty != systemProperties.end()) {
        PropertyRegistry::writeValue(system.get(), **watchdogProperty, PropValue(-3.0f));
        expect(system->ProcessWatchdogTimeoutSeconds == 0.25f,
               "invalid editor property watchdog timeout is rejected");
        PropertyRegistry::writeValue(system.get(), **watchdogProperty, PropValue(0.5f));
        expect(system->ProcessWatchdogTimeoutSeconds == 0.5f,
               "valid editor property watchdog timeout is accepted");
        system->ProcessWatchdogTimeoutSeconds = 0.25f;
    }
    system->EnableIOAPI = true;
    system->EnableIPCAPI = true;
    system->EnableExternalFileAccess = true;
    const auto systemYaml = root / "system.yaml";
    expect(SceneLoader::saveSceneResult(system.get(), systemYaml.string()),
           "System extension YAML save succeeds");
    auto mergedSystem = std::make_shared<System>();
    SceneLoader::LoadContext loadContext;
    loadContext.registerMergeInstance("System", mergedSystem);
    const auto loadedSystem = SceneLoader::loadSceneResult(systemYaml.string(), loadContext);
    expect(loadedSystem && mergedSystem->EnableIOAPI && mergedSystem->EnableIPCAPI &&
               mergedSystem->EnableExternalFileAccess,
           "System extension YAML round-trip preserves values");
    expect(loadedSystem && mergedSystem->ProcessWatchdogTimeoutSeconds == 0.25f,
           "System watchdog timeout YAML round-trip preserves value");
    const auto consentRoot = fs.root();
    SystemExtensionPermissions consentPermissions{true, false, false};
    expect(SystemExtensionConsent::shouldWarn(consentRoot, consentPermissions),
           "extension consent warns on first launch");
    expect(SystemExtensionConsent::write(consentRoot, consentPermissions) &&
               !SystemExtensionConsent::shouldWarn(consentRoot, consentPermissions),
           "same extension consent does not warn again");
    expect(std::filesystem::exists(root / "system_extensions.receipt"),
           "extension consent receipt is stored directly below root");
    SystemExtensionPermissions changedPermissions{true, true, false};
    expect(SystemExtensionConsent::shouldWarn(consentRoot, changedPermissions),
           "extension consent warns when configuration changes");
    SystemExtensionPermissions readPermissions;
    expect(SystemExtensionConsent::read(consentRoot, readPermissions) &&
               readPermissions.io && !readPermissions.ipc && !readPermissions.external,
           "extension consent round-trip preserves exact set");

    const auto originalCwd = std::filesystem::current_path(ec);
    const auto defaultRoot = root / "default-cwd";
    std::filesystem::create_directories(defaultRoot, ec);
    std::filesystem::current_path(defaultRoot, ec);
    RuntimeFileSystem defaultFs;
    expect(!ec && defaultFs.root() == std::filesystem::absolute(defaultRoot, ec).lexically_normal() &&
               static_cast<bool>(defaultFs.write("default.txt", "cwd")) &&
               std::filesystem::exists(defaultRoot / "default.txt"),
           "default file system uses construction-time current directory");
    std::filesystem::current_path(originalCwd, ec);

    // Exercise the Luau permission boundary and the read-only System fields.
    LuauEngine extensionEngine;
    system->EnableIOAPI = false;
    system->EnableIPCAPI = false;
    system->EnableExternalFileAccess = false;
    extensionEngine.setSystem(system.get());
    extensionEngine.setRuntimeFileSystem(std::make_shared<RuntimeFileSystem>(true, root));
    auto extensionWorkspace = std::make_shared<Workspace>();
    system->addChild(extensionWorkspace);
    extensionEngine.setWorkspace(extensionWorkspace);
    const auto seedPath = root / "seed.txt";
    { std::ofstream seed(seedPath, std::ios::binary); seed << "seed"; }
    auto textFile = std::make_shared<TextFile>();
    textFile->Path = seedPath.string();
    textFile->Name = "SaveData";
    extensionWorkspace->addChild(textFile);
    extensionEngine.setGlobalInstance("SaveData", textFile);
    auto permissionScript = std::make_shared<Script>();
    permissionScript->Source =
        "assert(pcall(function() IO.Exists('x') end) == false) "
        "assert(pcall(function() IPC.Connect('x') end) == false) "
        "System.EnableIOAPI = true System.EnableIPCAPI = true "
        "System.EnableExternalFileAccess = true";
    extensionEngine.setGlobalInstance("System", system);
    expect(extensionEngine.execute(*permissionScript),
           "Luau IO permission and read-only System assignments are handled");
    expect(!system->EnableIOAPI && !system->EnableExternalFileAccess,
           "System extension fields remain read-only from Luau");
    system->EnableIOAPI = true;
    auto ioScript = std::make_shared<Script>();
    ioScript->Source =
        "IO.WriteBytes('nul.bin', 'a\\0b') "
        "assert(IO.ReadBytes('nul.bin') == 'a\\0b')";
    expect(extensionEngine.execute(*ioScript), "Luau enabled IO binary round-trip succeeds");
    system->EnableIOAPI = false;
    system->EnableIPCAPI = true;
    auto ipcScript = std::make_shared<Script>();
    ipcScript->Source = "assert(pcall(function() IPC.Connect('x') end) == false)";
    expect(extensionEngine.execute(*ipcScript), "enabled IPC reports not implemented");
    auto contentScript = std::make_shared<Script>();
    contentScript->Source =
        "assert(SaveData.Content == 'seed') SaveData.Content = 'overlay' "
        "assert(SaveData.Content == 'overlay') assert(SaveData.StorageId == nil) "
        "assert(pcall(function() SaveData:Clone() end) == false) "
        "assert(pcall(function() Instance.new('TextFile') end) == false)";
    expect(extensionEngine.execute(*contentScript),
           "TextFile Content overlay works without exposing StorageId");
    std::filesystem::remove_all(root, ec);
    return failures;
}

int runLuauSignalUntilRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[LuauSignalUntil] " << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    auto cube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    cube->Name = "SourceCube";
    auto deadGate = std::make_shared<Event>();
    deadGate->Name = "DeadGate";
    auto liveGate = std::make_shared<Event>();
    liveGate->Name = "LiveGate";
    workspace->addChild(cube);
    workspace->addChild(deadGate);
    workspace->addChild(liveGate);
    auto script = std::make_shared<Script>();
    script->Source =
        "local cube = workspace.SourceCube\n"
        "local signal = cube.Touched\n"
        "local dead = workspace.DeadGate\n"
        "local live = workspace.LiveGate\n"
        "local function callback() end\n"
        "assert(not pcall(function() signal:Until(cube, callback) end))\n"
        "assert(not pcall(function() signal:Until(nil, callback) end))\n"
        "assert(not pcall(function() signal:Until(live, 42) end))\n"
        "dead:Destroy()\n"
        "assert(not pcall(function() signal:Until(dead, callback) end))\n"
        "task.wait()\n"
        "signal:Until(live, callback)\n"
        "task.wait()\n";
    workspace->addChild(script);

    LuauEngine engine;
    engine.setWorkspace(workspace);
    const bool started = engine.execute(*script);
    expect(started && script->Sleeping && script->Coroutine, "invalid arguments produce errors");
    expect(!cube->Touched->hasListeners(), "invalid arguments create no listeners");
    if (!started || !script->Coroutine) return 1;

    const bool resumed = engine.execute(*script);
    expect(resumed && script->Sleeping && script->Coroutine, "live Event accepts the listener");
    expect(cube->Touched->hasListeners(), "valid listener is connected");
    if (!resumed || !script->Coroutine) return 1;
    lua_gc(script->Coroutine, LUA_GCCOLLECT, 0);
    liveGate->fire();
    expect(!cube->Touched->hasListeners(), "Event disconnects even after the returned connection is collected");
    return failures == 0 ? 0 : 1;
}

int runLuauSignalLifetimeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[LuauSignalLifetime] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    auto script = std::make_shared<Script>();
    script->Source = "task.wait()\n";
    workspace->addChild(script);
    LuauEngine engine;
    engine.setWorkspace(workspace);
    const bool started = engine.execute(*script);
    expect(started && script->Coroutine && script->Sleeping, "probe coroutine is suspended");
    if (!started || !script->Coroutine) return 1;

    lua_State* L = lua_mainthread(script->Coroutine);
    const int originalTop = lua_gettop(L);
    for (const char* method : {"Connect", "Once", "Until"}) {
        auto signal = std::make_shared<RCBNScriptSignal>();
        std::weak_ptr<RCBNScriptSignal> weak = signal;
        LuauEngine::pushSignal(L, signal);
        lua_getfield(L, -1, method);
        lua_remove(L, -2);
        signal.reset();
        lua_gc(L, LUA_GCCOLLECT, 0);
        expect(!weak.expired(), "saved signal method retains its signal");
        if (std::string_view(method) != "Until" && !weak.expired()) {
            lua_pushvalue(L, -1);
            lua_pushnil(L);
            lua_pushcfunction(L, [](lua_State*) -> int { return 0; }, "signalProbe");
            const int status = lua_pcall(L, 2, 1, 0);
            expect(status == 0, "saved signal method can connect after collection");
            lua_pop(L, 1);
        }
        lua_pop(L, 1);
        lua_gc(L, LUA_GCCOLLECT, 0);
        expect(weak.expired(), "signal is released after the saved method is collected");
    }

    auto connection = std::make_shared<RCBNScriptConnection>(
        std::weak_ptr<RCBNScriptSignal>{}, -1);
    std::weak_ptr<RCBNScriptConnection> connectionWeak = connection;
    LuauEngine::pushConnection(L, connection);
    lua_getfield(L, -1, "Disconnect");
    lua_remove(L, -2);
    connection.reset();
    lua_gc(L, LUA_GCCOLLECT, 0);
    expect(!connectionWeak.expired(), "saved Disconnect retains its connection");
    const int status = lua_pcall(L, 0, 0, 0);
    expect(status == 0, "saved Disconnect can be called after collection");
    lua_settop(L, originalTop);
    lua_gc(L, LUA_GCCOLLECT, 0);
    expect(connectionWeak.expired(), "connection is released after the method is collected");

    auto cube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto touched = cube->Touched;
    auto touchEnded = cube->TouchEnded;
    cube.reset();
    for (const auto& signal : {touched, touchEnded}) {
        lua_pushcfunction(L, [](lua_State*) -> int { return 0; }, "touchProbe");
        const int ref = lua_ref(L, -1);
        lua_pop(L, 1);
        const int id = signal->connect(L, ref, false);
        expect(id >= 0, "touch signal can connect after the cube is destroyed");
        signal->disconnect(id);
        expect(!signal->hasListeners(), "touch signal can disconnect after cube destruction");
    }
    return failures == 0 ? 0 : 1;
}

int runLuauChildLifetimeRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[LuauChildLifetime] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto workspace = std::make_shared<Workspace>();
    auto model = std::make_shared<Model>();
    auto cube = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    auto folder = std::make_shared<Folder>();
    model->Name = "LifetimeModel";
    cube->Name = "LifetimeCube";
    folder->Name = "LifetimeFolder";
    std::weak_ptr<Model> modelWeak = model;
    std::weak_ptr<Cube> cubeWeak = cube;
    std::weak_ptr<Folder> folderWeak = folder;
    cube->addChild(folder);
    model->addChild(cube);
    workspace->addChild(model);

    auto script = std::make_shared<Script>();
    script->Name = "LuauChildLifetimeProbe";
    script->Source =
        "local model = workspace.LifetimeModel\n"
        "local cube = model.LifetimeCube\n"
        "local cubeAlias = model.LifetimeCube\n"
        "local folder = cube.LifetimeFolder\n"
        "model.Parent = nil\n"
        "model = nil\n"
        "task.wait()\n"
        "assert(cube.Name == 'LifetimeCube')\n"
        "assert(cubeAlias.Name == 'LifetimeCube')\n"
        "assert(folder.Name == 'LifetimeFolder')\n"
        "cube = nil\n"
        "task.wait()\n"
        "assert(cubeAlias.Name == 'LifetimeCube')\n"
        "cubeAlias = nil\n"
        "folder = nil\n"
        "task.wait()\n";
    workspace->addChild(script);

    LuauEngine engine;
    engine.setWorkspace(workspace);
    const bool started = engine.execute(*script);
    expect(started && script->Coroutine != nullptr && script->Sleeping,
           "script reaches the wait after keeping only the child reference");
    if (!started || !script->Coroutine) return 1;

    model.reset();
    cube.reset();
    folder.reset();
    lua_gc(script->Coroutine, LUA_GCCOLLECT, 0);
    expect(modelWeak.expired(), "the unreferenced parent is released after collection");
    expect(!cubeWeak.expired(),
           "the child remains alive after the parent is unparented and collected");
    expect(!folderWeak.expired(),
           "the grandchild remains alive after the parent is collected");

    const bool resumed = engine.execute(*script);
    expect(resumed && script->Sleeping && script->Coroutine,
           "the waiting script reads child and grandchild properties successfully");
    if (!resumed || !script->Coroutine) return 1;
    lua_gc(script->Coroutine, LUA_GCCOLLECT, 0);
    expect(!cubeWeak.expired(), "a second userdata keeps the child alive after the first is collected");
    const bool resumedAgain = engine.execute(*script);
    expect(resumedAgain && script->Sleeping && script->Coroutine, "the second userdata remains usable");
    if (!resumedAgain || !script->Coroutine) return 1;
    lua_gc(script->Coroutine, LUA_GCCOLLECT, 0);
    expect(cubeWeak.expired(), "the child is released after its last Lua reference is cleared");
    expect(folderWeak.expired(), "the grandchild is released after its last Lua reference is cleared");

    auto destroyTarget = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(1, 1, 1));
    destroyTarget->Name = "LifetimeDestroyTarget";
    std::weak_ptr<Cube> destroyWeak = destroyTarget;
    workspace->addChild(destroyTarget);
    auto destroyScript = std::make_shared<Script>();
    destroyScript->Name = "LuauDestroyLifetimeProbe";
    destroyScript->Source =
        "local target = workspace.LifetimeDestroyTarget\n"
        "target:Destroy()\n"
        "task.wait()\n";
    workspace->addChild(destroyScript);
    const bool destroyStarted = engine.execute(*destroyScript);
    expect(destroyStarted && destroyScript->Sleeping && destroyScript->Coroutine,
           "Destroy lifetime probe reaches its wait");
    destroyTarget.reset();
    if (destroyScript->Coroutine) {
        lua_gc(destroyScript->Coroutine, LUA_GCCOLLECT, 0);
    }
    expect(destroyWeak.expired(), "Destroy releases the retained Instance even with userdata alive");

    auto poolScript = std::make_shared<Script>();
    poolScript->Name = "LuauPoolLifetimeProbe";
    poolScript->Source =
        "local first = Instance.pick('Cube')\n"
        "assert(first ~= nil)\n"
        "Instance.throw(first)\n"
        "local second = Instance.pick('Cube')\n"
        "assert(second ~= nil)\n"
        "second.Name = 'LifetimePoolReuse'\n"
        "assert(first.Name == 'LifetimePoolReuse')\n"
        "Instance.throw(second)\n";
    workspace->addChild(poolScript);
    expect(engine.execute(*poolScript),
           "Pool return and immediate reuse remain valid with an old userdata");
    return failures == 0 ? 0 : 1;
}

int runWaitChildRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[WaitChild] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    auto system = std::make_shared<System>();
    auto workspace = std::make_shared<Workspace>();
    workspace->Name = "WaitChildRegressionWorkspace";
    system->addChild(workspace);

    auto script = std::make_shared<Script>();
    script->Name = "WaitChildRegressionScript";
    script->Source =
        "local existing = Instance.new('Folder') "
        "existing.Name = 'WaitChildExisting' "
        "existing.Parent = workspace "
        "local immediate = workspace:WaitChild('WaitChildExisting', 1) "
        "if immediate ~= nil then print('[WaitChild] immediate') end "
        "task.delay(0.1, function() "
        "  local child = Instance.new('Folder') "
        "  child.Name = 'WaitChildTaskLate' "
        "  child.Parent = workspace "
        "end) "
        "task.spawn(function() "
        "  local child = workspace:WaitChild('WaitChildTaskLate', 1) "
        "  if child ~= nil and child.Name == 'WaitChildTaskLate' then print('[WaitChild] task-late') end "
        "  local second = workspace:WaitChild('WaitChildSecondLate', 1) "
        "  if second ~= nil and second.Name == 'WaitChildSecondLate' then print('[WaitChild] repeated') end "
        "end) "
        "task.delay(0.2, function() "
        "  local child = Instance.new('Folder') "
        "  child.Name = 'WaitChildSecondLate' "
        "  child.Parent = workspace "
        "end) "
        "task.delay(0, function() "
        "  local child = workspace:WaitChild('WaitChildDelayLate', 1) "
        "  if child ~= nil and child.Name == 'WaitChildDelayLate' then print('[WaitChild] delay-late') end "
        "end) "
        "task.delay(0.15, function() "
        "  local child = Instance.new('Folder') "
        "  child.Name = 'WaitChildDelayLate' "
        "  child.Parent = workspace "
        "end) "
        "task.spawn(function() "
        "  local missing = workspace:WaitChild('WaitChildNever', 0.1) "
        "  if missing == nil then print('[WaitChild] timeout') end "
        "end) "
        "task.spawn(function() "
        "  task.wait(0.05) "
        "  print('[WaitChild] task-wait') "
        "end) "
        "local signalValue = Instance.new('StringValue') "
        "signalValue.Parent = workspace "
        "signalValue.Changed:Connect(function() "
        "  workspace:WaitChild('WaitChildSignalNever', 1) "
        "end) "
        "signalValue.Value = 'trigger' "
        "print('[WaitChild] outer-continued') "
        "local child = workspace:WaitChild('WaitChildTaskLate', 1) "
        "if child ~= nil and child.Name == 'WaitChildTaskLate' then print('[WaitChild] script-late') end";
    workspace->addChild(script);

    LuauEngine engine;
    engine.setWorkspace(workspace);
    engine.setSystem(system.get());

    std::unordered_set<std::string> markers;
    bool signalFailureReported = false;
    const auto oldLogHook = g_luauLogHook;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[WaitChild]") != std::string::npos) {
            markers.insert(message);
        }
        if (message.find("Signal") != std::string::npos &&
            message.find("WaitChild") != std::string::npos) {
            signalFailureReported = true;
        }
    };

    const bool started = engine.execute(*script);
    expect(started, "WaitChild regression script starts");

    auto hasMarker = [&](std::string_view marker) {
        for (const auto& message : markers) {
            if (message.find(marker) != std::string::npos) return true;
        }
        return false;
    };

    engine.update(0.05f);
    expect(!hasMarker("[WaitChild] timeout"),
           "a task remains suspended before its timeout");
    expect(!hasMarker("[WaitChild] task-late"),
           "a task remains suspended before its child appears");

    for (int frame = 1; frame < 40; ++frame) {
        engine.update(0.05f);
    }
    g_luauLogHook = oldLogHook;

    expect(hasMarker("[WaitChild] immediate"),
           "an existing child is returned immediately");
    expect(hasMarker("[WaitChild] task-late"),
           "task.spawn WaitChild resumes when a child appears");
    expect(hasMarker("[WaitChild] delay-late"),
           "task.delay WaitChild resumes when a child appears");
    expect(hasMarker("[WaitChild] repeated"),
           "a task can wait for a second child after resuming");
    expect(hasMarker("[WaitChild] script-late"),
           "Script WaitChild resumes when a child appears");
    expect(hasMarker("[WaitChild] timeout"),
           "task WaitChild resumes with nil after timeout");
    expect(hasMarker("[WaitChild] task-wait"),
           "task.wait continues after a WaitChild task is active");
    expect(hasMarker("[WaitChild] outer-continued"),
           "the outer script continues after the Signal callback");
    expect(signalFailureReported,
           "Signal WaitChild reports an unsupported yielding callback");

    return failures == 0 ? 0 : 1;
}

int runFindPathTaskRegression() {
    int failures = 0;
    auto expect = [&](bool condition, const char* message) {
        std::cout << "[FindPathTask] "
                  << (condition ? "PASS: " : "FAIL: ") << message << '\n';
        if (!condition) ++failures;
    };

    std::unordered_set<std::string> markers;
    const auto oldLogHook = g_luauLogHook;
    g_luauLogHook = [&](const std::string& message) {
        if (message.find("[FindPathTask]") != std::string::npos) markers.insert(message);
    };
    auto hasMarker = [&](std::string_view marker) {
        for (const auto& message : markers) {
            if (message.find(marker) != std::string::npos) return true;
        }
        return false;
    };

    // cancelBuild=trueでは生成完了前に要求を取り消し、空テーブルで再開することを確認する。
    auto runScene = [&](const std::string& source, bool cancelBuild,
                        std::initializer_list<std::string_view> expectedMarkers) {
        auto system = std::make_shared<System>();
        auto workspace = std::make_shared<Workspace>();
        workspace->Name = "FindPathTaskRegressionWorkspace";
        system->addChild(workspace);
        auto service = std::make_shared<PathfindingService>();
        system->addChild(service);

        auto floor = std::make_shared<Cube>(Vector3(0, 0, 0), Vector3(40, 1, 40));
        floor->Name = "Floor";
        floor->Anchored = true;
        workspace->addChild(floor);

        auto script = std::make_shared<Script>();
        script->Name = "FindPathTaskRegressionScript";
        script->Source = source;
        workspace->addChild(script);

        LuauEngine engine;
        engine.setWorkspace(workspace);
        engine.setSystem(system.get());
        engine.setGlobalInstance("System", system);
        const bool started = engine.execute(*script);
        expect(started, "FindPath regression script starts");
        if (!started) return;
        if (cancelBuild) service->CancelPending();

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(20);
        auto finished = [&] {
            return std::all_of(expectedMarkers.begin(), expectedMarkers.end(), hasMarker);
        };
        while (!finished() && std::chrono::steady_clock::now() < deadline) {
            engine.update(0.01f);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    };

    const std::string prefix =
        "local service = System:FindChild('PathfindingService') "
        "local function find() "
        "  return service:FindPath(workspace, Vector3.new(-10, 1, 0), Vector3.new(10, 1, 0)) "
        "end "
        "local function report(name, path) "
        "  local kind = type(path) "
        "  if kind == 'table' then kind = #path > 0 and 'path' or 'empty' end "
        "  print('[FindPathTask] ' .. name .. '=' .. kind) "
        "end ";
    runScene(prefix +
        "task.spawn(function() "
        "  report('spawn', find()) "
        "  print('[FindPathTask] wait=' .. type(task.wait(0.05))) "
        "end) "
        "report('script', find())",
        false, {"spawn=", "wait=", "script="});
    // 生成済みキャッシュを使わず待機させるため、task.delayは別のサービスで確認する。
    runScene(prefix + "task.delay(0, function() report('delay', find()) end)",
             false, {"delay="});
    expect(hasMarker("spawn=path"), "task.spawn FindPath returns waypoints");
    expect(hasMarker("delay=path"), "task.delay FindPath returns waypoints");
    expect(hasMarker("script=path"), "Script FindPath returns waypoints");
    expect(hasMarker("wait=number"), "task.wait still returns elapsed seconds after FindPath");

    runScene(prefix + "task.spawn(function() report('cancelled', find()) end)",
             true, {"cancelled="});
    expect(hasMarker("cancelled=empty"), "a cancelled task FindPath returns an empty table");

    g_luauLogHook = oldLogHook;
    return failures == 0 ? 0 : 1;
}
