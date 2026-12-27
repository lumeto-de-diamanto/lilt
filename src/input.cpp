#include "runtime.hpp"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace {
// Libretro motor strengths persist until replaced. Renew a finite SDL lease
// during gameplay, rather than leaving motors running indefinitely after a stall.
constexpr Uint32 rumble_lease_ms = 5000;

constexpr std::array<SDL_GamepadButton, 16> mapping{{
    SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_BACK,
    SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
    SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT,
    SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_NORTH,
    SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,
    SDL_GAMEPAD_BUTTON_INVALID, SDL_GAMEPAD_BUTTON_INVALID,
    SDL_GAMEPAD_BUTTON_LEFT_STICK, SDL_GAMEPAD_BUTTON_RIGHT_STICK
}};

SDL_Scancode scancode(unsigned key) {
    if (key >= RETROK_a && key <= RETROK_z) return SDL_Scancode(SDL_SCANCODE_A + key - RETROK_a);
    if (key >= RETROK_1 && key <= RETROK_9) return SDL_Scancode(SDL_SCANCODE_1 + key - RETROK_1);
    if (key >= RETROK_F1 && key <= RETROK_F12) return SDL_Scancode(SDL_SCANCODE_F1 + key - RETROK_F1);
    if (key >= RETROK_KP1 && key <= RETROK_KP9) return SDL_Scancode(SDL_SCANCODE_KP_1 + key - RETROK_KP1);
    switch (key) {
        case RETROK_0: return SDL_SCANCODE_0;
        case RETROK_KP0: return SDL_SCANCODE_KP_0;
        case RETROK_RETURN: return SDL_SCANCODE_RETURN;
        case RETROK_KP_ENTER: return SDL_SCANCODE_KP_ENTER;
        case RETROK_ESCAPE: return SDL_SCANCODE_ESCAPE;
        case RETROK_SPACE: return SDL_SCANCODE_SPACE;
        case RETROK_BACKSPACE: return SDL_SCANCODE_BACKSPACE;
        case RETROK_TAB: return SDL_SCANCODE_TAB;
        case RETROK_UP: return SDL_SCANCODE_UP;
        case RETROK_DOWN: return SDL_SCANCODE_DOWN;
        case RETROK_LEFT: return SDL_SCANCODE_LEFT;
        case RETROK_RIGHT: return SDL_SCANCODE_RIGHT;
        case RETROK_LSHIFT: return SDL_SCANCODE_LSHIFT;
        case RETROK_RSHIFT: return SDL_SCANCODE_RSHIFT;
        case RETROK_LCTRL: return SDL_SCANCODE_LCTRL;
        case RETROK_RCTRL: return SDL_SCANCODE_RCTRL;
        case RETROK_LALT: return SDL_SCANCODE_LALT;
        case RETROK_RALT: return SDL_SCANCODE_RALT;
        case RETROK_HOME: return SDL_SCANCODE_HOME;
        case RETROK_END: return SDL_SCANCODE_END;
        case RETROK_INSERT: return SDL_SCANCODE_INSERT;
        case RETROK_DELETE: return SDL_SCANCODE_DELETE;
        case RETROK_PAGEUP: return SDL_SCANCODE_PAGEUP;
        case RETROK_PAGEDOWN: return SDL_SCANCODE_PAGEDOWN;
        case RETROK_MINUS: return SDL_SCANCODE_MINUS;
        case RETROK_EQUALS: return SDL_SCANCODE_EQUALS;
        case RETROK_COMMA: return SDL_SCANCODE_COMMA;
        case RETROK_PERIOD: return SDL_SCANCODE_PERIOD;
        case RETROK_SLASH: return SDL_SCANCODE_SLASH;
        case RETROK_BACKSLASH: return SDL_SCANCODE_BACKSLASH;
        case RETROK_SEMICOLON: return SDL_SCANCODE_SEMICOLON;
        case RETROK_QUOTE: return SDL_SCANCODE_APOSTROPHE;
        case RETROK_LEFTBRACKET: return SDL_SCANCODE_LEFTBRACKET;
        case RETROK_RIGHTBRACKET: return SDL_SCANCODE_RIGHTBRACKET;
        case RETROK_BACKQUOTE: return SDL_SCANCODE_GRAVE;
        case RETROK_CAPSLOCK: return SDL_SCANCODE_CAPSLOCK;
        case RETROK_NUMLOCK: return SDL_SCANCODE_NUMLOCKCLEAR;
        case RETROK_SCROLLOCK: return SDL_SCANCODE_SCROLLLOCK;
        case RETROK_PAUSE: return SDL_SCANCODE_PAUSE;
        case RETROK_PRINT: return SDL_SCANCODE_PRINTSCREEN;
        case RETROK_LSUPER: return SDL_SCANCODE_LGUI;
        case RETROK_RSUPER: return SDL_SCANCODE_RGUI;
        case RETROK_MENU: return SDL_SCANCODE_APPLICATION;
        case RETROK_KP_PERIOD: return SDL_SCANCODE_KP_PERIOD;
        case RETROK_KP_DIVIDE: return SDL_SCANCODE_KP_DIVIDE;
        case RETROK_KP_MULTIPLY: return SDL_SCANCODE_KP_MULTIPLY;
        case RETROK_KP_MINUS: return SDL_SCANCODE_KP_MINUS;
        case RETROK_KP_PLUS: return SDL_SCANCODE_KP_PLUS;
        case RETROK_KP_EQUALS: return SDL_SCANCODE_KP_EQUALS;
        default: return SDL_SCANCODE_UNKNOWN;
    }
}
}

