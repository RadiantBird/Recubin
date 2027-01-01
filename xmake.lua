set_project("Recubin")
set_version("0.1.0")
set_languages("cxx23")
add_rules("mode.debug", "mode.release")
if is_plat("windows") then
    set_runtimes("MD")
    add_cxflags("/utf-8", {tools = "cl"})
    add_cxxflags("/permissive-", {tools = "cl"})
end

option("enable-crash-test")
    set_default(false)
    set_showmenu(true)
option_end()

option("depdir")
    set_default("lib")
    set_showmenu(true)
option_end()
-- Dependencies are prepared by `xmake lua setup.lua`.  xmake itself must not
-- download or build third-party code.
local function dependency_root()
    local configured = get_config("depdir")
    if configured and configured ~= "" then
        return path.absolute(configured)
    end
    return path.absolute("lib")
end

local depdir = dependency_root()
local external_dir = path.absolute("external")
local generated_dir = path.join(os.projectdir(), "build", "generated")

local build_mode = is_mode("debug") and "Debug" or "Release"
local function prepared_dependency_dir()
    if is_plat("windows") and is_arch("x64") then
        return path.join(depdir, "windows", "x64", "msvc", build_mode)
    end
    return path.join(depdir, build_mode)
end

local prepared_dir = prepared_dependency_dir()
local gpu_dir = path.join(depdir, "gpu", "windows", "x64")
local sdl_include_dir = path.join(gpu_dir, "include")
local sdl_lib = path.join(gpu_dir, "SDL3.lib")
local dxc_executable = path.join(gpu_dir, "dxc", "dxc.exe")
local glslang_dir = path.join(gpu_dir, "glslang")

local function verify_gpu_dependencies(artifacts, readfile, sha256)
    local manifest = path.join(gpu_dir, "manifest.txt")
    local metadata = os.isfile(manifest) and readfile(manifest)
    for _, artifact in ipairs(artifacts) do
        local file = path.join(gpu_dir, artifact)
        if not metadata or not os.isfile(file) or
            not metadata:find("\n" .. artifact .. "=" .. sha256(file) .. "\n", 1, true) then
            return nil, "GPU dependency missing or changed: " .. file .. ". Run `xmake lua tools/setup-gpu.lua`."
        end
    end
    return manifest
end

local required_artifacts = {
    "box3d.lib", "Recast.lib", "Detour.lib",
    "Luau.Ast.lib", "Luau.Bytecode.lib", "Luau.Compiler.lib", "Luau.VM.lib",
    "Luau.Common.lib", "Luau.Analysis.lib", "Luau.Config.lib",
    "yaml-cpp.lib", "luar_compiler.dll"
}
rule("recubin.prepare")
    before_build(function (target)
        if not target:is_plat("windows") or not target:is_arch("x64") then
            raise("This dependency setup currently supports Windows x64 only.")
        end
        local manifest = path.join(prepared_dir, "manifest.txt")
        local setup_command = "Run `xmake lua setup.lua " .. build_mode .. "` first."
        local metadata = os.isfile(manifest) and io.readfile(manifest)
        local setup_hash = hash.sha256(path.join(os.projectdir(), "setup.lua"))
        if not metadata or not metadata:startswith("recubin-setup-v4\nready=true\n") or
           not metadata:find("\nconfiguration=" .. build_mode .. "\n", 1, true) or
           not metadata:find("\nsetup_sha256=" .. setup_hash .. "\n", 1, true) then
            return raise("Dependency cache is incomplete or does not match the build configuration: " .. manifest .. ". " .. setup_command)
        end
        local msvc = target:toolchain("msvc")
        local find_tool = import("lib.detect.find_tool")
        local tool = msvc and find_tool("cl", {program = target:tool("cxx"), envs = msvc:runenvs()})
        if not tool or not metadata:find("\ncompiler_sha256=" .. hash.sha256(tool.program) .. "\n", 1, true) then
            raise("Dependency cache was built with a different MSVC compiler. " .. setup_command)
        end
        for _, artifact in ipairs(required_artifacts) do
            local file = path.join(prepared_dir, artifact)
            if not os.isfile(file) or not metadata:find("\n" .. artifact .. "=" .. hash.sha256(file) .. "\n", 1, true) then
                raise("Dependency artifact is missing or differs from the cache manifest: " .. file .. ". " .. setup_command)
            end
        end
    end)
