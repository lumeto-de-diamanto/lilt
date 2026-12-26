#include "menu.hpp"
#include <algorithm>
#include <set>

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