unsigned Input::key_code(const std::string& key) {
    if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z') return RETROK_a + key[0] - 'a';
    if (key.size() == 1 && key[0] >= '0' && key[0] <= '9') return RETROK_0 + key[0] - '0';
    for (unsigned n = 1; n <= 12; ++n) if (key == "f" + std::to_string(n)) return RETROK_F1 + n - 1;
    for (unsigned n = 0; n <= 9; ++n) if (key == "kp" + std::to_string(n)) return RETROK_KP0 + n;
    static const std::pair<const char*, unsigned> special[]{
        {"enter", RETROK_RETURN}, {"kp_enter", RETROK_KP_ENTER}, {"escape", RETROK_ESCAPE},
        {"space", RETROK_SPACE}, {"backspace", RETROK_BACKSPACE}, {"tab", RETROK_TAB},
        {"up", RETROK_UP}, {"down", RETROK_DOWN}, {"left", RETROK_LEFT}, {"right", RETROK_RIGHT},
        {"lshift", RETROK_LSHIFT}, {"rshift", RETROK_RSHIFT}, {"lctrl", RETROK_LCTRL}, {"rctrl", RETROK_RCTRL},
        {"lalt", RETROK_LALT}, {"ralt", RETROK_RALT}, {"home", RETROK_HOME}, {"end", RETROK_END},
        {"insert", RETROK_INSERT}, {"delete", RETROK_DELETE}, {"pageup", RETROK_PAGEUP}, {"pagedown", RETROK_PAGEDOWN},
        {"minus", RETROK_MINUS}, {"equals", RETROK_EQUALS}, {"comma", RETROK_COMMA}, {"period", RETROK_PERIOD},
        {"slash", RETROK_SLASH}, {"backslash", RETROK_BACKSLASH}, {"semicolon", RETROK_SEMICOLON},
        {"quote", RETROK_QUOTE}, {"leftbracket", RETROK_LEFTBRACKET}, {"rightbracket", RETROK_RIGHTBRACKET},
        {"backquote", RETROK_BACKQUOTE}, {"capslock", RETROK_CAPSLOCK}, {"numlock", RETROK_NUMLOCK},
        {"scrolllock", RETROK_SCROLLOCK}, {"pause", RETROK_PAUSE}, {"print", RETROK_PRINT},
        {"lsuper", RETROK_LSUPER}, {"rsuper", RETROK_RSUPER}, {"menu", RETROK_MENU},
        {"kp_period", RETROK_KP_PERIOD}, {"kp_divide", RETROK_KP_DIVIDE}, {"kp_multiply", RETROK_KP_MULTIPLY},
        {"kp_minus", RETROK_KP_MINUS}, {"kp_plus", RETROK_KP_PLUS}, {"kp_equals", RETROK_KP_EQUALS}};
    for (auto [id, code] : special) if (key == id) return code;
    return RETROK_UNKNOWN;
}

Input::Input() {
    int count = 0;
    auto ids = SDL_GetGamepads(&count);
    for (int i = 0; i < count; ++i) added(ids[i]);
    SDL_free(ids);
}

Input::~Input() {
    stop_motion();
    stop_rumble();
    for (auto pad : pads) if (pad) SDL_CloseGamepad(pad);
}

