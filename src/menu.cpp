#include "menu.hpp"
#include "menu_fonts.hpp"
#include "menu_palette.hpp"
#include "description_ticker.hpp"
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <algorithm>
#include <cfloat>
#include <cctype>
#include <cmath>
#include <iostream>

namespace {
constexpr ImU32 ink = IM_COL32(229, 240, 244, 255), muted = IM_COL32(147, 173, 185, 255),
                highlight = MenuPalette::accent;
using MenuPalette::surface_alpha;
// Readable screen swatches, not hardware LED bytes. Keep all player badges on
// the same palette without changing the actual controller lightbar output.
constexpr std::array<ImU32, 8> player_previews{
    IM_COL32(98, 140, 255, 255), IM_COL32(255, 119, 119, 255), IM_COL32(108, 222, 148, 255),
    IM_COL32(238, 142, 219, 255), IM_COL32(237, 179, 117, 255), IM_COL32(104, 217, 205, 255),
    IM_COL32(229, 240, 244, 255), IM_COL32(237, 237, 117, 255)};
std::string bool_label(bool value) { return value ? "On" : "Off"; }
const char* core_message_prefix(retro_log_level level) {
    switch (level) {
        case RETRO_LOG_DEBUG: return "Core debug: ";
        case RETRO_LOG_INFO: return "Core info: ";
        case RETRO_LOG_WARN: return "Core warning: ";
        case RETRO_LOG_ERROR: return "Core error: ";
        default: return "Core: ";
    }
}
std::string display_label(const std::string& value) {
    return value.empty() ? "Primary display (SDL / compositor)" : value;
}
std::string frontend_label(const Json& value) {
    if (value.is_number()) return value.dump();
    return value.is_boolean() ? bool_label(value.get<bool>()) : display_label(value.get<std::string>());
}
std::string single_line(const std::string& value) {
    std::string result;
    bool space = false;
    for (unsigned char c : value) {
        if (std::isspace(c)) space = !result.empty();
        else {
            if (space) result += ' ';
            result += char(c); space = false;
        }
    }
    return result;
}
}

double Menu::now() { return SDL_GetTicksNS() / 1e9; }

Menu::Menu(Settings& s, Video& v, Input& i, Core& c)
    : settings(s), video(v), input(i), core(c), last_game_browser(s.browser_start()),
      applied_display(s.display), applied_fullscreen(bool(SDL_GetWindowFlags(v.window) & SDL_WINDOW_FULLSCREEN)) {
    input.set_rumble_enabled(s.value("rumble").get<bool>());
    for (const auto& [key, warning] : s.directory_warnings) notify(warning, true);
    rebuild();
    check_batteries();
}

void Menu::check_batteries() {
    for (auto* pad : input.pads) if (pad && SDL_GamepadConnected(pad)) {
        int percent = -1;
        auto state = SDL_GetGamepadPowerInfo(pad, &percent);
        battery_update(SDL_GetGamepadID(pad), state, percent);
    }
}

void Menu::battery_update(SDL_JoystickID id, SDL_PowerState state, int percent) {
    for (unsigned p = 0; p < input.pads.size(); ++p) {
        auto* pad = input.pads[p];
        if (!pad || SDL_GetGamepadID(pad) != id || !SDL_GamepadConnected(pad)) continue;
        if (battery_alerts.observe(id, state, percent)) {
            const char* name = SDL_GetGamepadName(pad);
            notify("Low battery (" + std::to_string(percent) + "%): " +
                   (name ? name : "Controller") + ".", true, int(p));
        }
        return;
    }
}

void Menu::notify(const std::string& text, bool error, int player) {
    Notification notification{text, error, now() + (error ? 8 : 4),
                              player >= 0 && player < int(input.pads.size()) ? player : -1};
    notification.priority = error ? 3 : 0;
    notification.level = error ? RETRO_LOG_ERROR : RETRO_LOG_INFO;
    enqueue_notification(std::move(notification));
}

void Menu::enqueue_notification(Notification notification) {
    if (notification.from_core && notification.status_update)
        std::erase_if(notifications, [](const auto& n) { return n.from_core && n.status_update; });
    if (notifications.size() >= 128) {
        auto lowest = std::min_element(notifications.begin(), notifications.end(),
            [](const auto& a, const auto& b) { return a.priority < b.priority; });
        if (lowest->priority > notification.priority) return;
        notifications.erase(lowest);
    }
    notifications.push_back(std::move(notification));
}

void Menu::report_error(const std::string& message, const std::exception& error) {
    std::cerr << message << " " << error.what() << '\n';
    notify(message, true);
}

void Menu::pause(bool paused) {
    try { core.audio.pause(paused); }
    catch (const std::exception& e) {
        report_error("Audio could not be resumed.", e);
        return;
    }
    menu = paused;
    held_direction = 0;
    dropdown.reset();
    dragging = 0;
    core.last_frame_ns = 0;
    input.release_keys();
    if (!paused) input.resume_block = true;
    if (paused) {
        input.stop_rumble();
        SDL_ShowCursor(); SDL_EnableScreenSaver();
        location = {}; history.clear(); rebuild();
    } else { SDL_HideCursor(); SDL_DisableScreenSaver(); }
}

void Menu::apply_settings(bool controllers) {
    auto display = settings.value("display").get<std::string>();
    bool fullscreen = settings.value("fullscreen").get<bool>();
    if (display != applied_display || fullscreen != applied_fullscreen) {
        try { video.fullscreen(display, fullscreen); }
        catch (...) {
            try { video.fullscreen(applied_display, applied_fullscreen); }
            catch (const std::exception& e) { std::cerr << "Display rollback: " << e.what() << '\n'; }
            throw;
        }
        applied_display = display;
        applied_fullscreen = fullscreen;
    }
    input.set_rumble_enabled(settings.value("rumble").get<bool>());
    core.set_notification_level(settings.value("core_notifications").get<std::string>());
    if (!settings.value("ds_motion_pointer").get<bool>()) input.set_motion_enabled(false);
    if (core.loaded) {
        core.refresh_options();
        if (controllers) core.configure_controllers();
    }
}

void Menu::stop_game() { finish_game(false); }

void Menu::request_quit() { finish_game(true); }

void Menu::finish_game(bool quitting, bool discard_save) {
    pause(true);
    if (quitting) {
        // A broken save location must not prevent writing otherwise-writable
        // settings. Menu edits are also persisted when they are committed.
        try { settings.remember_browser(game_browser_path()); settings.write(); }
        catch (const std::exception& e) { report_error("Settings could not be written.", e); }
    }
    try { core.unload(discard_save); }
    catch (const std::exception& e) {
        report_error("Save data could not be written. Your game is still loaded.", e);
        save_failure_quit = quitting;
        go(Page::SaveFailure);
        return;
    }
    video.clear_frame();
    try { apply_settings(); } catch (const std::exception& e) { report_error("Display could not be changed.", e); }
    pause(true);
    if (quitting) quit = true;
}

std::string Menu::core_name(const fs::path& path) {
    auto name = lower(path.filename().string());
    static const std::map<std::string, std::string> additional{
        {"melondsds_libretro.so", "melonDS DS"}, {"mesen_libretro.so", "Mesen"},
        {"mgba_libretro.so", "mGBA"},
        {"mupen64plus_next_libretro.so", "Mupen64Plus-Next"}, {"pcsx2_libretro.so", "PCSX2"},
        {"picodrive_libretro.so", "PicoDrive"}, {"stella2023_libretro.so", "Stella 2023"},
    };
    if (auto it = additional.find(name); it != additional.end()) return it->second;
    if (name.find("swanstation") != std::string::npos) return "SwanStation";
    if (name.find("bsnes") != std::string::npos) return "bsnes-hd";
    if (name.find("dolphin") != std::string::npos) return "Dolphin";
    if (name.find("np2kai") != std::string::npos) return "NP2kai";
    return path.stem().string();
}

std::string Menu::system_name() const {
    auto name = console_name(core.path);
    return name == "Super Nintendo" ? "SNES" : name == "Nintendo Entertainment System / Famicom" ? "NES" :
        name == "Game Boy / Game Boy Color / Game Boy Advance" ? "Game Boy / Color / Advance" : name;
}

bool Menu::has_discs() const {
    return core.loaded && core.disk.get_num_images && core.disk.get_image_index &&
        core.disk.set_eject_state && core.disk.set_image_index && core.disk.get_num_images() > 0;
}

void Menu::go(Page page, bool per_game, const std::string& category) {
    auto breadcrumb = rows.empty() ? std::string{} : rows[selected_index()].label;
    history.push_back(location);
    location = {};
    location.page = page; location.per_game = per_game; location.category = category;
    location.breadcrumb = std::move(breadcrumb);
    reveal_selection = true;
    dropdown.reset();
    try { rebuild(); }
    catch (...) {
        location = history.back(); history.pop_back();
        rebuild();
        throw;
    }
}