rule_end()

local all_sources = {}
for _, source in ipairs(os.files("app/src/**/*.cpp")) do
    table.insert(all_sources, source)
end
for _, source in ipairs(os.files("app/src/**/*.c")) do
    table.insert(all_sources, source)
end

local per_target = {
    [path.normalize("app/src/ProcessInfiniteFixture.cpp")] = true,
    [path.normalize("app/src/ProcessWatchdogProbe.cpp")] = true,
    [path.normalize("app/src/ProcessRuntimeProbe.cpp")] = true,
    [path.normalize("app/src/main.cpp")] = true,
    [path.normalize("app/src/Studio/StudioLaunch.cpp")] = true,
    [path.normalize("app/src/Studio/StudioApplication.cpp")] = true,
    [path.normalize("app/src/game_main.cpp")] = true,
    [path.normalize("app/src/test_main.cpp")] = true,
    [path.normalize("app/src/watcher.cpp")] = true,
    [path.normalize("app/src/Core/User.cpp")] = true,
    [path.normalize("app/src/Core/RecubinRuntime.cpp")] = true,
}
local core_sources = {}
for _, source in ipairs(all_sources) do
    local relative = path.normalize(path.relative(path.absolute(source), os.projectdir()))
    local vendor = relative:gsub("\\", "/")
    if not per_target[relative] and
       not relative:find("PhysXPhysicsBackend.cpp", 1, true) and
       vendor ~= "app/src/Core/SDLInputBackend.cpp" and
       vendor ~= "app/src/Core/SdlGpuWindow.cpp" and
       vendor ~= "app/src/Core/SdlAppIcon.cpp" and
       vendor ~= "app/src/Core/SdlBasicRenderer.cpp" and
       vendor ~= "app/src/Core/SdlPostEffects.cpp" and
       vendor ~= "app/src/Core/SdlPostEffectDxil.cpp" and
       vendor ~= "app/src/Core/SdlPostEffectMsl.cpp" and
       vendor ~= "app/src/Core/SdlScenePreview.cpp" and
       vendor ~= "app/src/Core/SdlImGuiBackend.cpp" and
       vendor ~= "app/src/Core/SdlGameGuiResources.cpp" and
       vendor ~= "app/src/Core/SdlSurfaceGuiRenderer.cpp" and
       vendor ~= "app/src/Core/SdlImagePreviewCache.cpp" and
       vendor ~= "app/src/Core/SdlStudioViewportRenderer.cpp" and
       vendor ~= "app/src/Core/PostEffectSpirv.cpp" and
       not vendor:startswith("app/src/imgui/") and
       not vendor:startswith("app/src/Network/Vendor/enet/") and
       vendor ~= "app/src/ThirdParty/pugixml.cpp" and
       vendor ~= "app/src/ThirdParty/xatlas.cpp" then
        table.insert(core_sources, source)
    end
end

local vendor_sources = {
    "external/imgui/imgui.cpp",
    "external/imgui/imgui_demo.cpp",
    "external/imgui/imgui_draw.cpp",
    "external/imgui/imgui_tables.cpp",
    "external/imgui/imgui_widgets.cpp",
    "external/enet/*.c",
    "external/pugixml/src/pugixml.cpp",
    "external/xatlas/source/xatlas/xatlas.cpp",
    "external/IntelliLune/src/IntelliLune.cpp",
    "external/IntelliLune/src/FileManager.cpp",
    "external/IntelliLune/src/TextField.cpp",
    "external/IntelliLune/src/LanguageService.cpp",
    "external/IntelliLune/src/Highlighter.cpp",
    "external/IntelliLune/src/Completion.cpp",
    "external/IntelliLune/src/Diagnostics.cpp",
    "external/IntelliLune/src/EditorConfig.cpp",
}

