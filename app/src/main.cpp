#include "Studio/Studio.hpp"

#include <Util/RuntimeLaunchArgs.hpp>
#include <iostream>

int main(int argc, char* argv[])
{
    const auto runtime = parseRuntimeLaunchArgs(argc, argv);
    if (!runtime.valid) {
        std::cerr << runtime.error << '\n';
        return 1;
    }
    const auto launch = StudioMain::prepareLaunch(argc, argv);
    if (const auto* exitCode = std::get_if<int>(&launch)) {
        return *exitCode;
    }
    return StudioMain::runStudio(std::get<StudioMain::LaunchOptions>(launch));
}