std::vector<std::string> Menu::breadcrumbs() const {
    std::vector<std::string> result;
    result.reserve(history.size() + 1);
    for (const auto& frame : history) result.push_back(frame.breadcrumb);
    result.push_back(location.breadcrumb);
    return result;
}

void Menu::back() {
    if (dropdown) { dropdown.reset(); return; }
    if (history.empty()) return;
    location = history.back(); history.pop_back();
    reveal_selection = true;
    dragging = 0;
    try { rebuild(); }
    catch (const std::exception& e) {
        report_error("Directory is unavailable.", e);
        location = {}; history.clear(); rebuild();
    }
}

void Menu::add_back() {
    Row row;
    row.id = "back"; row.label = "Back"; row.back = true;
    row.description = "Return to the previous menu.";
    row.action = [this] { back(); };
    rows.push_back(std::move(row));
}

void Menu::add_navigation(const std::string& id, const std::string& label, const std::string& description,
                          Page page, bool per_game) {
    Row row;
    row.id = id; row.label = label; row.description = description;
    row.action = [this, page, per_game] { go(page, per_game); };
    rows.push_back(std::move(row));
}

void Menu::add_frontend(const std::string& key, const std::string& label,
                       const std::string& description, bool per_game, std::vector<Choice> choices) {
    Row row;
    row.id = key; row.label = label; row.description = description;
    auto general = settings.general_value(key);
    if (choices.empty()) choices = {{"On", true}, {"Off", false}};
    if (per_game) {
        auto label = frontend_label(general);
        for (const auto& choice : choices) if (choice.value == general) { label = choice.label; break; }
        choices.insert(choices.begin(), {"Default (" + label + ")", {}, true});
    }
    bool temporary = settings.launch_overridden(key);
    Json selected = per_game || temporary ? settings.value(key) : general;
    bool inherited = per_game && !settings.overridden(key) && !temporary;
    row.choices = choices;
    for (size_t n = 0; n < choices.size(); ++n) {
        if ((inherited && choices[n].inherit) || (!inherited && !choices[n].inherit && choices[n].value == selected)) {
            row.choice = int(n); break;
        }
    }
    row.value = choices[row.choice].label;
    row.commit = [this, key, per_game](const Choice& choice) {
        Settings previous = settings;
        try {
            if (choice.inherit) settings.inherit(key);
            else settings.set_value(key, choice.value, per_game);
            apply_settings(key == "multitap" || key == "nes_multitap" || key.starts_with("ps1_controller_"));
            settings.write();
        } catch (...) {
            settings = previous;
            apply_settings(key == "multitap" || key == "nes_multitap" || key.starts_with("ps1_controller_"));
            throw;
        }
    };
    rows.push_back(std::move(row));
}

void Menu::add_option(const Option& option, bool per_game) {
    Row row;
    row.id = option.key; row.label = option.title;
    row.icon = menu_option_icon(core.path.filename().string(), option.key);
    row.description = option.description.empty() ? "Configure this core option." : option.description;
    auto friendly = [&option](const std::string& value) {
        auto it = std::find(option.values.begin(), option.values.end(), value);
        size_t index = size_t(it - option.values.begin());
        return index < option.labels.size() ? option.labels[index] : value;
    };
    auto general = core.resolved_option(option, false);
    auto saved = settings.options.find(option.key);
    if (saved != settings.options.end() && saved->second != general)
        row.description += " The saved global choice is currently unavailable. Its fallback is " +
            friendly(general) + "; your saved choice is kept for when it becomes available again.";
    if (per_game) row.choices.push_back({"Default (" + friendly(general) + ")", {}, true});
    for (const auto& value : option.values) row.choices.push_back({friendly(value), value});
    bool temporary = settings.launch_overridden(option.key, true);
    auto value = per_game || temporary ? core.active_options.at(option.key) : general;
    bool inherited = per_game && !settings.overridden(option.key, true) && !temporary;
    for (size_t n = 0; n < row.choices.size(); ++n)
        if ((inherited && row.choices[n].inherit) ||
            (!inherited && !row.choices[n].inherit && row.choices[n].value == value)) {
            row.choice = int(n); break;
        }
    row.value = row.choices[row.choice].label;
    row.commit = [this, key = option.key, per_game](const Choice& choice) {
        Settings previous = settings;
        try {
            if (choice.inherit) { settings.inherit(key, true); core.refresh_options(); }
            else core.change_option(key, choice.value.get<std::string>(), per_game);
            if (key == "swanstation_ControllerPorts_MultitapMode") core.configure_controllers();
            settings.write();
        } catch (...) {
            settings = previous; core.refresh_options();
            if (key == "swanstation_ControllerPorts_MultitapMode") core.configure_controllers();
            throw;
        }
    };
    rows.push_back(std::move(row));
}

void Menu::add_system_options(bool per_game) {
    auto system = console_name(core.path);
    if (system == "PlayStation") {
        auto multitap = std::find_if(core.options.begin(), core.options.end(),
            [](const auto& option) { return option.key == "swanstation_ControllerPorts_MultitapMode"; });
        if (multitap != core.options.end()) {
            Option option = *multitap; option.title = "Multitap";
            option.description = "Port 1 maps players 1-4 to its adapter and player 5 to port 2. Port 2 keeps player 1 on port 1 and maps players 2-5 to its adapter. Both supports eight.";
            add_option(option, per_game);
        }
        for (unsigned p = 0; p < 2; ++p) {
            auto key = "swanstation_Controller" + std::to_string(p + 1) + "_ForceAnalog";
            auto it = std::find_if(core.options.begin(), core.options.end(), [&](const auto& option) { return option.key == key; });
            std::vector<Choice> choices{{"Digital", "digital"}, {"DualShock", "dualshock"}};
            if (it != core.options.end()) choices.push_back({"DualShock — Force analog", "forced_analog"});
            add_frontend("ps1_controller_" + std::to_string(p), "Controller mode",
                "Digital maximizes compatibility. DualShock lets the game or Analog Mode Combo control analog mode. "
                "Force analog is for compatible games that need it; it can cause problems with older games.",
                per_game, choices);
            rows.back().player = int(p);
        }
    } else if (system == "Nintendo Entertainment System / Famicom")
        add_frontend("nes_multitap", "Multiplayer adapter",
            "Auto uses the core's game detection. Four Score enables four NES controllers; Famicom uses the expansion-port adapter.",
            per_game, {{"Auto (core detection)", "auto"}, {"Off (two players)", "off"},
                       {"Four Score (four players)", "four_score"}, {"Famicom 4-player adapter", "famicom"}});
    else if (system == "Super Nintendo")
        add_frontend("multitap", "Multitap on port 2", "Enable players 2–5 through an SNES multitap.", per_game);
    else if (system == "Nintendo DS") {
        add_frontend("ds_motion_pointer", "Motion-control pointing",
            "Aim with P1's player-space gyro using its accelerometer. Gyro-only controllers use local yaw/pitch. "
            "The mapped pointer joystick can reposition the same cursor. "
            "Use the core's mapped Touch Joystick action to touch/drag. "
            "Requires a gyro-capable controller and the core's Touch Mode set to Pointer or Auto. ", per_game);
        std::vector<Choice> sensitivities;
        for (int percent : ds_gyro_sensitivities)
            sensitivities.push_back({std::to_string(percent) + "%", percent});
        for (unsigned axis = 0; axis < 2; ++axis) {
            auto choices = sensitivities;
            auto preserve_saved = [&](const Json& value) {
                if (std::none_of(choices.begin(), choices.end(), [&](const auto& choice) { return choice.value == value; }))
                    choices.push_back({std::to_string(value.get<int>()) + "%", value});
            };
            auto key = ds_gyro_sensitivity_keys[axis];
            preserve_saved(settings.general_value(key));
            if (per_game) preserve_saved(settings.value(key));
            add_frontend(ds_gyro_sensitivity_keys[axis], axis == 0 ? "Gyro sensitivity — X-axis" : "Gyro sensitivity — Y-axis",
                axis == 0 ? "Set horizontal gyro-pointer speed. 100% is the default. Does not change joystick speed." :
                            "Set vertical gyro-pointer speed. 100% is the default. Does not change joystick speed.",
                per_game, choices);
        }
    }
}

