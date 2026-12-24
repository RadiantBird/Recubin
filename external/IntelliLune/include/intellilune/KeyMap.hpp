#pragma once

#if __has_include("include/imgui/imgui.h")
#include "include/imgui/imgui.h"
#else
#include <imgui.h>
#endif

#include <array>
#include <optional>

namespace intellilune {

struct KeyCharMapping {
    ImGuiKey key;
    char normal;
    char shifted;
};

/// Reference mapping from ImGuiKey to ASCII characters (US layout).
inline constexpr std::array<KeyCharMapping, 48> kKeyCharTable = {{
    {ImGuiKey_A, 'a', 'A'},
    {ImGuiKey_B, 'b', 'B'},
    {ImGuiKey_C, 'c', 'C'},
    {ImGuiKey_D, 'd', 'D'},
    {ImGuiKey_E, 'e', 'E'},
    {ImGuiKey_F, 'f', 'F'},
    {ImGuiKey_G, 'g', 'G'},
    {ImGuiKey_H, 'h', 'H'},
    {ImGuiKey_I, 'i', 'I'},
    {ImGuiKey_J, 'j', 'J'},
    {ImGuiKey_K, 'k', 'K'},
    {ImGuiKey_L, 'l', 'L'},
    {ImGuiKey_M, 'm', 'M'},
    {ImGuiKey_N, 'n', 'N'},
    {ImGuiKey_O, 'o', 'O'},
    {ImGuiKey_P, 'p', 'P'},
    {ImGuiKey_Q, 'q', 'Q'},
    {ImGuiKey_R, 'r', 'R'},
    {ImGuiKey_S, 's', 'S'},
    {ImGuiKey_T, 't', 'T'},
    {ImGuiKey_U, 'u', 'U'},
    {ImGuiKey_V, 'v', 'V'},
    {ImGuiKey_W, 'w', 'W'},
    {ImGuiKey_X, 'x', 'X'},
    {ImGuiKey_Y, 'y', 'Y'},
    {ImGuiKey_Z, 'z', 'Z'},

    {ImGuiKey_0, '0', ')'},
    {ImGuiKey_1, '1', '!'},
    {ImGuiKey_2, '2', '@'},
    {ImGuiKey_3, '3', '#'},
    {ImGuiKey_4, '4', '$'},
    {ImGuiKey_5, '5', '%'},
    {ImGuiKey_6, '6', '^'},
    {ImGuiKey_7, '7', '&'},
    {ImGuiKey_8, '8', '*'},
    {ImGuiKey_9, '9', '('},

    {ImGuiKey_Space, ' ', ' '},
    {ImGuiKey_Minus, '-', '_'},
    {ImGuiKey_Equal, '=', '+'},
    {ImGuiKey_LeftBracket, '[', '{'},
    {ImGuiKey_RightBracket, ']', '}'},
    {ImGuiKey_Backslash, '\\', '|'},
    {ImGuiKey_Semicolon, ';', ':'},
    {ImGuiKey_Apostrophe, '\'', '"'},
    {ImGuiKey_Comma, ',', '<'},
    {ImGuiKey_Period, '.', '>'},
    {ImGuiKey_Slash, '/', '?'},
    {ImGuiKey_GraveAccent, '`', '~'},
}};

/// Looks up the character corresponding to an ImGuiKey in kKeyCharTable.
[[nodiscard]] constexpr std::optional<char> keyToChar(ImGuiKey key, bool shift) noexcept {
    for (const auto& entry : kKeyCharTable) {
        if (entry.key == key) {
            return shift ? entry.shifted : entry.normal;
        }
    }
    return std::nullopt;
}

} // namespace intellilune