local include_dirs = {
    "external/modded/ImGui",
    "external/imgui",
    "external/imgui/backends",
    "external/enet/include",
    "external/pugixml/src",
    "external/xatlas/source/xatlas",
    "external/cgltf",
    "external/dr_libs",
    "external/miniaudio",
    "external/nanosvg/src",
    "external/stb",
    "external/yaml-cpp/include",
    "external/luau/Ast/include",
    "external/luau/Common/include",
    "external/luau/Analysis/include",
    "external/luau/Config/include",
    "external/luau/Compiler/include",
    "external/IntelliLune/include",
    external_dir,
    "app",
    "app/include",
    "app/include/imgui",
    "app/src",
    "external/box3d/include",
    "external/recastnavigation/Recast/Include",
    "external/recastnavigation/Detour/Include",
    "external/signalsmith-stretch/include",
    "external/signalsmith-linear/include",
    generated_dir,
}
local function configure_compilation(editor_disabled)
    add_includedirs(include_dirs, {public = false})
    add_defines("YAML_CPP_STATIC_DEFINE", "YAML_CPP_STATIC_LIBRARIES", "NOMINMAX")
    if is_plat("windows") then
        add_defines("RECUBIN_NO_LUAU_PRAGMA")
    end
    if editor_disabled then
        add_defines("EDITOR_DISABLED")
    end
end

local function configure_binary(editor_disabled)
    configure_compilation(editor_disabled)
    set_rundir(os.projectdir())
    add_deps("RecubinCore")
    add_linkdirs(prepared_dir)
    add_links("Luau.Ast", "Luau.Bytecode", "Luau.Compiler",
              "Luau.VM", "Luau.Common", "Luau.Analysis", "Luau.Config",
              "yaml-cpp", "Recast", "Detour", "box3d")
    if is_plat("windows") then
        add_syslinks("user32", "gdi32", "shell32", "ole32", "ws2_32", "winmm")
    elseif is_plat("macosx") then
        add_frameworks("Cocoa", "UniformTypeIdentifiers", "IOKit", "CoreFoundation", "CoreVideo")
    end
    on_load(function(target)
        local linkdeps = {}
        for _, artifact in ipairs(required_artifacts) do
            if path.extension(artifact) == ".lib" then
                table.insert(linkdeps, path.join(prepared_dir, artifact))
            end
        end
        target:data_set("linkdepfiles", linkdeps)
    end)
    after_build(function(target)
        local target_dir = target:targetdir()
        os.mkdir(path.join(target_dir, "dlls"))
        os.cp(path.join(prepared_dir, "luar_compiler.dll"), path.join(target_dir, "dlls", "luar_compiler.dll"))
    end)
end

