#include <Editor/RecubinLuauDefinitions.hpp>

#include <Core/LuauEngine.hpp>
#include <Core/PropertyRegistry.hpp>
#include <Util/Logger.hpp>

#include <algorithm>
#include <cctype>
#include <functional>
#include <sstream>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace {

bool isLuauIdentifier(std::string_view name) {
    if (name.empty()) return false;
    const unsigned char first = static_cast<unsigned char>(name.front());
    if (!(std::isalpha(first) || first == '_')) return false;
    for (const char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (!(std::isalnum(c) || c == '_')) return false;
    }
    return true;
}

const char* luauTypeForProp(PropType type) {
    switch (type) {
    case PropType::Float:
    case PropType::Int:
    case PropType::Enum:
        return "number";
    case PropType::Bool:
        return "boolean";
    case PropType::String:
        return "string";
    case PropType::Vec3:
        return "Vector3";
    case PropType::Vec2:
        return "Vector2";
    case PropType::Color4:
        return "Color4";
    case PropType::CFrame:
        return "CFrame";
    case PropType::Quaternion:
        return "Quaternion";
    }
    return "any";
}

void appendMathAndGlobals(std::ostringstream& out) {
    out << R"(
declare class Vector2
    X: number
    Y: number
    x: number
    y: number
    function set(self, x: number, y: number): Vector2
end
declare Vector2: {
    new: (x: number?, y: number?) -> Vector2
}

declare class Vector3
    x: number
    y: number
    z: number
    function length(self): number
    function normalize(self): Vector3
    function set(self, x: number, y: number, z: number): Vector3
end
declare Vector3: {
    new: (x: number?, y: number?, z: number?) -> Vector3,
    zero: Vector3
}

declare class Color4
    r: number
    g: number
    b: number
    a: number
end
declare Color4: {
    new: (r: number?, g: number?, b: number?, a: number?) -> Color4,
    fromRGBA: (r: number, g: number, b: number, a: number?) -> Color4
}

declare class Quaternion
    w: number
    x: number
    y: number
    z: number
    function toEuler(self): Vector3
end
declare Quaternion: {
    new: (w: number?, x: number?, y: number?, z: number?) -> Quaternion,
    fromEuler: (x: number, y: number, z: number) -> Quaternion,
    fromAxisAngle: (axis: Vector3, angle: number) -> Quaternion,
    Slerp: (a: Quaternion, b: Quaternion, t: number) -> Quaternion,
    LookRotation: (forward: Vector3, up: Vector3?) -> Quaternion
}

declare class CFrame
    Position: Vector3
    Rotation: Quaternion
    LookVector: Vector3
    function inverse(self): CFrame
end
declare CFrame: {
    new: (...any) -> CFrame,
    fromAxisAngle: (axis: Vector3, angle: number) -> CFrame,
    lookAt: (eye: Vector3, target: Vector3, up: Vector3?) -> CFrame,
    Angles: (xDeg: number, yDeg: number, zDeg: number) -> CFrame
}

declare class Instance
    Name: string
    Parent: Instance?
    function FindChild(self, name: string): Instance?
    function GetChildren(self): {Instance}
    function WaitChild(self, name: string): Instance?
    function IsA(self, className: string): boolean
    function Destroy(self): ()
    function Clone(self): Instance
end
declare Instance: {
    new: (className: string) -> Instance,
    pick: (...any) -> any,
    throw: (...any) -> any
}

declare Enum: {
    CursorType: any
}

declare task: {
    wait: (seconds: number?) -> number,
    spawn: (callback: (...any) -> ()) -> (),
    delay: (seconds: number, callback: (...any) -> ()) -> ()
}

declare IO: {
    ReadText: (path: string) -> string,
    ReadBytes: (path: string) -> any,
    WriteText: (path: string, content: string) -> boolean,
    WriteBytes: (path: string, content: any) -> boolean,
    AppendText: (path: string, content: string) -> boolean,
    AppendBytes: (path: string, content: any) -> boolean,
    Exists: (path: string) -> boolean,
    IsFile: (path: string) -> boolean,
    IsDirectory: (path: string) -> boolean,
    List: (path: string) -> {string},
    CreateDirectory: (path: string) -> boolean,
    Copy: (from: string, to: string) -> boolean,
    Move: (from: string, to: string) -> boolean,
    Remove: (path: string) -> boolean,
    RemoveTree: (path: string) -> boolean
}

declare IPC: {
    Connect: (...any) -> any,
    Send: (...any) -> any,
    Receive: (...any) -> any,
    Close: (...any) -> any
}

declare wait: (seconds: number?) -> number
declare add: (...any) -> any
declare print: (...any) -> ()
declare require: (target: any) -> any
)";
}