void Menu::add_binding(unsigned source, bool keyboard, bool per_game) {
    Row row;
    row.id = std::string(keyboard ? "keybinding:" : "binding:") + binding_ids[source];
    row.icon = "input:" + std::string(binding_ids[source]);
    row.label = binding_labels[source];
    auto core_id = lower(core.path.filename().string());
    bool pc98 = !keyboard && pc98_binding_core(core_id);
    row.description = keyboard ? "Physical keyboard to P1 RetroPad mappings." :
        pc98 ? "RetroPad to keyboard mappings." :
        "RetroPad to core input mappings.";
    auto label = [&](const std::string& target) -> std::string {
        if (target == "none") return "Unmapped";
        if (keyboard || pc98) {
            for (const auto& key : binding_keys()) if (key.id == target) return key.label;
        } else if (int index = binding_index(target); index >= 0) return single_line(core.input_label(unsigned(index)));
        return "Unmapped";
    };
    auto inherited = keyboard ? (per_game ? settings.keyboard_binding(source, false) : default_keyboard_binding(source)) :
        per_game ? settings.core_binding(core_id, source, false) : default_core_binding(core_id, source);
    row.choices.push_back({"Default (" + label(inherited) + ")", {}, true});
    row.choices.push_back({"Unmapped", "none"});
    if (keyboard || pc98) {
        for (const auto& key : binding_keys())
            if (valid_binding_key(key.id, pc98)) row.choices.push_back({key.label, key.id});
    } else for (unsigned target : binding_order)
        row.choices.push_back({label(binding_ids[target]), binding_ids[target], false, -1,
                               "input:" + std::string(binding_ids[target])});
    row.choices[1].icon = "zero-config";
    bool uses_default = keyboard ? (per_game ? !settings.keyboard_binding_overridden(source) :
        !settings.keyboard_bindings.contains(binding_ids[source])) :
        per_game ? !settings.binding_overridden(core_id, source) :
        !settings.core_bindings.contains(core_id) || !settings.core_bindings[core_id].is_object() ||
            !settings.core_bindings[core_id].contains(binding_ids[source]);
    auto current = keyboard ? settings.keyboard_binding(source, per_game) : settings.core_binding(core_id, source, per_game);
    if (!uses_default) for (size_t n = 1; n < row.choices.size(); ++n)
        if (row.choices[n].value == current) row.choice = int(n);
    row.value = row.choices[row.choice].label;
    row.commit = [this, keyboard, per_game, core_id, source](const Choice& choice) {
        Settings previous = settings;
        try {
            auto target = choice.inherit ? "none" : choice.value.get<std::string>();
            if (keyboard) settings.set_keyboard_binding(source, target, choice.inherit, per_game);
            else settings.set_core_binding(core_id, source, target, per_game, choice.inherit);
            settings.write();
        } catch (...) { settings = previous; throw; }
    };
    rows.push_back(std::move(row));
}

void Menu::add_disc() {
    Row row;
    row.id = "disc"; row.label = "Disc"; row.description = "Change the inserted disc.";
    row.choice = int(core.disk.get_image_index());
    for (unsigned n = 0; n < core.disk.get_num_images(); ++n)
        row.choices.push_back({"Disc " + std::to_string(n + 1), n});
    row.choice = std::clamp(row.choice, 0, int(row.choices.size()) - 1);
    row.value = row.choices[row.choice].label;
    row.commit = [this](const Choice& choice) {
        unsigned previous = core.disk.get_image_index();
        bool ejected = core.disk.get_eject_state && core.disk.get_eject_state();
        if (!core.disk.set_eject_state(true) || !core.disk.set_image_index(choice.value.get<unsigned>()) ||
            !core.disk.set_eject_state(false)) {
            core.disk.set_eject_state(true);
            core.disk.set_image_index(previous);
            core.disk.set_eject_state(ejected);
            throw std::runtime_error("Core rejected disc change.");
        }
    };
    rows.push_back(std::move(row));
}

void Menu::choose_directory(const std::string& key) {
    if (core.loaded) return;
    fs::path path = settings.effective_directory(key);
    std::error_code error;
    while (!path.empty() && !fs::is_directory(path, error)) { path = path.parent_path(); error.clear(); }
    if (path.empty()) path = settings.browser_start();
    go(Page::Browser);
    location.directory_key = key;
    browse(path);
}

void Menu::browse(const fs::path& directory) {
    auto checked = Settings::checked_directory(directory);
    // Enumerate before changing state, so an inaccessible directory keeps the old list.
    fs::directory_iterator test(checked);
    location.directory = checked;
    location.selected = "back"; location.scroll = 0;
    if (location.directory_key.empty()) last_game_browser = checked;
    rebuild();
}

void Menu::launch(const fs::path& path) {
    bool launched = false;
    try {
        core.load(path, pending_game);
        launched = true;
        apply_settings(true);
        settings.preferred_cores[Settings::game_identity(pending_game)] = path.string();
        settings.remember_browser(last_game_browser);
        settings.write();
        pause(false);
    } catch (const std::exception& e) {
        // A failed preflight save leaves the original game live. Do not unload
        // it accidentally while handling a failed replacement launch.
        if (launched || !core.loaded)
            try { core.unload(); apply_settings(); } catch (const std::exception& cleanup) { std::cerr << cleanup.what() << '\n'; }
        if (core.loaded) pause(true);
        report_error("Game could not be loaded.", e);
    }
}

