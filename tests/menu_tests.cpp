#include "menu_harness.hpp"
#include <fcntl.h>
#include <iostream>

static std::optional<Uint64> notification_clock;
extern "C" Uint64 SDLCALL __real_SDL_GetTicksNS();
extern "C" Uint64 SDLCALL __wrap_SDL_GetTicksNS() {
    return notification_clock ? *notification_clock : __real_SDL_GetTicksNS();
}
static std::map<SDL_JoystickID, std::pair<SDL_PowerState, int>> power_reports;
extern "C" SDL_PowerState SDLCALL __real_SDL_GetGamepadPowerInfo(SDL_Gamepad*, int*);
extern "C" SDL_PowerState SDLCALL __wrap_SDL_GetGamepadPowerInfo(SDL_Gamepad* pad, int* percent) {
    auto found = power_reports.find(SDL_GetGamepadID(pad));
    if (found == power_reports.end()) return __real_SDL_GetGamepadPowerInfo(pad, percent);
    if (percent) *percent = found->second.second;
    return found->second.first;
}
static bool fail_audio_resume = false;
extern "C" bool SDLCALL __real_SDL_ResumeAudioStreamDevice(SDL_AudioStream*);
extern "C" bool SDLCALL __wrap_SDL_ResumeAudioStreamDevice(SDL_AudioStream* stream) {
    if (fail_audio_resume) return SDL_SetError("fixture failure");
    return __real_SDL_ResumeAudioStreamDevice(stream);
}
static std::array<Uint16, 2> motors{};
static bool rumble(void*, Uint16 strong, Uint16 weak) { motors = {strong, weak}; return true; }

using test::require;

static void start_rumble() {
    retro_rumble_interface interface{};
    require(Core::environment_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &interface) &&
            interface.set_rumble_state &&
            interface.set_rumble_state(0, RETRO_RUMBLE_STRONG, 12000) &&
            interface.set_rumble_state(0, RETRO_RUMBLE_WEAK, 6000) &&
            motors == std::array<Uint16, 2>{12000, 6000}, "core rumble did not reach both motors");
}

static SDL_JoystickID attach(MenuHarness& h) {
    SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "fixture controller";
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.Rumble = rumble;
    auto id = SDL_AttachVirtualJoystick(&desc);
    require(id, "attach controller"); h.frame(); return id;
}
static unsigned slot(MenuHarness& h, SDL_JoystickID id) {
    for (unsigned p = 0; p < h.input.pads.size(); ++p)
        if (h.input.pads[p] && SDL_GetGamepadID(h.input.pads[p]) == id) return p;
    throw std::runtime_error("controller lost its assignment");
}
static size_t notices(MenuHarness& h) { return h.state()["notifications"].get<size_t>(); }
static void error_notice(MenuHarness& h, size_t before, int player = -1) {
    auto current = h.state();
    require(current["notifications"].get<size_t>() > before &&
            current["notification_details"].back()["error"].get<bool>() &&
            current["notification_details"].back()["player"] == player &&
            current["notification_remaining"].back().get<double>() > 0,
            "missing usable error notification or incorrect player attribution");
}
static void battery(MenuHarness& h, SDL_JoystickID id, SDL_PowerState state, int percent) {
    power_reports[id] = {state, percent};
    SDL_Event event{}; event.type = SDL_EVENT_JOYSTICK_BATTERY_UPDATED;
    event.jbattery.which = id; event.jbattery.state = state; event.jbattery.percent = percent;
    require(SDL_PushEvent(&event), "push battery update"); h.frame();
}

static void navigation_tests(MenuHarness& h) {
    require(h.has("start") && !h.has("reset") && !h.has("resume"), "unloaded actions");
    auto ids = h.state()["ids"];
    h.key(SDL_SCANCODE_UP); require(h.state()["selection"] == ids.back(), "navigation does not wrap upward");
    h.key(SDL_SCANCODE_DOWN); require(h.state()["selection"] == ids.front(), "navigation does not wrap downward");
    h.click_row("controllers");
    require(h.has("player0") && h.has("back"), "mouse navigation");
    auto depth = h.state()["history_depth"].get<unsigned>();
    h.click_row("back");
    require(h.has("start") && h.state()["history_depth"].get<unsigned>() < depth, "mouse back navigation");
    h.display();
    bool original = h.settings.fps;
    h.click_row("fps"); h.click_choice(!original);
    require(h.settings.fps != original && Settings(h.settings.root).fps == !original, "mouse setting persistence");
    h.choose("fps"); h.key(SDL_SCANCODE_DOWN); h.key(SDL_SCANCODE_LEFT);
    require(h.settings.fps == !original && h.state()["dropdown_values"].empty(), "cancel changed the setting");
    h.choose("fps"); h.click(1, 1);
    require(h.state()["dropdown_values"].empty() && h.settings.fps == !original, "outside click did not cancel");
    h.choose("fps"); h.choice(original);
    h.main(); h.choose("settings"); h.choose("controller-settings");
    h.choose("pause_on_controller_disconnect"); h.choice(false);
    require(!Settings(h.settings.root).pause_on_controller_disconnect, "disconnect policy persistence");
    h.choose("pause_on_controller_disconnect"); h.choice(true);
    h.choose("keyboard-mapping"); h.choose("keybinding:l_up");
    auto values = h.state()["dropdown_values"];
    for (const char* reserved : {"f10", "f11", "escape"})
        require(std::find(values.begin(), values.end(), Json(reserved)) == values.end(), "reserved shortcut is bindable");
    h.choice("k");
    require(Settings(h.settings.root).keyboard_binding(16) == "k", "keyboard mapping did not persist");
    h.choose("keybinding:l_up"); h.choice(nullptr);
    h.choose("keybinding:r_right"); h.key(SDL_SCANCODE_UP);
    auto navigation = h.navigation();
    for (bool focus : {false, true, false, true}) {
        h.focus_event(focus);
        require(h.navigation() == navigation && h.menu.menu, "focus changed a paused navigation session");
    }
    h.key(SDL_SCANCODE_LEFT); h.choose("back");
    require(h.state()["selection"] == "keyboard-mapping", "back lost its parent selection");
    h.main(); h.choose("settings"); h.choose("directories");
    for (const char* key : {"cores", "games", "data", "system", "saves"}) {
        h.focus(key); auto before = h.navigation();
        h.choose(key);
        require(h.state()["selection"] == "parent", "directory picker did not default to its parent action");
        auto picker_depth = h.state()["history_depth"];
        h.choose("parent");
        require(h.state()["selection"] == "parent", "directory picker traversal lost its default selection");
        require(h.state()["history_depth"] == picker_depth, "directory traversal created an extra back step");
        h.choose("back");
        require(h.navigation() == before, "directory picker did not restore parent navigation");
    }
    h.main();
}

static void browser_tests(MenuHarness& h, const fs::path& games, const fs::path& fixture) {
    h.choose("start");
    require(h.state()["selection"] == "parent", "game browser did not default to its parent action");
    require(h.has((games / "Standalone.bin").string()), "standalone BIN file was hidden");
    for (const char* file : {"cover.png", "settings.cfg", "save.srm", "save.sav", "clock.rtc", ".hidden.menu"})
        require(!h.has((games / file).string()), "hidden or sidecar file was offered as a game");
    auto depth = h.state()["history_depth"];
    h.choose((games / "folder").string());
    require(h.state()["selection"] == "parent", "empty directory did not default to its parent action");
    h.key(SDL_SCANCODE_RETURN);
    require(h.has((games / "folder").string()) && h.state()["selection"] == "parent",
            "default browser action did not return to the parent directory");
    require(h.state()["history_depth"] == depth, "browser traversal created extra back steps");
    auto last = (games / "Other29.menu").string();
    h.focus(last);
    require(h.state()["row_bounds"].contains(last), "keyboard navigation did not reveal the selected file");
    h.choose(last); h.choose("back");
    require(h.state()["selection"] == last, "browser lost selection on return from core picker");
    auto old_cores = h.settings.cores;
    h.settings.cores = games / "absent-cores";
    auto before = h.navigation(); auto warnings = notices(h);
    h.choose(last);
    require(h.navigation() == before, "failed core picker did not restore browser navigation");
    error_notice(h, warnings); h.settings.cores = old_cores;

    // The chosen installed core must be remembered, without loading other cores.
    auto game = games / "Alpha.menu";
    h.choose(game.string());
    require(h.has(fixture.string()), "installed core was not offered");
    auto broken = fixture.parent_path() / "broken_libretro.so";
    test::write(broken, "not a library");
    h.choose("back"); h.choose(game.string());
    auto remembered = h.settings.preferred_cores;
    warnings = notices(h); h.choose(broken.string());
    require(!h.core.loaded && h.menu.menu && h.settings.preferred_cores == remembered, "failed launch changed preferences");
    error_notice(h, warnings);
    h.choose(fixture.string());
    require(h.core.loaded && !h.menu.menu, "browser launch failed");
    h.core.run(); h.main();
    require(Settings(h.settings.root).preferred_cores.at(Settings::game_identity(game)) == fixture.string(),
            "successful launch was not remembered");
}

