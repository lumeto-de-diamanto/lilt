#include "storage.hpp"
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>

static bool valid_nes_multitap(const std::string& value) {
    return value == "auto" || value == "off" || value == "four_score" || value == "famicom";
}

unsigned core_notification_threshold(const std::string& level) {
    static constexpr std::array<std::string_view, 5> levels{"debug", "info", "warning", "error", "none"};
    auto found = std::find(levels.begin(), levels.end(), level);
    if (found == levels.end()) throw std::runtime_error("Invalid core notification severity.");
    return unsigned(found - levels.begin());
}

static bool valid_ds_gyro_sensitivity(const Json& value) {
    // Presets are UI choices, not the persisted format. Preserve the original
    // supported range when the list changes (e.g. an existing 125% setting).
    return value.is_number_integer() && value >= 25 && value <= 400;
}

static int ds_gyro_axis(const std::string& key) {
    auto it = std::find(ds_gyro_sensitivity_keys.begin(), ds_gyro_sensitivity_keys.end(), key);
    return it == ds_gyro_sensitivity_keys.end() ? -1 : int(it - ds_gyro_sensitivity_keys.begin());
}

static int ps1_mode_port(const std::string& key) {
    if (key == "ps1_controller_0") return 0;
    if (key == "ps1_controller_1") return 1;
    return -1;
}

static std::string ps1_force_key(int port) {
    return "swanstation_Controller" + std::to_string(port + 1) + "_ForceAnalog";
}

static fs::path home() {
    if (const char* h = std::getenv("HOME")) return h;
    throw std::runtime_error("HOME is not set; use --data-dir.");
}

static fs::path expanded_directory(const fs::path& directory) {
    if (directory.empty()) return {};
    auto text = directory.string();
    auto expanded = text == "~" ? home() :
        text.starts_with("~/") ? home() / text.substr(2) : directory;
    return fs::absolute(expanded).lexically_normal();
}

static bool available_directory(const fs::path& path, bool writable = false) {
    std::error_code error;
    return fs::is_directory(path, error) &&
        faccessat(AT_FDCWD, path.c_str(), R_OK | X_OK | (writable ? W_OK : 0), AT_EACCESS) == 0;
}

fs::path Settings::resolve_directory(const std::string& key, const fs::path& path, bool create, bool warn_missing) {
    auto requested = expanded_directory(path);
    auto fallback = home();
    if (create) {
        fallback /= ".local/share/lilt";
        if (key != "data") fallback /= key;
    }
    bool available = available_directory(requested, create);
    auto ensure = [&](const fs::path& candidate) {
        if (available_directory(candidate, create)) return true;
        std::error_code error;
        if (create && !candidate.empty()) fs::create_directories(candidate, error);
        return available_directory(candidate, create);
    };
    fs::path active = requested;
    if (!available && !ensure(requested)) {
        active = ensure(fallback) ? fallback : home();
        directory_fallbacks[key] = path;
    } else directory_fallbacks.erase(key);
    directory_warnings.erase(key);
    if (!available && (warn_missing || active != requested)) {
        auto label = key == "system" ? "Firmware" : key == "data" ? "Data" :
            key == "saves" ? "Saves" : key == "cores" ? "Cores" : "Games";
        auto message = std::string(label) + " directory was unavailable: " + path.string() + ". ";
        message += active == requested ? "Created the directory." : "Using " + active.string() + " instead.";
        if (create) message += " Make sure the directory settings are correct.";
        directory_warnings[key] = std::move(message);
    }
    return active;
}