void Menu::rebuild() {
    rows.clear(); title.clear(); trail.clear();
    bool per_game = location.per_game;
    auto visible_option = [ps1 = console_name(core.path) == "PlayStation"](const Option& option) {
        // These native options are represented once by the direct console controls.
        return option.visible && !(ps1 && (option.key == "swanstation_Controller1_ForceAnalog" ||
                                          option.key == "swanstation_Controller2_ForceAnalog" ||
                                          option.key == "swanstation_ControllerPorts_MultitapMode"));
    };
    if (location.page != Page::Main) add_back();
    switch (location.page) {
        case Page::Main: {
            title = "Main menu";
            auto action = [this](const std::string& id, const std::string& label, const std::string& desc,
                                 std::function<void()> fn) {
                Row row; row.id = id; row.label = label; row.description = desc; row.action = std::move(fn);
                rows.push_back(std::move(row));
            };
            if (core.loaded) {
                action("resume", "Resume", "Return to your game.", [this] { pause(false); });
                action("reset", "Reset game", "Reset this game and resume immediately. Unsaved progress will be lost.",
                       [this] { core.reset(); pause(false); });
                action("stop", "Stop game", "Stop this game.", [this] { stop_game(); });
                add_navigation("console", system_name() + " settings",
                               "Configure emulation, controller modes and input mappings.", Page::Console);
                add_navigation("pergame", "Per-game settings", "Override settings for this game file.", Page::PerGame);
            } else action("start", "Start game", "Start a game from your games directory.", [this] {
                go(Page::Browser); browse(settings.browser_start());
            });
            add_navigation("controllers", "Controllers", "Assign connected controllers to player slots.", Page::Controllers);
            add_navigation("settings", "Global settings", "Configure display and directories.", Page::Settings);
            action("quit", "Quit", "Quit Lilt.", [this] { request_quit(); });
            break;
        }
        case Page::Controllers:
            title = "Controllers";
            for (unsigned p = 0; p < input.pads.size(); ++p) {
                Row row;
                row.id = "player" + std::to_string(p); row.table = true; row.player = int(p);
                auto* pad = input.pads[p];
                row.enabled = pad && SDL_GamepadConnected(pad);
                const char* name = row.enabled ? SDL_GetGamepadName(pad) : nullptr;
                row.label = row.enabled ? (name ? name : "Controller") : "Not connected";
                row.focusable = row.enabled;
                row.description = row.enabled ?
                    "Move this controller to any player slot. Occupied slots swap controllers; choosing its current slot changes nothing." :
                    "Controller assignment.";
                if (row.enabled) {
                    row.choice = int(p);
                    for (unsigned target = 0; target < input.pads.size(); ++target) {
                        auto label = "P" + std::to_string(target + 1);
                        if (target == p) label += " (current)";
                        else if (input.pads[target] && SDL_GamepadConnected(input.pads[target])) {
                            const char* other = SDL_GetGamepadName(input.pads[target]);
                            label += " — " + single_line(other ? other : "Controller");
                        } else label += " (empty)";
                        row.choices.push_back({label, target, false, int(target)});
                    }
                    // Bind to the physical connection, not a slot that hotplug
                    // or another assignment could have changed in the meantime.
                    auto id = SDL_GetGamepadID(pad);
                    row.commit = [this, id](const Choice& choice) {
                        unsigned target = choice.value.get<unsigned>();
                        if (target >= input.pads.size()) throw std::runtime_error("Invalid player slot.");
                        for (unsigned source = 0; source < input.pads.size(); ++source)
                            if (input.pads[source] && SDL_GetGamepadID(input.pads[source]) == id &&
                                SDL_GamepadConnected(input.pads[source])) {
                                input.swap_players(source, target);
                                location.selected = "player" + std::to_string(target);
                                reveal_selection = true;
                                return;
                            }
                        throw std::runtime_error("The controller is no longer connected.");
                    };
                }
                rows.push_back(std::move(row));
            }
            break;
        case Page::Settings:
            title = per_game ? "Lilt settings" : "Global settings";
            add_navigation("display", "Display", "Configure presentation and scaling.", Page::Display, per_game);
            if (!per_game) add_navigation("directories", "Directories", "Choose core, game and data locations.", Page::Directories);
            add_navigation("controller-settings", "Controllers",
                "Configure rumble, disconnect behavior and keyboard input.", Page::ControllerSettings, per_game);
            add_frontend("core_notifications", "Core notifications",
                "Choose the minimum severity of on-screen core messages. Lilt alerts and core logging are unaffected.", per_game,
                {{"Debug and up", "debug"}, {"Info and up", "info"}, {"Warnings and up", "warning"},
                 {"Errors only", "error"}, {"None", "none"}});
            break;
        case Page::ControllerSettings:
            title = "Controller settings";
            add_frontend("rumble", "Enable rumble",
                "Allow controller vibration requested by games. Turning this off stops vibration immediately.", per_game);
            add_frontend("pause_on_controller_disconnect", "Pause on controller disconnect",
                "Pause gameplay when an assigned controller disconnects. Reconnecting never resumes automatically.", per_game);
            add_navigation("keyboard-mapping", "Keyboard to RetroPad",
                "Configure keyboard input for P1. Not used for PC-98.", Page::KeyboardMapping, per_game);
            break;
        case Page::Display: {
            title = "Display";
            std::vector<Choice> displays{{"Primary display (SDL / compositor)", ""}};
            int count = 0; auto ids = SDL_GetDisplays(&count);
            for (int n = 0; n < count; ++n) {
                const char* name = SDL_GetDisplayName(ids[n]);
                if (name) displays.push_back({name, name});
            }
            SDL_free(ids);
            auto stored = settings.general_value("display").get<std::string>();
            if (!stored.empty() && std::none_of(displays.begin(), displays.end(), [&](const auto& c) { return c.value == stored; }))
                displays.push_back({stored + " (unavailable)", stored});
            auto effective = settings.value("display").get<std::string>();
            if (per_game && !effective.empty() &&
                std::none_of(displays.begin(), displays.end(), [&](const auto& c) { return c.value == effective; }))
                displays.push_back({effective + " (unavailable)", effective});
            add_frontend("display", "Monitor", "Choose the output display.", per_game, displays);
            add_frontend("fullscreen", "Fullscreen", "Change fullscreen immediately.", per_game);
            add_frontend("fps", "Show FPS", "Show frame rate, core time and queued audio.", per_game);
            add_frontend("linear", "Smooth pixel scaling", "Choose smooth or nearest-neighbor pixel scaling.", per_game);
            break;
        }
        case Page::Directories: {
            title = "Directories";
            for (const auto& [key, label] : std::vector<std::pair<std::string, std::string>>{
                {"cores", "Cores"}, {"games", "Games"}, {"data", "Data"},
                {"system", "Firmware"}, {"saves", "Saves"}}) {
                Row row; row.id = key; row.label = label;
                row.value = (settings.launch_directories.contains(key) ?
                    settings.effective_directory(key) : settings.directory(key)).string();
                row.description = core.loaded ? "Stop the game before changing directories." :
                    key == "data" ? "Choose the data directory for the next launch." : "Choose a directory without moving existing files.";
                if (auto warning = settings.directory_warnings.find(key); warning != settings.directory_warnings.end())
                    row.description += " " + warning->second;
                row.enabled = !core.loaded;
                row.action = [this, key] { choose_directory(key); };
                rows.push_back(std::move(row));
            }
            break;
        }
        case Page::Browser: {
            bool picker = !location.directory_key.empty();
            std::string label = picker ? location.directory_key == "cores" ? "Cores" :
                location.directory_key == "games" ? "Games" : location.directory_key == "data" ? "Data" :
                location.directory_key == "system" ? "Firmware" : "Saves" : "Start game";
            title = label + " - " + (location.directory.filename().empty() ? "/" : location.directory.filename().string());
            Row parent; parent.id = "parent"; parent.label = "<Parent directory>";
            parent.description = "Open the parent directory.";
            parent.action = [this] { browse(location.directory.parent_path()); };
            rows.push_back(std::move(parent));
            if (picker) {
                Row row; row.id = "select-directory"; row.label = "<Select>";
                row.description = location.directory_key == "data" ? "Use this directory on the next launch." : "Use this directory.";
                row.action = [this] {
                    if (core.loaded) throw std::runtime_error("A game is loaded.");
                    auto directory = Settings::checked_directory(location.directory);
                    Settings previous = settings;
                    try {
                        const auto& key = location.directory_key;
                        settings.set_directory(key, directory);
                        settings.write();
                        if (key == "games") last_game_browser = directory;
                    } catch (...) { settings = previous; throw; }
                    back();
                };
                rows.push_back(std::move(row));
            }
            if (!location.directory.empty()) {
                std::vector<std::pair<fs::path, bool>> entries;
                for (const auto& entry : fs::directory_iterator(location.directory)) {
                    std::error_code error;
                    bool directory = entry.is_directory(error);
                    if (error || (!directory && picker)) continue;
                    auto name = entry.path().filename().string();
                    if (!picker && name.starts_with(".")) continue;
                    auto ext = lower(entry.path().extension().string());
                    if (!directory && (ext == ".png" || ext == ".cfg" || ext == ".srm" || ext == ".sav" || ext == ".rtc")) continue;
                    if (!directory && !entry.is_regular_file(error)) continue;
                    entries.emplace_back(entry.path(), directory);
                }
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) {
                    return a.second != b.second ? a.second : lower(a.first.filename().string()) < lower(b.first.filename().string());
                });
                for (const auto& [path, directory] : entries) {
                    Row row; row.id = path.string(); row.label = path.filename().string();
                    row.icon = directory ? "folder" : suggested_core(path).empty() ? "file-unknown" : "file";
                    row.description = directory ? "Open this directory." : "Choose a core for this game.";
                    row.action = [this, path, directory] {
                        if (directory) browse(path);
                        else {
                            pending_game = path;
                            go(Page::Cores);
                            auto it = settings.preferred_cores.find(Settings::game_identity(path));
                            if (it != settings.preferred_cores.end() &&
                                std::any_of(rows.begin(), rows.end(), [&](const auto& r) { return r.id == it->second; }))
                                location.selected = it->second;
                            // Suggested installed cores are already first. If a
                            // remembered core is unavailable, use that fallback.
                            else if (rows.size() > 1) location.selected = rows[1].id;
                        }
                    };
                    rows.push_back(std::move(row));
                }
            }
            break;
        }
        case Page::Cores: {
            title = "Choose core";
            auto suggestions = suggested_core(pending_game);
            auto rank = [&](const fs::path& path) -> size_t {
                auto found = std::find(suggestions.begin(), suggestions.end(), lower(path.filename().string()));
                return size_t(found - suggestions.begin());
            };
            std::vector<fs::path> paths;
            for (const auto& entry : fs::directory_iterator(settings.cores))
                if (entry.is_regular_file() && lower(entry.path().extension().string()) == ".so") paths.push_back(entry.path());
            std::sort(paths.begin(), paths.end(), [&](const auto& a, const auto& b) {
                auto ra = rank(a), rb = rank(b);
                if (ra != rb) return ra < rb;
                auto na = lower(a.filename().string()), nb = lower(b.filename().string());
                return na == nb ? a.filename().string() < b.filename().string() : na < nb;
            });
            for (const auto& path : paths) {
                Row row; row.id = path.string();
                row.icon = "cpu";
                row.label = core_name(path) + (rank(path) < suggestions.size() ? " (Suggested)" : "");
                row.value = console_name(path);
                row.description = "Start this game with " + core_name(path) + ".";
                row.action = [this, path] { launch(path); };
                rows.push_back(std::move(row));
            }
            break;
        }
        case Page::Console: {
            title = system_name() + " settings";
            add_system_options(per_game);
            add_navigation("input-mapping", "Input mapping", "Configure shared RetroPad bindings for this core.",
                           Page::InputMapping, per_game);
            std::set<std::string> added;
            for (const auto& category : core.categories) {
                if (std::none_of(core.options.begin(), core.options.end(), [&](const auto& o) { return visible_option(o) && o.category == category.key; })) continue;
                Row row; row.id = "category:" + category.key; row.label = category.title; row.description = category.description;
                row.icon = menu_category_icon(core.path.filename().string(), category.key);
                row.action = [this, key = category.key, per_game] { go(Page::Options, per_game, key); };
                rows.push_back(std::move(row)); added.insert(category.key);
            }
            for (const auto& option : core.options) {
                if (!visible_option(option) || added.contains(option.category)) continue;
                Row row; row.id = "category:" + option.category; row.label = option.category.empty() ? "Options" : option.category;
                row.icon = menu_category_icon(core.path.filename().string(), option.category);
                row.description = "Configure core options.";
                row.action = [this, key = option.category, per_game] { go(Page::Options, per_game, key); };
                rows.push_back(std::move(row)); added.insert(option.category);
            }
            // Disc insertion is an operation, not a saved per-game preference.
            if (!per_game && has_discs()) add_disc();
            break;
        }
        case Page::InputMapping:
        case Page::KeyboardMapping: {
            bool keyboard = location.page == Page::KeyboardMapping;
            title = keyboard ? "Keyboard to RetroPad" : pc98_binding_core(lower(core.path.filename().string())) ?
                "RetroPad to keyboard" : "RetroPad to core";
            for (unsigned source : binding_order) add_binding(source, keyboard, per_game);
            break;
        }
        case Page::Options:
            title = location.category.empty() ? "Options" : location.category;
            for (const auto& category : core.categories) if (category.key == location.category) title = category.title;
            for (const auto& option : core.options)
                if (visible_option(option) && option.category == location.category) add_option(option, per_game);
            break;
        case Page::PerGame:
            title = "Per-game settings";
            add_navigation("console", system_name() + " settings",
                           "Override emulation, controller modes and input mappings for this game.", Page::Console, true);
            add_navigation("general", "Lilt settings", "Override display, controller and notification settings for this game.", Page::Settings, true);
            break;
        case Page::SaveFailure:
        case Page::DiscardSave: {
            bool confirming = location.page == Page::DiscardSave;
            title = confirming ? "Discard unsaved progress?" : "Save failed — game retained";
            auto action = [&](const char* id, const char* label, const char* description,
                              const char* icon, std::function<void()> fn) {
                Row row; row.id = id; row.label = label; row.description = description;
                row.icon = icon; row.action = std::move(fn); rows.push_back(std::move(row));
            };
            if (confirming) {
                action("confirm-discard-save", save_failure_quit ? "Discard and quit" : "Discard and stop",
                    "Lose progress that has not reached disk. This cannot be undone.",
                    save_failure_quit ? "power" : "player-stop", [this] { finish_game(save_failure_quit, true); });
            } else {
                action("retry-save", "Retry saving", "Save the retained game, then complete the requested stop or quit.",
                    "device-floppy", [this] { finish_game(save_failure_quit); });
                action("cancel-save", "Keep playing", "Cancel stopping or quitting and resume the retained game.",
                    "player-play", [this] { pause(false); });
                action("discard-save", save_failure_quit ? "Discard and quit…" : "Discard and stop…",
                    "Review before discarding unsaved progress.",
                    save_failure_quit ? "power" : "player-stop", [this] { go(Page::DiscardSave); });
            }
            break;
        }
    }
    for (auto& row : rows) {
        if (row.icon.empty() && !row.back && row.player < 0)
            row.icon = menu_frontend_icon(row.id);
        for (auto& choice : row.choices)
            if (choice.inherit) choice.icon = "link";
        row.label = single_line(row.label);
        row.value = single_line(row.value);
        row.description = single_line(row.description);
    }
    if (std::none_of(rows.begin(), rows.end(), [&](const auto& r) { return r.id == location.selected; }))
        location.selected = rows.empty() ? "" : rows.front().id;
    if (location.breadcrumb.empty()) location.breadcrumb = single_line(title);
    if (!history.empty()) for (const auto& label : breadcrumbs()) {
        if (!trail.empty()) trail += " / ";
        trail += label;
    }
}