void Input::added(SDL_JoystickID id) {
    for (auto pad : pads) if (pad && SDL_GetGamepadID(pad) == id) return;
    auto pad = SDL_OpenGamepad(id);
    if (!pad) return;
    const char* serial = SDL_GetGamepadSerial(pad);
    std::string identity = serial && *serial ? serial : "";
    size_t slot = pads.size();
    // Reclaim a disconnected controller's slot without renumbering other players.
    if (!identity.empty())
        for (size_t i = 0; i < pads.size(); ++i)
            if (!pads[i] && identities[i] == identity) { slot = i; break; }
    if (slot == pads.size())
        for (size_t i = 0; i < pads.size(); ++i) if (!pads[i]) { slot = i; break; }
    if (slot == pads.size()) { SDL_CloseGamepad(pad); return; }
    pads[slot] = pad; identities[slot] = identity;
    leds();
    const char* path = SDL_GetGamepadPath(pad);
    std::cerr << "Player " << slot + 1 << ": " << SDL_GetGamepadName(pad)
              << " [" << (path ? path : "unknown device path") << "]\n";
}

void Input::removed(SDL_JoystickID id) {
    for (size_t i = 0; i < pads.size(); ++i) {
        if (pads[i] && SDL_GetGamepadID(pads[i]) == id) {
            if (pads[i] == motion_pad) stop_motion();
            if (rumble_strength[i][0] || rumble_strength[i][1]) SDL_RumbleGamepad(pads[i], 0, 0, 0);
            rumble_strength[i] = {};
            SDL_CloseGamepad(pads[i]); pads[i] = nullptr; buttons[i] = 0; axes[i] = {}; button_strengths[i] = {};
            if (i == 0) pointer = {};
        }
    }
}

const Input::PlayerColor& Input::player_color(unsigned player) {
    // SDL 3.2.10 DualSense lightbar defaults, with a distinct eighth-player color.
    // These are the actual LED bytes; the menu scales them only for display.
    static constexpr std::array<PlayerColor, 8> colors{{
        {"Blue", 0, 0, 64}, {"Red", 64, 0, 0}, {"Green", 0, 64, 0},
        {"Pink", 32, 0, 32}, {"Orange", 32, 16, 0}, {"Teal", 0, 16, 16},
        {"White", 32, 32, 32}, {"Yellow", 32, 32, 0},
    }};
    return colors[player % colors.size()];
}

void Input::leds() {
    for (size_t i = 0; i < pads.size(); ++i) {
        if (!pads[i]) continue;
        SDL_SetGamepadPlayerIndex(pads[i], int(i));
        // Player-index lights and RGB lightbars are separate features. Explicit
        // RGB output also activates the HIDAPI enhanced-report path where needed.
        auto properties = SDL_GetGamepadProperties(pads[i]);
        if (SDL_GetBooleanProperty(properties, SDL_PROP_GAMEPAD_CAP_RGB_LED_BOOLEAN, false)) {
            const auto& color = player_color(unsigned(i));
            if (!SDL_SetGamepadLED(pads[i], color.r, color.g, color.b))
                std::cerr << "Player " << i + 1 << " lightbar: " << SDL_GetError() << '\n';
            else
                std::cerr << "Player " << i + 1 << " lightbar: requested " << color.name << '\n';
        } else {
            auto type = SDL_GetGamepadType(pads[i]);
            if (type == SDL_GAMEPAD_TYPE_PS4 || type == SDL_GAMEPAD_TYPE_PS5)
                std::cerr << "Player " << i + 1 << ": controller driver does not expose RGB LED control."
                          << " Check hidraw access and SDL's libudev backend; input may still work through evdev.\n";
        }
    }
}

void Input::swap_players(unsigned a, unsigned b) {
    if (a >= pads.size() || b >= pads.size() || a == b) return;
    if (a == 0 || b == 0) stop_motion();
    std::swap(pads[a], pads[b]); std::swap(identities[a], identities[b]);
    std::swap(rumble_strength[a], rumble_strength[b]); leds();
}