Settings::Settings(fs::path data) {
    if (data.empty()) {
        const char* xdg = std::getenv("XDG_DATA_HOME");
        root = (xdg && *xdg ? fs::path(xdg) : home() / ".local/share") / "lilt";
    } else root = fs::absolute(data);
    root = root.lexically_normal();
    location_file = root / "data-location.json";
    bool redirected = false;
    std::error_code error;
    // Only default-location launches follow the saved redirect. An explicit
    // data root must remain usable even if its redirect is stale or malformed.
    if (data.empty() && fs::is_regular_file(location_file, error)) {
        Json location; std::ifstream(location_file) >> location;
        auto target = location.value("directory", "");
        if (!target.empty()) { root = target; redirected = true; }
    }
    // A new installation is not an error. A lost redirect target is.
    root = resolve_directory("data", root, true, redirected);
    config = root / "settings.json";
    cores = root / "cores";
    auto defaults = directory_fallbacks.contains("data") ? home() / ".local/share/lilt" : root;
    system = defaults / "system";
    saves = defaults / "saves";
    options["dolphin_osd_enabled"] = "disabled";
    auto games = root / "cores";
    browse = fs::is_directory(games) ? games : home();
    bool configured = fs::exists(config);
    if (configured) {
        std::ifstream in(config);
        Json j;
        in >> j;
        cores = j.value("cores", cores.string());
        browse = j.value("browse", browse.string());
        game_directory = j.value("game_directory", "");
        display = j.value("display", "");
        fullscreen = j.value("fullscreen", true);
        fps = j.value("fps", false);
        pause_on_controller_disconnect = j.value("pause_on_controller_disconnect", true);
        rumble = j.value("rumble", true);
        auto notifications = j.value("core_notifications", Json("info"));
        // Preserve the old toggle's behavior when loading an existing file.
        if (notifications.is_boolean()) notifications = notifications.get<bool>() ? "debug" : "none";
        if (!notifications.is_string()) throw std::runtime_error("Invalid core notification severity.");
        core_notifications = notifications.get<std::string>();
        core_notification_threshold(core_notifications);
        ds_motion_pointer = j.value("ds_motion_pointer", false);
        for (unsigned axis = 0; axis < ds_gyro_sensitivity.size(); ++axis) {
            // Preserve the earlier shared speed on both axes unless explicitly
            // overridden by the new independent controls.
            auto speed = j.value(ds_gyro_sensitivity_keys[axis], j.value("ds_gyro_sensitivity", Json(100)));
            if (!valid_ds_gyro_sensitivity(speed))
                throw std::runtime_error("Invalid DS gyro sensitivity.");
            ds_gyro_sensitivity[axis] = speed.get<int>();
        }
        multitap = j.value("multitap", false);
        nes_multitap = j.value("nes_multitap", "auto");
        if (!valid_nes_multitap(nes_multitap)) throw std::runtime_error("Invalid NES multiplayer adapter.");
        linear = j.value("linear", false);
        ps1_analog = j.value("ps1_analog", ps1_analog);
        options = j.value("options", options);
        system = j.value("system", system.string());
        saves = j.value("saves", saves.string());
        profiles = j.value("profiles", Json::object());
        if (!profiles.is_object()) throw std::runtime_error("Invalid game profiles.");
        for (auto& profile : profiles) {
            if (!profile.is_object() || !profile.contains("frontend") || !profile["frontend"].is_object()) continue;
            auto& frontend = profile["frontend"];
            if (frontend.contains("core_notifications") && frontend["core_notifications"].is_boolean())
                frontend["core_notifications"] = frontend["core_notifications"].get<bool>() ? "debug" : "none";
            if (!frontend.contains("ds_gyro_sensitivity")) continue;
            auto shared = frontend.at("ds_gyro_sensitivity");
            for (const auto* key : ds_gyro_sensitivity_keys)
                if (!frontend.contains(key)) frontend[key] = shared;
            frontend.erase("ds_gyro_sensitivity");
        }
        preferred_cores = j.value("preferred_cores", preferred_cores);
        keyboard_bindings = j.value("keyboard_bindings", Json::object());
        core_bindings = j.value("core_bindings", Json::object());
        if (!keyboard_bindings.is_object() || !core_bindings.is_object())
            throw std::runtime_error("Invalid input bindings.");
    }
    // The empty default core folder is also normal on a fresh installation.
    if (!configured && !directory_fallbacks.contains("data") && cores == root / "cores")
        fs::create_directories(cores, error);
    cores = resolve_directory("cores", cores, false);
    system = resolve_directory("system", system, true, configured);
    saves = resolve_directory("saves", saves, true, configured);
    if (!game_directory.empty()) resolve_directory("games", game_directory, false);
    else if (!available_directory(browse)) resolve_directory("games", browse, false);
}