static void core_ordering_tests(MenuHarness& h, const fs::path& root) {
    auto old_cores = h.settings.cores;
    auto cores = root / "ordering-cores";
    // Synthetic files are listed but never loaded.
    for (const char* file : {"swanstation_libretro.so", "stella2023_libretro.so",
                             "picodrive_libretro.so", "pcsx2_libretro.so",
                             "mupen64plus_next_libretro.so", "dolphin_libretro.so",
                             "Zulu_libretro.so", "aaa_libretro.so", "z_bsnes_libretro.so"})
        test::write(cores / file, "fixture");
    h.settings.cores = cores;
    auto games = h.settings.game_directory;
    auto iso = games / "Ordering.iso", bin = games / "Ordering.bin";
    test::write(iso, "fixture"); test::write(bin, "fixture");
    h.main(); h.choose("start");
    auto check_order = [&](const fs::path& game, const std::vector<std::string>& files) {
        h.choose(game.string());
        std::vector<std::string> expected{"back"};
        for (const auto& file : files) expected.push_back((cores / file).string());
        require(h.state()["ids"] == Json(expected),
                "core picker did not put alphabetized suggestions before alphabetized alternatives");
        require(h.state()["selection"] == expected[1], "core picker did not select its first suggestion");
        h.choose("back");
        require(h.state()["selection"] == game.string(), "core picker lost the selected game on return");
    };
    check_order(iso, {"dolphin_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so",
                      "swanstation_libretro.so", "aaa_libretro.so", "z_bsnes_libretro.so",
                      "mupen64plus_next_libretro.so", "stella2023_libretro.so", "Zulu_libretro.so"});
    check_order(bin, {"mupen64plus_next_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so",
                      "stella2023_libretro.so", "swanstation_libretro.so", "aaa_libretro.so",
                      "z_bsnes_libretro.so", "dolphin_libretro.so", "Zulu_libretro.so"});
    auto identity = Settings::game_identity(iso);
    h.settings.preferred_cores[identity] = (cores / "aaa_libretro.so").string();
    h.choose(iso.string());
    require(h.state()["selection"] == (cores / "aaa_libretro.so").string(),
            "alphabetical ordering overrode the remembered core");
    h.choose("back");
    h.settings.preferred_cores[identity] = (cores / "absent_libretro.so").string();
    h.choose(iso.string());
    require(h.state()["selection"] == (cores / "dolphin_libretro.so").string(),
            "unavailable remembered core did not fall back to the first alphabetical suggestion");
    h.choose("back");
    h.settings.preferred_cores.erase(identity);
    h.settings.cores = old_cores;
    h.main();
}

static void controller_tests(MenuHarness& h, SDL_JoystickID id) {
    require(slot(h, id) == 0, "first virtual controller was not assigned");
    auto messages = h.state()["notification_details"];
    require(std::any_of(messages.begin(), messages.end(), [](const auto& notice) {
        return notice["player"] == 0 && !notice["error"].template get<bool>();
    }), "connection notification attribution");
    h.main(); h.choose("controllers");
    for (unsigned target = 0; target < h.input.pads.size(); ++target) {
        unsigned source = slot(h, id);
        h.move_player(source, target);
        require(slot(h, id) == target && h.state()["selection"] == "player" + std::to_string(target),
                "controller move did not follow the selected destination");
    }
    h.move_player(slot(h, id), 0);
    h.choose("player0"); h.key(SDL_SCANCODE_DOWN); h.key(SDL_SCANCODE_ESCAPE);
    require(slot(h, id) == 0 && h.state()["dropdown_values"].empty(), "cancel changed controller assignment");
    auto second = attach(h);
    h.move_player(0, 1);
    require(slot(h, id) == 1 && slot(h, second) == 0, "occupied slot did not swap controllers");
    h.move_player(1, 0);
    h.choose("player0");
    h.input.removed(id); h.input.swap_players(1, 0);
    auto before = notices(h); h.choice(7);
    require(slot(h, second) == 0 && !h.input.pads[7], "stale move reassigned a replacement controller");
    error_notice(h, before);
    h.input.added(id); h.main(); h.choose("controllers");
    h.move_player(slot(h, id), 0);
    h.choose("player0");
    require(SDL_DetachVirtualJoystick(second), "detach move target"); h.frame();
    require(h.state()["dropdown_values"].empty() && slot(h, id) == 0, "hot-unplug did not cancel a stale picker");

    h.main(); h.choose("pergame"); h.choose("console"); h.choose("input-mapping");
    h.choose("binding:r_right"); h.key(SDL_SCANCODE_UP);
    auto navigation = h.navigation(); before = notices(h);
    battery(h, id, SDL_POWERSTATE_ON_BATTERY, 20);
    error_notice(h, before, 0);
    require(h.navigation() == navigation && h.menu.menu, "battery alert interrupted menu navigation");
    before = notices(h);
    for (int percent : {19, 0, 21, 24, 20, -1, 101})
        battery(h, id, SDL_POWERSTATE_ON_BATTERY, percent);
    require(notices(h) == before, "battery noise repeated an alert");
    h.input.swap_players(0, 7); battery(h, id, SDL_POWERSTATE_ON_BATTERY, 10);
    require(notices(h) == before, "player reassignment rearmed the battery warning");
    battery(h, id, SDL_POWERSTATE_ON_BATTERY, 25); battery(h, id, SDL_POWERSTATE_ON_BATTERY, 20);
    error_notice(h, before, 7);
    h.input.swap_players(7, 0);
    battery(h, id, SDL_POWERSTATE_CHARGING, 10);
    h.key(SDL_SCANCODE_LEFT); h.main(); h.choose("resume");
    before = notices(h); auto frames = h.core.frames;
    battery(h, id, SDL_POWERSTATE_ON_BATTERY, 10);
    error_notice(h, before, 0);
    require(!h.menu.menu && !h.core.audio.muted && h.core.frames == frames, "battery alert interrupted gameplay");
    power_reports.clear(); h.main();
}

static void pause_tests(MenuHarness& h) {
    h.choose("pergame"); h.choose("console"); h.choose("input-mapping"); h.choose("binding:r_right");
    h.key(SDL_SCANCODE_UP);
    auto before = h.navigation();
    h.focus_event(false); h.focus_event(true);
    require(h.navigation() == before, "window focus changed a nested picker");
    h.key(SDL_SCANCODE_LEFT); h.main(); h.choose("resume");
    h.input.keys[RETROK_z] = h.input.previous_keys[RETROK_z] = true;
    h.input.buttons[0] = 1; h.input.pointer.pressed = true;
    auto frames = h.core.frames;
    start_rumble();
    h.focus_event(false);
    require(h.menu.menu && h.core.audio.muted && SDL_CursorVisible() &&
            !h.input.buttons[0] && !h.input.keys[RETROK_z] && !h.input.pointer.pressed &&
            h.core.frames == frames, "focus loss did not safely pause and release input");
    require(motors == std::array<Uint16, 2>{}, "focus loss left rumble active");
    h.focus_event(true);
    require(h.menu.menu && h.core.audio.muted, "focus regain automatically resumed gameplay");
    auto count = notices(h);
    fail_audio_resume = true; h.choose("resume"); fail_audio_resume = false;
    require(h.menu.menu && h.core.audio.muted && SDL_CursorVisible(), "audio failure left paused gameplay");
    error_notice(h, count);
    h.choose("resume");
    require(!h.menu.menu && !h.core.audio.muted && !SDL_CursorVisible() && h.input.resume_block,
            "explicit resume failed after audio recovery");
    h.core.run();
    require(motors == std::array<Uint16, 2>{}, "resume replayed pre-pause rumble");
    require(h.input.rumble(0, RETRO_RUMBLE_WEAK, 2000) && motors == std::array<Uint16, 2>{0, 2000},
            "fresh post-pause rumble revived the old strong motor");
    h.key(SDL_SCANCODE_ESCAPE);
    require(h.menu.menu && motors == std::array<Uint16, 2>{}, "menu pause left rumble active");
    h.choose("resume"); h.core.run();
    require(motors == std::array<Uint16, 2>{}, "menu resume revived old rumble");
    h.main();

    for (bool enabled : {true, false}) {
        h.settings.pause_on_controller_disconnect = enabled;
        auto second = attach(h);
        h.main(); h.choose("controllers"); h.move_player(slot(h, second), 7);
        h.main(); h.choose("resume");
        count = notices(h);
        require(SDL_DetachVirtualJoystick(second), "detach during gameplay"); h.frame();
        require(h.menu.menu == enabled && h.core.audio.muted == enabled, "disconnect policy was not respected");
        error_notice(h, count, 7);
        second = attach(h);
        require(h.menu.menu == enabled, "reconnection changed paused state");
        require(SDL_DetachVirtualJoystick(second), "detach replacement"); h.frame();
        h.main();
    }
    h.settings.pause_on_controller_disconnect = true;
}

