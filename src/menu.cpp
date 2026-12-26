#include "menu.hpp"
#include <algorithm>
#include <cctype>
#include <iostream>

std::string Menu::single_line(const std::string& value) {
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

std::string Menu::system_name() const {
    auto name = console_name(core.path);
    return name == "Super Nintendo" ? "SNES" : name == "Nintendo Entertainment System / Famicom" ? "NES" :
        name == "Game Boy / Game Boy Color / Game Boy Advance" ? "Game Boy / Color / Advance" : name;
}

bool Menu::has_discs() const {
    return core.loaded && core.disk.get_num_images && core.disk.get_image_index &&
        core.disk.set_eject_state && core.disk.set_image_index && core.disk.get_num_images() > 0;
}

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
