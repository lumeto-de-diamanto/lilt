#include "menu.hpp"
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

static void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

// Exercise actual dropdown commits as well as direct runtime changes.
struct Navigation {
    Menu& menu;
    void frame() {
        // Gameplay routing probes intentionally press Start/Back on other pads;
        // don't replay their queued button events as menu navigation.
        SDL_FlushEvents(SDL_EVENT_GAMEPAD_AXIS_MOTION, SDL_EVENT_GAMEPAD_BUTTON_UP);
        menu.events(); menu.update_fonts();
        ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplSDL3_NewFrame();
        ImGui::GetIO().AddMousePosEvent(-1000, -1000);
        ImGui::NewFrame(); menu.draw(); ImGui::Render();
    }
    Json state() { return menu.diagnostics(); }
    void key(SDL_Scancode code) {
        SDL_Event event{}; event.type = SDL_EVENT_KEY_DOWN; event.key.scancode = code; event.key.down = true;
        SDL_PushEvent(&event);
        event.type = SDL_EVENT_KEY_UP; event.key.down = false; SDL_PushEvent(&event); frame();
    }
    void choose(const std::string& id) {
        auto ids = state()["ids"];
        for (size_t n = 0; n <= ids.size(); ++n) {
            if (state()["selection"] == id) { key(SDL_SCANCODE_RETURN); return; }
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("Missing menu row: " + id + " in " + state().dump());
    }
    void choice(const std::string& label) {
        auto options = state()["dropdown"];
        auto found = std::find(options.begin(), options.end(), Json(label));
        check(found != options.end(), "Missing choice: " + label);
        for (size_t n = 0; n <= options.size(); ++n) {
            if (state()["dropdown_selection"] == found - options.begin()) { key(SDL_SCANCODE_RETURN); return; }
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("Unreachable choice: " + label);
    }
    void system(bool per_game = false) {
        menu.pause(true); frame();
        if (per_game) choose("pergame");
        choose("console");
    }
};

int main(int argc, char** argv) {
    try {
        check(argc == 2, "usage: multitap_tests multitap_libretro.so");
        auto name = (fs::temp_directory_path() / "lilt-multitap-XXXXXX").string();
        auto directory = mkdtemp(name.data()); check(directory, "create test directory");
        struct DirectoryGuard {
            fs::path path;
            ~DirectoryGuard() { std::error_code error; fs::remove_all(path, error); }
        } temporary{directory};
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(temporary.path); settings.fullscreen = false;
        Video video(settings, true); Input input; Core core(settings, video, input);
        ImGui::CreateContext(); ImGui::GetIO().IniFilename = nullptr;
        check(ImGui_ImplSDL3_InitForOpenGL(video.window, video.frontend), "SDL backend");
        check(ImGui_ImplOpenGL3_Init("#version 330 core"), "GL backend");
        struct UIGuard {
            ~UIGuard() { ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext(); }
        } ui;
        Menu menu(settings, video, input, core); Navigation nav{menu};
        std::array<SDL_JoystickID, 8> ids{};
        for (unsigned p = 0; p < ids.size(); ++p) {
            SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
            desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "Lilt multitap test pad";
            desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
            desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
            desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
            ids[p] = SDL_AttachVirtualJoystick(&desc); check(ids[p], "attach virtual pad");
            SDL_UpdateGamepads(); input.added(ids[p]);
            check(input.pads[p] && SDL_GetGamepadID(input.pads[p]) == ids[p], "player slot allocation");
        }
        constexpr std::array<SDL_GamepadButton, 8> buttons{{
            SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_BACK, SDL_GAMEPAD_BUTTON_START,
            SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT}};
        std::array<unsigned, 8> expected{};
        for (unsigned p = 0; p < 8; ++p) expected[p] = 1u << p;
        auto press = [&](bool down) {
            for (unsigned p = 0; p < 8; ++p)
                check(SDL_SetJoystickVirtualButton(SDL_GetGamepadJoystick(input.pads[p]), buttons[p], down), "virtual press");
            SDL_UpdateGamepads();
        };
        auto load = [&](const std::string& system, const std::string& game) {
            auto path = temporary.path / system;
            if (!fs::exists(path)) fs::create_symlink(fs::absolute(argv[1]), path);
            auto content = temporary.path / game; std::ofstream(content) << "fixture";
            core.load(path, content); core.run();
        };
        auto ram = [&] { return static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM)); };
        auto device = [&](unsigned p) {
            unsigned result = 0;
            for (unsigned b = 0; b < 4; ++b) result |= unsigned(ram()[p * 4 + b]) << (b * 8);
            return result;
        };
        auto route = [&](unsigned active) {
            input.resume_block = false; press(true); core.run();
            check(ram()[64] == active, "wrong active player count");
            for (unsigned p = 0; p < 8; ++p) {
                unsigned mask = ram()[32 + p * 2] | (unsigned(ram()[33 + p * 2]) << 8);
                check(mask == (p < active ? expected[p] : 0), "routing mismatch for player " + std::to_string(p + 1));
            }
            press(false); core.run();
        };
        constexpr auto standard = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 12);
        constexpr auto digital = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 5);
        constexpr auto analog = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 13);
        const std::string mode = "swanstation_ControllerPorts_MultitapMode";
        load("mesen_libretro.so", "auto-four.nes");
        for (unsigned p = 0; p < 5; ++p) check(device(p) == RETRO_DEVICE_JOYPAD, "NES Auto not preserved");
        route(4);
        nav.system(); nav.choose("nes_multitap"); nav.choice("Off (two players)");
        core.run(); route(2);
        check(device(0) == standard && device(2) == RETRO_DEVICE_NONE && device(4) == RETRO_DEVICE_NONE, "NES Off devices");
        nav.system(true); nav.choose("nes_multitap"); nav.choice("Four Score (four players)");
        core.run(); route(4);
        check(settings.nes_multitap == "off" && device(3) == standard, "NES profile or advertised subtype");
        settings.set_value("nes_multitap", "auto"); core.configure_controllers(); route(4);
        check(settings.value("nes_multitap") == "four_score", "general NES setting displaced profile");
        settings.set_value("nes_multitap", "off");
        nav.system(true); nav.choose("nes_multitap"); nav.choice("Famicom 4-player adapter");
        core.run(); route(4); check(ram()[65] == 1, "Famicom expansion not connected");
        nav.system(true); nav.choose("nes_multitap"); nav.choice("Default (Off (two players))");
        core.run(); route(2); check(!settings.overridden("nes_multitap"), "NES inheritance");
        settings.set_value("nes_multitap", "auto"); core.configure_controllers(); route(4);
        core.unload(); load("mesen_libretro.so", "standard.nes"); route(2);
        settings.set_value("nes_multitap", "four_score", true); core.configure_controllers(); route(4);
        settings.write(); core.unload(); load("mesen_libretro.so", "standard.nes"); route(4);
        core.reset(); core.run(); route(4);
        input.swap_players(0, 3); std::swap(expected[0], expected[3]);
        // The physical buttons keep their identities when player slots are swapped.
        for (unsigned p = 0; p < 8; ++p) {
            auto joy = SDL_GetJoystickFromID(ids[p]);
            check(SDL_SetJoystickVirtualButton(joy, buttons[p], true), "swap press");
        }
        input.resume_block = false; SDL_UpdateGamepads(); core.run();
        check(ram()[32] == 8 && ram()[38] == 1, "multitap player reassignment");
        for (unsigned p = 0; p < 8; ++p) SDL_SetJoystickVirtualButton(SDL_GetJoystickFromID(ids[p]), buttons[p], false);
        input.swap_players(0, 3); std::swap(expected[0], expected[3]); SDL_UpdateGamepads();
        core.unload(); load("swanstation_libretro.so", "ps1.cue"); route(2);
        check(device(0) == digital && device(2) == RETRO_DEVICE_NONE, "PS1 default devices");
        for (unsigned p = 0; p < 2; ++p) {
            auto key = "ps1_controller_" + std::to_string(p);
            for (const std::string label : {"DualShock — Force analog", "DualShock", "Digital"}) {
                nav.system(); nav.choose(key); nav.choice(label); core.run();
                check(device(p) == (label == "Digital" ? digital : analog) &&
                      ram()[66 + p] == (label == "DualShock — Force analog") &&
                      device(1 - p) == digital, "global combined PS1 mode delivery/isolation");
            }
            nav.system(true); nav.choose(key); nav.choice("DualShock — Force analog"); core.run();
            settings.set_value(key, "dualshock"); core.refresh_options(); core.configure_controllers(); core.run();
            check(device(p) == analog && ram()[66 + p] == 1, "profile mode did not pin force analog");
            settings.write(); core.reset(); core.run();
            check(device(p) == analog && ram()[66 + p] == 1, "combined mode lost on reset");
            core.unload(); load("swanstation_libretro.so", "ps1.cue");
            check(device(p) == analog && ram()[66 + p] == 1, "combined mode lost on reload");
            nav.system(true); nav.choose(key); nav.choice("Default (DualShock)"); core.run();
            check(device(p) == analog && ram()[66 + p] == 0 && !settings.overridden(key),
                  "combined PS1 Default did not restore both inherited settings");
            nav.system(); nav.choose(key); nav.choice("Digital"); core.run();
        }
        // A core without an advertised DualShock must reject the whole change.
        {
            auto controllers = core.controllers;
            auto& p1 = core.controllers[0];
            p1.erase(std::remove_if(p1.begin(), p1.end(), [](const auto& item) {
                return (item.second & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG;
            }), p1.end());
            nav.system(); auto notices = nav.state()["notifications"].get<unsigned>();
            nav.choose("ps1_controller_0"); nav.choice("DualShock — Force analog"); core.run();
            check(device(0) == digital && ram()[66] == 0 && settings.general_value("ps1_controller_0") == "digital" &&
                  nav.state()["notifications"].get<unsigned>() == notices + 1 && menu.menu,
                  "unsupported combined mode did not roll back both settings");
            core.controllers = controllers;
        }
        for (const std::string value : {"Port1Only", "Port2Only", "BothPorts", "Disabled"}) {
            core.change_option(mode, value); core.run(); route(value == "BothPorts" ? 8 : value == "Disabled" ? 2 : 5);
        }
        nav.system(); nav.choose(mode); nav.choice("Enable on Port 2 Only"); core.run(); route(5);
        nav.system(true); nav.choose(mode); nav.choice("Enable on Ports 1 and 2"); core.run(); route(8);
        check(settings.options.at(mode) == "Port2Only", "PS1 profile leaked globally");
        core.change_option(mode, "Disabled"); core.run(); route(8);
        check(core.active_options.at(mode) == "BothPorts", "general PS1 setting displaced profile");
        core.change_option(mode, "Port2Only");
        core.set_ps1_analog(0, true); core.run();
        check(device(0) == analog && device(1) == digital && device(7) == digital, "PS1 analog preference disturbed extra players");
        auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
        SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, -20000); SDL_UpdateGamepads(); core.run();
        check(int16_t(unsigned(ram()[48]) | (unsigned(ram()[49]) << 8)) == -20000, "PS1 multitap analog routing");
        SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0); SDL_UpdateGamepads();
        settings.write(); core.reset(); core.run(); route(8);
        core.unload(); load("swanstation_libretro.so", "ps1.cue"); route(8);
        check(device(0) == analog, "PS1 reload lost DualShock");
        nav.system(true); nav.choose(mode); nav.choice("Default (Enable on Port 2 Only)"); core.run(); route(5);
        check(!settings.overridden(mode, true), "PS1 inheritance");
        // Native port options remain accessible, without duplicate controller controls.
        menu.pause(true); nav.frame(); nav.choose("console"); nav.choose("category:port");
        auto raw_ids = nav.state()["ids"];
        check(std::find(raw_ids.begin(), raw_ids.end(), Json("swanstation_Controller1_ForceAnalog")) == raw_ids.end() &&
              std::find(raw_ids.begin(), raw_ids.end(), Json("swanstation_Controller2_ForceAnalog")) == raw_ids.end() &&
              std::find(raw_ids.begin(), raw_ids.end(), Json(mode)) == raw_ids.end(),
              "native port options expose duplicate controller controls");
        nav.choose("swanstation_Controller_AnalogCombo"); nav.choice("Disabled"); core.run(); route(5);
        check(core.active_options.at("swanstation_Controller_AnalogCombo") == "0", "native port option was lost");
        nav.choose("back"); nav.choose(mode);
        nav.choice("Enable on Ports 1 and 2"); core.run(); route(8);
        core.unload(); load("swanstation_libretro.so", "other.cue"); route(8);
        core.change_option(mode, "Disabled"); core.run(); core.unload();
        load("swanstation_libretro.so", "limited.cue");
        nav.system(); auto notices = nav.state()["notifications"].get<unsigned>();
        nav.choose(mode); nav.choice("Enable on Ports 1 and 2"); core.run(); route(2);
        check(settings.options.at(mode) == "Disabled" && menu.menu &&
              nav.state()["notifications"].get<unsigned>() == notices + 1, "unsupported mode rollback/non-modal error");
        core.unload(); settings.ps1_analog = {false, false};
        load("bsnes_hd_beta_libretro.so", "snes.sfc"); route(2);
        nav.system(); nav.choose("multitap"); nav.choice("On"); core.run(); route(5);
        check(device(1) == RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 55), "SNES port-2 multitap changed");
        check(settings.nes_multitap == "auto", "SNES touched NES adapter");
        core.unload();
        Settings saved(temporary.path); saved.activate_game(temporary.path / "standard.nes");
        check(saved.value("nes_multitap") == "four_score" && saved.multitap, "multitap settings persistence");
        for (auto id : ids) { input.removed(id); SDL_DetachVirtualJoystick(id); }
        std::cout << "PASS: NES adapters, PS1 2/5/8-player routing, SNES, dropdowns, profiles, reset/reload and rollback\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Multitap test: " << e.what() << '\n'; return 1;
    }
}