rule("recubin.sdl-gpu-shaders")
    before_build(function(target)
        if not target:is_plat("windows") or not target:is_arch("x64") then
            raise("The SDL GPU shader build currently supports Windows x64.")
        end
        local manifest, error = verify_gpu_dependencies({"include/SDL3/SDL.h", "SDL3.lib", "SDL3.dll",
            "dxc/dxc.exe", "dxc/dxcompiler.dll", "dxc/dxil.dll"}, io.readfile, hash.sha256)
        if not manifest then
            raise(error)
        end
        local generator = path.join(os.projectdir(), "tools", "generate_sdl_gpu_shaders.lua")
        local output_dir = target:values("recubin.gpu_shader_output_dir") or generated_dir
        local depend = import("core.project.depend")
        local converter = path.join(generated_dir, "tools", "SdlSpirvToMsl.exe")
        local function generate(relative_source, prefix, stage)
            local source = path.join(os.projectdir(), relative_source)
            local output = path.join(output_dir, prefix .. "_shaders.hpp")
            depend.on_changed(function()
                os.vrunv(os.programfile(), {"lua", generator, dxc_executable, source, output, prefix,
                                           stage or "both", converter})
            end, {files = {generator, manifest, source, converter}, dependfile = output .. ".d",
                  changed = not os.isfile(output)})
        end
        generate(target:values("recubin.gpu_shader_source"), target:values("recubin.gpu_shader_prefix"), "both")
        if target:values("recubin.gpu_post_effects") then
            local glslang_manifest, glslang_error = verify_gpu_dependencies({
                "glslang/include/glslang/Include/glslang_c_interface.h",
                "glslang/lib/glslang.lib", "glslang/lib/glslang-default-resource-limits.lib",
                "glslang/bin/glslang.dll", "glslang/bin/glslang-default-resource-limits.dll"}, io.readfile, hash.sha256)
            if not glslang_manifest then
                raise(glslang_error)
            end
            generate("shaders/sdl_gpu/post_effect.hlsl", "post_effect_gpu")
            generate("shaders/sdl_gpu/shadow.hlsl", "shadow_gpu", "fragment")
            generate("shaders/sdl_gpu/selection_mask.hlsl", "selection_mask_gpu", "fragment")
            generate("shaders/sdl_gpu/highlight_fill.hlsl", "highlight_fill_gpu", "fragment")
            generate("shaders/sdl_gpu/selection_outline.hlsl", "selection_outline_gpu", "fragment")
            generate("shaders/sdl_gpu/terrain_guide.hlsl", "terrain_guide_gpu")
            generate("shaders/sdl_gpu/celestial.hlsl", "celestial_gpu")
            generate("shaders/sdl_gpu/cloud.hlsl", "cloud_gpu")
            generate("shaders/sdl_gpu/env_prefilter.hlsl", "env_prefilter_gpu")
        generate("shaders/sdl_gpu/surface_mark.hlsl", "surface_mark_gpu")
        generate("shaders/sdl_gpu/surface_mark_depth.hlsl", "surface_mark_depth_gpu", "fragment")
            generate("shaders/sdl_gpu/particle.hlsl", "particle_gpu")
        end
    end)
    after_build(function(target)
        os.cp(path.join(gpu_dir, "SDL3.dll"), path.join(target:targetdir(), "SDL3.dll"))
        if target:values("recubin.gpu_post_effects") then
            for _, library in ipairs({"glslang.dll", "glslang-default-resource-limits.dll"}) do
                os.cp(path.join(glslang_dir, "bin", library), path.join(target:targetdir(), library))
            end
            for _, library in ipairs({"dxcompiler.dll", "dxil.dll"}) do
                os.cp(path.join(gpu_dir, "dxc", library), path.join(target:targetdir(), library))
            end
        end
    end)
rule_end()

target("RecubinGpuSmoke")
    set_kind("binary")
    set_default(false)
    set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/gpu-smoke")
    add_files("tools/gpu_smoke.cpp", "app/src/Util/PngWriter.cpp",
              "app/src/Core/SDLInputBackend.cpp", "app/src/Core/SdlGpuWindow.cpp")
    add_includedirs("app", "app/include", generated_dir, sdl_include_dir)
    add_links(sdl_lib)
    set_values("recubin.gpu_shader_source", "tools/gpu_smoke.hlsl")
    set_values("recubin.gpu_shader_prefix", "gpu_smoke")
    add_rules("recubin.sdl-gpu-shaders")
    add_deps("SdlSpirvToMsl")
target_end()

target("RecubinPostEffectSpirvCheck")
    set_kind("binary")
    set_default(false)
    set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/gpu-smoke")
    add_files("tools/PostEffectSpirvCheck.cpp", "app/src/Core/PostEffectGlsl.cpp",
              "app/src/Core/PostEffectSpirv.cpp", "app/src/Core/SdlGpuWindow.cpp")
    add_includedirs("app/include", sdl_include_dir, path.join(glslang_dir, "include"))
    add_links(sdl_lib, path.join(glslang_dir, "lib", "glslang.lib"),
              path.join(glslang_dir, "lib", "glslang-default-resource-limits.lib"))
    add_defines("GLSLANG_IS_SHARED_LIBRARY")
    add_undefines("NDEBUG")
    before_build(function(target)
        if not target:is_plat("windows") or not target:is_arch("x64") then
            raise("The PostEffect SPIR-V check currently supports Windows x64.")
        end
        local manifest, error = verify_gpu_dependencies({"include/SDL3/SDL.h", "SDL3.lib", "SDL3.dll",
            "glslang/include/glslang/Include/glslang_c_interface.h",
            "glslang/lib/glslang.lib", "glslang/lib/glslang-default-resource-limits.lib",
            "glslang/bin/glslang.dll", "glslang/bin/glslang-default-resource-limits.dll"}, io.readfile, hash.sha256)
        if not manifest then
            raise(error)
        end
    end)
    after_build(function(target)
        os.cp(path.join(gpu_dir, "SDL3.dll"), target:targetdir())
        os.cp(path.join(glslang_dir, "bin", "glslang.dll"), target:targetdir())
        os.cp(path.join(glslang_dir, "bin", "glslang-default-resource-limits.dll"), target:targetdir())
    end)