void appendInstanceGlobals(std::ostringstream& out, bool declareWorkspaceGlobal) {
    out << "declare script: Script\n";
    out << "declare System: System\n";
    out << "declare system: System\n";
    out << "declare User: User\n";
    if (declareWorkspaceGlobal) {
        out << "declare workspace: Workspace\n";
    }
}

std::string parentClassName(std::string_view className) {
    if (className == "Instance") return {};
    if (className == "LocalScript" || className == "ModuleScript") return "Script";
    const std::string_view registeredBase = PropertyRegistry::baseClassName(className);
    if (!registeredBase.empty()) return std::string(registeredBase);
    return "Instance";
}

void collectInheritedMemberNames(std::string_view className,
                                 std::unordered_set<std::string>& names) {
    std::string parent = parentClassName(className);
    while (!parent.empty()) {
        for (const PropertyDesc* desc : PropertyRegistry::collectSchema(parent)) {
            if (desc) names.insert(std::string(desc->name));
        }
        for (const std::string_view memberName : LuauEngine::dispatchMemberNames(parent)) {
            names.insert(std::string(memberName));
        }
        if (parent == "Instance") break;
        parent = parentClassName(parent);
    }
}

void appendClassDefinition(std::ostringstream& out, std::string_view className) {
    if (!isLuauIdentifier(className) || className == "Instance") return;

    const std::string parent = parentClassName(className);
    out << "declare class " << className;
    if (!parent.empty() && isLuauIdentifier(parent)) {
        out << " extends " << parent;
    }
    out << "\n";

    std::unordered_set<std::string> emitted;
    for (const PropertyDesc& desc : PropertyRegistry::schemaFor(className)) {
        if (desc.noLuaRead) continue;
        if (!isLuauIdentifier(desc.name)) continue;
        const std::string name(desc.name);
        if (!emitted.insert(name).second) continue;
        if (desc.kind == PropKind::Signal) {
            out << "    " << name << ": any\n";
            continue;
        }
        if (!desc.get) continue;
        out << "    " << name << ": " << luauTypeForProp(desc.type) << "\n";
    }

    std::unordered_set<std::string> inherited;
    collectInheritedMemberNames(className, inherited);
    for (const PropertyDesc* desc : PropertyRegistry::collectSchema(className)) {
        if (desc) inherited.insert(std::string(desc->name));
    }

    for (const std::string_view memberName : LuauEngine::dispatchMemberNames(className)) {
        if (!isLuauIdentifier(memberName)) continue;
        const std::string name(memberName);
        if (inherited.contains(name)) continue;
        if (!emitted.insert(name).second) continue;
        out << "    function " << name << "(self, ...: any): any\n";
    }

    out << "end\n\n";
}

} // namespace

std::string buildRecubinLuauDefinitions(bool declareWorkspaceGlobal) {
    std::ostringstream out;
    appendMathAndGlobals(out);

    std::vector<std::string> classNames;
    std::unordered_set<std::string> seen;
    auto addClass = [&](std::string_view className) {
        if (className.empty() || className == "Instance") return;
        if (!seen.insert(std::string(className)).second) return;
        classNames.emplace_back(className);
    };

    for (const std::string_view className : PropertyRegistry::registeredClassNames()) {
        addClass(className);
    }
    addClass("LocalScript");
    addClass("ModuleScript");

    const std::vector<std::string_view> dispatchClasses = LuauEngine::dispatchClassNames();
    if (dispatchClasses.empty()) {
        static bool loggedEmptyDispatch = false;
        if (!loggedEmptyDispatch) {
            RCBN_ERROR("RecubinLuauDefinitions: LuauEngine DispatchTable is empty; "
                       "method completion will be incomplete");
            loggedEmptyDispatch = true;
        }
    }
    for (const std::string_view className : dispatchClasses) {
        addClass(className);
    }

    std::sort(classNames.begin(), classNames.end());
    // Emit parents before children so `extends` names already exist.
    std::vector<std::string> ordered;
    std::unordered_set<std::string> placed;
    std::function<void(const std::string&)> place = [&](const std::string& className) {
        if (!placed.insert(className).second) return;
        const std::string parent = parentClassName(className);
        if (!parent.empty() && parent != "Instance" && seen.contains(parent)) {
            place(parent);
        }
        ordered.push_back(className);
    };
    for (const std::string& className : classNames) {
        place(className);
    }

    for (const std::string& className : ordered) {
        appendClassDefinition(out, className);
    }

    appendInstanceGlobals(out, declareWorkspaceGlobal);
    return out.str();
}