int Menu::selected_index() const {
    auto it = std::find_if(rows.begin(), rows.end(), [&](const auto& r) { return r.id == location.selected; });
    return it == rows.end() ? 0 : int(it - rows.begin());
}

void Menu::move(int direction) {
    reveal_selection = true;
    if (dropdown) {
        int count = int(dropdown->row.choices.size());
        dropdown->selected = (dropdown->selected + direction + count) % count;
        return;
    }
    if (rows.empty()) return;
    int index = selected_index(), count = int(rows.size());
    for (int n = 0; n < count; ++n) {
        index = (index + direction + count) % count;
        if (rows[index].focusable) { location.selected = rows[index].id; break; }
    }
}

void Menu::select() {
    if (dropdown) {
        auto active = *dropdown;
        dropdown.reset();
        try { active.row.commit(active.row.choices[active.selected]); }
        catch (const std::exception& e) { report_error("Setting could not be changed.", e); }
    } else if (!rows.empty()) {
        // Copy callbacks before transitions rebuild/destroy the current row list.
        Row row = rows[selected_index()];
        if (!row.enabled) return;
        if (!row.choices.empty()) { dropdown = Dropdown{row, row.choice, 0}; reveal_selection = true; }
        else if (row.action) {
            try { row.action(); }
            catch (const std::exception& e) { report_error("Action could not be completed.", e); }
        }
    }
    try { rebuild(); } catch (const std::exception& e) { report_error("Directory is unavailable.", e); }
}

void Menu::command(int action) {
    if (action == -1 || action == 1) move(action);
    else if (action == 2) select();
    else if (action == 3 && dropdown) dropdown.reset();
}

void Menu::events() {
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT) { request_quit(); continue; }
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            bool known = std::any_of(input.pads.begin(), input.pads.end(), [&](auto pad) {
                return pad && SDL_GetGamepadID(pad) == event.gdevice.which;
            });
            if (!known && dropdown && dropdown->row.table) dropdown.reset();
            input.added(event.gdevice.which);
            if (!known) for (unsigned p = 0; p < input.pads.size(); ++p)
                if (input.pads[p] && SDL_GetGamepadID(input.pads[p]) == event.gdevice.which)
                    notify(std::string(SDL_GetGamepadName(input.pads[p])) + " connected.", false, int(p));
            check_batteries();
            if (menu) {
                try { rebuild(); } catch (const std::exception& e) { report_error("Directory is unavailable.", e); back(); }
            }
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            battery_alerts.forget(event.gdevice.which);
            // Capture the name and current slot before removed() closes the pad.
            // Unknown/duplicate removals must not interrupt keyboard-only play.
            int player = -1;
            std::string name;
            for (unsigned p = 0; p < input.pads.size(); ++p)
                if (input.pads[p] && SDL_GetGamepadID(input.pads[p]) == event.gdevice.which) {
                    player = int(p);
                    const char* label = SDL_GetGamepadName(input.pads[p]);
                    name = single_line(label ? label : "Controller");
                    break;
                }
            input.removed(event.gdevice.which);
            if (player >= 0) {
                if (dropdown && dropdown->row.table) dropdown.reset();
                bool auto_paused = core.loaded && !menu && settings.value("pause_on_controller_disconnect").get<bool>();
                if (auto_paused) pause(true);
                notify(name + " disconnected." + (auto_paused ? " Game paused." : ""), true, player);
            }
            if (held_pad == event.gdevice.which) held_direction = 0;
            if (menu && player >= 0) {
                try { rebuild(); } catch (const std::exception& e) { report_error("Directory is unavailable.", e); back(); }
            }
        }
        if (event.type == SDL_EVENT_JOYSTICK_BATTERY_UPDATED)
            battery_update(event.jbattery.which, event.jbattery.state, event.jbattery.percent);
        if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            held_direction = 0;
            dragging = 0;
            if (core.loaded && !menu) pause(true);
        }
        bool key = event.type == SDL_EVENT_KEY_DOWN;
        bool button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        bool guide = button && event.gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE;
        bool toggle = key && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F10;
        bool escape = key && !event.key.repeat && event.key.scancode == SDL_SCANCODE_ESCAPE;
        if (guide || toggle || (escape && !input.pc98 && !menu)) {
            if (core.loaded) pause(!menu);
        } else if (key && !event.key.repeat && event.key.scancode == SDL_SCANCODE_F11) {
            Settings previous = settings;
            try {
                settings.set_value("fullscreen", !settings.value("fullscreen").get<bool>(), core.loaded &&
                    settings.overridden("fullscreen"));
                apply_settings(); settings.write();
            } catch (const std::exception& e) {
                settings = previous;
                try { apply_settings(); } catch (const std::exception& restore) { std::cerr << restore.what() << '\n'; }
                report_error("Display could not be changed.", e);
            }
            if (menu) rebuild();
        } else if (menu) {
            if (key) {
                switch (event.key.scancode) {
                    case SDL_SCANCODE_UP: command(-1); break;
                    case SDL_SCANCODE_DOWN: command(1); break;
                    case SDL_SCANCODE_RETURN: case SDL_SCANCODE_SPACE:
                        if (!event.key.repeat) command(2);
                        break;
                    case SDL_SCANCODE_LEFT: command(3); break;
                    case SDL_SCANCODE_ESCAPE: if (!event.key.repeat) back(); break;
                    default: break;
                }
            }
            if (button) {
                int direction = event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP ? -1 :
                    event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN ? 1 : 0;
                if (direction) {
                    command(direction); held_direction = direction; held_pad = event.gbutton.which;
                    held_since = now(); held_next = held_since + .38;
                } else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH) command(2);
                else if (event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_LEFT) command(3);
            }
        }
        if (event.type == SDL_EVENT_GAMEPAD_BUTTON_UP && event.gbutton.which == held_pad &&
            ((held_direction == -1 && event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_UP) ||
             (held_direction == 1 && event.gbutton.button == SDL_GAMEPAD_BUTTON_DPAD_DOWN)))
            held_direction = 0;
        ImGui_ImplSDL3_ProcessEvent(&event);
    }
    if (menu && held_direction && now() >= held_next) { command(held_direction); held_next = now() + .085; }
}