void Settings::write() const {
    Json j{{"cores", directory("cores").string()}, {"browse", browse.string()}, {"game_directory", game_directory.string()}, {"display", display},
            {"rumble", rumble},
             {"core_notifications", core_notifications},
            {"ds_motion_pointer", ds_motion_pointer},
            {"ds_gyro_sensitivity_x", ds_gyro_sensitivity[0]},
            {"ds_gyro_sensitivity_y", ds_gyro_sensitivity[1]},
            {"pause_on_controller_disconnect", pause_on_controller_disconnect},
           {"fullscreen", fullscreen}, {"fps", fps}, {"multitap", multitap}, {"nes_multitap", nes_multitap},
            {"linear", linear}, {"ps1_analog", ps1_analog}, {"options", options},
            {"system", directory("system").string()}, {"saves", directory("saves").string()}, {"profiles", profiles},
             {"preferred_cores", preferred_cores}, {"keyboard_bindings", keyboard_bindings}, {"core_bindings", core_bindings}};
    auto data = j.dump(2) + "\n";
    atomic_write(config, data.data(), data.size());
    if (!next_data.empty()) {
        auto location = Json{{"directory", next_data.string()}}.dump(2) + "\n";
        atomic_write(location_file, location.data(), location.size());
    }
}

fs::path Settings::directory(const std::string& key) const {
    if (key == "data" && !next_data.empty()) return next_data;
    if (auto found = directory_fallbacks.find(key); found != directory_fallbacks.end()) return found->second;
    if (key == "data") return root;
    if (key == "cores") return cores;
    if (key == "system") return system;
    if (key == "saves") return saves;
    if (key == "games") return game_directory.empty() ? browser_start() : game_directory;
    throw std::runtime_error("Unknown directory setting: " + key);
}

fs::path Settings::effective_directory(const std::string& key) const {
    if (auto found = launch_directories.find(key); found != launch_directories.end()) return found->second;
    if (key == "system") return system;
    if (key == "saves") return saves;
    if (key == "cores") return cores;
    if (key == "games") return browser_start();
    if (key == "data") return next_data.empty() ? root : next_data;
    return directory(key);
}

void Settings::override_directory(const std::string& key, const fs::path& path) {
    if (key != "games" && key != "system") throw std::runtime_error("Unsupported launch directory: " + key);
    // Resolution may report a runtime fallback, but must not replace the saved
    // configured path (including an already-active fallback for that setting).
    auto previous = directory_fallbacks;
    struct Restore {
        std::map<std::string, fs::path>& current;
        std::map<std::string, fs::path>& previous;
        ~Restore() { current.swap(previous); }
    } restore{directory_fallbacks, previous};
    launch_directories[key] = resolve_directory(key, expanded_directory(path), key == "system");
}

void Settings::remember_browser(const fs::path& path) {
    if (!launch_directories.contains("games")) browse = path;
}

void Settings::set_directory(const std::string& key, const fs::path& path) {
    auto checked = checked_directory(path);
    if (key == "data") next_data = checked;
    else if (key == "cores") cores = checked;
    else if (key == "system") system = checked;
    else if (key == "saves") saves = checked;
    else if (key == "games") game_directory = checked;
    else throw std::runtime_error("Unknown directory setting: " + key);
    directory_fallbacks.erase(key);
    directory_warnings.erase(key);
    launch_directories.erase(key);
}

fs::path Settings::browser_start() const {
    if (auto found = launch_directories.find("games"); found != launch_directories.end())
        return available_directory(found->second) ? found->second : home();
    if (!game_directory.empty()) return available_directory(game_directory) ? game_directory : home();
    if (available_directory(browse)) return browse;
    return home();
}