target_end()

target("RecubinPostEffectGlslCheck")
    set_kind("binary")
    set_default(false)
    add_files("tools/PostEffectGlslCheck.cpp", "app/src/Core/PostEffectGlsl.cpp")
    add_includedirs("app/include")
    add_undefines("NDEBUG")
target_end()

rule("recubin.studio_runtime_assets")
    after_buildcmd(function(target, batchcmds)
        local project_dir = os.projectdir()
        local target_dir = target:targetdir()

        local shader_sources = os.files(path.join(project_dir, "shaders", "*.glsl"))
        if #shader_sources == 0 then
            raise("No runtime GLSL shaders found in " .. path.join(project_dir, "shaders"))
        end
        local shader_dir = path.join(target_dir, "shaders")
        batchcmds:mkdir(shader_dir)
        batchcmds:cp(path.join(project_dir, "shaders", "*.glsl"), shader_dir)

        local fonts_dir = path.join(project_dir, "assets", "fonts")
        local font_sources = os.files(path.join(fonts_dir, "**"))
        if #font_sources == 0 then
            raise("Studio font assets are missing from " .. fonts_dir)
        end
        local fonts_target_dir = path.join(target_dir, "assets", "fonts")
        batchcmds:mkdir(fonts_target_dir)
        batchcmds:cp(path.join(fonts_dir, "**"), fonts_target_dir, {rootdir = fonts_dir})

        local logo_source = path.join(project_dir, "assets", "image", "rcbnstudio.png")
        if not os.isfile(logo_source) then
            raise("Studio logo asset is missing: " .. logo_source)
        end
        local image_dir = path.join(target_dir, "assets", "image")
        batchcmds:mkdir(image_dir)
        batchcmds:cp(logo_source, path.join(image_dir, "rcbnstudio.png"))

        local localization_source = path.join(project_dir, "assets", "editor", "localization.yaml")
        if not os.isfile(localization_source) then
            raise("Studio localization file is missing: " .. localization_source)
        end
        local editor_asset_dir = path.join(target_dir, "assets", "editor")
        batchcmds:mkdir(editor_asset_dir)
        batchcmds:cp(localization_source, path.join(editor_asset_dir, "localization.yaml"))

        -- Process compilation runs from the Studio output directory, so keep
        -- its public SDK headers beside the executable instead of relying on
        -- the source tree as the current working directory.
        local sdk_source_dir = path.join(project_dir, "app", "include")
        local sdk_include_dir = path.join(target_dir, "sdk", "include")
        local sdk_headers = {
            {"recubin.h", "recubin.h"},
            {"recubin_process.h", "recubin_process.h"},
            {"recubin_process_api.h", "recubin_process_api.h"},
            {"Math/Vector3.hpp", "Math/Vector3.hpp"},
            {"Math/CFrame.hpp", "Math/CFrame.hpp"},
            {"Math/Quaternion.hpp", "Math/Quaternion.hpp"},
            {"Math/Matrix4.hpp", "Math/Matrix4.hpp"},
            {"Util/Color4.hpp", "Util/Color4.hpp"},
            {"Util/Logger.hpp", "Util/Logger.hpp"},
        }
        for _, header in ipairs(sdk_headers) do
            local source = path.join(sdk_source_dir, header[1])
            if not os.isfile(source) then
                raise("Process SDK header is missing: " .. source)
            end
        end
        batchcmds:mkdir(sdk_include_dir)
        batchcmds:mkdir(path.join(sdk_include_dir, "Math"))
        batchcmds:mkdir(path.join(sdk_include_dir, "Util"))
        for _, header in ipairs(sdk_headers) do
            batchcmds:cp(path.join(sdk_source_dir, header[1]),
                         path.join(sdk_include_dir, header[2]))
        end

        batchcmds:mkdir(path.join(target_dir, "assets", "scenes"))

        local luah_source = path.join(project_dir, "RCBN.luah")
        if not os.isfile(luah_source) then
            raise("Studio Luau definition file is missing: " .. luah_source)
        end
        batchcmds:cp(luah_source, path.join(target_dir, "RCBN.luah"))

        local layout_source = path.join(project_dir, "imgui.ini")
        if not os.isfile(layout_source) then
            raise("Studio layout file is missing: " .. layout_source)
        end
        batchcmds:cp(layout_source, path.join(target_dir, "imgui.ini"))
    end)
