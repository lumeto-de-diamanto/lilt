#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <vector>
inline constexpr int binding_digital_threshold = 16384; // Halfway in 0..32767.

// The first sixteen indices match the Libretro joypad bits. Stick inputs are
// positive directional strengths, not another set of digital buttons.
inline constexpr std::array<const char*, 24> binding_ids{
    "south", "west", "select", "start", "up", "down", "left", "right",
    "east", "north", "l", "r", "l2", "r2", "l_thumb", "r_thumb",
    "l_up", "l_down", "l_left", "l_right", "r_up", "r_down", "r_left", "r_right"};
inline constexpr std::array<const char*, 24> binding_labels{
    "South", "West", "Select", "Start", "D-Pad Up", "D-Pad Down", "D-Pad Left", "D-Pad Right",
    "East", "North", "L", "R", "L2", "R2", "L-Thumb", "R-Thumb",
    "L-Stick Up", "L-Stick Down", "L-Stick Left", "L-Stick Right",
    "R-Stick Up", "R-Stick Down", "R-Stick Left", "R-Stick Right"};
inline constexpr std::array<unsigned, 24> binding_order{
    9, 0, 8, 1, 4, 5, 6, 7, 2, 3, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23};
inline int binding_index(const std::string& id) {
    auto it = std::find(binding_ids.begin(), binding_ids.end(), id);
    return it == binding_ids.end() ? -1 : int(it - binding_ids.begin());
}
struct BindingKey { std::string id, label; };
inline const std::vector<BindingKey>& binding_keys() {
    static const auto keys = [] {
        std::vector<BindingKey> result;
        for (char c = 'a'; c <= 'z'; ++c) result.push_back({std::string(1, c), std::string(1, char(c - 'a' + 'A'))});
        for (char c = '0'; c <= '9'; ++c) result.push_back({std::string(1, c), std::string(1, c)});
        for (unsigned n = 1; n <= 12; ++n) result.push_back({"f" + std::to_string(n), "F" + std::to_string(n)});
        for (unsigned n = 0; n <= 9; ++n) result.push_back({"kp" + std::to_string(n), "Keypad " + std::to_string(n)});
        const BindingKey special[]{
            {"enter", "Enter"}, {"kp_enter", "Keypad Enter"}, {"escape", "Escape"}, {"space", "Space"},
            {"backspace", "Backspace"}, {"tab", "Tab"}, {"up", "Up"}, {"down", "Down"},
            {"left", "Left"}, {"right", "Right"}, {"lshift", "Left Shift"}, {"rshift", "Right Shift"},
            {"lctrl", "Left Ctrl"}, {"rctrl", "Right Ctrl"}, {"lalt", "Left Alt"}, {"ralt", "Right Alt"},
            {"home", "Home (keyboard)"}, {"end", "End"}, {"insert", "Insert"}, {"delete", "Delete"},
            {"pageup", "Page Up"}, {"pagedown", "Page Down"}, {"minus", "Minus"}, {"equals", "Equals"},
            {"comma", "Comma"}, {"period", "Period"}, {"slash", "Slash"}, {"backslash", "Backslash"},
            {"semicolon", "Semicolon"}, {"quote", "Apostrophe"}, {"leftbracket", "Left bracket"},
            {"rightbracket", "Right bracket"}, {"backquote", "Backtick"}, {"capslock", "Caps Lock"},
            {"numlock", "Num Lock"}, {"scrolllock", "Scroll Lock"}, {"pause", "Pause"},
            {"print", "Print Screen"}, {"lsuper", "Left Super"}, {"rsuper", "Right Super"},
            {"menu", "Menu"}, {"kp_period", "Keypad decimal"}, {"kp_divide", "Keypad divide"},
            {"kp_multiply", "Keypad multiply"}, {"kp_minus", "Keypad minus"}, {"kp_plus", "Keypad plus"},
            {"kp_equals", "Keypad equals"}};
        result.insert(result.end(), std::begin(special), std::end(special));
        return result;
    }();
    return keys;
}
inline bool valid_binding_key(const std::string& key, bool pc98) {
    if (key == "none") return true;
    if (key == "f10" || key == "f11" || (!pc98 && key == "escape")) return false;
    return std::any_of(binding_keys().begin(), binding_keys().end(), [&](const auto& k) { return k.id == key; });
}
inline bool pc98_binding_core(const std::string& core) { return core.find("np2kai") != std::string::npos; }
inline std::string default_keyboard_binding(unsigned input) {
    static constexpr const char* defaults[]{
        "z", "a", "rshift", "enter", "up", "down", "left", "right", "x", "s", "q", "w"};
    return input < std::size(defaults) ? defaults[input] : "none";
}
inline std::string default_core_binding(const std::string& core, unsigned input) {
    if (!pc98_binding_core(core)) return binding_ids.at(input);
    static constexpr std::array<const char*, 24> keys{
        "z", "lshift", "escape", "enter", "kp8", "kp2", "kp4", "kp6",
        "x", "space", "lctrl", "f1", "f12", "none", "none", "none",
        "kp8", "kp2", "kp4", "kp6", "none", "none", "none", "none"};
    return keys.at(input);
}