void Input::snapshot() {
    pointer_blocked = resume_block;
    SDL_GetRelativeMouseState(&mouse_x, &mouse_y);
    mouse_buttons = SDL_GetMouseState(&absolute_x, &absolute_y);
    for (size_t p = 0; p < pads.size(); ++p) {
        buttons[p] = 0; axes[p] = {};
        if (!pads[p]) continue;
        const auto& motors = rumble_strength[p];
        if (rumble_enabled && (motors[0] || motors[1]))
            SDL_RumbleGamepad(pads[p], motors[0], motors[1], rumble_lease_ms);
        for (size_t b = 0; b < mapping.size(); ++b)
            if (mapping[b] != SDL_GAMEPAD_BUTTON_INVALID && SDL_GetGamepadButton(pads[p], mapping[b]))
                buttons[p] |= uint16_t(1u << b);
        for (size_t a = 0; a < axes[p].size(); ++a) axes[p][a] = SDL_GetGamepadAxis(pads[p], SDL_GamepadAxis(a));
        if (axes[p][SDL_GAMEPAD_AXIS_LEFT_TRIGGER] >= binding_digital_threshold) buttons[p] |= 1u << RETRO_DEVICE_ID_JOYPAD_L2;
        if (axes[p][SDL_GAMEPAD_AXIS_RIGHT_TRIGGER] >= binding_digital_threshold) buttons[p] |= 1u << RETRO_DEVICE_ID_JOYPAD_R2;
    }
    auto physical = SDL_GetKeyboardState(nullptr);
    keys.fill(false);
    for (unsigned k = 0; k < keys.size(); ++k) {
        auto code = scancode(k);
        if (code != SDL_SCANCODE_UNKNOWN) keys[k] = physical[code];
    }
    if (resume_block) {
        bool active = std::any_of(buttons.begin(), buttons.end(), [](auto b) { return b != 0; }) ||
            std::any_of(keys.begin(), keys.end(), [](auto k) { return k; }) ||
            mouse_buttons != 0;
        for (const auto& pad_axes : axes)
            for (unsigned a = 0; a < 4; ++a) active |= std::abs(int(pad_axes[a])) >= binding_digital_threshold;
        if (!active) resume_block = false;
        buttons.fill(0); keys.fill(false);
        for (auto& pad_axes : axes) pad_axes.fill(0);
    }
    apply_bindings();
    snapshot_motion();
}

void Input::set_motion_enabled(bool enabled) {
    motion_enabled = enabled;
    if (!enabled) stop_motion();
}

void Input::stop_motion() {
    if (motion_pad) {
        if (motion_accel_enabled) SDL_SetGamepadSensorEnabled(motion_pad, SDL_SENSOR_ACCEL, false);
        SDL_SetGamepadSensorEnabled(motion_pad, SDL_SENSOR_GYRO, false);
    }
    motion_pad = nullptr;
    motion_accel_enabled = false;
    motion_space.reset();
    if (motion_active) pointer = {};
    motion_active = motion_touch = motion_pending = false;
    motion_touch_block = true;
    motion = {};
    motion_gyro = {};
    motion_accel = {};
    motion_rates = {};
    motion_stick = {};
    motion_time = 0;
}

void Input::snapshot_motion() {
    auto* wanted = motion_enabled && ds_touch.enabled && !pointer_blocked ? pads[0] : nullptr;
    if (motion_pad && motion_pad != wanted) stop_motion();
    if (!wanted || !SDL_GamepadHasSensor(wanted, SDL_SENSOR_GYRO)) return;
    if (!motion_pad) {
        if (!SDL_SetGamepadSensorEnabled(wanted, SDL_SENSOR_GYRO, true)) return;
        motion_pad = wanted;
        motion_accel_enabled = SDL_GamepadHasSensor(wanted, SDL_SENSOR_ACCEL) &&
            SDL_SetGamepadSensorEnabled(wanted, SDL_SENSOR_ACCEL, true);
    }
    // melonDS DS's existing Touch Joystick action, after keyboard/core remapping.
    // Route it through POINTER once; forwarding it as well would let Auto mode
    // touch the core's separate joystick cursor outside our safe touch regions.
    bool touch = buttons[0] & (1u << RETRO_DEVICE_ID_JOYPAD_R3);
    if (!touch) motion_touch_block = false;
    motion_touch = touch && !motion_touch_block;
    buttons[0] &= ~(1u << RETRO_DEVICE_ID_JOYPAD_R3);
    button_strengths[0][RETRO_DEVICE_ID_JOYPAD_R3] = 0;
    // Touch Joystick Horizontal/Vertical are mapped right-stick destinations,
    // not necessarily the physical R-stick. Keep Auto mode on a single cursor.
    motion_stick = {axes[0][2] / 32767.f, axes[0][3] / 32767.f};
    axes[0][2] = axes[0][3] = 0;
    if (!SDL_GetGamepadSensorData(wanted, SDL_SENSOR_GYRO, motion_gyro.data(), 3)) motion_gyro = {};
    if (!motion_accel_enabled || !SDL_GetGamepadSensorData(wanted, SDL_SENSOR_ACCEL, motion_accel.data(), 3))
        motion_accel = {};
    uint64_t now = SDL_GetTicksNS();
    motion_seconds = motion_time ? double(now - motion_time) / 1e9 : 0;
    motion_time = now;
    // SDL retains old readings while sensors are disabled. Give the event pump
    // a frame to refresh them before seeding gravity after activation.
    motion_rates = motion_seconds > 0 ? motion_space.process(motion_gyro, motion_accel, motion_seconds) :
                                      std::array<float, 2>{};
    motion_pending = true;
}