void Menu::update_fonts() {
    int w, h, pw, ph; SDL_GetWindowSize(video.window, &w, &h); SDL_GetWindowSizeInPixels(video.window, &pw, &ph);
    float logical = MenuLayout::fit(float(w), float(h)).scale;
    float density = std::clamp(logical * (w ? float(pw) / w : 1.f), .5f, 6.f);
    if (std::abs(density - font_density) < .02f) return;
    auto& io = ImGui::GetIO();
    ImGui_ImplOpenGL3_DestroyFontsTexture(); io.Fonts->Clear();
    auto load = [&](float size, bool weight) {
        return add_menu_font(*io.Fonts, size * density, weight);
    };
    regular = load(17, false); bold = load(17, true); small = load(12, false); heading = load(32, true);
    io.FontDefault = regular; io.FontGlobalScale = 1;
    font_density = density;
    reveal_selection = true;
}

void Menu::update_layout() {
    auto size = ImGui::GetIO().DisplaySize;
    auto next = MenuLayout::fit(size.x, size.y);
    if (next.scale != layout.scale || next.x_scale != layout.x_scale || next.ox != layout.ox ||
        next.oy != layout.oy || next.bottom != layout.bottom) {
        reveal_selection = true;
        dragging = 0;
    }
    layout = next;
    scale = layout.scale; ox = layout.ox; oy = layout.oy;
}

ImVec2 Menu::point(float x, float y) const { return {layout.x(x), layout.y(y)}; }

void Menu::rect(ImDrawList* d, float x, float y, float w, float h, ImU32 color, float radius) const {
    d->AddRectFilled(point(x, y), point(x + w, y + h), color, radius * scale);
}

void Menu::arrow(ImDrawList* d, float y, float height, MenuArrow direction, ImU32 color) const {
    auto center = point(1013, y + height / 2);
    auto path = menu_chevron(direction, scale * layout.x_scale, scale);
    for (unsigned n = 1; n < path.size(); ++n)
        d->AddLine({center.x + path[n - 1].x, center.y + path[n - 1].y},
                   {center.x + path[n].x, center.y + path[n].y}, color, scale);
}

float Menu::player_badge_width(unsigned player, float size) const {
    return (2 * size * .35f + 7) / layout.x_scale +
        text_width("P" + std::to_string(player + 1), size, true);
}

float Menu::player_indicator(ImDrawList* d, float x, float y, float height, unsigned player, float size) const {
    if (player >= player_previews.size()) return 0;
    const float radius = size * .35f;
    const float label_offset = (2 * radius + 7) / layout.x_scale;
    auto center = point(x, y + height / 2);
    center.x += (radius + 1) * scale;
    // Concentric fills keep the black rim outside the color even at small
    // sizes, without the half-pixel radius bias of ImGui's stroked circles.
    d->AddCircleFilled(center, (radius + .6f) * scale, IM_COL32(0, 0, 0, 255));
    d->AddCircleFilled(center, (radius - .6f) * scale, player_previews[player]);
    return label_offset;
}

float Menu::player_badge(ImDrawList* d, float x, float y, float height, unsigned player, float size) const {
    if (player >= player_previews.size()) return 0;
    float label_offset = player_indicator(d, x, y, height, player, size);
    auto label = "P" + std::to_string(player + 1);
    text(d, x + label_offset, centered_text_y(y, height, size), label, size, ink, true);
    return player_badge_width(player, size);
}

void Menu::battery_status(ImDrawList* d, float y, unsigned player) const {
    ControllerBatteryStatus status;
    auto* pad = input.pads[player];
    if (pad && SDL_GamepadConnected(pad)) {
        int percent = -1;
        // SDL returns its cached reading; drawing never changes the alert latch.
        auto state = SDL_GetGamepadPowerInfo(pad, &percent);
        status = ControllerBatteryStatus::from(state, percent);
    }
    using Icon = ControllerBatteryStatus::Icon;
    if (status.icon == Icon::None) {
        boxed_text(d, 815, y, 115, 35, "—", 13, muted);
        return;
    }
    // Native approved Outline assets; no added black rim or separate bolt.
    std::string_view glyph = status.icon == Icon::Charging ? "battery-vertical-charging" :
        status.percent < 20 ? "battery-vertical-1" : status.percent < 40 ? "battery-vertical-2" :
        status.percent < 70 ? "battery-vertical-3" : "battery-vertical-4";
    ImU32 color = status.icon == Icon::Charging ? IM_COL32(255, 255, 255, 255) :
        status.icon == Icon::Red ? IM_COL32(255, 119, 119, 255) :
        status.icon == Icon::Yellow ? IM_COL32(237, 237, 117, 255) : IM_COL32(98, 140, 255, 255);
    draw_menu_icon(d, glyph, point(815, y + 5.5f), 24 * scale, color);
    if (status.percent >= 0) {
        float x = 815 + 31 / layout.x_scale;
        boxed_text(d, x, y, 930 - x, 35, std::to_string(status.percent) + "%", 13, ink);
    }
}

void Menu::text(ImDrawList* d, float x, float y, const std::string& value, float size, ImU32 color, bool weight) const {
    auto position = point(x, y);
    position.y = std::round(position.y);
    d->AddText(text_font(size, weight), size * scale, position, color, value.c_str());
}

ImFont* Menu::text_font(float size, bool weight) const {
    return size >= 30 ? heading : weight ? bold : size <= 12 ? small : regular;
}

float Menu::centered_text_y(float y, float height, float size) const {
    float center = size * .5f;
    return y + height * .5f - center;
}

void Menu::boxed_text(ImDrawList* d, float x, float y, float width, float height, const std::string& value,
                      float size, ImU32 color, bool weight) const {
    d->PushClipRect(point(x, y), point(x + width, y + height), true);
    text(d, x, centered_text_y(y, height, size), value, size, color, weight);
    d->PopClipRect();
}

float Menu::text_width(const std::string& value, float size, bool weight) const {
    auto face = text_font(size, weight);
    return face->CalcTextSizeA(size, FLT_MAX, 0, value.c_str()).x / layout.x_scale;
}

void Menu::clipped_text(ImDrawList* d, float x, float y, float width, const std::string& value,
                        float size, ImU32 color, bool weight) const {
    d->PushClipRect(point(x, y - 2), point(x + width, y + size * 1.6f), true);
    text(d, x, y, value, size, color, weight);
    d->PopClipRect();
}

bool Menu::hit(float x, float y, float w, float h) const {
    auto mouse = ImGui::GetIO().MousePos;
    auto start = point(x, y), end = point(x + w, y + h);
    return mouse.x >= start.x && mouse.y >= start.y && mouse.x < end.x && mouse.y < end.y;
}

void Menu::draw_background(ImDrawList* d) {
    auto size = ImGui::GetIO().DisplaySize;
    unsigned alpha = core.loaded ? 163 : 255;
    d->AddRectFilledMultiColor({0, 0}, size, IM_COL32(5, 12, 35, alpha), IM_COL32(8, 20, 63, alpha), IM_COL32(6, 15, 48, alpha), IM_COL32(5, 15, 47, alpha));
    if (scale <= 0) return;
    // Use the entire viewport, not the centered 1280×720 layout: otherwise flakes
    // appear/disappear visibly inside the margins of tall or ultrawide windows.
    // Flakes live in normalized viewport coordinates, so a resize rescales the
    // same snowfall without causing viewport-boundary spawns or despawns.
    snow.advance(ImGui::GetIO().DeltaTime, size.x / scale, size.y / scale);
    for (const auto& flake : snow.flakes())
        d->AddCircleFilled({flake.x * size.x, flake.y * size.y}, flake.radius * scale,
                           IM_COL32(221, 241, 248, flake.opacity));
}