rule_end()

target("RecubinCore")
    set_kind("object")
    set_policy("build.fence", true)
    add_rules("recubin.prepare")
    add_files(core_sources)
    add_files(vendor_sources)
    add_files("app/src/Core/TimeStretchNode.cpp", {cxxflags = "/O2"})
    configure_compilation(false)
target_end()

local spirv_cross_dir = "external/spirv-cross"
target("RecubinSpirvCross")
    set_kind("static")
    set_default(false)
    set_languages("cxx17")
    add_files(path.join(spirv_cross_dir, "spirv_cfg.cpp"),
              path.join(spirv_cross_dir, "spirv_cross.cpp"),
              path.join(spirv_cross_dir, "spirv_cross_parsed_ir.cpp"),
              path.join(spirv_cross_dir, "spirv_glsl.cpp"),
              path.join(spirv_cross_dir, "spirv_hlsl.cpp"),
              path.join(spirv_cross_dir, "spirv_msl.cpp"),
              path.join(spirv_cross_dir, "spirv_parser.cpp"),
              path.join(spirv_cross_dir, "spirv_cross_util.cpp"))
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/EHsc")
    end
target_end()

target("SdlSpirvToMsl")
    set_kind("binary")
    set_default(false)
    set_targetdir(path.join(generated_dir, "tools"))
    set_languages("cxx17")
    add_files("tools/SdlSpirvToMsl.cpp")
    add_deps("RecubinSpirvCross")
    add_includedirs(spirv_cross_dir)
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/EHsc")
    end
target_end()

local function configure_sdl_gpu(target_name)
    local shader_output_dir = path.join(generated_dir, target_name)
    add_files("app/src/Core/SdlGpuWindow.cpp", "app/src/Core/SdlAppIcon.cpp", "app/src/Core/SdlBasicRenderer.cpp",
              "app/src/Core/SdlScenePreview.cpp", "app/src/Core/SDLInputBackend.cpp",
              "app/src/Core/SdlPostEffects.cpp", "app/src/Core/SdlPostEffectDxil.cpp",
              "app/src/Core/SdlPostEffectMsl.cpp",
              "app/src/Core/PostEffectSpirv.cpp", "app/src/Core/SdlImGuiBackend.cpp",
              "app/src/Core/SdlGameGuiResources.cpp", "app/src/Core/SdlSurfaceGuiRenderer.cpp",
              "external/imgui/backends/imgui_impl_sdl3.cpp",
              "external/imgui/backends/imgui_impl_sdlgpu3.cpp")
    add_deps("RecubinSpirvCross")
    add_deps("SdlSpirvToMsl")
    add_includedirs(sdl_include_dir, shader_output_dir, path.join(glslang_dir, "include"), spirv_cross_dir)
    add_links(sdl_lib, path.join(glslang_dir, "lib", "glslang.lib"),
              path.join(glslang_dir, "lib", "glslang-default-resource-limits.lib"))
    add_defines("GLSLANG_IS_SHARED_LIBRARY")
    set_values("recubin.gpu_post_effects", true)
    set_values("recubin.gpu_shader_source", "shaders/sdl_gpu/basic.hlsl")
    set_values("recubin.gpu_shader_prefix", "basic_gpu")
    set_values("recubin.gpu_shader_output_dir", shader_output_dir)
    add_rules("recubin.sdl-gpu-shaders")