void Input::apply_bindings() {
    std::array<std::array<int, 24>, 8> sources{};
    auto positive = [](int value) { return std::clamp(value, 0, 32767); };
    for (unsigned p = 0; p < pads.size(); ++p) {
        for (unsigned b = 0; b < 16; ++b) sources[p][b] = buttons[p] & (1u << b) ? 32767 : 0;
        sources[p][12] = positive(axes[p][4]); sources[p][13] = positive(axes[p][5]);
        for (unsigned stick = 0; stick < 2; ++stick) {
            unsigned base = 16 + stick * 4;
            sources[p][base] = positive(-int(axes[p][stick * 2 + 1]));
            sources[p][base + 1] = positive(axes[p][stick * 2 + 1]);
            sources[p][base + 2] = positive(-int(axes[p][stick * 2]));
            sources[p][base + 3] = positive(axes[p][stick * 2]);
        }
    }
    // Keyboard joins P1 before core mapping, but is never translated through
    // this layer for PC-98. Its direct keyboard state remains independent.
    if (!pc98) for (unsigned b = 0; b < binding_ids.size(); ++b) {
        auto key = binding_settings ? binding_settings->keyboard_binding(b) : default_keyboard_binding(b);
        unsigned code = key_code(key);
        if (code && keys[code]) sources[0][b] = 32767;
    }
    std::array<std::string, 24> destinations;
    auto core_id = binding_core.empty() && pc98 ? "np2kai_libretro.so" : binding_core;
    for (unsigned b = 0; b < destinations.size(); ++b)
        destinations[b] = binding_settings ? binding_settings->core_binding(core_id, b) : default_core_binding(core_id, b);
    buttons.fill(0); for (auto& a : axes) a.fill(0);
    for (unsigned p = 0; p < pads.size(); ++p) {
        std::array<int, 24> mapped{};
        for (unsigned b = 0; b < destinations.size(); ++b) {
            if (!sources[p][b]) continue;
            if (pc98) {
                if (sources[p][b] >= binding_digital_threshold)
                    if (auto code = key_code(destinations[b])) keys[code] = true;
            } else if (int target = binding_index(destinations[b]); target >= 0)
                mapped[target] = std::max(mapped[target], sources[p][b]);
        }
        button_strengths[p].fill(0);
        if (pc98) continue;
        for (unsigned b = 0; b < 16; ++b) {
            button_strengths[p][b] = int16_t(mapped[b]);
            if (mapped[b] >= binding_digital_threshold) buttons[p] |= uint16_t(1u << b);
        }
        axes[p][4] = int16_t(mapped[12]); axes[p][5] = int16_t(mapped[13]);
        for (unsigned stick = 0; stick < 2; ++stick) {
            unsigned base = 16 + stick * 4;
            axes[p][stick * 2] = int16_t(mapped[base + 3] - mapped[base + 2]);
            axes[p][stick * 2 + 1] = int16_t(mapped[base + 1] - mapped[base]);
        }
    }
    for (unsigned k = 0; k < keys.size(); ++k)
        if (key_pulses[k]) { keys[k] = true; --key_pulses[k]; }
    if (keyboard.callback)
        for (unsigned k = 0; k < keys.size(); ++k)
            if (keys[k] != previous_keys[k])
                keyboard.callback(keys[k], k, keys[k] && k >= 32 && k < 127 ? k : 0, 0);
    previous_keys = keys;
    if (pointer_blocked) {
        mouse_x = mouse_y = 0; mouse_buttons = 0;
        pointer = {};
    }
}

