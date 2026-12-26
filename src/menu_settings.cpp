#include "menu.hpp"
#include <algorithm>
#include <iostream>

namespace {
std::string bool_label(bool value) { return value ? "On" : "Off"; }
std::string display_label(const std::string& value) {
    return value.empty() ? "Primary display (SDL / compositor)" : value;
}
std::string frontend_label(const Json& value) {
    if (value.is_number()) return value.dump();
    return value.is_boolean() ? bool_label(value.get<bool>()) : display_label(value.get<std::string>());
}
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