end

target("Recubin")
    if has_config("enable-crash-test") then
        add_defines("RCBN_ENABLE_CRASH_TEST")
        set_targetdir("$(builddir)/$(plat)/$(arch)/$(mode)/crash-test")
        after_link(function(target)
            os.cp(target:dep("Watcher"):targetfile(), target:targetdir())
        end)
    end
    set_kind("binary")
    add_files("app/src/main.cpp", "app/src/Studio/StudioLaunch.cpp", "app/src/Studio/StudioApplication.cpp",
              "app/src/Core/User.cpp")
    if is_plat("windows") then
        configure_sdl_gpu("studio")
        add_files("app/src/Core/SdlStudioViewportRenderer.cpp",
                  "app/src/Core/SdlImagePreviewCache.cpp")
    end
    configure_binary(false)
    set_rundir("$(builddir)/$(plat)/$(arch)/$(mode)")
    add_rules("recubin.studio_runtime_assets")
    if is_plat("windows") then
        add_deps("Watcher", "launcher", {inherit = false})
    end
target_end()

target("RecubinEngine")
    set_kind("binary")
    add_files("app/src/game_main.cpp", "app/src/Core/User.cpp")
    if is_plat("windows") then
        configure_sdl_gpu("engine")
    end
    configure_binary(true)
target_end()

target("RecubinTest")
    set_kind("binary")
    add_files("app/src/test_main.cpp", "app/src/Core/User.cpp")
    configure_binary(true)
target_end()

target("RecubinProcessWatchdogProbe")
    set_kind("binary")
    add_files("app/src/ProcessWatchdogProbe.cpp", "app/src/Core/ProcessWatchdog.cpp")
    add_includedirs("app/include", "app")
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/utf-8", {tools = "cl"})
    end
target_end()

target("RecubinProcessWaitFixture")
    set_kind("shared")
    add_includedirs("app/include", "app")
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/utf-8", {tools = "cl"})
    end
    add_files("scripts/ProcessWaitFixture.cpp")
target_end()

target("RecubinProcessShowcase")
    set_kind("shared")
    set_languages("c++23")
    add_includedirs("app/include")
    add_files("scripts/ProcessShowcase.cpp")
    add_includedirs("app/include", "app")
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/utf-8", {tools = "cl"})
    end
target_end()

target("RecubinProcessInfiniteFixture")
    set_kind("shared")
    add_files("app/src/ProcessInfiniteFixture.cpp")
    add_includedirs("app/include", "app")
    if is_plat("windows") then
        set_runtimes("MD")
        add_cxxflags("/utf-8", {tools = "cl"})
    end
target_end()

target("RecubinProcessRuntimeProbe")
    set_kind("binary")
    add_files("app/src/ProcessRuntimeProbe.cpp", "app/src/Core/User.cpp")
    configure_binary(true)
target_end()

target("RecubinRuntime")
    set_kind("static")
    add_files("app/src/Core/User.cpp", "app/src/Core/RecubinRuntime.cpp")
    if is_plat("windows") then
        configure_sdl_gpu("runtime")
    end
    configure_binary(true)
target_end()

if is_plat("windows") then
    target("launcher")
        set_kind("binary")
        add_files("app/launcher/main.cpp")
        add_syslinks("shell32", "ole32", "user32", "uuid")
        add_ldflags("/SUBSYSTEM:WINDOWS")
    target_end()

    target("Watcher")
        set_kind("binary")
        add_files("app/src/watcher.cpp")
        add_includedirs("app/include")
        add_defines("WINVER=0x0600", "_WIN32_WINNT=0x0600")
        add_syslinks("comctl32", "user32")
end

target("RecubinRuntimeCheck")
    set_kind("binary")
    set_default(false)
    add_files("tools/RecubinRuntimeCheck.cpp")
    add_deps("RecubinRuntime")
    configure_binary(true)
target_end()