void Settings::set_game_directory(const fs::path& directory) {
    if (directory.empty()) {
        game_directory.clear(); directory_fallbacks.erase("games"); directory_warnings.erase("games");
        launch_directories.erase("games"); return;
    }
    game_directory = expanded_directory(directory);
    resolve_directory("games", game_directory, false);
    launch_directories.erase("games");
}

fs::path Settings::checked_directory(const fs::path& directory) {
    if (directory.empty()) throw std::runtime_error("Directory is empty.");
    auto candidate = expanded_directory(directory);
    if (!available_directory(candidate))
        throw std::runtime_error("Directory is unavailable: " + candidate.string());
    return candidate;
}

std::string Settings::game_identity(const fs::path& game) {
    return fs::absolute(game).lexically_normal().string();
}

void Settings::activate_game(const fs::path& game) {
    active_game = game.empty() ? "" : game_identity(game);
}

Json Settings::general_value(const std::string& key) const {
    if (int port = ps1_mode_port(key); port >= 0) {
        auto force = options.find(ps1_force_key(port));
        return !ps1_analog[port] ? "digital" :
            force != options.end() && force->second == "true" ? "forced_analog" : "dualshock";
    }
    if (key == "display") return display;
    if (key == "fullscreen") return fullscreen;
    if (key == "fps") return fps;
    if (key == "pause_on_controller_disconnect") return pause_on_controller_disconnect;
    if (key == "rumble") return rumble;
    if (key == "core_notifications") return core_notifications;
    if (key == "ds_motion_pointer") return ds_motion_pointer;
    if (int axis = ds_gyro_axis(key); axis >= 0) return ds_gyro_sensitivity[axis];
    if (key == "linear") return linear;
    if (key == "multitap") return multitap;
    if (key == "nes_multitap") return nes_multitap;
    if (key == "ps1_analog_0") return ps1_analog[0];
    if (key == "ps1_analog_1") return ps1_analog[1];
    throw std::runtime_error("Unknown frontend setting: " + key);
}

bool Settings::overridden(const std::string& key, bool option) const {
    if (int port = option ? -1 : ps1_mode_port(key); port >= 0)
        return overridden("ps1_analog_" + std::to_string(port)) || overridden(ps1_force_key(port), true);
    if (active_game.empty() || !profiles.contains(active_game)) return false;
    const auto& profile = profiles.at(active_game);
    const char* group = option ? "options" : "frontend";
    return profile.contains(group) && profile.at(group).is_object() && profile.at(group).contains(key);
}

bool Settings::launch_overridden(const std::string& key, bool option) const {
    if (option) return launch_options.contains(key);
    if (int port = ps1_mode_port(key); port >= 0)
        return launch_overridden("ps1_analog_" + std::to_string(port)) || launch_overridden(ps1_force_key(port), true);
    return launch_frontend.contains(key);
}

Json Settings::value(const std::string& key) const {
    if (auto found = launch_frontend.find(key); found != launch_frontend.end()) return found->second;
    // Compose old profiles without rewriting their independent overrides.
    if (int port = ps1_mode_port(key); port >= 0)
        return !value("ps1_analog_" + std::to_string(port)).get<bool>() ? "digital" :
            option_value(ps1_force_key(port)) == "true" ? "forced_analog" : "dualshock";
    if (overridden(key)) {
        const auto& result = profiles.at(active_game).at("frontend").at(key);
        if (ds_gyro_axis(key) >= 0 && !valid_ds_gyro_sensitivity(result))
            throw std::runtime_error("Invalid DS gyro sensitivity.");
        if (key == "core_notifications") core_notification_threshold(result.get<std::string>());
        return result;
    }
    return general_value(key);
}

