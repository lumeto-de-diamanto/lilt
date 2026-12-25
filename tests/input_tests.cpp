#include "runtime.hpp"
#include "test_support.hpp"
#include <atomic>
#include <iostream>
#include <stdexcept>

Core* Core::current = nullptr;
static std::atomic<Uint64> rumble_clock{0};
// SDL's static dynapi build uses the _REAL clock internally. Keep its device
// expiration and the frontend on the same controllable clock.
extern "C" Uint64 SDLCALL __real_SDL_GetTicks_REAL();
extern "C" Uint64 SDLCALL __wrap_SDL_GetTicks_REAL() {
    auto now = rumble_clock.load();
    return now ? now : __real_SDL_GetTicks_REAL();
}
extern "C" Uint64 SDLCALL __wrap_SDL_GetTicks() {
    return __wrap_SDL_GetTicks_REAL();
}

struct LightRecord {
    Uint8 r = 0, g = 0, b = 0;
    int player = -1, calls = 0;
    Uint16 low = 0, high = 0;
    int rumble_calls = 0;
    int rumble_stops = 0;
    bool fail_rumble = false;
    bool sensors = false;
    int sensor_calls = 0;
};

static bool record_sensors(void* data, bool enabled) {
    auto& record = *static_cast<LightRecord*>(data);
    record.sensors = enabled; ++record.sensor_calls;
    return true;
}

static bool record_rumble(void* data, Uint16 low, Uint16 high) {
    auto& record = *static_cast<LightRecord*>(data);
    ++record.rumble_calls;
    if (record.fail_rumble) return SDL_SetError("fixture rumble failure");
    record.low = low; record.high = high;
    if (!low && !high) ++record.rumble_stops;
    return true;
}

static bool record_led(void* data, Uint8 r, Uint8 g, Uint8 b) {
    auto& record = *static_cast<LightRecord*>(data);
    record.r = r; record.g = g; record.b = b; ++record.calls;
    return true;
}

static void record_player(void* data, int player) {
    static_cast<LightRecord*>(data)->player = player;
}

static bool matches(const LightRecord& record, unsigned player) {
    // Reassignment should be consistent, regardless of the chosen palette.
    static std::map<unsigned, std::array<Uint8, 3>> assigned;
    auto color = std::array{record.r, record.g, record.b};
    if (record.calls <= 0) return false;
    return assigned.emplace(player, color).first->second == color;
}

static void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(std::string(what) + ": " + SDL_GetError());
}

