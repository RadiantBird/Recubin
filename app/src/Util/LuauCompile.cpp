#include <Util/LuauCompile.hpp>
#include "include/luau/luacode.h"

#include <algorithm>

namespace LuauCompile {

const std::vector<std::string>& instanceGlobals() {
    // SceneRuntime/LuauEngineがsetGlobalInstanceやlua_setglobalで公開するInstance。
    static const std::vector<std::string> names = {
        "workspace", "script", "System", "system", "User", "ChatService"};
    return names;
}

} // namespace LuauCompile

namespace {

const std::vector<std::string>& importUnsafeGlobals() {
    // Vector3.zero はアクセスごとに独立した mutable userdata を返す。
    static const std::vector<std::string> names = {"Vector3"};
    return names;
}

void appendUniqueNames(std::vector<std::string>& names, const std::vector<std::string>& extra) {
    for (const std::string& name : extra) {
        if (std::find(names.begin(), names.end(), name) == names.end()) {
            names.push_back(name);
        }
    }
}

} // namespace

namespace LuauCompile {

char* compile(const std::string& source, size_t& bytecodeSize,
              const std::vector<std::string>& extraMutableGlobals) {
    std::vector<std::string> names = instanceGlobals();
    appendUniqueNames(names, importUnsafeGlobals());
    appendUniqueNames(names, extraMutableGlobals);

    std::vector<const char*> pointers;
    pointers.reserve(names.size() + 1);
    for (const std::string& name : names) {
        pointers.push_back(name.c_str());
    }
    pointers.push_back(nullptr);

    static const char* disabledBuiltins[] = {"assert", "tostring", nullptr};

    lua_CompileOptions options = {};
    options.optimizationLevel = 2;
    options.debugLevel = 1;         // luacode.hの既定値
    options.mutableGlobals = pointers.data();
    options.disabledBuiltins = disabledBuiltins;
    return luau_compile(source.c_str(), source.size(), &options, &bytecodeSize);
}

} // namespace LuauCompile