static void settings_tests(MenuHarness& h) {
    auto* ram = static_cast<unsigned char*>(h.core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    h.main(); h.choose("settings"); h.choose("controller-settings"); h.choose("rumble");
    require(h.input.rumble(0, RETRO_RUMBLE_STRONG, 12000) &&
            h.input.rumble(0, RETRO_RUMBLE_WEAK, 6000), "fixture rumble");
    h.choice(false);
    require(motors == std::array<Uint16, 2>{} && !Settings(h.settings.root).rumble, "rumble disable did not stop/persist");
    require(h.input.rumble(0, RETRO_RUMBLE_STRONG, 65535) && motors == std::array<Uint16, 2>{}, "disabled rumble escaped");
    h.choose("rumble"); h.choice(true);
    require(motors == std::array<Uint16, 2>{}, "reenabling replayed old vibration");
    auto config = h.settings.config;
    h.settings.config = h.settings.root / "blocked-config"; fs::create_directory(h.settings.config);
    auto count = notices(h);
    h.choose("rumble"); h.choice(false);
    require(h.settings.rumble && h.input.rumble_enabled, "failed persistence did not roll back the setting");
    error_notice(h, count); h.settings.config = config;

    auto core_id = lower(h.core.path.filename().string());
    h.system(); h.choose("input-mapping"); h.choose("binding:south"); h.choice("east");
    require(Settings(h.settings.root).core_binding(core_id, 0, false) == "east", "core mapping did not persist");
    h.system(true); h.choose("input-mapping"); h.choose("binding:south"); h.choice("none");
    require(h.settings.core_binding(core_id, 0) == "none" && h.settings.core_binding(core_id, 0, false) == "east",
            "game mapping leaked globally");
    h.choose("binding:south"); h.choice(nullptr);
    require(!h.settings.binding_overridden(core_id, 0) && h.settings.core_binding(core_id, 0) == "east",
            "mapping inheritance did not restore the general value");
    h.settings.set_core_binding(core_id, 0, "south", false, true);
    h.system(); h.choose("category:display"); h.choose("fixture_color"); h.choice("green"); h.core.run();
    require(ram[14] == 1, "changed option did not reach the core");
    h.system(true); h.choose("category:display"); h.choose("fixture_color"); h.choice("red"); h.core.run();
    require(ram[14] == 0 && h.settings.options.at("fixture_color") == "green", "game core option leaked globally");
    h.choose("fixture_color"); h.choice(nullptr); h.core.run();
    require(ram[14] == 1 && !h.settings.overridden("fixture_color", true), "core option inheritance failed");
    h.display(true); h.choose("fps"); h.choice(true);
    require(h.settings.value("fps") == true && !h.settings.fps, "game display option leaked globally");
    h.choose("fps"); h.choice(nullptr);

    h.system(); h.choose("disc"); h.choice(1); h.core.run();
    require(ram[12] == 1 && ram[13] == 0 && !h.settings.overridden("disc"), "disc operation left the tray open or became a preference");
    h.system(true);
    require(!h.has("disc"), "disc operation exposed as a game preference");
    h.choose("ps1_controller_0"); h.choice("forced_analog"); h.core.run();
    require(ram[2] == RETRO_DEVICE_ANALOG && h.core.active_options.at("swanstation_Controller1_ForceAnalog") == "true",
            "combined controller mode did not reach the core");
    h.choose("ps1_controller_0"); h.choice("digital"); h.core.run();
    require(ram[2] == RETRO_DEVICE_JOYPAD && h.core.active_options.at("swanstation_Controller1_ForceAnalog") == "false",
            "digital controller mode retained forced analog");
    h.choose("ps1_controller_0"); h.choice(nullptr);
    h.main(); h.choose("settings"); h.choose("directories");
    for (const char* key : {"data", "system", "saves", "games", "cores"})
        require(!h.enabled(key), "directory change allowed while a core is loaded");

    h.main(); ram[20] = 173;
    auto resets = ram[24];
    start_rumble();
    h.click_row("reset");
    require(h.core.loaded && !h.menu.menu && ram[24] == resets + 1 && ram[20] == 173, "mouse reset changed SRAM or failed to resume");
    require(motors == std::array<Uint16, 2>{}, "reset left rumble active");
    h.core.run();
    require(motors == std::array<Uint16, 2>{}, "post-reset gameplay revived rumble");
    require(h.input.rumble(0, RETRO_RUMBLE_WEAK, 2000) && motors == std::array<Uint16, 2>{0, 2000},
            "fresh post-reset rumble revived the old strong motor");
    h.main();
    auto reset = h.core.retro_reset; count = notices(h);
    h.core.retro_reset = [] { throw std::runtime_error("fixture failure"); };
    h.choose("reset"); h.core.retro_reset = reset;
    require(h.menu.menu && h.core.loaded && h.core.audio.muted, "failed reset did not remain paused");
    error_notice(h, count);
}

static void resizing_tests(MenuHarness& h) {
    int original_w, original_h; SDL_GetWindowSize(h.video.window, &original_w, &original_h);
    auto option = std::find_if(h.core.options.begin(), h.core.options.end(),
                              [](const auto& item) { return item.key == "fixture_resolution"; });
    require(option != h.core.options.end(), "resolution fixture option is missing");
    auto labels = option->labels;
    option->labels.back() = std::string(250, 'W'); // Arbitrary long translated/core-provided text.
    for (auto [w, height] : {std::pair{1280, 720}, {720, 1280}, {600, 1000}, {1600, 600}}) {
        require(SDL_SetWindowSize(h.video.window, w, height) && SDL_SyncWindow(h.video.window), "resize window");
        h.system(); h.choose("category:display"); h.choose("fixture_resolution");
        h.visible_controls();
        h.focus_choice("16"); h.visible_controls();
        auto selected = h.state()["dropdown_selection"];
        auto display = ImGui::GetIO().DisplaySize;
        h.frame([&] {
            ImGui::GetIO().DisplaySize = {display.x / 1.5f, display.y / 1.5f};
            ImGui::GetIO().DisplayFramebufferScale = {1.5f, 1.5f};
        });
        h.visible_controls();
        require(h.state()["dropdown_selection"] == selected, "DPI change selected another option");
        h.frame(); h.choice("16");
        require(h.settings.option_value("fixture_resolution") == "16", "long option could not be selected");
        h.choose("fixture_resolution"); h.choice("1");
        h.main(); h.choose("settings"); h.choose("controller-settings"); h.choose("keyboard-mapping");
        h.focus("keybinding:r_right"); h.visible_controls();
        require(h.state()["row_bounds"].contains("keybinding:r_right"), "resized list hid its selected control");
    }
    option->labels = labels;
    require(SDL_SetWindowSize(h.video.window, original_w, original_h) && SDL_SyncWindow(h.video.window), "restore window");
    h.main();
}

static void cli_override_tests(MenuHarness& h) {
    auto* ram = static_cast<unsigned char*>(h.core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    auto config = h.settings.config;
    bool fps = h.settings.fps;
    h.core.change_option("fixture_color", "red");
    h.settings.set_value("fullscreen", true);
    h.settings.launch_frontend["fullscreen"] = false;
    h.settings.launch_options["fixture_color"] = "green";
    h.menu.apply_settings(); h.core.run();
    require(ram[14] == 1 && !(SDL_GetWindowFlags(h.video.window) & SDL_WINDOW_FULLSCREEN),
            "launch values did not take effect");
    h.display(); h.choose("fps"); h.choice(!fps); h.core.run();
    Settings saved(h.settings.root);
    require(saved.fullscreen && saved.options.at("fixture_color") == "red" && saved.fps == !fps && ram[14] == 1,
            "an unrelated menu save persisted or discarded launch overrides");
    h.choose("fullscreen");
    require(h.state()["dropdown_values"][h.state()["dropdown_selection"].get<size_t>()] == false,
            "fullscreen menu did not show the effective launch value");
    h.choice(true);
    require((SDL_GetWindowFlags(h.video.window) & SDL_WINDOW_FULLSCREEN) && Settings(h.settings.root).fullscreen,
            "explicit menu edit did not replace the windowed override");
    h.choose("fullscreen"); h.choice(false);
    h.choose("fps"); h.choice(fps);
    h.system(); h.choose("category:display"); h.choose("fixture_color");
    require(h.state()["dropdown_values"][h.state()["dropdown_selection"].get<size_t>()] == "green",
            "core option menu did not show the launch value");
    h.settings.config = h.settings.root / "blocked-cli-write"; fs::create_directory(h.settings.config);
    auto count = notices(h); h.choice("red");
    h.settings.config = config; h.core.run();
    error_notice(h, count);
    require(ram[14] == 1 && Settings(h.settings.root).options.at("fixture_color") == "red",
            "failed explicit edit did not restore the launch override");
    h.choose("fixture_color"); h.choice("green"); h.core.run();
    require(ram[14] == 1 && Settings(h.settings.root).options.at("fixture_color") == "green",
            "explicit selection of a launch value could not be saved");

    // A core may adjust a CLI-selected option itself; that is not a user save.
    h.core.change_option("fixture_color", "red");
    h.settings.set_option("fixture_color", "green", true);
    h.settings.launch_options["fixture_color"] = "green";
    h.core.refresh_options();
    retro_variable adjustment{"fixture_color", "red"};
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &adjustment), "core-side option adjustment");
    h.core.run(); h.settings.write();
    saved = Settings(h.settings.root); saved.activate_game(h.core.game);
    require(ram[14] == 0 && saved.options.at("fixture_color") == "red" &&
            saved.option_value("fixture_color") == "green", "core-side launch adjustment rewrote a saved game profile");
    h.system(true); h.choose("category:display"); h.choose("fixture_color"); h.choice(nullptr); h.core.run();
    require(ram[14] == 0 && !h.settings.overridden("fixture_color", true),
            "explicit inheritance did not clear temporary/profile overrides");
    h.main();
}

