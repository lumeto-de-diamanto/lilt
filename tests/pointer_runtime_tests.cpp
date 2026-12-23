// Runs only on a disposable Xvfb display; never moves/clicks the user's pointer.
#include "runtime.hpp"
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
        check(argc == 2 && std::getenv("LILT_TEST_ISOLATED_X11"), "run through tests/smoke.py or isolated Xvfb");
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
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(send_key(display, x_code, true, 0), "physical PC98 keyboard press"); frame();
        check(ram[31] && !input.buttons[0], "PC98 direct keyboard passed through general RetroPad bindings");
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
        std::cout << "PASS: mouse → core pointer, ignored controller touchpad, layouts, focus/resume, keyboard remapping/PC98 isolation and unplug\n";
    } catch (const std::exception& e) {
        std::cerr << "Pointer runtime test: " << e.what() << '\n'; return 1;
    }
}