void Settings::set_value(const std::string& key, const Json& new_value, bool per_game) {
    auto original = general_value(key);
    if (key == "core_notifications") {
        if (!new_value.is_string()) throw std::runtime_error("Invalid core notification severity.");
        core_notification_threshold(new_value.get<std::string>());
    } else if (ds_gyro_axis(key) >= 0) {
        if (!valid_ds_gyro_sensitivity(new_value)) throw std::runtime_error("Invalid DS gyro sensitivity.");
    } else if (original.type() != new_value.type()) throw std::runtime_error("Invalid setting type.");
    if (int port = ps1_mode_port(key); port >= 0) {
        auto mode = new_value.get<std::string>();
        if (mode != "digital" && mode != "dualshock" && mode != "forced_analog")
            throw std::runtime_error("Invalid PS1 controller mode.");
        if (per_game && active_game.empty()) throw std::runtime_error("No game profile is active.");
        // Keep the existing on-disk schema; one dropdown owns both settings.
        set_value("ps1_analog_" + std::to_string(port), mode != "digital", per_game);
        set_option(ps1_force_key(port), mode == "forced_analog" ? "true" : "false", per_game);
        launch_frontend.erase(key);
        return;
    }
    if (key == "nes_multitap" && !valid_nes_multitap(new_value.get<std::string>()))
        throw std::runtime_error("Invalid NES multiplayer adapter.");
    if (per_game) {
        if (active_game.empty()) throw std::runtime_error("No game profile is active.");
        profiles[active_game]["frontend"][key] = new_value;
    } else if (key == "display") display = new_value.get<std::string>();
    else if (key == "fullscreen") fullscreen = new_value.get<bool>();
    else if (key == "fps") fps = new_value.get<bool>();
    else if (key == "pause_on_controller_disconnect") pause_on_controller_disconnect = new_value.get<bool>();
    else if (key == "rumble") rumble = new_value.get<bool>();
    else if (key == "core_notifications") core_notifications = new_value.get<std::string>();
    else if (key == "ds_motion_pointer") ds_motion_pointer = new_value.get<bool>();
    else if (int axis = ds_gyro_axis(key); axis >= 0) ds_gyro_sensitivity[axis] = new_value.get<int>();
    else if (key == "linear") linear = new_value.get<bool>();
    else if (key == "multitap") multitap = new_value.get<bool>();
    else if (key == "nes_multitap") nes_multitap = new_value.get<std::string>();
    else if (key == "ps1_analog_0") ps1_analog[0] = new_value.get<bool>();
    else if (key == "ps1_analog_1") ps1_analog[1] = new_value.get<bool>();
    launch_frontend.erase(key); // An explicit user edit replaces this launch override.
}

void Settings::inherit(const std::string& key, bool option) {
    if (int port = option ? -1 : ps1_mode_port(key); port >= 0) {
        inherit("ps1_analog_" + std::to_string(port));
        inherit(ps1_force_key(port), true);
        launch_frontend.erase(key);
        return;
    }
    if (option) launch_options.erase(key);
    else launch_frontend.erase(key);
    if (!overridden(key, option)) return;
    auto& profile = profiles[active_game];
    const char* group = option ? "options" : "frontend";
    profile[group].erase(key);
    if (profile[group].empty()) profile.erase(group);
    if (profile.empty()) profiles.erase(active_game);
}

std::string Settings::option_value(const std::string& key) const {
    if (auto found = launch_options.find(key); found != launch_options.end()) return found->second;
    if (overridden(key, true)) return profiles.at(active_game).at("options").at(key).get<std::string>();
    auto found = options.find(key);
    return found == options.end() ? "" : found->second;
}

void Settings::set_option(const std::string& key, const std::string& new_value, bool per_game) {
    if (per_game) {
        if (active_game.empty()) throw std::runtime_error("No game profile is active.");
        profiles[active_game]["options"][key] = new_value;
    } else options[key] = new_value;
    launch_options.erase(key);
}

bool Settings::keyboard_binding_overridden(unsigned input) const {
    auto id = binding_ids.at(input);
    if (active_game.empty() || !profiles.contains(active_game)) return false;
    const auto& profile = profiles.at(active_game);
    return profile.contains("keyboard_bindings") && profile["keyboard_bindings"].is_object() &&
        profile["keyboard_bindings"].contains(id);
}