void Input::update_pointer(SDL_Window* window, const retro_game_geometry& geometry, unsigned rotation,
                           bool aspect_already_rotated) {
    pointer = {};
    if (!window || pointer_blocked) return;
    // Mouse input belongs only to the focused game window.
    bool focused = (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0;
    if (!focused) { stop_motion(); return; }
    int w = 0, h = 0, pw = 0, ph = 0;
    SDL_GetWindowSize(window, &w, &h); SDL_GetWindowSizeInPixels(window, &pw, &ph);
    if (w <= 0 || h <= 0) return;
    auto view = fit_video(float(pw), float(ph), geometry.aspect_ratio, geometry.base_width, geometry.base_height,
                          geometry.base_width, geometry.base_height, rotation, aspect_already_rotated);
    if (SDL_GetMouseFocus() == window)
        pointer = pointer_in_view(absolute_x * pw / w, absolute_y * ph / h, view, mouse_buttons & SDL_BUTTON_LMASK);
    if (motion_pad && ds_touch.region_count) {
        if (!motion.initialized || motion_layout_revision != ds_touch.revision) {
            if (motion.initialized && motion_layout_revision != ds_touch.revision) {
                motion_touch_block |= motion_touch; motion_touch = false;
            }
            const auto& region = ds_touch.regions[0];
            auto [x, y] = ds_touch.to_display(region.x + region.width / 2, region.y + region.height / 2);
            motion.center(x, y);
            motion_layout_revision = ds_touch.revision;
        }
        if (motion_pending) {
            bool moved = motion.advance(motion_rates, motion_seconds, motion_sensitivity, motion_stick);
            // A mouse click owns the entire drag. A held motion touch similarly
            // ignores incidental mouse movement; a click blocks it until release.
            if (mouse_buttons & SDL_BUTTON_LMASK) {
                motion_active = false;
                motion_touch_block = true; motion_touch = false;
            } else if (!motion_touch && (mouse_x != 0 || mouse_y != 0)) motion_active = false;
            else if (moved || motion_touch) motion_active = true;
            motion_pending = false;
        }
        if (motion_active) pointer = motion.state(motion_touch);
    } else if (motion_pad) {
        motion_active = false;
        motion_touch_block = true;
        motion.initialized = false;
    }
    if (ds_touch.enabled && !ds_touch.accepts(pointer)) pointer.pressed = false;
}

void Input::release_keys() {
    stop_motion();
    if (keyboard.callback)
        for (unsigned k = 0; k < previous_keys.size(); ++k)
            if (previous_keys[k]) keyboard.callback(false, k, 0, 0);
    previous_keys.fill(false); keys.fill(false);
    buttons.fill(0);
    for (auto& strengths : button_strengths) strengths.fill(0);
    for (auto& pad_axes : axes) pad_axes.fill(0);
    pointer = {}; mouse_buttons = 0; mouse_x = mouse_y = 0;
    pointer_blocked = true;
    stop_rumble();
}

int16_t Input::state(unsigned port, unsigned device, unsigned index, unsigned id) const {
    if (port >= pads.size()) return 0;
    switch (device & RETRO_DEVICE_MASK) {
        case RETRO_DEVICE_JOYPAD:
            if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return int16_t(buttons[port]);
            return id < 16 ? !!(buttons[port] & (1u << id)) : 0;
        case RETRO_DEVICE_ANALOG:
            if (index == RETRO_DEVICE_INDEX_ANALOG_BUTTON) {
                return id < 16 ? button_strengths[port][id] : 0;
            }
            if (index < 2 && id < 2) return axes[port][index * 2 + id];
            return 0;
        case RETRO_DEVICE_KEYBOARD: return port == 0 && id < keys.size() ? keys[id] : 0;
        case RETRO_DEVICE_MOUSE:
            if (port != 0) return 0;
            switch (id) {
                case RETRO_DEVICE_ID_MOUSE_X: return int16_t(std::clamp(mouse_x, -32768.f, 32767.f));
                case RETRO_DEVICE_ID_MOUSE_Y: return int16_t(std::clamp(mouse_y, -32768.f, 32767.f));
                case RETRO_DEVICE_ID_MOUSE_LEFT: return !!(mouse_buttons & SDL_BUTTON_LMASK);
                case RETRO_DEVICE_ID_MOUSE_RIGHT: return !!(mouse_buttons & SDL_BUTTON_RMASK);
                case RETRO_DEVICE_ID_MOUSE_MIDDLE: return !!(mouse_buttons & SDL_BUTTON_MMASK);
            }
            break;
        case RETRO_DEVICE_POINTER:
            if (port != 0 || index != 0) return 0;
            switch (id) {
                case RETRO_DEVICE_ID_POINTER_X: return pointer.x;
                case RETRO_DEVICE_ID_POINTER_Y: return pointer.y;
                case RETRO_DEVICE_ID_POINTER_PRESSED: return pointer.pressed;
                case RETRO_DEVICE_ID_POINTER_COUNT: return pointer.pressed ? 1 : 0;
                case RETRO_DEVICE_ID_POINTER_IS_OFFSCREEN: return pointer.offscreen;
            }
    }
    return 0;
}

bool Input::rumble(unsigned port, retro_rumble_effect effect, uint16_t strength) {
    if (port >= pads.size() || !pads[port] ||
        (effect != RETRO_RUMBLE_STRONG && effect != RETRO_RUMBLE_WEAK)) return false;
    if (!rumble_enabled) return true; // Valid requests are handled but deliberately suppressed.
    auto value = rumble_strength[port];
    value[effect == RETRO_RUMBLE_STRONG ? 0 : 1] = strength;
    if (!SDL_RumbleGamepad(pads[port], value[0], value[1], rumble_lease_ms)) return false;
    rumble_strength[port] = value;
    return true;
}

void Input::stop_rumble() {
    for (unsigned p = 0; p < pads.size(); ++p) {
        if (pads[p] && (rumble_strength[p][0] || rumble_strength[p][1]))
            SDL_RumbleGamepad(pads[p], 0, 0, 0);
        rumble_strength[p] = {};
    }
}

void Input::set_rumble_enabled(bool enabled) {
    if (rumble_enabled == enabled) return;
    rumble_enabled = enabled;
    if (!enabled) stop_rumble();
}

Audio::~Audio() { if (stream) SDL_DestroyAudioStream(stream); }

void Audio::open(double sample_rate) {
    if (!std::isfinite(sample_rate) || sample_rate < 8000 || sample_rate > 384000)
        throw std::runtime_error("Invalid core audio rate.");
    int wanted = int(sample_rate);
    if (stream && rate == wanted) return;
    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, wanted};
    // Prepare first: opening/resuming a replacement must not destroy working
    // playback, its queued samples, or its paused state if the device fails.
    std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> next(
        SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr),
        SDL_DestroyAudioStream);
    if (!next || (!muted && !SDL_ResumeAudioStreamDevice(next.get())))
        throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
    if (stream) SDL_DestroyAudioStream(stream);
    stream = next.release();
    rate = wanted;
    reset_queue_control();
    discard_pending(); // Never reinterpret old-rate samples in the new stream.
    std::cerr << "Audio: " << SDL_GetCurrentAudioDriver() << ", " << rate << " Hz\n";
}