static void rumble_lifetime_tests(Input& input, LightRecord (&lights)[2]) {
    struct ClockGuard {
        ClockGuard() { rumble_clock = __real_SDL_GetTicks_REAL() + 1; }
        ~ClockGuard() { rumble_clock = 0; }
    } clock;
    auto advance = [&](unsigned milliseconds, std::array<Uint16, 4> expected) {
        auto stops = lights[0].rumble_stops + lights[1].rumble_stops;
        for (unsigned elapsed = 0; elapsed < milliseconds; elapsed += 16) {
            rumble_clock += 16;
            // Exercise SDL's real expiration/resend handling as well as gameplay input.
            SDL_UpdateGamepads(); input.snapshot();
            check(std::array{lights[0].low, lights[0].high, lights[1].low, lights[1].high} == expected,
                  "rumble changed without a core request");
            check(lights[0].rumble_stops + lights[1].rumble_stops == stops,
                  "sustained rumble briefly stopped between frames");
        }
    };
    check(input.rumble(0, RETRO_RUMBLE_STRONG, 12000) && input.rumble(0, RETRO_RUMBLE_WEAK, 6000) &&
          input.rumble(1, RETRO_RUMBLE_STRONG, 9000) && input.rumble(1, RETRO_RUMBLE_WEAK, 3000),
          "start sustained two-player rumble");
    // Longer than both the old half-second cutoff and SDL's maximum one-shot duration.
    advance(90000, {12000, 6000, 9000, 3000});
    check(input.rumble(0, RETRO_RUMBLE_STRONG, 0) && input.rumble(1, RETRO_RUMBLE_WEAK, 0),
          "stop individual motors");
    advance(2000, {0, 6000, 9000, 0});
    input.swap_players(0, 1);
    advance(2000, {0, 6000, 9000, 0});
    check(input.rumble(1, RETRO_RUMBLE_WEAK, 2000) && input.rumble(0, RETRO_RUMBLE_STRONG, 7000),
          "change reassigned players' motors");
    advance(2000, {0, 2000, 7000, 0});
    check(input.rumble(1, RETRO_RUMBLE_WEAK, 0) && input.rumble(0, RETRO_RUMBLE_STRONG, 0),
          "core stops sustained rumble");
    advance(2000, {});
    input.swap_players(0, 1);

    for (bool release : {false, true}) {
        check(input.rumble(0, RETRO_RUMBLE_STRONG, 10000) && input.rumble(0, RETRO_RUMBLE_WEAK, 5000) &&
              input.rumble(1, RETRO_RUMBLE_STRONG, 8000), "rumble before input cleanup");
        if (release) input.release_keys();
        else input.stop_rumble();
        check(lights[0].low == 0 && lights[0].high == 0 && lights[1].low == 0 && lights[1].high == 0,
              "input cleanup did not immediately stop all motors");
        advance(2000, {});
        check(input.rumble(0, RETRO_RUMBLE_WEAK, 2500), "fresh rumble after input cleanup");
        advance(1000, {0, 2500, 0, 0});
        input.stop_rumble();
    }
    lights[0].fail_rumble = true;
    check(!input.rumble(0, RETRO_RUMBLE_STRONG, 10000), "device rumble failure was not reported");
    lights[0].fail_rumble = false;
    advance(1000, {});
    check(input.rumble(0, RETRO_RUMBLE_WEAK, 2500), "fresh rumble after device recovery");
    advance(1000, {0, 2500, 0, 0});
    input.stop_rumble();
}

