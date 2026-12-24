#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlrenderer3.h>

#include <filesystem>
#include <print>

#include "intellilune/IntelliLune.hpp"

int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        std::print(stderr, "SDL_Init failed: {}\n", SDL_GetError());
        return 1;
    }

    constexpr SDL_WindowFlags window_flags =
        SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    SDL_Window* window = SDL_CreateWindow("IntelliLune Demo", 1280, 720, window_flags);
    if (window == nullptr) {
        std::print(stderr, "SDL_CreateWindow failed: {}\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    SDL_Renderer* renderer = SDL_CreateRenderer(window, nullptr);
    if (renderer == nullptr) {
        std::print(stderr, "SDL_CreateRenderer failed: {}\n", SDL_GetError());
        SDL_DestroyWindow(window);
        SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigWindowsMoveFromTitleBarOnly = true;
    ImGui::StyleColorsDark();
    const float displayScale = SDL_GetWindowDisplayScale(window);
    if (displayScale > 0.0f) {
        ImGuiStyle& style = ImGui::GetStyle();
        style.FontScaleDpi = displayScale;
        style.ScaleAllSizes(displayScale);
    }

    ImFont* codeFont = nullptr;
    const char* monoFonts[] = {
        "C:\\Windows\\Fonts\\CascadiaMono.ttf",
        "C:\\Windows\\Fonts\\consola.ttf",
    };
    for (const char* path : monoFonts) {
        if (std::filesystem::exists(path)) {
            codeFont = io.Fonts->AddFontFromFileTTF(path, 16.0f);
            break;
        }
    }
    if (codeFont != nullptr) {
        ImFontConfig merge;
        merge.MergeMode = true;
        const char* jpFonts[] = {
            "C:\\Windows\\Fonts\\YuGothM.ttc",
            "C:\\Windows\\Fonts\\meiryo.ttc",
            "C:\\Windows\\Fonts\\msgothic.ttc",
        };
        for (const char* path : jpFonts) {
            if (std::filesystem::exists(path)) {
                io.Fonts->AddFontFromFileTTF(
                    path, 16.0f, &merge, io.Fonts->GetGlyphRangesJapanese());
                break;
            }
        }
    }

    ImGui_ImplSDL3_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer3_Init(renderer);

    bool running = true;
    bool show_intellilune = true;

    intellilune::IntelliLune editor(
        "local message: string = \"Hello, IntelliLune!\"\n"
        "local c2Anchored: boolean = workspace.Cube.Cube2.Anchored\n"
        "local found = workspace:FindChild(\"Cube\")\n"
        "print(message, c2Anchored, found)\n"
        "-- long line: 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789 0123456789\n");
    if (codeFont != nullptr) {
        editor.setFont(codeFont);
    }
    editor.setDefinition(
        "@recubin/api-mini",
        "export type Instance = {\n"
        "    Name: string,\n"
        "    FindChild: <T>(Instance, string) -> T?,\n"
        "    WaitChild: <T>(Instance, string, number?) -> T?,\n"
        "}\n"
        "export type Cube = Instance & {\n"
        "    Anchored: boolean,\n"
        "}\n"
        "export type Camera = Instance & {\n"
        "    FieldOfView: number,\n"
        "}\n"
        "export type Workspace = Instance & {\n"
        "    PhysicsEnabled: boolean,\n"
        "}\n");
    editor.setSceneTree(intellilune::SceneNode{
        .name = "workspace",
        .typeName = "Workspace",
        .children = {
            intellilune::SceneNode{
                .name = "Cube",
                .typeName = "Cube",
                .children = {
                    intellilune::SceneNode{.name = "Cube2", .typeName = "Cube", .children = {}},
                },
            },
            intellilune::SceneNode{.name = "Floor", .typeName = "Cube", .children = {}},
            intellilune::SceneNode{.name = "Camera", .typeName = "Camera", .children = {}},
        },
    });

    while (running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            ImGui_ImplSDL3_ProcessEvent(&event);
            if (event.type == SDL_EVENT_QUIT) {
                running = false;
            }
            if (event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                event.window.windowID == SDL_GetWindowID(window)) {
                running = false;
            }
        }

        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0) {
            SDL_Delay(10);
            continue;
        }

        ImGui_ImplSDLRenderer3_NewFrame();
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();

        const float currentScale = SDL_GetWindowDisplayScale(window);
        if (currentScale > 0.0f) {
            ImGui::GetStyle().FontScaleDpi = currentScale;
        }

        if (show_intellilune) {
            ImGui::SetNextWindowSize(ImVec2(900.0f, 600.0f), ImGuiCond_FirstUseEver);
            if (ImGui::Begin("IntelliLune", &show_intellilune)) {
                ImGui::Text(
                    "IntelliLune v%.*s",
                    static_cast<int>(intellilune::version().size()),
                    intellilune::version().data());
                ImGui::Spacing();
                editor.render("##MainEditor");
            }
            ImGui::End();
        }

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 30, 32, 38, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer3_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    ImGui_ImplSDLRenderer3_Shutdown();
    ImGui_ImplSDL3_Shutdown();
    ImGui::DestroyContext();

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