void Audio::pause(bool paused) {
    discard_pending();
    if (stream) {
        SDL_ClearAudioStream(stream);
        if (playback_ratio != 1 && !SDL_SetAudioStreamFrequencyRatio(stream, 1))
            throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
        reset_queue_control();
        if (paused) SDL_PauseAudioStreamDevice(stream);
        else if (!SDL_ResumeAudioStreamDevice(stream))
            throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
    } else reset_queue_control();
    muted = paused;
}

void Audio::discard_pending() { pending_frames = 0; }

void Audio::reset_queue_control() {
    control_time_ns = 0; filtered_queue_error = rate_bias = 0;
    queue_primed = queue_low = false;
    target_queue_ms = 0; playback_ratio = 1;
    device_rate = device_period_frames = 0;
}

void Audio::begin_frame(double fps, bool paced) {
    if (!stream || muted) return;
    if (!paced) {
        if (playback_ratio != 1 && !SDL_SetAudioStreamFrequencyRatio(stream, 1))
            throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
        reset_queue_control();
        return;
    }
    // Offline/memory streams have no independently clocked consumer to follow.
    auto device = SDL_GetAudioStreamDevice(stream);
    if (!device || !rate || !std::isfinite(fps) || fps < 1 || fps > 1000) return;
    SDL_AudioSpec spec{};
    int period = 0;
    if (SDL_GetAudioDeviceFormat(device, &spec, &period)) {
        device_rate = spec.freq; device_period_frames = period;
    }
    double period_ms = device_rate > 0 && device_period_frames > 0 ?
        device_period_frames * 1000.0 / device_rate : 512000.0 / rate;
    // Measured just BEFORE retro_run: leave room above this cushion for the
    // next frame's batch. This is a target, not the emergency overflow ceiling.
    target_queue_ms = std::clamp(std::max(2 * period_ms, 1500.0 / fps), 20.0, 60.0);
    int bytes = SDL_GetAudioStreamQueued(stream);
    if (bytes < 0) throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
    double queued = (bytes / 4.0 + pending_frames) * 1000 / rate;
    uint64_t now = SDL_GetTicksNS();
    if (!queue_primed) {
        // Once per start/resume/rate change, not on every underrun. Continually
        // inserting silence would disguise a core that cannot keep up.
        size_t wanted = size_t(std::ceil(target_queue_ms * rate / 1000));
        size_t present = size_t(bytes) / 4 + pending_frames;
        if (wanted > present) {
            std::vector<int16_t> silence((wanted - present) * 2);
            if (!SDL_PutAudioStreamData(stream, silence.data(), int(silence.size() * sizeof(int16_t))))
                throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
            primed_frames += wanted - present;
        }
        queue_primed = true;
        control_time_ns = now;
        return;
    }
    bool low = queued < period_ms;
    if (low && !queue_low) ++low_queue_events;
    queue_low = low;
    double seconds = now > control_time_ns ? double(now - control_time_ns) / 1e9 : 0;
    control_time_ns = now;
    if (seconds <= 0) return;
    double error = queued - target_queue_ms;
    if (seconds > .25) {
        // A debugger stop or long core stall is not evidence of clock drift.
        rate_bias = 0;
        filtered_queue_error = error;
    }
    seconds = std::min(seconds, .1);
    // Smooth the device-period sawtooth, then use a slow integral term for
    // persistent clock skew. Anti-windup lets opposite drift recover promptly.
    filtered_queue_error += seconds / (.5 + seconds) * (error - filtered_queue_error);
    double proportional = .00015 * filtered_queue_error;
    double bias = std::clamp(rate_bias + .00002 * filtered_queue_error * seconds,
                             -max_rate_adjustment, max_rate_adjustment);
    double correction = proportional + bias;
    if (std::abs(correction) <= max_rate_adjustment || correction * filtered_queue_error < 0)
        rate_bias = bias;
    correction = std::clamp(proportional + rate_bias, -max_rate_adjustment, max_rate_adjustment);
    // A high queue needs faster consumption in SDL (the inverse of a
    // resampler's output/input ratio). Limit slew as well as total pitch change.
    float ratio = float(std::clamp(1 + correction,
                                  playback_ratio - .002 * seconds, playback_ratio + .002 * seconds));
    if (ratio != playback_ratio) {
        if (!SDL_SetAudioStreamFrequencyRatio(stream, ratio))
            throw std::runtime_error(std::string("Audio: ") + SDL_GetError());
        playback_ratio = ratio;
    }
}