std::string Settings::keyboard_binding(unsigned input, bool per_game) const {
    auto id = binding_ids.at(input);
    if (per_game && keyboard_binding_overridden(input)) {
        const auto& value = profiles.at(active_game).at("keyboard_bindings").at(id);
        if (value.is_string() && valid_binding_key(value.get<std::string>(), false))
            return value.get<std::string>();
    }
    if (keyboard_bindings.contains(id) && keyboard_bindings[id].is_string()) {
        auto key = keyboard_bindings[id].get<std::string>();
        if (valid_binding_key(key, false)) return key;
    }
    return default_keyboard_binding(input);
}

void Settings::set_keyboard_binding(unsigned input, const std::string& key, bool inherit, bool per_game) {
    auto id = binding_ids.at(input);
    if (per_game && active_game.empty()) throw std::runtime_error("No game profile is active.");
    if (inherit) {
        if (!per_game) keyboard_bindings.erase(id);
        else if (keyboard_binding_overridden(input)) {
            auto& profile = profiles[active_game];
            profile["keyboard_bindings"].erase(id);
            if (profile["keyboard_bindings"].empty()) profile.erase("keyboard_bindings");
            if (profile.empty()) profiles.erase(active_game);
        }
    }
    else {
        if (!valid_binding_key(key, false)) throw std::runtime_error("Invalid keyboard binding.");
        if (per_game) profiles[active_game]["keyboard_bindings"][id] = key;
        else keyboard_bindings[id] = key;
    }
}

bool Settings::binding_overridden(const std::string& core, unsigned input) const {
    auto id = binding_ids.at(input);
    if (active_game.empty() || !profiles.contains(active_game)) return false;
    const auto& p = profiles.at(active_game);
    return p.contains("bindings") && p["bindings"].is_object() &&
        p["bindings"].contains(core) && p["bindings"][core].is_object() && p["bindings"][core].contains(id);
}

std::string Settings::core_binding(const std::string& core, unsigned input, bool per_game) const {
    const auto* map = &core_bindings;
    if (per_game && binding_overridden(core, input)) map = &profiles.at(active_game).at("bindings");
    auto id = binding_ids.at(input);
    if (map->contains(core) && (*map)[core].is_object() &&
        (*map)[core].contains(id) && (*map)[core][id].is_string()) {
        auto value = (*map)[core][id].get<std::string>();
        if (pc98_binding_core(core) ? valid_binding_key(value, true) :
            value == "none" || binding_index(value) >= 0) return value;
    }
    if (per_game && binding_overridden(core, input)) return core_binding(core, input, false);
    return default_core_binding(core, input);
}

void Settings::set_core_binding(const std::string& core, unsigned input, const std::string& destination,
                                bool per_game, bool inherit) {
    auto id = binding_ids.at(input);
    if (!inherit && !(pc98_binding_core(core) ? valid_binding_key(destination, true) :
                     destination == "none" || binding_index(destination) >= 0))
        throw std::runtime_error("Invalid core input binding.");
    if (per_game && active_game.empty()) throw std::runtime_error("No game profile is active.");
    if (inherit) {
        if (per_game) {
            if (!binding_overridden(core, input)) return;
            auto& p = profiles[active_game]; auto& bindings = p["bindings"];
            bindings[core].erase(id);
            if (bindings[core].empty()) bindings.erase(core);
            if (bindings.empty()) p.erase("bindings");
            if (p.empty()) profiles.erase(active_game);
        } else if (core_bindings.contains(core) && core_bindings[core].is_object()) {
            core_bindings[core].erase(id);
            if (core_bindings[core].empty()) core_bindings.erase(core);
        }
    } else if (per_game) profiles[active_game]["bindings"][core][id] = destination;
    else core_bindings[core][id] = destination;
}