static void other_system_tests(MenuHarness& h, const fs::path& fixture, const fs::path& game) {
    auto alias = [&](const char* filename) {
        auto path = fixture.parent_path() / filename;
        fs::create_symlink(fs::absolute(fixture), path);
        h.core.load(path, game); h.core.run(); h.system();
    };
    alias("np2kai_libretro.so");
    require(!h.has("ps1_controller_0"), "PC98 inherited another system's controller controls");
    h.choose("input-mapping"); h.choose("binding:up");
    auto values = h.state()["dropdown_values"];
    require(std::find(values.begin(), values.end(), Json("escape")) != values.end() &&
            std::find(values.begin(), values.end(), Json("f10")) == values.end(), "PC98 shortcut choices");
    h.choice("k"); require(h.settings.core_binding("np2kai_libretro.so", 4) == "k", "PC98 mapping commit");
    h.choose("binding:up"); h.choice(nullptr);
    h.choose("binding:south"); h.choice("none");
    auto id = SDL_GetGamepadID(h.input.pads[0]);
    h.main(); h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
    require(!h.menu.menu, "gameplay remapping changed menu confirmation");
    h.button(id, SDL_GAMEPAD_BUTTON_GUIDE);
    require(h.menu.menu, "guide button did not reopen the menu");
    h.choose("console"); h.choose("input-mapping"); h.choose("binding:south"); h.choice(nullptr);
    h.menu.stop_game(); h.frame();

    alias("mgba_libretro.so");
    h.core.options.clear(); h.core.categories.clear(); h.core.disk = {};
    retro_core_option_v2_category categories[]{{"system", "arbitrary category", ""}, {}};
    retro_core_option_v2_definition definitions[]{
        {"fixture_model", "arbitrary label", nullptr, "", nullptr, "system",
            {{"automatic", "unrelated label"}, {"color", nullptr}, {"advance", nullptr}}, "automatic"}, {}};
    retro_core_options_v2 options{categories, definitions};
    require(h.core.environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options), "register core options");
    h.system(); require(!h.has("ps1_controller_0") && !h.has("disc"), "mGBA inherited unrelated controls");
    h.choose("category:system"); h.choose("fixture_model"); h.choice("color");
    h.system(true); h.choose("category:system"); h.choose("fixture_model"); h.choice("advance");
    require(h.settings.option_value("fixture_model") == "advance" && h.settings.options.at("fixture_model") == "color",
            "model option profile isolation");
    h.choose("fixture_model"); h.choice(nullptr);
    require(h.core.active_options.at("fixture_model") == "color", "model inheritance");
    h.menu.stop_game(); h.frame();

    alias("melondsds_libretro.so");
    h.choose("ds_motion_pointer"); h.choice(true);
    for (unsigned axis = 0; axis < 2; ++axis) {
        auto key = ds_gyro_sensitivity_keys[axis];
        auto before = h.settings.ds_gyro_sensitivity;
        int general = axis ? 160 : 120, per_game = axis ? 180 : 60;
        h.choose(key); h.choice(general);
        require(h.settings.ds_gyro_sensitivity[axis] == general &&
                h.settings.ds_gyro_sensitivity[1 - axis] == before[1 - axis], "sensitivity changed the wrong axis");
        h.system(true); h.choose(key); h.choice(per_game);
        require(h.settings.value(key) == per_game && h.settings.general_value(key) == general, "sensitivity profile isolation");
        h.choose(key); h.choice(nullptr);
        require(h.settings.value(key) == general && !h.settings.overridden(key), "sensitivity inheritance");
        h.system();
    }
    h.settings.set_value("ds_gyro_sensitivity_x", 127);
    h.settings.set_value("ds_gyro_sensitivity_y", 77, true);
    h.system(true);
    for (auto [key, value] : {std::pair{"ds_gyro_sensitivity_x", 127}, {"ds_gyro_sensitivity_y", 77}}) {
        h.choose(key);
        require(h.choice_index(value) < h.state()["dropdown_values"].size(), "old non-preset sensitivity is unreachable");
        h.choice(value);
        require(h.settings.value(key) == value, "old non-preset sensitivity changed");
    }
    h.menu.stop_game(); h.frame();
}

static void directory_override_tests(MenuHarness& h, const fs::path& root) {
    auto original_system = h.settings.directory("system");
    auto launch_games = root / "cli-games", launch_system = root / "cli-system", chosen = root / "chosen-games";
    fs::create_directories(launch_games); fs::create_directories(launch_system); fs::create_directories(chosen);
    test::write(launch_games / "temporary.bin", "fixture");
    h.settings.override_directory("games", launch_games);
    h.settings.override_directory("system", launch_system);
    h.main(); h.choose("start");
    require(h.has((launch_games / "temporary.bin").string()), "browser ignored its temporary directory");
    h.main(); h.choose("settings"); h.choose("directories"); h.choose("games");
    h.choose("parent"); h.choose(chosen.string()); h.choose("select-directory");
    h.settings.remember_browser(h.menu.game_browser_path()); h.settings.write();
    Settings saved(h.settings.root);
    require(saved.game_directory == chosen && saved.browser_start() == chosen && saved.browse == chosen &&
            saved.directory("system") == original_system &&
            h.settings.effective_directory("system") == launch_system,
            "explicit directory edit saved an unrelated override or remembered the old CLI browser");
    h.main();
}