void Menu::draw_row(ImDrawList* d, const Row& row, float y, bool focused) {
    float height = row.table ? 35.f : 44.f;
    const bool immediate = !row.table && !row.back && row.choices.empty() &&
        (row.id == "resume" || row.id == "reset" || row.id == "stop" ||
         row.id == "quit" || row.id == "select-directory" || row.id == "retry-save" ||
         row.id == "cancel-save" || row.id == "confirm-discard-save");
    ImU32 accent = row.back ? IM_COL32(184, 203, 212, 255) : highlight;
    using Role = MenuPalette::Role;
    // Reuse the immediate-action classification for both color and chevrons.
    auto role = !row.enabled ? Role::Disabled : row.back ? Role::Back :
        immediate ? Role::Action : row.table || !row.choices.empty() ? Role::Setting : Role::Navigation;
    ImU32 fill = MenuPalette::row(role, focused);
    rect(d, 240, y, 800, height, fill, row.table ? 5 : 8);
    if (row.table) {
        player_badge(d, 255, y, height, unsigned(row.player), 14);
        boxed_text(d, 347, y, 448, height, row.label, 13, input.pads[row.player] ? ink : muted);
        battery_status(d, y, unsigned(row.player));
        if (row.enabled) {
            rect(d, 946, y + 3, 82, 29,
                 focused ? MenuPalette::move_focus : MenuPalette::move, 5);
            boxed_text(d, 965, y + 3, 38, 29, "Move", 12, focused ? highlight : ink);
            arrow(d, y, height, MenuArrow::Down, focused ? highlight : muted);
        }
        return;
    }
    float value_width = row.value.empty() ? 0 : std::min(390.f, text_width(row.value, 14));
    float label_x = 262, label_width = row.value.empty() ? 725.f : 710 - value_width;
    if (row.player >= 0) {
        float prefix_width = player_badge(d, label_x, y, height, unsigned(row.player), 17) + 10 / layout.x_scale;
        label_x += prefix_width; label_width -= prefix_width;
    } else if (!row.icon.empty()) {
        // Fixed screen-space slot/gap: portrait must not squash the artwork.
        auto origin = point(label_x, y + (height - 20) / 2);
        origin.x += 2 * scale;
        draw_menu_icon(d, row.icon, origin, 20 * scale, row.enabled && focused ? highlight : muted);
        float prefix_width = 36 / layout.x_scale;
        label_x += prefix_width; label_width -= prefix_width;
    }
    boxed_text(d, label_x, y, label_width, height,
               row.label, 17, row.enabled ? ink : muted, false);
    if (!row.value.empty())
        boxed_text(d, 992 - value_width, y, value_width, height, row.value, 14, focused ? accent : muted);
    if (!row.choices.empty()) arrow(d, y, height, MenuArrow::Down, accent);
    else if (row.back) arrow(d, y, height, MenuArrow::Left, focused ? accent : muted);
    else if (!immediate)
        arrow(d, y, height, MenuArrow::Right, focused ? accent : muted);
}

void Menu::ensure_visible(int index, int capacity, int pinned, int& scroll) const {
    if (index < pinned) return;
    int offset = index - pinned, visible = capacity - pinned;
    if (offset < scroll) scroll = offset;
    if (offset >= scroll + visible) scroll = offset - visible + 1;
}

void Menu::scrollbar(ImDrawList* d, float x, float top, float bottom, int visible, int total, int& scroll, int id) {
    if (total <= visible) return;
    float height = bottom - top, thumb = std::max(22.f, height * visible / total);
    float position = top + (height - thumb) * scroll / (total - visible);
    rect(d, x, top, 5, height, MenuPalette::scroll_track, 2);
    rect(d, x, position, 5, thumb, MenuPalette::scroll_thumb, 2);
    if (ImGui::IsMouseClicked(0) && hit(x - 5, top, 15, height)) dragging = id;
    if (dragging == id) {
        if (!ImGui::IsMouseDown(0)) dragging = 0;
        else {
            float y = (ImGui::GetIO().MousePos.y - oy) / scale;
            scroll = std::clamp(int(std::round((y - top - thumb / 2) / (height - thumb) * (total - visible))), 0, total - visible);
        }
    }
}

void Menu::draw() {
    row_bounds.clear(); choice_bounds.clear();
    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    update_layout();
    constexpr float description_top = 137, description_width = 800, menu_top = 190;
    auto* d = ImGui::GetBackgroundDrawList();
    draw_background(d);
    std::string status = core.loaded ? core.game.stem().string() + " · " + core_name(core.path) : "No game loaded";
    float width = std::min({1150.f, layout.right - layout.left - 100, text_width(status, 16, true)});
    float status_right = layout.right - 50;
    rect(d, status_right - width - 32, 24, width + 32, 41, IM_COL32(0, 0, 0, surface_alpha));
    //d->AddRect(point(1198 - width, 24), point(1230, 65), IM_COL32(60, 86, 107, 255), 8 * scale);
    boxed_text(d, status_right - width - 16, 24, width, 41, status, 16, ink, true);
    if (!trail.empty()) clipped_text(d, 240, 79, 800, trail, 11, muted);
    clipped_text(d, 240, 103, 800, title, 32, ink, true);
    if (!rows.empty()) {
        const auto& row = rows[selected_index()];
        auto key = row.id + row.description + location.category + std::to_string(int(location.page));
        if (key != ticker_key) { ticker_key = key; ticker_since = now(); }
        constexpr float description_size = 16;
        float length = text_width(row.description, description_size);
        float offset = DescriptionTicker::offset(now() - ticker_since, length - description_width);
        d->PushClipRect(point(240, description_top), point(240 + description_width, description_top + 41), true);
        text(d, 240 - offset, centered_text_y(description_top, 41, description_size),
             row.description, description_size, IM_COL32(185, 217, 221, 255));
        d->PopClipRect();
    }
    bool mouse_moved = std::abs(io.MousePos.x - previous_mouse.x) + std::abs(io.MousePos.y - previous_mouse.y) > 1;
    previous_mouse = io.MousePos;
    bool table = location.page == Page::Controllers;
    int pinned = !rows.empty() && rows[0].back ? 1 : 0;
    float start = table ? menu_top + 88 : menu_top + pinned * 50;
    float step = table ? 38.f : 50.f;
    int visible = std::max(1, int((layout.bottom - start + (table ? 3 : 6)) / step));
    int total = int(rows.size()) - pinned;
    location.scroll = std::clamp(location.scroll, 0, std::max(0, total - visible));
    if (!dropdown && reveal_selection) {
        ensure_visible(selected_index(), visible + pinned, pinned, location.scroll);
        reveal_selection = false;
    }
    if (!dropdown && hit(240, menu_top, 825, layout.bottom - menu_top) && io.MouseWheel != 0)
        location.scroll = std::clamp(location.scroll - int(io.MouseWheel * 3), 0, std::max(0, total - visible));
    std::optional<int> clicked;
    auto render_row = [&](int index, float y) {
        const auto& row = rows[index];
        auto first = point(240, y), last = point(1040, y + (row.table ? 35 : 44));
        row_bounds[row.id] = {first.x, first.y, last.x, last.y};
        if (!dropdown && hit(240, y, 800, row.table ? 35 : 44)) {
            if ((mouse_moved || ImGui::IsMouseClicked(0)) && row.focusable) location.selected = row.id;
            if (ImGui::IsMouseClicked(0) && row.enabled) clicked = index;
        }
        draw_row(d, row, y, row.id == location.selected);
    };
    if (pinned) render_row(0, menu_top);
    if (table) {
        text(d, 255, menu_top + 61, "PLAYER", 10, muted, true); text(d, 347, menu_top + 61, "CONTROLLER", 10, muted, true);
        text(d, 815, menu_top + 61, "BATTERY", 10, muted, true);
        text(d, 967, menu_top + 61, "MOVE", 10, muted, true);
    }
    for (int n = 0; n < visible && n + location.scroll < total; ++n)
        render_row(pinned + n + location.scroll, start + n * step);
    scrollbar(d, 1053, start, start + visible * step - (table ? 3 : 6), visible, total, location.scroll, 1);
    if (location.page == Page::Browser)
        clipped_text(d, 240, layout.bottom + 5, 800, location.directory.string(), 12, muted);
    if (dropdown) {
        auto& drop = *dropdown;
        int parent = selected_index();
        float parent_y = parent < pinned ? menu_top : start + (parent - pinned - location.scroll) * step;
        int count = int(drop.row.choices.size());
        int count_visible = std::min(5, count);
        float height = count_visible * 39.f + 12;
        float longest = 0;
        for (const auto& choice : drop.row.choices) {
            float indicator = choice.player >= 0 ? (2 * 14 * .35f + 7) / layout.x_scale :
                              choice.icon.empty() ? 0 : 30 / layout.x_scale;
            longest = std::max(longest, indicator + text_width(choice.label, 14));
        }
        // Match the label's actual font and reserve the existing padding,
        // checkmark and scrollbar gutter. Measure every option, not just the
        // visible/selected one, so scrolling cannot resize the popup.
        float w = std::min(800.f, std::ceil(longest + 65));
        float x = 1040 - w, y = std::min(parent_y + (table ? 38 : 47), layout.bottom - height);
        drop.bounds = {x, y, w, height};
        drop.scroll = std::clamp(drop.scroll, 0, count - count_visible);
        if (reveal_selection) {
            ensure_visible(drop.selected, count_visible, 0, drop.scroll);
            reveal_selection = false;
        }
        if (hit(x, y, w, height) && io.MouseWheel != 0)
            drop.scroll = std::clamp(drop.scroll - int(io.MouseWheel * 3), 0, count - count_visible);
        rect(d, x + 5, y + 7, w, height, MenuPalette::popup_shadow, 10);
        rect(d, x, y, w, height, MenuPalette::popup, 10);
        d->AddRect(point(x, y), point(x + w, y + height), MenuPalette::popup_border, 10 * scale);
        bool choose = false;
        for (int n = 0; n < count_visible; ++n) {
            int index = n + drop.scroll;
            float ry = y + 6 + n * 39;
            auto first = point(x + 6, ry), last = point(x + w - 16, ry + 37);
            choice_bounds[unsigned(index)] = {first.x, first.y, last.x, last.y};
            if (hit(x + 6, ry, w - 22, 37)) {
                if (mouse_moved || ImGui::IsMouseClicked(0)) drop.selected = index;
                if (ImGui::IsMouseClicked(0)) choose = true;
            }
            if (index == drop.selected) rect(d, x + 6, ry, w - 12, 37, MenuPalette::popup_focus, 6);
            const auto& choice = drop.row.choices[index];
            float indicator = choice.player >= 0 ? player_indicator(d, x + 18, ry, 37, unsigned(choice.player), 14) : 0;
            if (choice.player < 0 && !choice.icon.empty()) {
                draw_menu_icon(d, choice.icon, point(x + 18, ry + 9.5f), 18 * scale,
                               index == drop.selected ? highlight : ink);
                indicator = 30 / layout.x_scale;
            }
            boxed_text(d, x + 18 + indicator, ry, w - 65 - indicator, 37, choice.label, 14, index == drop.selected ? highlight : ink);
            if (index == drop.row.choice) {
                // The Lato-only bundle has no U+2713. Use the bundled vector,
                // keeping it centered and unsquashed in portrait layouts.
                auto center = point(x + w - 18, ry + 18.5f);
                draw_menu_icon(d, "check", {center.x - 8 * scale, center.y - 8 * scale}, 16 * scale, highlight);
            }
        }
        scrollbar(d, x + w - 10, y + 8, y + height - 8, count_visible, count, drop.scroll, 2);
        if (choose) select();
        else if (ImGui::IsMouseClicked(0) && !hit(x, y, w, height)) dropdown.reset();
    } else if (clicked) select();
}