bool Audio::sample(int16_t left, int16_t right) {
    if (!stream || muted) return true;
    if (pending_frames == pending_samples.size() / 2 && !flush()) return false;
    pending_samples[pending_frames * 2] = left;
    pending_samples[pending_frames * 2 + 1] = right;
    ++pending_frames;
    return pending_frames < pending_samples.size() / 2 || flush();
}

bool Audio::flush() {
    // Submit the frontend's partial chunk, not SDL's resampler tail.
    if (!pending_frames) return true;
    if (submit(pending_samples.data(), pending_frames) != pending_frames) return false;
    discard_pending();
    return true;
}

size_t Audio::push(const int16_t* data, size_t frames) {
    if (!stream || muted) return frames;
    if (!frames) return 0;
    if (!data || frames > size_t(INT_MAX / 4)) return 0;
    // A core may mix individual samples and batches within one frame.
    if (!flush()) return 0;
    return submit(data, frames);
}

size_t Audio::submit(const int16_t* data, size_t frames) {
    if (!stream || muted) return frames;
    int queued = SDL_GetAudioStreamQueued(stream);
    if (queued < 0) return 0;
    size_t limit = size_t(rate) * max_queue_ms / 1000 * 4;
    size_t available = size_t(queued) < limit ? (limit - size_t(queued)) / 4 : 0;
    size_t accepted = std::min(frames, available);
    if (accepted && !SDL_PutAudioStreamData(stream, data, int(accepted * 4))) return 0;
    submitted += accepted;
    if (accepted < frames) { ++overflows; dropped_frames += frames - accepted; }
    // Consume overflow without blocking emulation or accumulating stale audio,
    // including when a single oversized core batch exceeds the entire budget.
    return frames;
}

double Audio::queued_ms() const {
    if (!stream || !rate) return 0;
    return (double(std::max(0, SDL_GetAudioStreamQueued(stream))) / 4 + pending_frames) * 1000.0 / rate;
}
