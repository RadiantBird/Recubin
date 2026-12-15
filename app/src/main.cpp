#include "Studio/Studio.hpp"

#include <Util/RuntimeLaunchArgs.hpp>
#include <iostream>

#ifdef RECUBIN_SDL_GPU_STUDIO
#include <Core/SdlScenePreview.hpp>
#include <Util/IPlatform.hpp>
#include <Util/Platform.hpp>
#endif

int main(int argc, char* argv[])
{
    const auto runtime = parseRuntimeLaunchArgs(argc, argv);
    if (!runtime.valid) {
        std::cerr << runtime.error << '\n';
        return 1;
    }
#ifndef RECUBIN_SDL_GPU_STUDIO
    if (runtime.gpuDriver) {
        std::cerr << "--gpu-driver requires a Windows SDL GPU Studio build\n";
        return 1;
    }
#endif
    const auto launch = StudioMain::prepareLaunch(argc, argv);
    if (const auto* exitCode = std::get_if<int>(&launch)) {
        return *exitCode;
    }
    return StudioMain::runStudio(std::get<StudioMain::LaunchOptions>(launch));
}
