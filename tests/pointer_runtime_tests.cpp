// Runs only on a disposable Xvfb display; never moves/clicks the user's pointer.
#include "runtime.hpp"
#include "test_support.hpp"
#include <dlfcn.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <cstdlib>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static void pump(SDL_Window* window) {
    check(SDL_SyncWindow(window), "sync window");
    SDL_PumpEvents();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {}
}

int main(int argc, char** argv) {
    try {
        check(argc == 2 && std::getenv("LILT_TEST_ISOLATED_X11"), "run through CTest or isolated Xvfb");
        test::Environment environment;
        auto directory = (fs::temp_directory_path() / "lilt-pointer-XXXXXX").string();
        check(mkdtemp(directory.data()), "temporary data");
        struct Temporary {
            fs::path path;
            ~Temporary() { std::error_code error; fs::remove_all(path, error); }
        } temporary{directory};
        // Xlib retains extension hooks until the display closes, so unload
        // XTest only after Video and SDL have destroyed that display.
        void* xtest = dlopen("libXtst.so.6", RTLD_NOW | RTLD_LOCAL);
        check(xtest, "XTest unavailable");
        struct Library { void* handle; ~Library() { dlclose(handle); } } library{xtest};
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        // These tests inject clicks immediately after focusing their Xvfb
        // window. SDL otherwise deliberately drops clicks within 10 ms of focus.
        SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(temporary.path); settings.fullscreen = false;
        Video video(settings);
        check(std::string_view(SDL_GetCurrentVideoDriver()) == "x11", "isolated X11 required");
        check(SDL_SetWindowSize(video.window, 960, 640), "resize window");
        check(SDL_RaiseWindow(video.window), "focus window");
        pump(video.window);
        check(SDL_GetWindowFlags(video.window) & SDL_WINDOW_INPUT_FOCUS, "test window not focused");
        Input input;
        Core core(settings, video, input);
        auto game = temporary.path / "pointer.8888"; std::ofstream(game) << "fixture";
        core.load(argv[1], game);
        uint64_t capabilities = 0;
        check(core.environment(RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES, &capabilities) &&
              capabilities & (1ull << RETRO_DEVICE_POINTER), "pointer capability missing");
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        auto axis = [&](unsigned offset) { return int16_t(unsigned(ram[offset]) | (unsigned(ram[offset + 1]) << 8)); };
        // Real X11 button state passes through SDL_GetMouseState, unlike an
        // SDL_PushEvent-only simulation.
        auto button = reinterpret_cast<int (*)(void*, unsigned, int, unsigned long)>(dlsym(xtest, "XTestFakeButtonEvent"));
        auto sync = reinterpret_cast<int (*)(void*, int)>(dlsym(xtest, "XSync"));
        check(button, "XTest mouse button");
        check(sync, "X11 event synchronization");
        void* display = SDL_GetPointerProperty(SDL_GetWindowProperties(video.window), SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
        auto frame = [&] { sync(display, 0); pump(video.window); core.run(); };
        struct XGuard {
            void* display; decltype(button) send;
            ~XGuard() { send(display, 1, 0, 0); }
        } xguard{display, button};
        input.ds_touch.enabled = true;
        video.aspect_already_rotated = true;
        core.active_options = {{"melonds_number_of_screen_layouts", "1"}, {"melonds_screen_layout1", "top-bottom"}};
        core.av.geometry = {256, 384, 256, 384, 2.f / 3};
        auto move = [&](float x, float y) {
            SDL_WarpMouseInWindow(video.window, x, y);
            sync(display, 0);
            pump(video.window);
        };
        auto press = [&](bool down) {
            check(button(display, 1, down, 0), "inject XTest button");
            sync(display, 0);
        };
        move(480, 480); press(true); frame();
        check(ram[22] == 1 && ram[23] == 1 && std::abs(axis(16)) < 100 &&
              std::abs(int(axis(18)) - 16384) < 100, "mouse click missed bottom-screen center");
        move(500, 500); frame();
        check(ram[22] == 1 && axis(16) > 1000 && axis(18) > 17000, "held mouse drag");
        move(480, 100); frame(); check(!ram[22], "top screen generated touch");
        move(20, 480); frame(); check(!ram[22], "pillarbox generated touch");
        move(480, 480); press(false); frame(); check(!ram[22], "mouse release stuck");
        press(true); input.resume_block = true; frame();
        check(!ram[22] && input.resume_block, "held mouse click leaked through resume");
        press(false); frame(); check(!input.resume_block, "mouse release did not clear resume block");

        SDL_VirtualJoystickTouchpadDesc touch{}; touch.nfingers = 2;
        SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "Lilt stylus test pad";
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT; desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
        desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        desc.ntouchpads = 1; desc.touchpads = &touch;
        std::array<SDL_VirtualJoystickSensorDesc, 2> sensors{{
            {SDL_SENSOR_GYRO, 100}, {SDL_SENSOR_ACCEL, 100}}};
        desc.nsensors = 2; desc.sensors = sensors.data();
        auto id = SDL_AttachVirtualJoystick(&desc); check(id, "virtual touchpad");
        SDL_UpdateGamepads(); input.added(id);
        unsigned slot = 0;
        while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
        check(slot < input.pads.size(), "open touchpad"); input.swap_players(0, slot);
        auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
        check(SDL_SetJoystickVirtualTouchpad(joystick, 0, 0, true, .25f, .75f, 1), "tablet contact");
        frame();
        check(!ram[22], "removed touchpad support still generated a touch");
        auto mouse_x = axis(16), mouse_y = axis(18);
        check(SDL_SetJoystickVirtualTouchpad(joystick, 0, 0, true, .75f, .25f, 1), "tablet drag");
        frame();
        check(!ram[22] && axis(16) == mouse_x && axis(18) == mouse_y, "touchpad moved the mouse pointer");
        input.resume_block = true; frame();
        check(!input.resume_block && !ram[22], "touchpad contact blocked resume");
        check(SDL_SetJoystickVirtualTouchpad(joystick, 0, 0, false, .75f, .25f, 0), "tablet lift");
        frame(); check(!ram[22], "touchpad lift generated a touch");
        core.active_options["melonds_number_of_screen_layouts"] = "2";
        core.active_options["melonds_screen_layout2"] = "left-right";
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN), "cycle trigger rest");
        frame();
        check(input.ds_touch.index == 0, "unexpected initial layout index");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX), "cycle trigger press");
        frame(); check(input.ds_touch.index == 1, "controller did not advance touch mapping");
        frame(); check(input.ds_touch.index == 1, "held controller repeated layout cycle");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN), "cycle trigger release");
        frame();
        settings.set_core_binding(input.binding_core, 0, "r2");
        settings.set_core_binding(input.binding_core, 13, "none");
        input.ds_touch.index = 0; input.ds_touch.next_held = false; input.ds_touch.rebuild();
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX), "unmapped cycle trigger");
        frame(); check(input.ds_touch.index == 0, "DS tracker used a raw trigger instead of mapped R2");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN) &&
              SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "remapped cycle button");
        frame();
        check(input.ds_touch.index == 1 && input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2),
              "DS tracker and core disagree about remapped R2");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "release remapped cycle button");
        frame();
        settings.set_core_binding(input.binding_core, 0, "", false, true);
        settings.set_core_binding(input.binding_core, 13, "", false, true);
        core.active_options["melonds_number_of_screen_layouts"] = "1";

        // Follow live options, screen gaps, sideways layouts and hybrids.
        for (const char* name : {"bottom-top", "left-right", "right-left", "bottom", "rotate-left",
                                 "rotate-right", "upside-down", "hybrid-top", "hybrid-bottom",
                                 "flipped-hybrid-top", "flipped-hybrid-bottom"}) {
            core.active_options["melonds_screen_layout1"] = name;
            core.active_options["melonds_screen_gap"] = "32";
            input.ds_touch.configure(core.active_options);
            auto& ds = input.ds_touch;
            core.av.geometry = {unsigned(ds.image_width), unsigned(ds.image_height), 1536, 1536,
                                ds.rotation & 1 ? ds.image_height / ds.image_width : ds.image_width / ds.image_height};
            video.rotation = ds.rotation;
            frame();
            const auto& region = ds.regions[0];
            auto position = ds.to_display(region.x + region.width * .1f, region.y + region.height * .9f);
            PointerState expected{pointer_axis(position.first), pointer_axis(position.second), true, false};
            auto view = fit_video(960, 640, core.av.geometry.aspect_ratio, core.av.geometry.base_width,
                                  core.av.geometry.base_height, 64, 48, video.rotation, video.aspect_already_rotated);
            float x = view.x + view.width * (expected.x + 32767.f) / 65534;
            float y = view.y + view.height * (expected.y + 32767.f) / 65534;
            move(x, y); press(true); frame();
            check(ram[22] && std::abs(int(axis(16)) - expected.x) < 400 &&
                  std::abs(int(axis(18)) - expected.y) < 400, "mouse missed touch screen after layout change");
            press(false); frame();
        }
        check(!SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_GYRO), "default Off enabled gyro");
        settings.set_value("ds_motion_pointer", true, true);
        frame();
        check(input.motion_pad == input.pads[0] && SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_GYRO),
              "DS setting did not enable P1 gyro");
        check(SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_ACCEL), "DS setting did not enable accelerometer");
        auto acceleration = [&](float x, float y, float z) {
            float data[]{x, y, z};
            check(SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_ACCEL, SDL_GetTicksNS(), data, 3), "inject acceleration");
            SDL_UpdateGamepads();
        };
        acceleration(0, SDL_STANDARD_GRAVITY, 0);
        auto gyro_frame = [&](float pitch, float roll, float yaw = 0) {
            float data[]{pitch, yaw, roll};
            check(SDL_SendJoystickVirtualSensorData(joystick, SDL_SENSOR_GYRO, SDL_GetTicksNS(), data, 3), "inject gyro");
            SDL_UpdateGamepads();
            input.motion_time = SDL_GetTicksNS() - 16000000;
            frame();
        };
        auto stick_click = [&](SDL_GamepadButton button, bool down) {
            check(SDL_SetJoystickVirtualButton(joystick, button, down), "virtual stick click");
            SDL_UpdateGamepads();
            frame();
        };
        for (const char* name : {"top-bottom", "bottom-top", "left-right", "right-left", "bottom",
                                 "rotate-left", "rotate-right", "upside-down", "hybrid-top", "hybrid-bottom",
                                 "flipped-hybrid-top", "flipped-hybrid-bottom"}) {
            core.active_options["melonds_screen_layout1"] = name;
            input.ds_touch.configure(core.active_options);
            auto& ds = input.ds_touch;
            core.av.geometry = {unsigned(ds.image_width), unsigned(ds.image_height), 1536, 1536,
                                ds.rotation & 1 ? ds.image_height / ds.image_width : ds.image_width / ds.image_height};
            video.rotation = ds.rotation;
            gyro_frame(.021f, 0); // Activate hover without appreciably leaving the initial center.
            check(input.motion_space.ready(), "runtime player space has no gravity");
            const auto& region = ds.regions[0];
            auto center = ds.to_display(region.x + region.width / 2, region.y + region.height / 2);
            check(input.motion_active && !ram[22] && std::abs(int(axis(16)) - pointer_axis(center.first)) < 5 &&
                  std::abs(int(axis(18)) - pointer_axis(center.second)) < 5, "motion center/hover missed layout");
            auto before_pan = input.pointer;
            gyro_frame(0, 0, .25f);
            check(input.pointer.x < before_pan.x && input.pointer.y == before_pan.y && !ram[22],
                  "yaw/pan did not move the shared horizontal pointer");
            before_pan = input.pointer;
            gyro_frame(0, .25f, -.25f);
            check(input.pointer.x > before_pan.x && input.pointer.y == before_pan.y,
                  "flat player-space turn was incorrectly cancelled by local roll");
            gyro_frame(0, 0);
            stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
            check(ram[22] && ram[23] && ds.accepts(input.pointer), "R3 did not touch visible DS region");
            check(!input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3), "R3 leaked to core");
            auto x = axis(16), y = axis(18);
            gyro_frame(.25f, -.25f, -.25f);
            check(ram[22] && axis(16) > x && axis(18) < y, "combined roll/yaw and pitch drag did not reach core");
            gyro_frame(0, 0);
            x = axis(16); y = axis(18);
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 20000) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, -20000), "pointer joystick drag");
            gyro_frame(0, 0);
            check(ram[22] && axis(16) > x && axis(18) < y, "pointer joystick did not share the gyro cursor");
            check(!input.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) &&
                  !input.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_Y),
                  "pointer joystick also moved the core's separate Auto cursor");
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0) &&
                  SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTY, 0), "release pointer joystick");
            x = axis(16); y = axis(18);
            gyro_frame(0, 0);
            check(axis(16) == x && axis(18) == y, "neutral pointer joystick snapped back");
            auto before_lid = input.pointer;
            stick_click(SDL_GAMEPAD_BUTTON_LEFT_STICK, true);
            check(input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_L3) &&
                  input.pointer.x == before_lid.x && input.pointer.y == before_lid.y,
                  "L3 was consumed or recentered the motion pointer");
            stick_click(SDL_GAMEPAD_BUTTON_LEFT_STICK, false);
            auto once = input.pointer;
            core.poll_pointer(); core.poll_pointer();
            check(input.pointer.x == once.x && input.pointer.y == once.y && input.pointer.pressed == once.pressed,
                  "multiple core polls integrated gyro more than once");
            stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
            check(!ram[22], "R3 release left stylus down");
        }
        // The same world-space turn uses the local roll axis when held upright.
        gyro_frame(0, 0);
        acceleration(0, 0, SDL_STANDARD_GRAVITY);
        input.release_keys(); frame();
        gyro_frame(0, .25f);
        auto upright_x = input.pointer.x;
        check(input.motion_space.ready() && input.motion_rates[0] > .24f && !ram[22], "upright roll was not player-space turn");
        gyro_frame(0, -.25f);
        check(input.pointer.x > upright_x, "upright reverse turn did not reach core");
        gyro_frame(0, 0);
        acceleration(0, SDL_STANDARD_GRAVITY, 0);
        input.release_keys(); frame(); gyro_frame(0, 0);
        core.active_options["melonds_screen_layout1"] = "top-bottom";
        core.active_options["melonds_screen_gap"] = "0";
        core.av.geometry = {256, 384, 256, 384, 2.f / 3}; video.rotation = 0;
        gyro_frame(0, 0);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        gyro_frame(100, 0);
        check(!ram[22] && input.motion_active, "gyro outside touch screen generated touch");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        gyro_frame(0, 0);
        input.release_keys(); frame(); // Normal pause/lifecycle reset, not a reserved button.
        gyro_frame(0, 0);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22], "motion touch before layout switch");
        core.active_options["melonds_number_of_screen_layouts"] = "2";
        core.active_options["melonds_screen_layout2"] = "left-right";
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX), "motion layout trigger");
        frame(); check(input.ds_touch.index == 1, "motion interfered with R2 layout cycle");
        frame(); check(!ram[22], "layout switch retained a motion touch");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN), "motion layout release");
        core.active_options["melonds_number_of_screen_layouts"] = "1";
        frame();
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22], "motion touch before mouse override");
        move(480, 100); press(true); frame();
        check(!input.motion_active && !ram[22], "mouse click did not take over/clamp top-screen press");
        move(480, 480); frame();
        check(ram[22] && !input.motion_active, "mouse drag lost ownership to gyro");
        press(false); frame();
        check(!ram[22], "held R3 reactivated after mouse release");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22] && input.motion_active, "fresh motion click did not reclaim pointer");
        input.release_keys();
        check(!input.motion_pad && !input.pointer.pressed && !SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_GYRO),
              "pause left gyro/touch active");
        input.resume_block = true;
        frame(); check(!ram[22] && input.resume_block, "held motion press leaked through resume");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        gyro_frame(0, 0);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22], "motion touch did not recover after resume");
        auto motion_other = SDL_CreateWindow("Motion focus-loss fixture", 80, 80, 0);
        check(motion_other && SDL_RaiseWindow(motion_other), "motion focus loss"); pump(motion_other);
        frame(); check(!ram[22] && !input.motion_pad, "background window accepted gyro touch");
        SDL_DestroyWindow(motion_other);
        check(SDL_HideWindow(video.window) && SDL_ShowWindow(video.window) && SDL_RaiseWindow(video.window), "motion restore focus");
        pump(video.window); frame();
        check(!ram[22], "held R3 leaked after refocus");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22], "motion touch did not recover after refocus");
        input.swap_players(0, 1); frame();
        check(!ram[22] && !input.motion_pad && !SDL_GamepadSensorEnabled(input.pads[1], SDL_SENSOR_GYRO),
              "moving gyro away from P1 left a touch/sensor active");
        input.swap_players(0, 1); frame();
        check(!ram[22], "held R3 leaked across player reassignment");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(ram[22], "P1 motion touch did not recover after reassignment");
        settings.set_value("ds_motion_pointer", false, true); frame();
        check(!input.motion_pad && !input.motion_active && !ram[22] &&
              !SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_GYRO), "motion Off did not release");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        // Touch follows the existing mapped action, including the user's R2
        // assignment. R2 must no longer cycle layouts when mapped to touch.
        settings.set_value("ds_motion_pointer", true, true); frame();
        settings.set_core_binding(input.binding_core, 13, "r_thumb");
        settings.set_core_binding(input.binding_core, 15, "none");
        core.active_options["melonds_number_of_screen_layouts"] = "2";
        frame();
        auto index_before_touch = input.ds_touch.index;
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(!ram[22], "unmapped physical R3 still touched");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MAX), "remapped R2 touch");
        frame();
        check(ram[22] && input.ds_touch.index == index_before_touch &&
              !input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2),
              "remapped R2 did not touch or also cycled layout");
        input.resume_block = true; frame();
        check(!ram[22] && input.resume_block, "remapped trigger touch bypassed resume");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER, SDL_JOYSTICK_AXIS_MIN), "remapped R2 release");
        frame(); frame();
        check(!ram[22] && !input.resume_block, "remapped touch release did not clear resume");
        // Keyboard mappings feed the same Touch Joystick action.
        settings.set_keyboard_binding(0, "x");
        settings.set_core_binding(input.binding_core, 0, "r_thumb");
        input.buttons[0] = 0;
        input.keys[RETROK_x] = true;
        input.apply_bindings(); input.snapshot_motion(); core.poll_pointer();
        check(input.pointer.pressed && !input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3),
              "keyboard-mapped touch did not follow the shared action");
        settings.set_keyboard_binding(0, "", true);
        settings.set_core_binding(input.binding_core, 0, "", false, true);
        settings.set_core_binding(input.binding_core, 13, "", false, true);
        settings.set_core_binding(input.binding_core, 15, "", false, true);
        core.active_options["melonds_number_of_screen_layouts"] = "1";
        frame();
        settings.set_value("ds_gyro_sensitivity_x", 200, true);
        settings.set_value("ds_gyro_sensitivity_y", 50, true); frame();
        check(input.motion_sensitivity == std::array<float, 2>{2, .5f}, "independent per-game gyro sensitivities not applied");
        settings.set_value("ds_gyro_sensitivity_x", 50); settings.inherit("ds_gyro_sensitivity_x"); frame();
        check(input.motion_sensitivity == std::array<float, 2>{.5f, .5f}, "X sensitivity inheritance changed Y");
        settings.set_value("ds_gyro_sensitivity_x", 100);
        settings.set_value("ds_gyro_sensitivity_y", 200); settings.inherit("ds_gyro_sensitivity_y"); frame();
        check(input.motion_sensitivity == std::array<float, 2>{1, 2}, "Y sensitivity inheritance changed X");
        settings.set_value("ds_gyro_sensitivity_y", 100); frame();
        // Reposition using the existing mapped joystick destinations: move them
        // to the L-stick and ensure the old physical R-stick no longer drives it.
        settings.set_core_binding(input.binding_core, 19, "r_right");
        settings.set_core_binding(input.binding_core, 23, "none");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 24000), "unmapped right stick");
        auto parked = input.pointer;
        gyro_frame(0, 0);
        check(input.pointer.x == parked.x && input.pointer.y == parked.y, "unmapped physical R-stick moved pointer");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 24000), "remapped pointer joystick");
        gyro_frame(0, 0);
        check(input.pointer.x > parked.x && !ram[22], "mapped L-stick could not reposition pointer while hovering");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0) &&
              SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0), "release remapped joystick");
        settings.set_core_binding(input.binding_core, 19, "", false, true);
        settings.set_core_binding(input.binding_core, 23, "", false, true);
        gyro_frame(0, 0);
        // Joystick-only mode must retain the original action instead of
        // consuming it for a POINTER input that the core would ignore.
        core.active_options["melonds_touch_mode"] = "joystick";
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, true);
        check(!input.motion_pad && !ram[22] &&
              input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R3),
              "joystick-only mode lost its touch action");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 24000), "stock joystick-only cursor");
        frame();
        check(input.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_RIGHT, RETRO_DEVICE_ID_ANALOG_X) == 24000,
              "joystick-only mode lost its pointer movement");
        check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_RIGHTX, 0), "stock joystick-only neutral");
        stick_click(SDL_GAMEPAD_BUTTON_RIGHT_STICK, false);
        core.active_options.erase("melonds_touch_mode");
        frame();
        settings.set_value("ds_motion_pointer", false, true); frame();
        // Return to the unchanged mouse/focus/keyboard regression path.
        core.active_options["melonds_screen_layout1"] = "top-bottom";
        core.active_options["melonds_screen_gap"] = "0";
        core.av.geometry = {256, 384, 256, 384, 2.f / 3};
        video.rotation = 0;
        move(480, 480); press(true); frame();
        check(ram[22], "mouse touch not restored before focus test");
        auto other = SDL_CreateWindow("Focus-loss fixture", 80, 80, 0);
        check(other && SDL_RaiseWindow(other), "second window focus"); pump(other);
        frame(); check(!ram[22], "background window accepted mouse touch");
        SDL_DestroyWindow(other);
        check(SDL_HideWindow(video.window) && SDL_ShowWindow(video.window), "remap window after focus loss");
        check(SDL_RaiseWindow(video.window), "restore focus"); pump(video.window);
        check(SDL_GetWindowFlags(video.window) & SDL_WINDOW_INPUT_FOCUS, "restored window not focused");
        move(480, 480); press(false); frame();
        press(true);
        input.resume_block = true; frame(); check(!ram[22], "held mouse click leaked after refocus");
        press(false);
        frame(); check(!input.resume_block, "mouse release did not unblock");
        press(true);
        frame(); check(ram[22], "new mouse touch not restored");
        input.release_keys();
        check(!input.pointer.pressed, "pause did not release mouse touch");
        press(false);
        // Real keyboard state, not SDL_PushEvent-only simulation. General keys
        // feed P1 before core mapping; PC98 must bypass that layer completely.
        auto send_key = reinterpret_cast<int (*)(void*, unsigned, int, unsigned long)>(dlsym(xtest, "XTestFakeKeyEvent"));
        auto keycode = reinterpret_cast<unsigned char (*)(void*, unsigned long)>(dlsym(xtest, "XKeysymToKeycode"));
        check(send_key && keycode, "XTest keyboard functions");
        unsigned x_code = keycode(display, 'x'), c_code = keycode(display, 'c');
        check(x_code && c_code, "XTest keyboard codes");
        struct KeyGuard {
            void* display; decltype(send_key) send; unsigned x, c;
            ~KeyGuard() { send(display, x, false, 0); send(display, c, false, 0); }
        } keyguard{display, send_key, x_code, c_code};
        settings.set_keyboard_binding(0, "x"); settings.set_keyboard_binding(8, "none");
        settings.set_core_binding(input.binding_core, 0, "north");
        check(send_key(display, x_code, true, 0), "physical mapped keyboard press"); frame();
        check(input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X) &&
              !input.state(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_X) && ram[31],
              "physical keyboard did not merge into P1 before mapping or lost direct keyboard state");
        check(send_key(display, x_code, false, 0), "physical mapped keyboard release"); frame();
        auto pc98 = temporary.path / "np2kai_libretro.so";
        fs::create_symlink(fs::absolute(argv[1]), pc98);
        settings.set_core_binding("np2kai_libretro.so", 1, "c");
        core.load(pc98, game);
        settings.set_value("ds_motion_pointer", true, true);
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(send_key(display, x_code, true, 0), "physical PC98 keyboard press"); frame();
        check(ram[31] && !input.buttons[0], "PC98 direct keyboard passed through general RetroPad bindings");
        check(!input.motion_pad && !SDL_GamepadSensorEnabled(input.pads[0], SDL_SENSOR_GYRO),
              "DS motion preference enabled gyro for a different core");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, true), "PC98 mapped controller key"); frame();
        check(ram[30] && ram[31], "PC98 controller and physical keyboard did not merge");
        check(send_key(display, c_code, true, 0), "physical PC98 shared key"); frame();
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, false), "PC98 controller key release"); frame();
        check(ram[30] && ram[31], "controller release cancelled a physical key");
        check(send_key(display, c_code, false, 0) && send_key(display, x_code, false, 0), "physical key release"); frame();
        check(!ram[30] && !ram[31], "physical or mapped keyboard key stuck");
        input.removed(id); SDL_DetachVirtualJoystick(id);
        frame(); check(!ram[22], "unplug left stylus down");
        core.unload();
        check(!input.ds_touch.enabled && !input.pointer.pressed, "unload left DS input active");
        std::cout << "PASS: mouse/gyro → core pointer, ignored controller touchpad, layouts, focus/resume, keyboard remapping/PC98 isolation and unplug\n";
    } catch (const std::exception& e) {
        std::cerr << "Pointer runtime test: " << e.what() << '\n'; return 1;
    }
}
