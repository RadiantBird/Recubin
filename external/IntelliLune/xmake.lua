set_project("IntelliLune")
set_version("0.1.0")

set_languages("cxx23")
add_rules("mode.debug", "mode.release")
add_rules("plugin.compile_commands.autoupdate", {outputdir = "."})

option("demo")
    set_default(true)
    set_showmenu(true)
    set_description("Build the SDL3 + SDL_Renderer3 demo application")
option_end()

add_requires("luau", "nlohmann_json", "toml++")

if has_config("demo") then
    add_requires("libsdl3")
    add_requires("imgui", {configs = {sdl3 = true, sdl3_renderer = true}})
else
    add_requires("imgui")
end

target("intellilune")
    set_kind("static")
    add_includedirs("include", {public = true})
    add_files(
        "src/IntelliLune.cpp",
        "src/FileManager.cpp",
        "src/TextField.cpp",
        "src/LanguageService.cpp",
        "src/Highlighter.cpp",
        "src/Completion.cpp",
        "src/Diagnostics.cpp",
        "src/EditorConfig.cpp"
    )
    add_packages("luau", "imgui", "nlohmann_json", "toml++", {public = true})

if has_config("demo") then
    target("intellilune_demo")
        set_kind("binary")
        add_deps("intellilune")
        add_files("src/main.cpp")
        add_packages("libsdl3")
end

target("intellilune_smoke")
    set_kind("binary")
    set_default(false)
    add_deps("intellilune")
    add_files("tests/smoke_test.cpp")
    add_tests("default")

option("recubin_root")
    set_showmenu(true)
    set_description("Recubin checkout for the Instance analysis integration test")
    set_type("string")
option_end()

if get_config("recubin_root") then
    add_requires("yaml-cpp")
    target("intellilune_instance_analysis")
        set_kind("binary")
        set_default(false)
        add_deps("intellilune")
        add_packages("yaml-cpp")
        add_files("tests/instance_analysis_test.cpp")
        set_rundir(path.absolute(get_config("recubin_root")))
        add_tests("default", {rundir = path.absolute(get_config("recubin_root"))})
end