static void core_notification_tests(MenuHarness& h, const fs::path& fixture, const fs::path& game) {
    notification_clock = __real_SDL_GetTicksNS();
    struct ClockGuard { ~ClockGuard() { notification_clock.reset(); } } clock;
    auto advance = [&](unsigned milliseconds) {
        *notification_clock += Uint64(milliseconds) * 1000000;
        h.frame();
    };
    auto messages = [&] {
        Json result = Json::array();
        auto state = h.state();
        for (const auto& message : state["notification_details"])
            if (message.value("source", "") == "core") result.push_back(message);
        return result;
    };
    auto fits = [&](const Json& message) {
        require(message["visible"].get<bool>(), "core notification was not displayed");
        auto bounds = message["bounds"], text = message["text_bounds"];
        auto size = ImGui::GetIO().DisplaySize;
        require(bounds[0].get<float>() >= 0 && bounds[1].get<float>() >= 0 &&
                bounds[2].get<float>() <= size.x && bounds[3].get<float>() <= size.y &&
                text[0].get<float>() >= bounds[0].get<float>() && text[1].get<float>() >= bounds[1].get<float>() &&
                text[2].get<float>() <= bounds[2].get<float>() && text[3].get<float>() <= bounds[3].get<float>(),
                "core notification text was clipped or outside the viewport");
        require(std::abs((text[1].get<float>() + text[3].get<float>()) -
                         (bounds[1].get<float>() + bounds[3].get<float>())) <= 1.1f,
                "notification text block was not vertically centered");
    };
    struct CaptureLog {
        fs::path path;
        int previous = -1;
        explicit CaptureLog(const fs::path& root) : path(root / "core-message.log") {
            fflush(stderr);
            int output = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            require(output >= 0, "open private log capture");
            previous = dup(STDERR_FILENO);
            bool redirected = previous >= 0 && dup2(output, STDERR_FILENO) >= 0;
            close(output);
            if (!redirected) {
                if (previous >= 0) close(previous);
                throw std::runtime_error("redirect core log");
            }
        }
        ~CaptureLog() { fflush(stderr); dup2(previous, STDERR_FILENO); close(previous); }
        std::string text() const { fflush(stderr); return test::read(path); }
    };
    advance(60000); // Expire unrelated frontend notifications without waiting.
    h.core.load(fixture, game); h.core.run(); h.main(); h.choose("resume");
    h.menu.notify("arbitrary frontend notice");
    retro_message_ext single{"an unrelated single-line core notice", 3000, 0, RETRO_LOG_INFO,
                             RETRO_MESSAGE_TARGET_OSD, RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &single), "submit single-line core notification");
    h.frame();
    auto single_line_messages = messages();
    require(single_line_messages.size() == 1, "single-line core notification was not displayed");
    fits(single_line_messages[0]);
    auto single_line_state = h.state();
    for (const auto& notice : single_line_state["notification_details"]) fits(notice);
    advance(60000);
    auto navigation = h.navigation();
    {
        char text[] = "arbitrary first line\nan unrelated second line";
        retro_message legacy{text, 120};
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &legacy), "submit legacy core message");
        text[0] = '\0'; // The core owns this storage only until the callback returns.
    }
    h.frame();
    auto current = messages();
    require(current.size() == 1 && !current[0]["text"].get<std::string>().empty() &&
            !current[0]["error"].get<bool>() && current[0]["player"] == -1 &&
            current[0]["line_count"].get<unsigned>() >= 2, "legacy notification was lost, misattributed or flattened");
    fits(current[0]);
    require(!h.menu.menu && !h.core.audio.muted && h.navigation() == navigation,
            "core notification interrupted gameplay or navigation");
    advance(2000);
    require(messages().size() == 1, "legacy frame lifetime ignored the core's frame rate");
    advance(200);
    require(messages().empty(), "legacy notification did not expire");

    {
        std::string text = std::string(180, 'W') + "\nwith an unrelated second line";
        retro_message_ext extended{text.c_str(), 1500, 11, RETRO_LOG_WARN, RETRO_MESSAGE_TARGET_OSD,
                                   RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
        CaptureLog log(h.settings.root);
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &extended), "submit extended core message");
        require(log.text().empty(), "OSD-only message leaked to the log");
        text[0] = '\0'; extended.duration = 0; extended.level = RETRO_LOG_DEBUG;
    }
    h.frame(); current = messages();
    require(current.size() == 1 && current[0]["error"].get<bool>() &&
            current[0]["level"] == RETRO_LOG_WARN && current[0]["priority"] == 11 &&
            !current[0]["text"].get<std::string>().empty(), "extended notification metadata was not preserved");
    fits(current[0]);
    int original_w = 0, original_h = 0;
    SDL_GetWindowSize(h.video.window, &original_w, &original_h);
    for (auto [width, height] : {std::pair{640, 360}, {360, 640}}) {
        require(SDL_SetWindowSize(h.video.window, width, height) && SDL_SyncWindow(h.video.window), "resize notification viewport");
        h.frame(); current = messages();
        require(current.size() == 1 && current[0]["line_count"].get<unsigned>() >= 2,
                "resizing lost a multiline core notification");
        fits(current[0]);
    }
    require(SDL_SetWindowSize(h.video.window, original_w, original_h) && SDL_SyncWindow(h.video.window),
            "restore notification viewport");
    h.frame();
    advance(1499); require(messages().size() == 1, "extended notification expired before its requested duration");
    advance(2); require(messages().empty(), "extended millisecond lifetime was ignored");

    for (auto target : {RETRO_MESSAGE_TARGET_LOG, RETRO_MESSAGE_TARGET_ALL}) {
        retro_message_ext extended{"arbitrary information", 2000, 1, RETRO_LOG_INFO, target,
                                   RETRO_MESSAGE_TYPE_NOTIFICATION_ALT, -1};
        {
            CaptureLog log(h.settings.root);
            require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &extended), "submit routed core message");
            require(!log.text().empty(), "core message was not sent to its log target");
        }
        h.frame();
        require(messages().empty() == (target == RETRO_MESSAGE_TARGET_LOG), "incorrect core notification target routing");
        advance(2001);
    }
    for (const char* text : {static_cast<const char*>(nullptr), ""}) {
        retro_message empty{text, 120};
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &empty), "ignore empty legacy core message");
    }
    h.frame(); require(messages().empty(), "empty legacy message created a notification");
    {
        CaptureLog log(h.settings.root);
        retro_message_ext extended{"arbitrary log after an empty message", 0, 0, RETRO_LOG_INFO,
                                   RETRO_MESSAGE_TARGET_LOG, RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &extended) && !log.text().empty(),
                "empty message damaged subsequent logging");
    }

    // Live core status (such as a layout OSD) is a changing value, not a new
    // notification every frame. Use synthetic text rather than core wording.
    {
        retro_message_ext status{"synthetic status A", 60, 4, RETRO_LOG_INFO,
                                RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_STATUS, -1};
        auto submit = [&] {
            require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &status), "submit core status");
        };
        {
            CaptureLog log(h.settings.root);
            for (unsigned n = 0; n < 200; ++n) submit();
            require(!log.text().empty(), "coalescing core status suppressed its log target");
        }
        h.frame(); current = messages();
        require(current.size() == 1, "identical status burst created multiple notifications");
        fits(current[0]);
        advance(200);
        require(messages().size() == 1, "short core status disappeared before it could be read");
        {
            CaptureLog log(h.settings.root);
            for (unsigned n = 0; n < 100; ++n) {
                submit(); advance(50);
                require(messages().size() <= 1, "unchanged status updates stacked notifications");
            }
            require(!log.text().empty(), "suppressed status updates stopped being logged");
        }
        require(messages().empty(), "unchanged status updates kept a notification visible indefinitely");

        status.msg = "synthetic status B"; submit(); h.frame();
        require(messages().size() == 1, "changed status was suppressed");
        status.msg = "synthetic status A"; submit(); h.frame();
        require(messages().size() == 1, "returning to a previous status stacked notifications");
        // The new value needs its own lifetime even though the preceding one
        // was nearly expired; identical refreshes must not extend that lifetime.
        advance(1500);
        status.msg = "synthetic status C"; submit(); h.frame();
        advance(700); require(messages().size() == 1, "status change inherited the old expiration");
        {
            CaptureLog log(h.settings.root);
            for (unsigned n = 0; n < 100; ++n) { submit(); advance(50); }
        }
        require(messages().empty(), "changed status became a permanent notification");

        // A stopped stream may announce its value again. Toggling OSD back on
        // also permits a fresh status, without replaying the disabled backlog.
        advance(3000); submit(); h.frame();
        require(messages().size() == 1, "status did not rearm after a quiet interval");
        h.settings.core_notifications = "none"; h.frame();
        submit(); h.frame();
        require(messages().empty(), "disabled status updates created a notification");
        h.settings.core_notifications = "debug"; h.frame();
        require(messages().empty(), "enabling OSD replayed a disabled status");
        submit(); h.frame();
        require(messages().size() == 1, "enabling OSD did not permit a fresh status");
        {
            CaptureLog log(h.settings.root);
            for (unsigned n = 0; n < 100; ++n) { submit(); advance(50); }
        }
        require(messages().empty(), "re-enabled status did not expire");

        // Reset/reload must not suppress the new session's initial status.
        h.core.reset(); submit(); h.frame();
        require(messages().size() == 1, "reset suppressed the core's initial status");
        {
            CaptureLog log(h.settings.root);
            for (unsigned n = 0; n < 100; ++n) { submit(); advance(50); }
        }
        require(messages().empty(), "reset status did not expire");
        h.core.unload(); h.core.load(fixture, game); submit(); h.frame();
        require(messages().size() == 1, "reloading suppressed the core's initial status");

        // Escalation and frontend alerts remain independent of status filtering.
        status.level = RETRO_LOG_WARN;
        {
            CaptureLog log(h.settings.root);
            submit();
            require(!log.text().empty(), "status warning was not logged");
        }
        h.menu.notify(status.msg, true); h.frame(); current = messages();
        require(std::any_of(current.begin(), current.end(), [](const auto& n) {
                    return n["error"].template get<bool>() && n["level"] == RETRO_LOG_WARN;
                }), "unchanged text hid an escalated core warning");
        auto state = h.state();
        require(std::any_of(state["notification_details"].begin(), state["notification_details"].end(), [](const auto& n) {
                    return n["source"] == "frontend" && n["error"].template get<bool>();
                }), "core status filtering hid a frontend alert");
        auto before = current.size();
        auto ordinary = status; ordinary.type = RETRO_MESSAGE_TYPE_NOTIFICATION; ordinary.level = RETRO_LOG_INFO;
        {
            CaptureLog log(h.settings.root);
            require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &ordinary), "submit ordinary core notice");
        }
        h.frame();
        require(messages().size() == before + 1, "status filtering suppressed an ordinary notification");
        advance(60000);
    }

    // Severity is a global OSD filter, not a log filter. Test machine values
    // and rendered payloads without fixing any human-facing prefix wording.
    {
        const std::array<const char*, 5> policies{"debug", "info", "warning", "error", "none"};
        const std::string payload = "synthetic severity payload";
        std::set<std::string> prefixes;
        auto submit_levels = [&](retro_message_target target) {
            for (unsigned level = RETRO_LOG_DEBUG; level <= RETRO_LOG_ERROR; ++level) {
                retro_message_ext notice{payload.c_str(), 2000, level, retro_log_level(level), target,
                                         RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
                CaptureLog log(h.settings.root);
                require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &notice), "submit severity notification");
                require(log.text().empty() == (target == RETRO_MESSAGE_TARGET_OSD || level == RETRO_LOG_DEBUG),
                        "OSD severity filter changed core logging");
            }
        };
        h.main(); h.choose("settings");
        for (unsigned minimum = 0; minimum < policies.size(); ++minimum) {
            h.choose("core_notifications");
            auto choices = h.state()["dropdown_values"];
            for (const char* policy : policies)
                require(std::find(choices.begin(), choices.end(), Json(policy)) != choices.end(),
                        "notification selector is missing a severity");
            h.choice(policies[minimum]);
            require(Settings(h.settings.root).value("core_notifications") == policies[minimum],
                    "notification selector did not persist its severity");
            submit_levels(RETRO_MESSAGE_TARGET_ALL);
            h.frame(); current = messages();
            require(current.size() == policies.size() - 1 - minimum, "incorrect notification severity cutoff");
            for (const auto& notice : current) {
                require(notice["level"].get<unsigned>() >= minimum, "lower-severity notification passed the filter");
                auto text = notice["text"].get<std::string>();
                require(text.size() > payload.size() && text.ends_with(payload),
                        "core notification lacks a prefix or changed the payload");
                if (minimum == 0) prefixes.insert(text.substr(0, text.size() - payload.size()));
                fits(notice);
            }
            retro_message legacy{payload.c_str(), 120};
            {
                CaptureLog log(h.settings.root);
                require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &legacy) && !log.text().empty(),
                        "severity filtering changed legacy logging");
            }
            h.frame();
            require(messages().size() == current.size() + (minimum <= RETRO_LOG_INFO ? 1 : 0),
                    "legacy message did not use info severity");
            h.menu.notify(payload, true); h.frame();
            auto state = h.state();
            auto frontend = std::find_if(state["notification_details"].begin(), state["notification_details"].end(),
                [](const auto& n) { return n["source"] == "frontend"; });
            require(frontend != state["notification_details"].end() && (*frontend)["visible"].get<bool>() &&
                    (*frontend)["text"].get<std::string>().size() == payload.size() &&
                    (*frontend)["text"].get<std::string>().ends_with(payload),
                    "severity filtering hid or prefixed a frontend alert");
            advance(60000);
        }
        require(prefixes.size() == 4, "core severity prefixes do not distinguish the levels");

        h.choose("core_notifications"); h.choice("debug");
        submit_levels(RETRO_MESSAGE_TARGET_OSD); h.frame();
        require(messages().size() == 4, "initial severity notifications were lost");
        h.settings.set_value("core_notifications", "warning"); h.menu.apply_settings(); h.frame();
        current = messages();
        require(current.size() == 2 && std::all_of(current.begin(), current.end(), [](const auto& n) {
                    return n["level"] >= RETRO_LOG_WARN;
                }), "raising the threshold did not selectively clear active core notifications");
        advance(60000);
        h.settings.set_value("core_notifications", "debug"); h.menu.apply_settings();
        submit_levels(RETRO_MESSAGE_TARGET_OSD);
        h.settings.set_value("core_notifications", "warning"); h.menu.apply_settings(); h.frame();
        current = messages();
        require(current.size() == 2 && std::all_of(current.begin(), current.end(), [](const auto& n) {
                    return n["level"] >= RETRO_LOG_WARN;
                }), "raising the threshold did not selectively clear pending core notifications");
        h.settings.set_value("core_notifications", "debug"); h.menu.apply_settings(); h.frame();
        require(messages().size() == 2, "lowering the threshold replayed suppressed notifications");
        h.choose("core_notifications"); h.choice("debug");
        advance(60000); h.main(); h.choose("resume");
    }

    // A global preference suppresses only core OSD messages, not frontend alerts
    // or the core's log output. Disabled messages must not replay when enabled.
    h.main(); h.choose("settings");
    require(h.has("core_notifications"), "global core notification selector is missing");
    h.choose("core_notifications"); h.choice("none");
    require(Settings(h.settings.root).value("core_notifications") == "none", "menu did not save the notification preference");
    auto config = h.settings.config;
    h.settings.config = h.settings.root / "blocked-notification-write"; fs::create_directory(h.settings.config);
    h.choose("core_notifications"); h.choice("debug");
    h.settings.config = config;
    require(h.settings.value("core_notifications") == "none" && Settings(h.settings.root).value("core_notifications") == "none",
            "failed menu save changed the notification policy");
    retro_message disabled_legacy{"arbitrary suppressed legacy notice", 120};
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE, &disabled_legacy), "accept disabled legacy notification");
    {
        CaptureLog log(h.settings.root);
        retro_message_ext disabled{"arbitrary suppressed core warning", 3000, 7, RETRO_LOG_WARN,
                                   RETRO_MESSAGE_TARGET_ALL, RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &disabled) && !log.text().empty(),
                "disabling core notifications suppressed core logging");
    }
    auto frontend_count = notices(h);
    h.menu.notify("an unrelated frontend alert", true); h.frame();
    require(messages().empty() && notices(h) > frontend_count, "notification toggle hid frontend alerts or left core notices");
    h.choose("core_notifications"); h.choice("debug");
    require(messages().empty(), "re-enabling notifications replayed suppressed messages");
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &single), "submit re-enabled core notification");
    h.frame(); require(messages().size() == 1, "re-enabling did not restore core notifications");
    h.choose("core_notifications"); h.choice("none");
    require(messages().empty() && notices(h) > 0, "disabling did not clear active core notifications selectively");
    h.choose("core_notifications");
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &single), "accept suppressed pending notification");
    h.choice("debug");
    require(messages().empty() && Settings(h.settings.root).value("core_notifications") == "debug",
            "pending disabled messages leaked through or enabling did not persist");
    h.main(); h.choose("pergame"); h.choose("general");
    require(h.has("core_notifications"), "per-game notification selector is missing");
    h.main(); h.choose("resume");

    // Important messages must remain visible when lower-priority notices flood in.
    retro_message_ext important{"arbitrary important notice", 3000, 1000, RETRO_LOG_ERROR, RETRO_MESSAGE_TARGET_OSD,
                                RETRO_MESSAGE_TYPE_PROGRESS, -1};
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &important), "submit important core message");
    for (unsigned n = 0; n < 256; ++n) {
        auto text = "arbitrary background notice " + std::to_string(n);
        retro_message_ext low{text.c_str(), 3000, 0, RETRO_LOG_INFO, RETRO_MESSAGE_TARGET_OSD,
                              RETRO_MESSAGE_TYPE_STATUS, -1};
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &low), "submit background core message");
    }
    h.frame(); current = messages();
    auto important_notice = std::find_if(current.begin(), current.end(), [](const auto& notice) { return notice["priority"] == 1000; });
    require(important_notice != current.end(), "important core notification was discarded");
    fits(*important_notice);
    advance(3001); require(messages().empty(), "core notifications remained after expiration");

    h.menu.stop_game(); h.frame();
    auto failed_game = game.parent_path() / "failed.notice-fail"; test::write(failed_game, "fixture");
    bool failed = false;
    try { h.core.load(fixture, failed_game); } catch (const std::exception&) { failed = true; }
    require(failed && !h.core.loaded, "fixture load failure was not propagated");
    h.main(); current = messages();
    require(!current.empty() && current.back()["error"].get<bool>(), "failed core load lost its notification");
    fits(current.back());
    h.menu.stop_game(); h.frame();
    require(!messages().empty(), "stopping an unloaded core erased its error notification");
    advance(60000); require(messages().empty(), "failed-load notification did not expire");
}