void atomic_write(const fs::path& path, const void* data, size_t size) {
    auto destination = fs::absolute(path);
    struct stat previous{};
    bool existing = false;
    unsigned links = 0;
    for (;;) {
        fs::create_directories(destination.parent_path());
        // Resolve parent directory links before interpreting a relative leaf
        // link. Lexically removing '..' first can select a different file.
        destination = fs::canonical(destination.parent_path()) / destination.filename();
        if (lstat(destination.c_str(), &previous) != 0) {
            if (errno == ENOENT) break; // A new file, including a dangling link's target.
            throw fs::filesystem_error("Cannot inspect atomic-write target", destination,
                                       std::error_code(errno, std::generic_category()));
        }
        if (!S_ISLNK(previous.st_mode)) {
            if (!S_ISREG(previous.st_mode))
                throw std::runtime_error("Atomic-write target is not a regular file: " + destination.string());
            existing = true;
            break;
        }
        if (links++ == 40) throw std::runtime_error("Too many save-file symlinks: " + path.string());
        auto target = fs::read_symlink(destination);
        destination = target.is_absolute() ? target : destination.parent_path() / target;
    }
    // Stage beside the resolved target, not beside the link: the target may
    // reside on a different filesystem, where a cross-device rename would fail.
    std::string pattern = destination.string() + ".tmp.XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back(0);
    int fd = mkstemp(name.data());
    if (fd < 0) throw std::runtime_error("Cannot create temporary save: " + path.string());
    try {
        const auto* bytes = static_cast<const char*>(data);
        size_t done = 0;
        while (done < size) {
            auto n = ::write(fd, bytes + done, size - done);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) throw std::runtime_error("Cannot write " + path.string());
            done += size_t(n);
        }
        // Keep the staging file private while incomplete. Preserve existing
        // POSIX mode bits only once its complete contents are ready.
        if (existing && fchmod(fd, previous.st_mode & 07777) != 0)
            throw std::runtime_error("Cannot preserve save permissions: " + path.string());
        if (fsync(fd) != 0) throw std::runtime_error("Cannot sync " + path.string());
        int closed = close(fd); fd = -1;
        if (closed != 0) throw std::runtime_error("Cannot close temporary save: " + path.string());
        fs::rename(name.data(), destination);
        int dir = open(destination.parent_path().c_str(), O_RDONLY | O_DIRECTORY);
        if (dir >= 0) { fsync(dir); close(dir); }
    } catch (...) {
        if (fd >= 0) close(fd);
        std::error_code error;
        fs::remove(name.data(), error);
        throw;
    }
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

std::string console_name(const fs::path& p) {
    auto s = lower(p.filename().string());
    static const std::map<std::string, std::string> additional{
        {"melondsds_libretro.so", "Nintendo DS"},
        {"mesen_libretro.so", "Nintendo Entertainment System / Famicom"},
        {"mgba_libretro.so", "Game Boy / Game Boy Color / Game Boy Advance"},
        {"mupen64plus_next_libretro.so", "Nintendo 64"},
        {"pcsx2_libretro.so", "PlayStation 2"},
        {"picodrive_libretro.so", "Sega Master System / Game Gear / Mega Drive / CD / 32X / PICO"},
        {"stella2023_libretro.so", "Atari 2600"},
    };
    if (auto it = additional.find(s); it != additional.end()) return it->second;
    if (s.find("bsnes") != std::string::npos) return "Super Nintendo";
    if (s.find("dolphin") != std::string::npos) return "GameCube / Wii";
    if (s.find("np2kai") != std::string::npos) return "PC-98";
    if (s.find("swanstation") != std::string::npos) return "PlayStation";
    return p.stem().string();
}

