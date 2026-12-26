#include "runtime.hpp"
#include "test_support.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>

Core* Core::current = nullptr;
static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

int main() {
    try {
        test::Environment environment;
        auto root = (fs::temp_directory_path() / "lilt-bindings-XXXXXX").string();
        check(mkdtemp(root.data()), "temporary directory");
        struct Temp { fs::path path; ~Temp() { std::error_code e; fs::remove_all(path, e); } } temp{root};
        check(SDL_Init(SDL_INIT_GAMEPAD), "SDL initialization");
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(temp.path);
        Input input; input.binding_settings = &settings; input.binding_core = "test_libretro.so";
        auto clear = [&] { input.release_keys(); input.resume_block = false; };
        auto pressed = [&](unsigned p, unsigned b) { return input.state(p, RETRO_DEVICE_JOYPAD, 0, b); };
        check(binding_ids.size() == 24 && binding_index("guide") == -1, "RetroPad source inventory");
        for (const auto& key : binding_keys()) check(Input::key_code(key.id) != RETROK_UNKNOWN, "keyboard list/code mismatch");
        // All source/destination combinations; every slot shares the same map.
        for (unsigned source = 0; source < 24; ++source) {
            for (unsigned destination = 0; destination < 24; ++destination) {
                settings.core_bindings = Json::object();
                for (unsigned b = 0; b < 24; ++b) settings.set_core_binding(input.binding_core, b, "none");
                settings.set_core_binding(input.binding_core, source, binding_ids[destination]);
                clear();
                for (unsigned p = 0; p < 8; ++p) {
                    if (source < 12 || source == 14 || source == 15) input.buttons[p] = uint16_t(1u << source);
                    else if (source < 14) input.axes[p][source - 8] = 12345;
                    else {
                        unsigned direction = (source - 16) % 4, stick = (source - 16) / 4;
                        input.axes[p][stick * 2 + (direction < 2 ? 1 : 0)] = direction % 2 ? 12345 : -12345;
                    }
                }
                input.apply_bindings();
                for (unsigned p = 0; p < 8; ++p) {
                    int expected = source < 12 || source == 14 || source == 15 ? 32767 : 12345;
                    check(destination >= 16 || bool(pressed(p, destination)) == (expected >= 16384), "digital mapped destination");
                    if (destination < 16)
                        check(input.state(p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_BUTTON, destination) == expected,
                              "analog button strength was quantized");
                    if (destination == 12 || destination == 13)
                        check(input.axes[p][destination - 8] == expected, "analog trigger strength");
                    if (destination >= 16) {
                        unsigned direction = (destination - 16) % 4, stick = (destination - 16) / 4;
                        check(input.axes[p][stick * 2 + (direction < 2 ? 1 : 0)] ==
                              (direction % 2 ? expected : -expected), "directional analog strength");
                    }
                }
            }
        }
        settings.core_bindings = Json::object();
        settings.set_core_binding(input.binding_core, 19, "south");
        for (int magnitude : {0, 1, 16000, 16383, 16384, 16385, 32767}) {
            clear(); input.axes[0][0] = int16_t(magnitude); input.apply_bindings();
            check(bool(pressed(0, 0)) == (magnitude >= 16384), "halfway digital threshold");
            check(input.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_BUTTON, 0) == magnitude,
                  "analog strength lost at digital threshold");
        }
        settings.core_bindings = Json::object();
        settings.set_core_binding(input.binding_core, 12, "south");
        settings.set_core_binding(input.binding_core, 19, "south");
        clear(); input.axes[0][4] = 10000; input.axes[0][0] = 12000; input.apply_bindings();
        check(!pressed(0, 0) &&
              input.state(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_BUTTON, 0) == 12000,
              "weak shared sources were added instead of taking maximum");
        settings.set_core_binding(input.binding_core, 12, "l_left");
        settings.set_core_binding(input.binding_core, 19, "l_right");
        clear(); input.axes[0][4] = 10000; input.axes[0][0] = 20000; input.apply_bindings();
        check(input.axes[0][0] == 10000, "unequal opposing directions did not retain the difference");
        settings.core_bindings = Json::object();
        settings.set_core_binding(input.binding_core, 0, "r2");
        settings.set_core_binding(input.binding_core, 1, "r2");
        clear(); input.buttons[0] = 3; input.apply_bindings();
        check(input.axes[0][5] == 32767, "many-to-one maximum");
        clear(); input.buttons[0] = 2; input.apply_bindings();
        check(input.axes[0][5] == 32767, "one source release released another");
        settings.set_core_binding(input.binding_core, 0, "l_left");
        settings.set_core_binding(input.binding_core, 1, "l_right");
        clear(); input.buttons[0] = 3; input.apply_bindings();
        check(input.axes[0][0] == 0, "opposing analog directions did not cancel");
        settings.core_bindings = Json::object();
        settings.set_keyboard_binding(0, "k");
        settings.set_core_binding(input.binding_core, 0, "north");
        clear(); input.keys[RETROK_k] = true; input.apply_bindings();
        check(pressed(0, 9) && !pressed(0, 0) && !pressed(1, 9) && input.keys[RETROK_k],
              "keyboard did not merge into P1 before core mapping or damaged direct keyboard");
        settings.set_keyboard_binding(19, "d"); // L-Stick Right.
        clear(); input.keys[RETROK_d] = true; input.apply_bindings();
        check(input.axes[0][0] == 32767, "keyboard to analog direction");
        settings.activate_game(temp.path / "keyboard.test");
        settings.set_keyboard_binding(0, "j", false, true);
        clear(); input.keys[RETROK_k] = true; input.apply_bindings();
        check(!pressed(0, 9), "game keyboard override did not mask global key");
        clear(); input.keys[RETROK_j] = true; input.apply_bindings();
        check(pressed(0, 9) && !pressed(1, 9), "game keyboard key was not routed through P1 core mapping");
        settings.set_keyboard_binding(0, "none", false, true);
        clear(); input.keys[RETROK_j] = input.keys[RETROK_k] = true; input.apply_bindings();
        check(!pressed(0, 9), "game Unmapped did not suppress keyboard input");
        settings.set_keyboard_binding(0, "", true, true);
        clear(); input.keys[RETROK_k] = true; input.apply_bindings();
        check(pressed(0, 9), "game Default did not restore global keyboard input");
        settings.set_keyboard_binding(0, "j", false, true);
        settings.activate_game(temp.path / "other-keyboard.test");
        clear(); input.keys[RETROK_k] = true; input.apply_bindings();
        check(pressed(0, 9), "keyboard profile leaked into another game");
        settings.activate_game({});
        for (const auto& key : {"f10", "f11", "escape", "guide"}) {
            bool rejected = false;
            try { settings.set_keyboard_binding(0, key); } catch (...) { rejected = true; }
            check(rejected, "reserved keyboard binding accepted");
        }
        settings.set_keyboard_binding(0, "none");
        clear(); input.keys[RETROK_z] = true; input.apply_bindings();
        check(!input.buttons[0] && input.keys[RETROK_z], "unmapped keyboard input consumed direct keyboard");
        settings.activate_game(temp.path / "game.test");
        settings.set_core_binding(input.binding_core, 0, "east");
        check(settings.core_binding(input.binding_core, 0) == "east", "core inheritance");
        settings.set_core_binding(input.binding_core, 0, "none", true);
        settings.set_core_binding(input.binding_core, 1, "north", true);
        settings.set_core_binding(input.binding_core, 0, "west");
        check(settings.core_binding(input.binding_core, 0) == "none" &&
              settings.core_binding(input.binding_core, 1) == "north" &&
              settings.core_binding(input.binding_core, 8) == "east", "per-input game override");
        settings.set_core_binding(input.binding_core, 0, "", true, true);
        check(settings.core_binding(input.binding_core, 0) == "west" &&
              settings.binding_overridden(input.binding_core, 1), "Default erased unrelated override");
        check(settings.core_binding("another.so", 0) == "south", "core mapping leaked");
        settings.write(); Settings saved(temp.path); saved.activate_game(temp.path / "game.test");
        check(saved.core_binding(input.binding_core, 0) == "west" &&
              saved.core_binding(input.binding_core, 1) == "north" &&
              saved.keyboard_binding(19) == "d", "mapping persistence");
        saved.activate_game(temp.path / "other.test");
        check(saved.core_binding(input.binding_core, 1) == "west", "game mapping leaked");
        input.pc98 = true; input.binding_core = "np2kai_libretro.so";
        settings.set_keyboard_binding(0, "a");
        settings.set_core_binding(input.binding_core, 0, "b");
        settings.set_core_binding(input.binding_core, 1, "b");
        settings.set_core_binding(input.binding_core, 8, "none");
        clear(); input.keys[RETROK_a] = input.keys[RETROK_x] = true;
        input.buttons[7] = 1; input.apply_bindings();
        check(input.keys[RETROK_a] && input.keys[RETROK_x] && input.keys[RETROK_b] &&
              !input.keys[RETROK_z] && !input.buttons[7], "PC98 keyboard isolation or shared-controller mapping");
        clear(); input.buttons[0] = (1u << 4) | (1u << 8); input.apply_bindings();
        check(input.keys[RETROK_KP8] && !input.keys[RETROK_UP] && !input.keys[RETROK_x],
              "PC98 keypad defaults or explicit Unmapped");
        settings.set_core_binding(input.binding_core, 2, "escape");
        bool rejected = false;
        try { settings.set_core_binding(input.binding_core, 0, "f10"); } catch (...) { rejected = true; }
        check(rejected, "PC98 reserved key accepted");
        settings.set_core_binding(input.binding_core, 19, "c");
        for (int magnitude : {1, 16383, 16384, 32767}) {
            clear(); input.axes[0][0] = int16_t(magnitude); input.apply_bindings();
            check(input.keys[RETROK_c] == (magnitude >= 16384), "PC98 halfway keyboard threshold");
        }
        std::cout << "PASS: all 24x24 bindings on eight slots, analog strengths, merge/cancel, keyboard/PC98 isolation, inheritance and persistence\n";
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