static void game_global_tests(MenuHarness& h, const fs::path& fixture, const fs::path& root) {
    auto previous = h.settings;
    auto game = root / "overrides.rumble-on-load.notice-info.menu";
    auto other = root / "inherited.rumble-on-load.notice-info.menu";
    test::write(game, "fixture"); test::write(other, "fixture");
    h.settings.set_value("rumble", true);
    h.settings.set_value("core_notifications", "debug");
    h.settings.set_value("pause_on_controller_disconnect", true);
    h.settings.set_keyboard_binding(0, "j");
    h.settings.activate_game(game);
    h.settings.set_value("rumble", false, true);
    h.settings.set_value("core_notifications", "none", true);
    h.settings.write();
    h.core.load(fixture, game);
    require(!h.input.rumble_enabled && motors == std::array<Uint16, 2>{} && h.core.take_notifications().empty(),
            "game output policies were not applied before load callbacks");
    auto general = [&] { h.main(); h.choose("pergame"); h.choose("general"); };
    auto controllers = [&] { general(); h.choose("controller-settings"); };
    general();
    require(!h.has("directories"), "per-game settings exposed directory controls");
    h.choose("core_notifications"); h.choice("warning");
    Settings saved(h.settings.root); saved.activate_game(game);
    require(saved.value("core_notifications") == "warning" && saved.core_notifications == "debug",
            "per-game notification edit changed the global policy");
    auto config = h.settings.config;
    auto blocked = root / "blocked-game-config"; fs::create_directory(blocked);
    h.settings.config = blocked;
    h.choose("core_notifications"); h.choice("debug");
    h.settings.config = config;
    require(h.settings.value("core_notifications") == "warning",
            "failed game notification save changed the policy");
    retro_message_ext info{"synthetic info", 1000, 1, RETRO_LOG_INFO, RETRO_MESSAGE_TARGET_OSD,
                           RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
    retro_message_ext warning = info; warning.level = RETRO_LOG_WARN;
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &info) &&
            Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &warning), "submit policy probe");
    auto notes = h.core.take_notifications();
    require(notes.size() == 1 && notes.front().level == RETRO_LOG_WARN, "game severity did not filter live output");
    h.choose("core_notifications"); h.choice(nullptr);
    require(h.settings.value("core_notifications") == "debug" &&
            !h.settings.overridden("core_notifications"), "notification Default did not restore global policy");
    controllers();
    h.choose("rumble"); h.choice(nullptr);
    require(h.input.rumble_enabled, "rumble Default did not restore global policy");
    start_rumble();
    h.choose("rumble"); h.choice(false);
    require(motors == std::array<Uint16, 2>{} && !h.input.rumble_enabled && h.settings.rumble,
            "game rumble disable did not stop motors or changed global preference");
    h.settings.config = blocked;
    h.choose("rumble"); h.choice(true);
    h.settings.config = config;
    require(!h.input.rumble_enabled && h.settings.value("rumble") == false,
            "failed game settings write changed effective rumble");
    h.main(); h.choose("settings"); h.choose("controller-settings");
    h.choose("rumble"); h.choice(true);
    require(!h.input.rumble_enabled, "editing a global default bypassed the game's override");
    controllers(); h.choose("keyboard-mapping"); h.choose("keybinding:south"); h.choice("k");
    saved = Settings(h.settings.root); saved.activate_game(game);
    require(saved.keyboard_binding(0) == "k" && saved.keyboard_binding(0, false) == "j",
            "per-game keyboard edit did not persist independently");
    h.settings.config = blocked;
    h.choose("keybinding:south"); h.choice("m");
    h.settings.config = config;
    require(h.settings.keyboard_binding(0) == "k", "failed game keyboard save changed effective mapping");
    h.main(); h.choose("settings"); h.choose("controller-settings"); h.choose("keyboard-mapping");
    h.choose("keybinding:south"); h.choice("l");
    require(h.settings.keyboard_binding(0) == "k", "editing global keyboard mapping bypassed game override");
    controllers(); h.choose("keyboard-mapping"); h.choose("keybinding:south"); h.choice(nullptr);
    require(h.settings.keyboard_binding(0) == "l" && !h.settings.keyboard_binding_overridden(0),
            "keyboard Default did not follow the edited global mapping");
    for (bool pause : {false, true}) {
        h.settings.set_value("pause_on_controller_disconnect", !pause);
        controllers(); h.choose("pause_on_controller_disconnect"); h.choice(pause);
        saved = Settings(h.settings.root); saved.activate_game(game);
        require(saved.value("pause_on_controller_disconnect") == pause &&
                saved.pause_on_controller_disconnect == !pause, "game disconnect policy did not persist independently");
        auto id = attach(h);
        h.main(); h.choose("resume");
        require(SDL_DetachVirtualJoystick(id), "detach per-game disconnect fixture"); h.frame();
        require(h.menu.menu == pause && h.core.audio.muted == pause,
                "controller disconnect did not follow game policy");
    }
    general(); h.choose("core_notifications"); h.choice("none");
    // No menu reapplication: core lifecycle alone must select the right output policies.
    h.core.load(fixture, other);
    require(h.input.rumble_enabled && motors[0] == 12000 && !h.core.take_notifications().empty(),
            "switching games did not restore inherited startup output");
    h.core.load(fixture, game);
    require(!h.input.rumble_enabled && motors == std::array<Uint16, 2>{} && h.core.take_notifications().empty(),
            "reloading a game lost saved output overrides");
    h.menu.stop_game(); h.frame();
    require(h.input.rumble_enabled && h.settings.active_game.empty(), "stopping did not restore global output policy");
    bool failed = false;
    try { h.core.load(root / "missing-core.so", game); } catch (...) { failed = true; }
    require(failed && !h.core.loaded && h.settings.active_game.empty() && h.input.rumble_enabled,
            "failed core open retained game policy");
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &info) &&
            !h.core.take_notifications().empty(), "failed load did not restore global notification policy");
    auto rejected = root / "rejected.rumble-on-load.notice-fail";
    test::write(rejected, "fixture");
    h.settings.activate_game(rejected);
    h.settings.set_value("rumble", false, true);
    h.settings.set_value("core_notifications", "none", true);
    failed = false;
    try { h.core.load(fixture, rejected); } catch (...) { failed = true; }
    require(failed && !h.core.loaded && h.settings.active_game.empty() && h.input.rumble_enabled &&
            motors == std::array<Uint16, 2>{} && h.core.take_notifications().empty(),
            "rejected game load emitted disabled output or retained game policy");
    h.settings = previous; h.settings.write(); h.menu.apply_settings(); h.main();
}

