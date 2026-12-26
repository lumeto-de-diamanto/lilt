#include "menu.hpp"
#include <imgui_impl_sdl3.h>
#include <algorithm>
#include <iostream>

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