void Menu::draw_notifications() {
    auto policy = settings.value("core_notifications").get<std::string>();
    core.set_notification_level(policy);
    auto minimum = core_notification_threshold(policy);
    std::erase_if(notifications, [minimum](const auto& n) { return n.from_core && unsigned(n.level) < minimum; });
    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    update_layout();
    double time = now();
    std::erase_if(notifications, [time](const auto& n) { return n.expires <= time; });
    // Do not clear pending messages on unload: a core may stop precisely to
    // explain a load error. Their display lifetime begins when the UI gets them.
    for (auto& message : core.take_notifications()) {
        double fps = std::isfinite(core.av.timing.fps) && core.av.timing.fps > 0 ? core.av.timing.fps : 60;
        double duration = message.frame_duration ? message.duration / fps : message.duration / 1000.0;
        // Live OSDs often request only a few milliseconds because they expect
        // continuous refresh. Changed values need a readable transient lifetime.
        if (message.status_update()) duration = std::max(duration, 2.0);
        Notification notification{core_message_prefix(message.level) + message.text,
                                  message.level >= RETRO_LOG_WARN, time + duration};
        notification.from_core = true;
        notification.status_update = message.status_update();
        notification.priority = message.priority;
        notification.level = message.level;
        enqueue_notification(std::move(notification));
    }
    auto* d = ImGui::GetForegroundDrawList();
    std::vector<Notification*> ordered;
    for (auto it = notifications.rbegin(); it != notifications.rend(); ++it) {
        it->visible = false;
        ordered.push_back(&*it);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) { return a->priority > b->priority; });
    float bottom = layout.viewport_bottom - 26;
    float top = -layout.oy / scale + 24;
    float x = layout.left + 32;
    float max_width = std::min(1100.f, layout.right - layout.left - 64);
    constexpr float text_size = 13;
    auto face = text_font(text_size, true);
    for (auto* notification : ordered) {
        auto& n = *notification;
        if (bottom - top < 44) break;
        // Reserve the complete badge before clipping an unusually long device
        // name. Never infer slot metadata from arbitrary notification text.
        float badge_width = n.player >= 0 ?
            player_badge_width(unsigned(n.player), text_size) + 10 / layout.x_scale : 0;
        float width = std::clamp(badge_width + text_width(n.text, text_size, true) + 40,
                                 std::min(300.f, max_width), max_width);
        float wrap = (width - 36 - badge_width) * scale * layout.x_scale;
        auto measured = face->CalcTextSizeA(text_size * scale, FLT_MAX, wrap, n.text.c_str());
        float height = std::max(44.f, measured.y / scale + 24);
        height = std::min(height, bottom - top);
        float y = bottom - height;
        auto first = point(x, y), last = point(x + width, bottom);
        n.bounds = {first.x, first.y, last.x, last.y};
        n.line_count = std::max(1u, unsigned(std::ceil(measured.y / (text_size * scale))));
        n.visible = true;
        rect(d, x, y, width, height, n.error ? MenuPalette::error : MenuPalette::notice);
        d->AddRect(first, last, n.error ? MenuPalette::error_border : MenuPalette::notice_border, 8 * scale);
        if (n.player >= 0) player_badge(d, x + 18, y, height, unsigned(n.player), text_size);
        // Use the same font, pixel alignment and centered block layout for
        // frontend and core messages, including wrapped/multiline text.
        auto position = point(x + 18 + badge_width, y), end = point(x + width - 18, bottom);
        position.y = std::round(first.y + std::max(0.f, (last.y - first.y - measured.y) / 2));
        n.text_bounds = {position.x, position.y, position.x + measured.x, position.y + measured.y};
        d->PushClipRect({position.x, first.y}, end, true);
        d->AddText(face, text_size * scale, position, ink, n.text.c_str(), nullptr, wrap);
        d->PopClipRect();
        bottom = y - 9;
    }
}

fs::path Menu::game_browser_path() const { return last_game_browser; }

Json Menu::diagnostics() const {
    Json labels = Json::array(), ids = Json::array(), values = Json::array(), enabled = Json::array(),
         players = Json::array(), icons = Json::array();
    for (const auto& row : rows) {
        labels.push_back(row.label); ids.push_back(row.id); values.push_back(row.value); enabled.push_back(row.enabled);
        players.push_back(row.player);
        icons.push_back(row.icon);
    }
    Json choices = Json::array(), choice_players = Json::array(), choice_icons = Json::array(),
         choice_values = Json::array(), choice_inherited = Json::array();
    if (dropdown) for (const auto& choice : dropdown->row.choices) {
        choices.push_back(choice.label);
        choice_players.push_back(choice.player);
        choice_icons.push_back(choice.icon);
        choice_values.push_back(choice.value);
        choice_inherited.push_back(choice.inherit);
    }
    Json row_rects = Json::object(), choice_rects = Json::object();
    for (const auto& [id, bounds] : row_bounds)
        row_rects[id] = {bounds.x, bounds.y, bounds.z, bounds.w};
    for (const auto& [index, bounds] : choice_bounds)
        choice_rects[std::to_string(index)] = {bounds.x, bounds.y, bounds.z, bounds.w};
    Json lifetimes = Json::array(), notices = Json::array();
    for (const auto& notification : notifications) {
        lifetimes.push_back(notification.expires - now());
        notices.push_back({{"text", notification.text}, {"error", notification.error}, {"player", notification.player},
            {"source", notification.from_core ? "core" : "frontend"}, {"priority", notification.priority},
            {"level", notification.level}, {"visible", notification.visible}, {"line_count", notification.line_count},
            {"bounds", {notification.bounds.x, notification.bounds.y, notification.bounds.z, notification.bounds.w}},
            {"text_bounds", {notification.text_bounds.x, notification.text_bounds.y,
                             notification.text_bounds.z, notification.text_bounds.w}}});
    }
    return {{"title", title}, {"trail", trail}, {"breadcrumbs", breadcrumbs()},
            {"rows", labels}, {"ids", ids}, {"values", values}, {"enabled", enabled}, {"players", players},
            {"icons", icons}, {"dropdown_icons", choice_icons},
            {"layout", {{"scale", scale}, {"x_scale", layout.x_scale}, {"ox", ox}, {"oy", oy},
                        {"content_bottom", layout.bottom}, {"viewport_left", layout.left},
                        {"viewport_right", layout.right}, {"viewport_bottom", layout.viewport_bottom}}},
            {"selection", location.selected}, {"scroll", location.scroll}, {"dropdown", choices},
            {"dropdown_selection", dropdown ? dropdown->selected : -1},
             {"dropdown_scroll", dropdown ? dropdown->scroll : 0}, {"per_game", location.per_game},
             {"dropdown_players", choice_players},
             {"dropdown_values", choice_values}, {"dropdown_inherited", choice_inherited},
             {"row_bounds", row_rects}, {"choice_bounds", choice_rects}, {"history_depth", history.size()},
             {"dropdown_bounds", dropdown ? Json{{"x", dropdown->bounds.x}, {"y", dropdown->bounds.y},
                 {"width", dropdown->bounds.z}, {"height", dropdown->bounds.w}} : Json()},
             {"directory_warnings", settings.directory_warnings},
             {"notifications", notifications.size()}, {"notification_remaining", lifetimes}, {"notification_details", notices}};
}