int main() {
    try {
        test::Environment environment;
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD), "SDL init");
        {
            LightRecord lights[2];
            Input input;
            SDL_VirtualJoystickDesc desc{};
            SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
            desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
            desc.name = "Lilt test controller";
            desc.userdata = &lights[0];
            desc.SetLED = record_led;
            desc.Rumble = record_rumble;
            desc.SetPlayerIndex = record_player;
            SDL_VirtualJoystickTouchpadDesc touchpad{};
            touchpad.nfingers = 2;
            desc.ntouchpads = 1; desc.touchpads = &touchpad;
            auto id = SDL_AttachVirtualJoystick(&desc);
            check(id != 0, "attach");
            SDL_UpdateGamepads();
            input.added(id);
            unsigned slot = 0;
            while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
            check(slot < input.pads.size(), "autoconnect");
            // Map one physical controller to P1 before testing.
            input.swap_players(slot, 0);
            check(matches(lights[0], 0) && lights[0].player == 0, "P1 lightbar color/index");
            desc.name = "Lilt second test controller";
            desc.userdata = &lights[1];
            auto second_id = SDL_AttachVirtualJoystick(&desc);
            check(second_id != 0, "attach second controller");
            SDL_UpdateGamepads(); input.added(second_id);
            unsigned second_slot = 0;
            while (second_slot < input.pads.size() &&
                (!input.pads[second_slot] || SDL_GetGamepadID(input.pads[second_slot]) != second_id)) ++second_slot;
            check(second_slot < input.pads.size(), "second controller autoconnect");
            input.swap_players(second_slot, 1);
            check(matches(lights[1], 1) && lights[1].player == 1, "P2 lightbar color/index");
            for (unsigned player = 2; player < input.pads.size(); ++player) {
                input.swap_players(0, player);
                check(matches(lights[0], player) && lights[0].player == int(player), "player lightbar palette/index");
                input.swap_players(player, 0);
            }
            check(lights[0].r != lights[1].r || lights[0].g != lights[1].g || lights[0].b != lights[1].b,
                "P1 and P2 received the same color");
            input.swap_players(0, 1);
            check(matches(lights[0], 1) && matches(lights[1], 0), "lightbar colors did not follow reassignment");
            input.swap_players(0, 1);
            {
                auto locate = [&](SDL_JoystickID wanted) {
                    for (unsigned p = 0; p < input.pads.size(); ++p)
                        if (input.pads[p] && SDL_GetGamepadID(input.pads[p]) == wanted) return p;
                    throw std::runtime_error("move test controller lost");
                };
                auto* first = SDL_GetGamepadJoystick(input.pads[0]);
                auto* second = SDL_GetGamepadJoystick(input.pads[1]);
                input.identities[0] = "move-test-first"; input.identities[1] = "move-test-second";
                check(SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_SOUTH, true) &&
                      SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_EAST, true), "move routing buttons");
                SDL_UpdateGamepads();
                for (bool occupied : {false, true})
                    for (unsigned source = 0; source < 8; ++source)
                        for (unsigned target = 0; target < 8; ++target) {
                            input.swap_players(locate(id), source);
                            if (source != target) {
                                unsigned other = target;
                                if (!occupied) {
                                    other = 0;
                                    while (other == source || other == target) ++other;
                                }
                                input.swap_players(locate(second_id), other);
                            }
                            input.snapshot();
                            auto expected_pads = input.pads; auto expected_ids = input.identities;
                            std::swap(expected_pads[source], expected_pads[target]);
                            std::swap(expected_ids[source], expected_ids[target]);
                            auto buttons = input.buttons; auto axes = input.axes; auto strengths = input.button_strengths;
                            input.swap_players(source, target);
                            check(input.pads == expected_pads && input.identities == expected_ids, "arbitrary move/swap identity");
                            if (source == target)
                                 check(input.buttons == buttons && input.axes == axes && input.button_strengths == strengths,
                                       "same-slot move changed input state");
                            input.snapshot();
                            for (unsigned p = 0; p < 8; ++p) {
                                bool a = input.pads[p] && SDL_GetGamepadID(input.pads[p]) == id;
                                bool b = input.pads[p] && SDL_GetGamepadID(input.pads[p]) == second_id;
                                check(bool(input.state(p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B)) == a &&
                                      bool(input.state(p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A)) == b,
                                      "move/swap left input in the wrong player slot");
                            }
                            check(matches(lights[0], locate(id)) && lights[0].player == int(locate(id)) &&
                                  matches(lights[1], locate(second_id)) && lights[1].player == int(locate(second_id)),
                                  "arbitrary move/swap lightbar/index");
                        }
                input.swap_players(locate(id), 0); input.swap_players(locate(second_id), 1);
                check(SDL_SetJoystickVirtualButton(first, SDL_GAMEPAD_BUTTON_SOUTH, false) &&
                      SDL_SetJoystickVirtualButton(second, SDL_GAMEPAD_BUTTON_EAST, false), "release move routing buttons");
                SDL_UpdateGamepads(); input.snapshot();
                auto pads = input.pads; auto identities = input.identities;
                input.swap_players(8, 0); input.swap_players(0, 99);
                check(input.pads == pads && input.identities == identities, "invalid move changed assignments");
            }
            rumble_lifetime_tests(input, lights);
            {
                check(input.rumble_enabled, "rumble default On");
                check(input.rumble(0, RETRO_RUMBLE_STRONG, 12000) &&
                      input.rumble(0, RETRO_RUMBLE_WEAK, 6000), "both rumble motors");
                check(lights[0].low == 12000 && lights[0].high == 6000, "motor strengths were not combined");
                check(input.rumble(1, RETRO_RUMBLE_STRONG, 9000), "second player's rumble");
                input.swap_players(0, 1);
                check(input.rumble(1, RETRO_RUMBLE_WEAK, 3000) &&
                      lights[0].low == 12000 && lights[0].high == 3000,
                      "rumble cache did not follow the reassigned device");
                input.set_rumble_enabled(false);
                check(lights[0].low == 0 && lights[0].high == 0 && lights[1].low == 0 && lights[1].high == 0,
                      "disabling rumble did not immediately stop both players");
                auto calls = lights[0].rumble_calls + lights[1].rumble_calls;
                check(input.rumble(0, RETRO_RUMBLE_STRONG, 65535) && input.rumble(1, RETRO_RUMBLE_WEAK, 65535) &&
                      lights[0].rumble_calls + lights[1].rumble_calls == calls,
                      "disabled rumble reached the devices");
                for (const auto& motor : input.rumble_strength)
                    check(motor[0] == 0 && motor[1] == 0, "disabled rumble retained a cached motor");
                LightRecord connected_while_disabled;
                auto extra = desc; extra.name = "Disabled rumble hotplug";
                extra.userdata = &connected_while_disabled;
                auto extra_id = SDL_AttachVirtualJoystick(&extra);
                check(extra_id != 0, "attach while rumble disabled");
                SDL_UpdateGamepads(); input.added(extra_id);
                unsigned extra_slot = 0;
                while (extra_slot < input.pads.size() &&
                       (!input.pads[extra_slot] || SDL_GetGamepadID(input.pads[extra_slot]) != extra_id)) ++extra_slot;
                check(extra_slot < input.pads.size() && input.rumble(extra_slot, RETRO_RUMBLE_STRONG, 65535) &&
                      connected_while_disabled.rumble_calls == 0, "hotplug bypassed disabled rumble");
                input.removed(extra_id); SDL_DetachVirtualJoystick(extra_id);
                input.set_rumble_enabled(true);
                check(lights[0].rumble_calls + lights[1].rumble_calls == calls, "reenabling replayed stale vibration");
                check(input.rumble(1, RETRO_RUMBLE_WEAK, 2000) && lights[0].low == 0 && lights[0].high == 2000,
                      "fresh rumble restored a stale strong motor");
                check(!input.rumble(8, RETRO_RUMBLE_STRONG, 123) &&
                      !input.rumble(7, RETRO_RUMBLE_WEAK, 123) &&
                      !input.rumble(1, static_cast<retro_rumble_effect>(99), 123), "invalid rumble request accepted");
                input.stop_rumble();
                check(lights[0].low == 0 && lights[0].high == 0, "explicit stop did not clear both motors");
                input.swap_players(0, 1);
            }
            auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
            check(SDL_GetNumGamepadTouchpads(input.pads[0]) == 1, "virtual touchpad capability");
            input.ds_touch.enabled = true;
            check(SDL_SetJoystickVirtualTouchpad(joystick, 0, 0, true, .5f, .5f, 1), "ignored touchpad contact");
            input.resume_block = true;
            SDL_UpdateGamepads(); input.snapshot();
            check(!input.resume_block && !input.pointer.pressed, "touchpad contact affected DS input/resume");
            input.ds_touch.enabled = false;
            check(SDL_SetJoystickVirtualTouchpad(joystick, 0, 0, false, .5f, .5f, 0), "ignored touchpad lift");
            SDL_UpdateGamepads(); input.snapshot();
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "set south");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_EAST, true), "set east");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_DPAD_UP, true), "set up");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, -20000), "set axis");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFT_TRIGGER, 32767), "set trigger");
            SDL_UpdateGamepads();
            input.snapshot();
            check(input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B), "south -> B");
            check(input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A), "east -> A");
            check(input.state(0, RETRO_DEVICE_ANALOG, 0, 0) == -20000, "analog stick");
            check(input.state(0, RETRO_DEVICE_ANALOG, 2, RETRO_DEVICE_ID_JOYPAD_L2) == 32767, "analog trigger");
            check(input.state(99, RETRO_DEVICE_JOYPAD, 0, 0) == 0, "bounds");
            check(input.state(0, RETRO_DEVICE_JOYPAD, 0, 999) == 0, "button bounds");
            input.pointer = {123, -456, true, false};
            check(input.state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X) == 123, "pointer X");
            check(input.state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y) == -456, "pointer Y");
            check(input.state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED) == 1, "pointer press");
            check(input.state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_COUNT) == 1, "single pointer count");
            check(input.state(1, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED) == 0 &&
                  input.state(0, RETRO_DEVICE_POINTER, 1, RETRO_DEVICE_ID_POINTER_PRESSED) == 0,
                  "pointer port/index isolation");
            input.release_keys();
            check(!input.state(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED) &&
                  !input.state(0, RETRO_DEVICE_MOUSE, 0, RETRO_DEVICE_ID_MOUSE_LEFT), "pause did not release pointer");
            input.pc98 = true; input.snapshot();
            check(input.state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_z), "PC98 Z");
            check(input.state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_x), "PC98 X");
            check(input.state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_KP8), "PC98 keypad");
            input.resume_block = true; input.snapshot();
            check(!input.state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_z), "menu activation leaked into game");
            input.pulse_key(RETROK_1); input.snapshot();
            check(input.state(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_1), "on-screen keyboard pulse");
            input.resume_block = false;
            input.pc98 = false;
            input.swap_players(0, 4); input.snapshot();
            check(matches(lights[0], 4) && lights[0].player == 4, "P5 lightbar color/index");
            check(input.state(4, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B), "P5 assignment");
            check(!input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B), "old slot cleared");
            check(input.rumble(4, RETRO_RUMBLE_STRONG, 5000), "rumble before disconnect");
            input.removed(id);
            check(!input.pads[4] && !input.buttons[4], "hot-unplug clears input");
            check(input.rumble_strength[4] == std::array<uint16_t, 2>{}, "hot-unplug retained rumble");
            check(lights[0].low == 0 && lights[0].high == 0, "disconnect left a motor active");
            SDL_DetachVirtualJoystick(id);
            input.removed(second_id); SDL_DetachVirtualJoystick(second_id);
        }
        {
            Input input;
            LightRecord record;
            std::array<SDL_VirtualJoystickSensorDesc, 2> sensors{{
                {SDL_SENSOR_GYRO, 100}, {SDL_SENSOR_ACCEL, 100}}};
            SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "Lilt gyro test";
            desc.naxes = SDL_GAMEPAD_AXIS_COUNT; desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
            desc.nsensors = 2; desc.sensors = sensors.data();
            desc.userdata = &record; desc.SetSensorsEnabled = record_sensors;
            auto id = SDL_AttachVirtualJoystick(&desc); check(id, "attach gyro");
            SDL_UpdateGamepads(); input.added(id);
            unsigned slot = 0;
            while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
            check(slot < input.pads.size(), "find gyro");
            input.swap_players(slot, 0);
            auto* pad = input.pads[0];
            auto* joystick = SDL_GetGamepadJoystick(pad);
            input.ds_touch.enabled = true;
            input.snapshot();
            check(!record.sensors && !record.sensor_calls, "motion Off enabled sensors");
            input.ds_touch.enabled = false;
            input.set_motion_enabled(true); input.snapshot();
            check(!record.sensors, "non-DS enabled gyro");
            input.ds_touch.enabled = true;
            input.snapshot();
            check(record.sensors && SDL_GamepadSensorEnabled(pad, SDL_SENSOR_GYRO) &&
                  SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL), "gyro/accelerometer enable");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 24000) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, -18000) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 10000), "pointer joystick input");
            SDL_UpdateGamepads(); input.snapshot();
            check(input.motion_stick == std::array<float, 2>{24000 / 32767.f, -18000 / 32767.f} &&
                  input.axes[0][2] == 0 && input.axes[0][3] == 0 && input.axes[0][0] == 10000,
                  "pointer joystick was not routed once or consumed unrelated input");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, 0) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0), "neutral pointer joystick");
            SDL_UpdateGamepads(); input.snapshot();
            float acceleration[]{0, SDL_STANDARD_GRAVITY, 0};
            check(SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_ACCEL, 1, acceleration, 3), "inject acceleration");
            SDL_UpdateGamepads();
            float data[]{1, 7, -1}; // SDL pitch, yaw, roll.
            check(SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_GYRO, 1, data, 3), "inject gyro");
            SDL_UpdateGamepads(); input.snapshot();
            check(input.motion_gyro == std::array<float, 3>{1, 7, -1}, "read all gyro axes");
            check(input.motion_accel[1] == SDL_STANDARD_GRAVITY && input.motion_space.ready(),
                  "accelerometer did not initialize player space");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_RIGHT_STICK, true), "motion touch");
            SDL_UpdateGamepads(); input.snapshot();
            check(input.motion_touch && !(input.buttons[0] & (1u << RETRO_DEVICE_ID_JOYPAD_R3)),
                  "mapped touch duplicated the core's joystick touch");
            check(input.button_strengths[0][RETRO_DEVICE_ID_JOYPAD_R3] == 0, "mapped analog-button touch duplicated");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_LEFT_STICK, true), "close lid input");
            SDL_UpdateGamepads(); input.snapshot();
            check(input.buttons[0] & (1u << RETRO_DEVICE_ID_JOYPAD_L3), "gyro consumed the close-lid action");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_LEFT_STICK, false), "release lid input");
            SDL_UpdateGamepads();
            input.release_keys();
            check(!record.sensors && !input.motion_active && !input.pointer.pressed &&
                  !input.motion_space.ready() && !SDL_GamepadSensorEnabled(pad, SDL_SENSOR_ACCEL), "pause motion release");
            input.resume_block = true; input.snapshot();
            check(input.resume_block && !record.sensors && !input.motion_touch, "held R3 bypassed resume");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_RIGHT_STICK, false), "release motion touch");
            SDL_UpdateGamepads(); input.snapshot();
            check(!input.resume_block && !record.sensors, "motion neutral resume");
            input.snapshot();
            check(record.sensors && !input.motion_touch, "gyro did not restart after neutral");
            input.swap_players(0, 1);
            check(!record.sensors && !input.motion_pad && !input.motion_active, "P1 swap did not stop gyro");
            input.snapshot();
            check(!record.sensors, "P2 gyro enabled");
            input.swap_players(0, 1); input.snapshot();
            check(record.sensors, "gyro did not follow P1 assignment");
            input.set_motion_enabled(false);
            check(!record.sensors && !input.motion_pad, "motion Off did not disable sensor immediately");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 24000), "stock right joystick");
            SDL_UpdateGamepads(); input.snapshot();
            check(input.axes[0][2] == 24000, "motion Off consumed the stock pointer joystick");
            input.set_motion_enabled(true); input.snapshot();
            check(record.sensors, "motion reenable");
            input.removed(id);
            check(!record.sensors && !input.motion_pad && !input.motion_active, "unplug did not stop gyro");
            SDL_DetachVirtualJoystick(id);
            desc.nsensors = 0; desc.sensors = nullptr;
            id = SDL_AttachVirtualJoystick(&desc); check(id, "attach no gyro");
            SDL_UpdateGamepads(); input.added(id); input.snapshot();
            check(!input.motion_pad && !input.motion_touch, "missing gyro activated motion");
            input.removed(id); SDL_DetachVirtualJoystick(id);
            desc.nsensors = 1; desc.sensors = sensors.data(); // Gyro only, no accelerometer.
            id = SDL_AttachVirtualJoystick(&desc); check(id, "attach gyro-only controller");
            SDL_UpdateGamepads(); input.added(id); input.snapshot();
            check(input.motion_pad && !input.motion_accel_enabled, "gyro-only controller did not use local fallback");
            joystick = SDL_GetGamepadJoystick(input.motion_pad);
            float local[]{0, 1, 1};
            check(SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_GYRO, 2, local, 3), "inject fallback gyro");
            SDL_UpdateGamepads(); input.snapshot();
            check(!input.motion_space.ready() && input.motion_rates == std::array<float, 2>{1, 0},
                  "gyro-only fallback pretended to have player-space gravity");
            input.removed(id); SDL_DetachVirtualJoystick(id);
        }
        SDL_Quit();
        std::cout << "All virtual-controller tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n'; SDL_Quit(); return 1;
    }
}