std::vector<std::string> suggested_core(const fs::path& game) {
    auto extension = lower(game.extension().string());
    if (extension.empty()) return {};
    auto needle = "|" + extension.substr(1) + "|";
    // Public Libretro core-info formats (plus mGBA's advertised SGB format). Shared image
    // and playlist extensions intentionally return several candidates; no core
    // is loaded and no game contents are inspected to produce these hints.
    // Keep established SNES/PC-98/PS1/GameCube choices ahead of alternatives.
    static constexpr struct { const char* file; const char* extensions; } rules[]{
        {"bsnes_hd_beta_libretro.so", "|smc|sfc|swc|fig|gb|gbc|bs|"},
        {"np2kai_libretro.so", "|d98|zip|98d|fdi|fdd|2hd|tfd|d88|88d|hdm|xdf|dup|cmd|hdi|thd|nhd|hdd|hdn|"},
        {"swanstation_libretro.so", "|exe|psexe|cue|bin|img|iso|chd|pbp|ecm|mds|psf|m3u|"},
        {"dolphin_libretro.so", "|gcm|iso|wbfs|ciso|gcz|elf|dol|dff|tgc|wad|rvz|m3u|wia|"},
        {"melondsds_libretro.so", "|nds|ids|dsi|"},
        {"mesen_libretro.so", "|nes|fds|unf|unif|"},
        {"mgba_libretro.so", "|gba|gb|gbc|sgb|"},
        {"mupen64plus_next_libretro.so", "|n64|v64|z64|ndd|bin|u1|"},
        {"pcsx2_libretro.so", "|elf|iso|ciso|cue|bin|gz|chd|cso|zso|mdf|nrg|dump|img|m3u|"},
        {"picodrive_libretro.so", "|bin|gen|smd|md|32x|cue|iso|chd|sms|gg|sg|sc|m3u|68k|sgd|pco|"},
        {"stella2023_libretro.so", "|a26|bin|"},
    };
    std::vector<std::string> result;
    for (const auto& rule : rules)
        if (std::string_view(rule.extensions).find(needle) != std::string_view::npos)
            result.emplace_back(rule.file);
    return result;
}

ImportResult copy_missing(const fs::path& source, const fs::path& destination,
    const std::vector<std::pair<std::string, std::string>>& relocate) {
    if (!fs::is_directory(source) || fs::is_symlink(source))
        throw std::runtime_error("Import source must be a real directory.");
    auto src = fs::weakly_canonical(source), dst = fs::weakly_canonical(destination);
    auto within = [](const fs::path& a, const fs::path& b) {
        auto rel = a.lexically_relative(b);
        return rel.empty() || (!rel.is_absolute() && *rel.begin() != "..");
    };
    if (within(src, dst) || within(dst, src))
        throw std::runtime_error("Import source and destination must not overlap.");
    fs::create_directories(dst);
    ImportResult result;
    for (const auto& entry : fs::recursive_directory_iterator(src)) {
        auto relative = entry.path().lexically_relative(src);
        auto target = dst / relative;
        // Check every existing destination component, not just the leaf.
        fs::path cursor = dst;
        bool unsafe = false;
        for (const auto& part : relative) {
            cursor /= part;
            if (fs::is_symlink(fs::symlink_status(cursor))) { unsafe = true; break; }
        }
        if (unsafe || entry.is_symlink()) { ++result.skipped; continue; }
        if (entry.is_directory()) fs::create_directories(target);
        else if (entry.is_regular_file()) {
            fs::create_directories(target.parent_path());
            if (fs::copy_file(entry.path(), target, fs::copy_options::skip_existing)) {
                ++result.copied;
                auto ext = lower(target.extension().string());
                // Old NP2/Dolphin configs may contain absolute paths into the old
                // installation. Relocate only NEW copies, never existing configs.
                if (!relocate.empty() && (ext == ".cfg" || ext == ".ini") && fs::file_size(target) < 4 * 1024 * 1024) {
                    std::ifstream in(target, std::ios::binary);
                    std::string text((std::istreambuf_iterator<char>(in)), {});
                    in.close();
                    for (const auto& [from, to] : relocate) {
                        size_t pos = 0;
                        while ((pos = text.find(from, pos)) != std::string::npos) {
                            text.replace(pos, from.size(), to); pos += to.size();
                        }
                    }
                    atomic_write(target, text.data(), text.size());
                }
            }
            else ++result.skipped;
        }
    }
    return result;
}