static void save_failure_tests(MenuHarness& h, const fs::path& fixture, const fs::path& root) {
    auto previous = h.settings;
    auto game = root / "save-failure-recovery.menu"; test::write(game, "fixture");
    auto ram = [&] { return static_cast<unsigned char*>(h.core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM)); };
    h.core.load(fixture, game); ram()[20] = 17; h.core.save_memory();
    auto save = fs::path(h.core.save_dir) / "save-failure-recovery.srm";
    ram()[20] = 173;
    {
        test::UnavailableDirectory unavailable(h.core.save_dir);
        h.main(); start_rumble();
        auto count = notices(h);
        h.choose("stop");
        require(h.core.loaded && h.core.audio.muted && h.menu.menu && !h.menu.quit && ram()[20] == 173 &&
                motors == std::array<Uint16, 2>{} && h.settings.active_game == Settings::game_identity(game),
                "failed stop lost progress, kept rumbling or left gameplay active");
        error_notice(h, count);
        require(h.has("retry-save") && h.has("cancel-save") && h.has("discard-save"), "save recovery controls missing");
        h.visible_controls();
        h.choose("retry-save");
        require(h.core.loaded && ram()[20] == 173 && h.has("retry-save"), "failed retry discarded retained progress");
        h.choose("discard-save");
        require(h.core.loaded && h.has("confirm-discard-save"), "discard happened without confirmation");
        h.choose("back"); h.choose("cancel-save");
        require(h.core.loaded && !h.menu.menu && !h.menu.quit, "cancel did not keep playing");
        h.core.run();
        require(ram()[20] == 173, "continued gameplay lost retained progress");
        h.main(); h.choose("stop");
        unavailable.restore();
        h.choose("retry-save");
        require(!h.core.loaded && !h.menu.quit && static_cast<unsigned char>(test::read(save)[20]) == 173,
                "successful retry did not save and finish stopping");
    }
    h.core.load(fixture, game); ram()[20] = 211;
    {
        test::UnavailableDirectory unavailable(h.core.save_dir);
        h.settings.fps = !Settings(h.settings.root).fps;
        h.main(); h.choose("quit");
        require(h.core.loaded && !h.menu.quit && ram()[20] == 211 && h.has("retry-save") &&
                Settings(h.settings.root).fps == h.settings.fps,
                "failed quit destroyed progress, exited or skipped independent settings persistence");
        h.choose("cancel-save");
        SDL_Event close{}; close.type = SDL_EVENT_QUIT;
        require(SDL_PushEvent(&close), "push window-close request"); h.frame();
        require(h.core.loaded && !h.menu.quit && h.menu.menu && h.has("retry-save") && ram()[20] == 211,
                "window close bypassed save recovery");
        unavailable.restore();
        h.choose("retry-save");
        require(h.menu.quit && !h.core.loaded && static_cast<unsigned char>(test::read(save)[20]) == 211,
                "successful quit retry did not persist progress before exiting");
        h.menu.quit = false;
    }
    for (bool quitting : {false, true}) {
        h.core.load(fixture, game); ram()[20] = 232;
        {
            test::UnavailableDirectory unavailable(h.core.save_dir);
            h.main(); h.choose(quitting ? "quit" : "stop");
            h.choose("discard-save");
            require(h.core.loaded && ram()[20] == 232 && !h.menu.quit, "opening discard confirmation lost progress");
            h.choose("confirm-discard-save");
            require(!h.core.loaded && h.menu.quit == quitting && h.settings.active_game.empty(),
                    "confirmed discard did not finish the requested stop/quit");
            h.menu.quit = false;
        }
        require(static_cast<unsigned char>(test::read(save)[20]) == 211, "discard overwrote the last successful save");
    }
    h.settings = previous; h.settings.write(); h.menu.apply_settings(); h.main();
}

static void disk_unregister_tests(MenuHarness& h, const fs::path& fixture, const fs::path& game) {
    h.core.load(fixture, game);
    auto extended = h.core.disk;
    // Complete both public interfaces from the fixture's working disc callbacks.
    extended.replace_image_index = [](unsigned, const retro_game_info*) { return false; };
    extended.add_image_index = [] { return false; };
    retro_disk_control_callback legacy{
        extended.set_eject_state, extended.get_eject_state, extended.get_image_index, extended.set_image_index,
        extended.get_num_images, extended.replace_image_index, extended.add_image_index};
    unsigned next_disc = 1;
    for (unsigned registration : {RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE,
                                  RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE}) {
        for (unsigned removal : {RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE,
                                 RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE}) {
            void* interface = registration == RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE ?
                static_cast<void*>(&legacy) : static_cast<void*>(&extended);
            require(Core::environment_cb(registration, interface), "register disc interface");
            h.system(); require(h.has("disc"), "registered disc control unavailable");
            h.choose("disc"); h.choice(next_disc); h.core.run();
            auto* ram = static_cast<unsigned char*>(h.core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            require(ram[12] == next_disc && !ram[13], "registered interface could not switch discs");
            require(Core::environment_cb(removal, nullptr) && Core::environment_cb(removal, nullptr),
                    "disc unregister was not idempotent");
            h.system(); require(!h.has("disc"), "unregistered disc interface remained usable in the menu");
            h.core.run();
            require(ram[12] == next_disc && !ram[13] && h.core.callback_error.empty(),
                    "unregister changed the inserted disc or stopped the core");
            next_disc ^= 1;
        }
    }
    h.menu.stop_game(); h.frame();
}

static void dynamic_option_tests(MenuHarness& h, const fs::path& fixture, const fs::path& game) {
    h.core.load(fixture, game);
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, nullptr), "clear fixture options");
    retro_core_option_v2_category categories[]{{"dynamic_before", "arbitrary category", ""}, {}};
    retro_core_option_v2_definition definitions[]{
        {"menu_dynamic", "arbitrary heading", nullptr, "", nullptr, "dynamic_before",
            {{"one", "label A"}, {"two", "label B"}}, "one"}, {}};
    retro_core_options_v2 options{categories, definitions};
    auto define = [&] {
        require(Core::environment_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options), "replace menu options");
    };
    auto selected = [&] {
        auto state = h.state();
        return state["dropdown_values"][state["dropdown_selection"].get<size_t>()];
    };
    define();
    h.system(); h.choose("category:dynamic_before"); h.choose("menu_dynamic"); h.choice("two");

    definitions[0].values[1] = {"three", nullptr};
    definitions[0].default_value = "three"; // Fallback is deliberately not the first choice.
    define();
    h.system(); h.choose("category:dynamic_before"); h.choose("menu_dynamic");
    require(selected() == "three" && h.settings.options.at("menu_dynamic") == "two",
            "global menu did not show the valid fallback while preserving the saved preference");
    h.key(SDL_SCANCODE_LEFT);
    h.display();
    bool old_fps = h.settings.fps;
    h.choose("fps"); h.choice(!old_fps); // An unrelated menu edit also writes all settings.
    require(Settings(h.settings.root).options.at("menu_dynamic") == "two" &&
            h.core.active_options.at("menu_dynamic") == "three",
            "unrelated settings write committed a runtime fallback or exposed an invalid value");
    h.choose("fps"); h.choice(old_fps);
    h.system(true); h.choose("category:dynamic_before"); h.choose("menu_dynamic");
    require(h.state()["dropdown_inherited"][h.state()["dropdown_selection"].get<size_t>()],
            "unavailable global preference broke per-game inheritance");
    h.choice("one");
    require(h.core.active_options.at("menu_dynamic") == "one" && h.settings.options.at("menu_dynamic") == "two",
            "valid per-game override did not supersede the global fallback");
    h.choose("menu_dynamic"); h.choice(nullptr);
    require(h.core.active_options.at("menu_dynamic") == "three",
            "Default did not restore a valid fallback for an unavailable global choice");
    auto config = h.settings.config;
    h.settings.config = h.settings.root / "blocked-pending-option"; fs::create_directory(h.settings.config);
    h.system(); h.choose("category:dynamic_before"); h.choose("menu_dynamic"); h.choice("one");
    h.settings.config = config;
    require(h.settings.options.at("menu_dynamic") == "two" &&
            h.core.active_options.at("menu_dynamic") == "three",
            "failed option write did not roll back to the preserved preference and runtime fallback");
    definitions[0].values[1] = {"two", "label B"};
    definitions[0].default_value = "one";
    define();
    h.system(); h.choose("category:dynamic_before"); h.choose("menu_dynamic");
    require(selected() == "two" && h.core.active_options.at("menu_dynamic") == "two",
            "returning global choice did not restore the menu and running value");
    h.key(SDL_SCANCODE_LEFT);

    categories[0].key = definitions[0].category_key = "dynamic_after";
    definitions[0].values[0] = {"three", nullptr};
    definitions[0].values[1] = {"two", nullptr};
    definitions[0].values[2] = {"one", nullptr};
    definitions[0].default_value = "three";
    define();
    h.system();
    require(!h.has("category:dynamic_before") && h.has("category:dynamic_after"), "menu retained an old option category");
    h.choose("category:dynamic_after"); h.choose("menu_dynamic");
    require(selected() == "two", "menu reset a valid selection during re-registration");
    h.choice("three");
    h.system(true); h.choose("category:dynamic_after"); h.choose("menu_dynamic"); h.choice("two");

    definitions[0].values[0] = {"one", nullptr};
    definitions[0].values[1] = {"three", nullptr};
    definitions[0].values[2] = {};
    define();
    h.system(true); h.choose("category:dynamic_after"); h.choose("menu_dynamic");
    require(selected() == "three", "menu did not show the effective fallback for a removed profile choice");
    auto choices = h.state()["dropdown_values"];
    require(std::find(choices.begin(), choices.end(), Json("two")) == choices.end(), "menu offered a removed choice");
    h.choice(nullptr);

    // Removing a category definition makes its options uncategorized.
    options.categories = nullptr;
    define(); h.system();
    require(!h.has("category:dynamic_after") && h.has("category:"), "undefined category was not treated as uncategorized");
    h.choose("category:"); require(h.has("menu_dynamic"), "uncategorized option became unreachable");
    options.categories = categories;
    define();
    retro_variable legacy[]{{"menu_dynamic", "different heading; one|three"}, {}};
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLES, legacy), "switch option API");
    h.system();
    require(!h.has("category:dynamic_after") && h.has("category:"), "legacy registration retained v2 categories");
    require(Core::environment_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS, nullptr), "clear menu options");
    h.system();
    require(!h.has("category:") && !h.has("category:dynamic_after"), "cleared options remained in the menu");
    h.menu.stop_game(); h.frame();
}

int main(int argc, char** argv) {
    try {
        require(argc == 2, "usage: menu_tests fixture.so");
        test::Environment environment;
        auto root = environment.root, games = root / "games", data = root / "lilt";
        environment.set("XDG_DATA_HOME", root.string());
        fs::create_directories(games / "folder"); fs::create_directories(root / "cores");
        auto fixture = root / "cores/swanstation_libretro.so";
        fs::create_symlink(fs::absolute(argv[1]), fixture);
        auto game = games / "Alpha.menu"; test::write(game, "fixture");
        for (unsigned n = 0; n < 30; ++n) test::write(games / ("Other" + std::to_string(n) + ".menu"), "fixture");
        for (const char* file : {"Standalone.bin", "cover.png", "settings.cfg", "save.srm", "save.sav", "clock.rtc", ".hidden.menu"})
            test::write(games / file, "fixture");
        require(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings; settings.fullscreen = false; settings.cores = root / "cores";
        settings.set_game_directory(games);
        Video video(settings, true); Input input; Core core(settings, video, input);
        ImGui::CreateContext(); ImGui::GetIO().IniFilename = nullptr;
        require(ImGui_ImplSDL3_InitForOpenGL(video.window, video.frontend) && ImGui_ImplOpenGL3_Init("#version 330 core"),
                "initialize UI");
        struct UIGuard {
            ~UIGuard() { ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext(); }
        } ui;
        Menu menu(settings, video, input, core);
        MenuHarness h{settings, video, input, core, menu}; h.frame();
        navigation_tests(h);
        core_ordering_tests(h, root);
        auto id = attach(h);
        browser_tests(h, games, fixture);
        controller_tests(h, id);
        pause_tests(h);
        settings_tests(h);
        cli_override_tests(h);
        resizing_tests(h);
        start_rumble();
        h.choose("stop");
        require(!core.loaded && settings.active_game.empty(), "stop retained a loaded game/profile");
        require(motors == std::array<Uint16, 2>{}, "unload left rumble active");
        input.snapshot();
        require(motors == std::array<Uint16, 2>{}, "unload retained replayable rumble");
        other_system_tests(h, fixture, game);
        dynamic_option_tests(h, fixture, game);
        disk_unregister_tests(h, fixture, game);
        core_notification_tests(h, fixture, game);
        game_global_tests(h, fixture, root);
        save_failure_tests(h, fixture, root);
        directory_override_tests(h, root);
        h.main(); h.choose("settings"); h.choose("directories");
        auto replacement = root / "replacement"; fs::create_directories(replacement);
        h.choose("data"); h.choose("parent"); h.choose(replacement.string()); h.choose("select-directory");
        require(settings.root == data && settings.next_data == replacement &&
                Settings().root == replacement && Settings(data).root == data,
                "data directory replacement was not deferred to restart");
        input.removed(id); SDL_DetachVirtualJoystick(id);
        std::cout << "PASS: navigation, mouse/keyboard/controller interaction, profiles, persistence, hotplug, recovery and resizing\n";
    } catch (const std::exception& error) {
        std::cerr << "Menu test: " << error.what() << '\n'; return 1;
    }
}
