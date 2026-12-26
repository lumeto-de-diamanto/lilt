#include "storage.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <unistd.h>

static void check(bool value, const char* message) { if (!value) throw std::runtime_error(message); }

static void game_frontend_tests(const fs::path& root) {
    Settings settings(root);
    const auto game = root / "one.rom", other = root / "two.rom";
    const std::map<std::string, Json> overrides{
        {"display", "game-monitor"}, {"fullscreen", false}, {"fps", true}, {"linear", true},
        {"rumble", false}, {"pause_on_controller_disconnect", false}, {"core_notifications", "none"},
        {"ds_motion_pointer", true}, {"ds_gyro_sensitivity_x", 175}, {"ds_gyro_sensitivity_y", 225},
        {"multitap", true}, {"nes_multitap", "famicom"}, {"ps1_controller_0", "forced_analog"},
        {"ps1_controller_1", "dualshock"}};
    std::map<std::string, Json> defaults;
    settings.activate_game(game);
    for (const auto& [key, value] : overrides) {
        defaults[key] = settings.general_value(key);
        settings.set_value(key, value, true);
        check(settings.overridden(key) && settings.value(key) == value &&
              settings.general_value(key) == defaults[key], "game preference changed a global default");
    }
    for (unsigned input : binding_order) {
        settings.set_keyboard_binding(input, "j");
        settings.set_keyboard_binding(input, "k", false, true);
        check(settings.keyboard_binding_overridden(input) && settings.keyboard_binding(input) == "k" &&
              settings.keyboard_binding(input, false) == "j", "keyboard profile changed global bindings");
    }
    settings.write();
    Settings loaded(root);
    loaded.activate_game(game);
    for (const auto& [key, value] : overrides)
        check(loaded.value(key) == value && loaded.general_value(key) == defaults[key], "game preference roundtrip");
    for (const auto& path : {other, fs::path{}}) {
        loaded.activate_game(path);
        for (const auto& [key, value] : defaults)
            check(loaded.value(key) == value, "game preference leaked after switching/stopping");
        for (unsigned input : binding_order)
            check(loaded.keyboard_binding(input) == "j" && !loaded.keyboard_binding_overridden(input),
                  "keyboard profile leaked after switching/stopping");
    }
    bool rejected = false;
    try { loaded.set_keyboard_binding(0, "k", false, true); } catch (...) { rejected = true; }
    check(rejected, "keyboard game override accepted without an active game");
    loaded.activate_game(game);
    for (const auto& [key, value] : overrides) {
        loaded.launch_frontend[key] = defaults[key];
        check(loaded.value(key) == defaults[key], "launch override lost precedence over game preference");
        loaded.set_value(key, value, true);
        check(!loaded.launch_overridden(key) && loaded.value(key) == value, "game edit did not replace launch override");
        loaded.inherit(key);
        check(!loaded.overridden(key) && loaded.value(key) == defaults[key], "game preference did not inherit");
        loaded.set_value(key, value);
        check(loaded.value(key) == value, "inherited game preference did not follow changed default");
    }
    for (unsigned input : binding_order) {
        loaded.set_keyboard_binding(input, "none", false, true);
        check(loaded.keyboard_binding(input) == "none", "explicitly unmapped game key inherited a mapping");
        loaded.set_keyboard_binding(input, "", true, true);
        loaded.set_keyboard_binding(input, "l");
        check(!loaded.keyboard_binding_overridden(input) && loaded.keyboard_binding(input) == "l",
              "keyboard Default did not follow global mapping");
        loaded.set_keyboard_binding(input, "", true);
        check(loaded.keyboard_binding(input) == default_keyboard_binding(input), "keyboard built-in inheritance");
    }
    loaded.write();
    Settings inherited(root); inherited.activate_game(game);
    for (const auto& [key, value] : overrides)
        check(!inherited.overridden(key) && inherited.value(key) == value, "inheritance did not persist");
    for (const char* key : {"data", "cores", "games", "system", "saves"}) {
        bool rejected = false;
        try { inherited.set_value(key, root.string(), true); } catch (...) { rejected = true; }
        check(rejected, "directory accepted as a per-game frontend preference");
    }
}

static void directory_tests(const fs::path& root) {
    struct EnvironmentGuard {
        bool had_home = std::getenv("HOME"), had_xdg = std::getenv("XDG_DATA_HOME");
        std::string old_home = had_home ? std::getenv("HOME") : "";
        std::string old_xdg = had_xdg ? std::getenv("XDG_DATA_HOME") : "";
        ~EnvironmentGuard() {
            if (had_home) setenv("HOME", old_home.c_str(), 1); else unsetenv("HOME");
            if (had_xdg) setenv("XDG_DATA_HOME", old_xdg.c_str(), 1); else unsetenv("XDG_DATA_HOME");
        }
    } environment;
    auto home = root / "home", defaults = home / ".local/share/lilt";
    fs::create_directories(home);
    setenv("HOME", home.c_str(), 1); unsetenv("XDG_DATA_HOME");
    auto read = [](const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    auto json_write = [](const fs::path& file, const Json& value) {
        auto text = value.dump();
        atomic_write(file, text.data(), text.size());
    };
    // A truly blank HOME must not produce missing-directory errors.
    Settings fresh;
    check(fresh.root == defaults && fresh.directory_warnings.empty() &&
          fs::is_directory(fresh.cores) && fs::is_directory(fresh.system) && fs::is_directory(fresh.saves),
          "blank installation did not initialize quietly");
    fresh.write();
    check(Settings().directory_warnings.empty(), "second launch warned about fresh defaults");
    auto explicit_root = root / "new-explicit-data";
    check(Settings(explicit_root).directory_warnings.empty(), "fresh explicit data root warned");
    auto xdg = root / "xdg";
    setenv("XDG_DATA_HOME", xdg.c_str(), 1);
    Settings xdg_settings;
    check(xdg_settings.root == xdg / "lilt" && xdg_settings.directory_warnings.empty(),
          "initial XDG data location changed");
    unsetenv("XDG_DATA_HOME");

    auto anchor = root / "redirect-xdg/lilt", requested = root / "recreated-data";
    setenv("XDG_DATA_HOME", anchor.parent_path().c_str(), 1);
    fs::create_directories(anchor);
    json_write(anchor / "data-location.json", Json{{"directory", requested.string()}});
    Settings recreated;
    check(recreated.root == requested && fs::is_directory(requested) &&
          recreated.directory_warnings.size() == 1 && recreated.directory_warnings.contains("data"),
          "missing configured data was not created with a warning");
    auto firmware = root / "new-firmware", saves = root / "new-saves";
    recreated.system = firmware; recreated.saves = saves; recreated.write();
    Settings created;
    check(created.system == firmware && created.saves == saves &&
          fs::is_directory(firmware) && fs::is_directory(saves) &&
          created.directory_warnings.size() == 2 && created.directory_warnings.contains("system") &&
          created.directory_warnings.contains("saves"), "configured firmware/save creation or warnings");

    // An ordinary file blocks mkdir even when tests run as root.
    auto blocked = root / "blocked";
    atomic_write(blocked, "keep", 4);
    auto lost_data = blocked / "data", lost_cores = blocked / "cores";
    auto lost_firmware = blocked / "firmware", lost_saves = blocked / "saves";
    auto lost_games = root / "unmounted-games";
    Json preferences{{"cores", lost_cores.string()}, {"system", lost_firmware.string()},
        {"saves", lost_saves.string()}, {"game_directory", lost_games.string()},
        {"browse", root.string()}, {"fps", true}};
    json_write(defaults / "settings.json", preferences);
    json_write(anchor / "data-location.json", Json{{"directory", lost_data.string()}});
    auto redirect = read(anchor / "data-location.json");
    auto original_config = read(anchor / "settings.json"); // No anchor settings are created by fallback.
    Settings fallback;
    check(fallback.root == defaults && fallback.system == defaults / "system" &&
          fallback.saves == defaults / "saves" && fallback.cores == home &&
          fallback.browser_start() == home && fallback.fps, "directory fallback order");
    check(fallback.directory_warnings.size() == 5, "not all unavailable directories warned");
    check(fallback.directory("data") == lost_data && fallback.directory("cores") == lost_cores &&
          fallback.directory("system") == lost_firmware && fallback.directory("saves") == lost_saves &&
          fallback.directory("games") == lost_games, "configured paths not retained in memory");
    fallback.write();
    Json persisted; std::ifstream(fallback.config) >> persisted;
    for (const auto* key : {"cores", "system", "saves", "game_directory"})
        check(persisted.at(key) == preferences.at(key), "runtime fallback overwrote a configured path");
    check(read(anchor / "data-location.json") == redirect &&
          read(anchor / "settings.json") == original_config && read(blocked) == "keep" &&
          !fs::exists(lost_games), "fallback changed the redirect, original data or missing game folder");
    auto replacement = root / "replacement";
    fs::create_directories(replacement);
    fallback.set_directory("cores", replacement);
    fallback.write();
    Settings changed;
    check(changed.cores == replacement && !changed.directory_warnings.contains("cores"),
          "explicit directory selection did not replace the old fallback preference");
    fallback.set_directory("data", replacement); fallback.write();
    check(Settings().root == replacement, "could not choose another data directory during fallback");

    // The default may not exist yet: create it after the requested path fails.
    auto new_home = root / "new-home";
    fs::create_directories(new_home); setenv("HOME", new_home.c_str(), 1);
    json_write(anchor / "data-location.json", Json{{"directory", lost_data.string()}});
    Settings new_default;
    check(new_default.root == new_home / ".local/share/lilt" && fs::is_directory(new_default.root) &&
          fs::is_directory(new_default.system) && fs::is_directory(new_default.saves),
          "missing default data fallback was not created");
    // If the default cannot be created either, use HOME for all writable paths.
    auto final_home = root / "last-resort";
    fs::create_directories(final_home);
    atomic_write(final_home / ".local", "keep", 4);
    setenv("HOME", final_home.c_str(), 1);
    Settings last_resort;
    check(last_resort.root == final_home && last_resort.system == final_home &&
          last_resort.saves == final_home && last_resort.cores == final_home &&
          !fs::exists(final_home / "cores"), "HOME last-resort fallback");
    last_resort.write();
    check(read(anchor / "data-location.json") == redirect, "last-resort fallback rewrote the redirect");

    // Read/write access matters, not just whether a directory exists.
    if (geteuid() != 0) {
        auto locked = root / "locked";
        fs::create_directories(locked);
        fs::permissions(locked, fs::perms::none);
        struct PermissionsGuard {
            fs::path path;
            ~PermissionsGuard() { std::error_code error; fs::permissions(path, fs::perms::owner_all, error); }
        } permissions{locked};
        json_write(anchor / "data-location.json", Json{{"directory", locked.string()}});
        Settings denied;
        check(denied.root == final_home && denied.directory_warnings.contains("data"),
              "inaccessible data directory was accepted");
    }
}

int main() {
    try {
        test::Environment sandbox;
        auto name = (fs::temp_directory_path() / "lilt-storage-test-XXXXXX").string();
        auto directory = mkdtemp(name.data());
        check(directory != nullptr, "create isolated test directory");
        fs::path root = directory;
        directory_tests(root / "directory-recovery");
        game_frontend_tests(root / "all-game-settings");
        fs::create_directories(root / "source/core");
        fs::create_directories(root / "target/core");
        atomic_write(root / "source/core/game.srm", "new", 3);
        atomic_write(root / "target/core/game.srm", "old", 3);
        atomic_write(root / "source/another.srm", "save", 4);
        fs::create_symlink(root / "source/another.srm", root / "source/symlink.srm");
        fs::create_directory_symlink(root / "source/core", root / "source/linked");
        auto result = copy_missing(root / "source", root / "target");
        check(result.copied == 1, "copy count");
        check(result.skipped == 3, "skip count");
        std::string text; std::ifstream(root / "target/core/game.srm") >> text;
        check(text == "old", "existing data was replaced");
        check(!fs::exists(root / "target/symlink.srm"), "followed a source symlink");
        bool rejected = false;
        try { copy_missing(root / "source", root / "source/child"); } catch (...) { rejected = true; }
        check(rejected, "overlapping import accepted");
        fs::create_directories(root / "source2/sub");
        atomic_write(root / "source2/sub/test", "x", 1);
        fs::create_directory_symlink(root / "source", root / "target/sub");
        result = copy_missing(root / "source2", root / "target");
        check(result.copied == 0, "followed a destination symlink");
        fs::create_directories(root / "old/system/np2kai");
        auto old_path = (root / "old/system/font.bmp").string();
        auto config = "fontfile = " + old_path + "\n";
        atomic_write(root / "old/system/np2kai/np2kai.cfg", config.data(), config.size());
        copy_missing(root / "old/system", root / "new/system",
            {{(root / "old/system").string(), (root / "new/system").string()}});
        std::ifstream relocated(root / "new/system/np2kai/np2kai.cfg");
        std::string line; std::getline(relocated, line);
        check(line == "fontfile = " + (root / "new/system/font.bmp").string(), "absolute config paths not relocated");
        Settings settings(root / "settings");
        check(settings.rumble && settings.general_value("rumble") == true, "rumble default On");
        check(!settings.ds_motion_pointer && settings.value("ds_motion_pointer") == false, "motion default Off");
        check(settings.ds_gyro_sensitivity == std::array<int, 2>{100, 100} &&
              settings.value("ds_gyro_sensitivity_x") == 100 && settings.value("ds_gyro_sensitivity_y") == 100,
              "gyro sensitivity default");
        check(settings.pause_on_controller_disconnect &&
              settings.general_value("pause_on_controller_disconnect") == true, "disconnect pause default");
        // Old settings files without the new key must retain automatic pausing.
        {
            auto legacy = root / "legacy-disconnect";
            fs::create_directories(legacy);
            std::ofstream(legacy / "settings.json") << R"({"fps":true,"profiles":{}})";
            Settings loaded(legacy);
            check(loaded.pause_on_controller_disconnect && loaded.fps, "legacy disconnect pause default");
            check(loaded.rumble, "legacy rumble default");
            check(loaded.value("core_notifications") == "info", "missing notification preference did not use the default severity");
            check(!loaded.ds_motion_pointer, "legacy motion default");
            check(loaded.ds_gyro_sensitivity == std::array<int, 2>{100, 100}, "legacy sensitivity default");
        }
        {
            Settings notifications(root / "notification-settings");
            check(notifications.general_value("core_notifications") == "info", "default notification severity is incorrect");
            for (const char* level : {"debug", "info", "warning", "error", "none"}) {
                notifications.set_value("core_notifications", level); notifications.write();
                check(Settings(notifications.root).value("core_notifications") == level,
                      "notification severity did not survive a settings roundtrip");
            }
            Settings restored(notifications.root);
            check(restored.value("core_notifications") == "none", "core notification preference was not saved");
            auto game = root / "notification-game.rom";
            restored.activate_game(game);
            restored.set_value("core_notifications", "debug", true);
            check(restored.value("core_notifications") == "debug" && restored.core_notifications == "none",
                  "notification game override changed the global default");
            restored.launch_frontend["core_notifications"] = "warning";
            check(restored.value("core_notifications") == "warning", "notification launch override lost precedence");
            restored.inherit("core_notifications");
            for (const auto& invalid : {Json("invalid"), Json(""), Json(true), Json(2), Json(), Json::array()}) {
                bool rejected = false;
                try { restored.set_value("core_notifications", invalid); } catch (...) { rejected = true; }
                check(rejected && restored.value("core_notifications") == "none",
                      "invalid notification severity changed the policy");
            }
            restored.set_value("core_notifications", "info"); restored.write();
            Settings enabled(restored.root); enabled.activate_game(game);
            check(enabled.value("core_notifications") == "info", "core notifications could not be re-enabled");
        }
        for (bool enabled : {false, true}) {
            auto legacy = root / (enabled ? "notifications-on" : "notifications-off");
            fs::create_directories(legacy);
            std::ofstream(legacy / "settings.json") << Json{{"core_notifications", enabled}};
            Settings migrated(legacy);
            auto policy = enabled ? "debug" : "none";
            check(migrated.value("core_notifications") == policy, "legacy notification preference changed during migration");
            migrated.write();
            check(Settings(legacy).value("core_notifications") == policy, "migrated notification preference did not persist");
            auto game = root / "legacy-profile.rom";
            std::ofstream(legacy / "settings.json") << Json{{"core_notifications", enabled},
                {"profiles", {{Settings::game_identity(game), {{"frontend", {{"core_notifications", !enabled}}}}}}}};
            Settings profile(legacy); profile.activate_game(game);
            auto game_policy = enabled ? "none" : "debug";
            check(profile.value("core_notifications") == game_policy && profile.core_notifications == policy,
                  "legacy profile notification migration changed inheritance");
            profile.write();
            Settings saved(legacy); saved.activate_game(game);
            check(saved.value("core_notifications") == game_policy, "migrated notification profile did not persist");
        }
        {
            auto invalid = root / "invalid-notification-settings";
            fs::create_directories(invalid);
            for (const auto& value : {Json("invalid"), Json(1), Json(), Json::array()}) {
                std::ofstream(invalid / "settings.json") << Json{{"core_notifications", value}};
                bool rejected = false;
                try { Settings loaded(invalid); } catch (...) { rejected = true; }
                check(rejected, "invalid persisted notification severity was accepted");
            }
        }
        settings.set_value("pause_on_controller_disconnect", false);
        settings.set_value("rumble", false);
        settings.set_value("ds_motion_pointer", true);
        settings.fps = true; settings.display = "test"; settings.options["x"] = "y";
        settings.ps1_analog = {true, false}; settings.nes_multitap = "four_score"; settings.write();
        Settings roundtrip(root / "settings");
        check(roundtrip.ds_motion_pointer && roundtrip.value("ds_motion_pointer") == true, "motion On roundtrip");
        roundtrip.set_value("ds_motion_pointer", false); roundtrip.write();
        check(!Settings(root / "settings").ds_motion_pointer, "motion Off roundtrip");
        check(!roundtrip.rumble && roundtrip.value("rumble") == false, "rumble Off roundtrip");
        roundtrip.set_value("rumble", true); roundtrip.write();
        check(Settings(root / "settings").rumble, "rumble On roundtrip");
        check(!roundtrip.pause_on_controller_disconnect &&
              roundtrip.general_value("pause_on_controller_disconnect") == false, "disconnect Off roundtrip");
        roundtrip.set_value("pause_on_controller_disconnect", true);
        roundtrip.write();
        check(Settings(root / "settings").pause_on_controller_disconnect, "disconnect On roundtrip");
        check(roundtrip.fps && roundtrip.display == "test" && roundtrip.options.at("x") == "y", "settings roundtrip");
        check(roundtrip.ps1_analog[0] && !roundtrip.ps1_analog[1], "PS1 analog settings roundtrip");
        check(roundtrip.nes_multitap == "four_score" && !roundtrip.multitap, "NES/SNES adapter persistence isolation");
        bool invalid_adapter = false;
        try { roundtrip.set_value("nes_multitap", "invalid"); } catch (...) { invalid_adapter = true; }
        check(invalid_adapter && roundtrip.nes_multitap == "four_score", "invalid NES adapter accepted");
        auto games = root / "video games";
        fs::create_directories(games);
        settings.set_game_directory(games);
        settings.browse = root / "source";
        settings.write();
        Settings game_settings(root / "settings");
        check(game_settings.game_directory == games && game_settings.browser_start() == games, "base game folder roundtrip/start");
        game_settings.set_game_directory(root / "missing");
        check(game_settings.browser_start() == fs::path(std::getenv("HOME")) &&
              game_settings.game_directory == root / "missing" && game_settings.directory_warnings.contains("games"),
              "unavailable game folder did not warn/fall back/preserve preference");
        game_settings.set_game_directory(games);
        fs::rename(games, root / "disconnected-games");
        check(game_settings.browser_start() == fs::path(std::getenv("HOME")) && game_settings.game_directory == games,
            "missing base folder did not safely fall back/preserve preference");
        game_settings.set_game_directory({});
        check(game_settings.game_directory.empty() && game_settings.browser_start() == game_settings.browse, "clear base folder");
        game_settings.set_game_directory("~");
        check(game_settings.game_directory == fs::path(std::getenv("HOME")), "base folder tilde expansion");
        Settings profile_settings(root / "profile-data");
        profile_settings.options["fixture"] = "general";
        auto game_a = root / "games/a.cue", game_b = root / "games/b.cue";
        profile_settings.activate_game(game_a);
        profile_settings.set_value("rumble", false, true);
        check(profile_settings.rumble && profile_settings.value("rumble") == false &&
              profile_settings.overridden("rumble"), "rumble override changed the global default");
        profile_settings.profiles.clear();
        profile_settings.set_value("fps", true, true);
        profile_settings.set_value("ds_motion_pointer", true, true);
        check(profile_settings.value("ds_motion_pointer") == true && !profile_settings.ds_motion_pointer,
              "motion override leaked globally");
        profile_settings.set_value("ps1_analog_1", true, true);
        profile_settings.set_value("nes_multitap", "famicom", true);
        profile_settings.options["swanstation_ControllerPorts_MultitapMode"] = "Disabled";
        profile_settings.set_option("swanstation_ControllerPorts_MultitapMode", "BothPorts", true);
        profile_settings.set_option("fixture", "override", true);
        check(profile_settings.value("fps") == true && !profile_settings.fps, "per-game frontend leaked globally");
        check(profile_settings.value("ps1_analog_1") == true && !profile_settings.ps1_analog[1], "per-game device leaked globally");
        check(profile_settings.option_value("fixture") == "override" && profile_settings.options.at("fixture") == "general",
            "per-game option leaked globally");
        profile_settings.activate_game(game_b);
        check(profile_settings.value("ds_motion_pointer") == false, "motion override leaked to another game");
        check(profile_settings.value("fps") == false && profile_settings.option_value("fixture") == "general", "profile leaked to another game");
        check(profile_settings.value("nes_multitap") == "auto" &&
              profile_settings.option_value("swanstation_ControllerPorts_MultitapMode") == "Disabled", "multitap profile leaked");
        profile_settings.activate_game(game_a);
        profile_settings.write();
        Settings restored_profile(root / "profile-data");
        restored_profile.activate_game(game_a);
        check(restored_profile.value("ds_motion_pointer") == true, "motion profile roundtrip");
        restored_profile.inherit("ds_motion_pointer");
        restored_profile.set_value("ds_motion_pointer", true);
        check(!restored_profile.overridden("ds_motion_pointer") && restored_profile.value("ds_motion_pointer") == true,
              "motion inheritance");
        check(restored_profile.value("fps") == true && restored_profile.option_value("fixture") == "override", "profile roundtrip");
        check(restored_profile.value("nes_multitap") == "famicom" &&
              restored_profile.option_value("swanstation_ControllerPorts_MultitapMode") == "BothPorts", "multitap profile roundtrip");
        restored_profile.inherit("nes_multitap");
        restored_profile.inherit("swanstation_ControllerPorts_MultitapMode", true);
        restored_profile.nes_multitap = "off";
        restored_profile.options["swanstation_ControllerPorts_MultitapMode"] = "Port2Only";
        check(restored_profile.value("nes_multitap") == "off" &&
              restored_profile.option_value("swanstation_ControllerPorts_MultitapMode") == "Port2Only", "multitap inheritance");
        restored_profile.inherit("fps"); restored_profile.inherit("fixture", true);
        restored_profile.fps = true; restored_profile.options["fixture"] = "updated-general";
        check(!restored_profile.overridden("fps") && restored_profile.value("fps") == true &&
            restored_profile.option_value("fixture") == "updated-general", "inheritance did not follow general setting");
        restored_profile.activate_game(root / "moved/a.cue");
        check(!restored_profile.overridden("ps1_analog_1"), "profiles are not tied to location");
        {
            Settings speeds(root / "gyro-speeds");
            for (const auto* key : ds_gyro_sensitivity_keys) for (int percent : ds_gyro_sensitivities) {
                speeds.set_value(key, percent);
                speeds.activate_game(game_a);
                int override = percent == 50 ? 200 : 50;
                speeds.set_value(key, override, true);
                speeds.write();
                Settings loaded(speeds.root);
                check(loaded.ds_gyro_sensitivity == speeds.ds_gyro_sensitivity, "axis sensitivity global roundtrip");
                loaded.activate_game(game_a);
                check(loaded.value(key) == override &&
                      loaded.general_value(key) == percent, "axis sensitivity profile roundtrip/isolation");
                loaded.activate_game(game_b);
                check(loaded.value(key) == percent, "axis sensitivity profile leaked");
                loaded.activate_game(game_a); loaded.inherit(key);
                check(!loaded.overridden(key) && loaded.value(key) == percent, "axis sensitivity Default inheritance");
            }
            // A menu preset edit must not invalidate settings from an earlier
            // build, either globally or in a game profile.
            for (const auto* key : ds_gyro_sensitivity_keys) for (int old : {25, 75, 125, 127, 300, 400}) {
                speeds.set_value(key, old);
                speeds.set_value(key, old, true);
                speeds.write();
                Settings loaded(speeds.root); loaded.activate_game(game_a);
                check(loaded.general_value(key) == old && loaded.value(key) == old,
                      "saved non-preset sensitivity was lost or rejected");
            }
            auto profiles = speeds.profiles;
            auto general = speeds.ds_gyro_sensitivity;
            for (const Json invalid : {Json(), Json(true), Json("100"), Json(100.5), Json(0), Json(-25),
                                       Json(24), Json(401), Json(uint64_t(-1))}) {
                for (const auto* key : ds_gyro_sensitivity_keys) for (bool per_game : {false, true}) {
                    bool rejected = false;
                    try { speeds.set_value(key, invalid, per_game); } catch (...) { rejected = true; }
                    check(rejected && speeds.ds_gyro_sensitivity == general && speeds.profiles == profiles,
                          "invalid sensitivity changed preferences");
                }
            }
            speeds.set_value("ds_gyro_sensitivity_x", Json(100u)); // Parsed positive JSON integers may be unsigned.
            speeds.profiles[speeds.active_game]["frontend"]["ds_gyro_sensitivity_x"] = -1;
            bool rejected = false;
            try { speeds.value("ds_gyro_sensitivity_x"); } catch (...) { rejected = true; }
            check(rejected, "invalid loaded sensitivity profile was accepted");
            std::ofstream(speeds.config) << R"({"ds_gyro_sensitivity_x":100.5})";
            rejected = false;
            try { Settings invalid(speeds.root); } catch (...) { rejected = true; }
            check(rejected, "invalid loaded global sensitivity was accepted");
        }
        {
            Settings old(root / "shared-gyro-speed");
            Json shared{{"ds_gyro_sensitivity", 200},
                {"profiles", {{Settings::game_identity(game_a), {{"frontend", {{"ds_gyro_sensitivity", 50}}}}}}}};
            std::ofstream(old.config) << shared;
            Settings both(old.root); both.activate_game(game_a);
            check(both.ds_gyro_sensitivity == std::array<int, 2>{200, 200} &&
                  both.value("ds_gyro_sensitivity_x") == 50 && both.value("ds_gyro_sensitivity_y") == 50,
                  "shared sensitivity was not preserved on both axes");
            Json legacy{{"ds_gyro_sensitivity", 200}, {"ds_gyro_sensitivity_y", 75},
                {"profiles", {{Settings::game_identity(game_a), {{"frontend",
                    {{"ds_gyro_sensitivity", 50}, {"ds_gyro_sensitivity_x", 125}}}}}}}};
            std::ofstream(old.config) << legacy;
            Settings migrated(old.root);
            check(migrated.ds_gyro_sensitivity == std::array<int, 2>{200, 75}, "shared global speed migration");
            migrated.activate_game(game_a);
            check(migrated.value("ds_gyro_sensitivity_x") == 125 && migrated.value("ds_gyro_sensitivity_y") == 50,
                  "shared speed migration overwrote an explicit axis or lost a profile");
            migrated.write();
            Json saved; std::ifstream(migrated.config) >> saved;
            check(!saved.contains("ds_gyro_sensitivity") &&
                  !saved["profiles"][migrated.active_game]["frontend"].contains("ds_gyro_sensitivity"),
                  "obsolete shared speed was persisted");
            Settings restored(old.root); restored.activate_game(game_a);
            restored.inherit("ds_gyro_sensitivity_x");
            check(restored.value("ds_gyro_sensitivity_x") == 200 && restored.value("ds_gyro_sensitivity_y") == 50,
                  "axis inheritance changed the other migrated axis");
        }
        {
            Settings modes(root / "ps1-modes");
            auto game = root / "games/controller.cue";
            for (unsigned p = 0; p < 2; ++p) {
                auto key = "ps1_controller_" + std::to_string(p);
                auto analog = "ps1_analog_" + std::to_string(p);
                auto force = "swanstation_Controller" + std::to_string(p + 1) + "_ForceAnalog";
                // All four old combinations, including the dormant ForceAnalog
                // preference on a digital device, must load without rewriting.
                for (bool enabled : {false, true}) for (bool forced : {false, true}) {
                    modes.ps1_analog[p] = enabled;
                    modes.options[force] = forced ? "true" : "false";
                    auto expected = !enabled ? "digital" : forced ? "forced_analog" : "dualshock";
                    modes.activate_game(game);
                    check(modes.general_value(key) == expected && modes.value(key) == expected,
                          "legacy PS1 global combination composed incorrectly");
                    modes.set_value(analog, !enabled, true);
                    auto profiles = modes.profiles;
                    check(modes.value(key) == (enabled ? "digital" : forced ? "forced_analog" : "dualshock") &&
                          modes.overridden(key) && modes.profiles == profiles, "legacy partial device override");
                    modes.inherit(key);
                    modes.set_option(force, forced ? "false" : "true", true);
                    check(modes.value(key) == (!enabled ? "digital" : forced ? "dualshock" : "forced_analog"),
                          "legacy partial force override");
                    modes.inherit(key);
                    check(!modes.overridden(key), "combined PS1 inheritance did not clear both old keys");
                    modes.write();
                    Settings legacy(modes.root); legacy.activate_game(game);
                    check(legacy.value(key) == expected && legacy.options.at(force) == modes.options.at(force),
                          "legacy PS1 combination changed on reload");
                }
                for (const std::string mode : {"digital", "dualshock", "forced_analog"}) {
                    modes.set_value(key, mode);
                    check(modes.general_value(key) == mode && modes.ps1_analog[p] == (mode != "digital") &&
                          modes.options.at(force) == (mode == "forced_analog" ? "true" : "false"),
                          "combined PS1 global mode did not update both settings");
                    modes.set_value(key, mode, true);
                    modes.set_value(key, mode == "digital" ? "forced_analog" : "digital");
                    check(modes.value(key) == mode && modes.overridden(analog) && modes.overridden(force, true),
                          "explicit PS1 profile did not pin the entire mode");
                    modes.write();
                    Settings saved(modes.root); saved.activate_game(game);
                    check(saved.value(key) == mode && saved.overridden(key), "combined PS1 profile roundtrip");
                    saved.activate_game(root / "games/other.cue");
                    check(saved.value(key) == saved.general_value(key) && !saved.overridden(key), "PS1 profile leaked");
                    modes.inherit(key);
                    check(modes.value(key) == modes.general_value(key) && !modes.overridden(key),
                          "combined Default did not follow current general mode");
                }
                auto profiles = modes.profiles, general = modes.general_value(key);
                for (const Json invalid : {Json("invalid"), Json(true), Json(2), Json()}) {
                    bool rejected = false;
                    try { modes.set_value(key, invalid, true); } catch (...) { rejected = true; }
                    check(rejected && modes.profiles == profiles && modes.general_value(key) == general,
                          "invalid PS1 mode mutated preferences");
                }
                modes.activate_game({});
                bool rejected = false;
                try { modes.set_value(key, "dualshock", true); } catch (...) { rejected = true; }
                check(rejected && modes.profiles == profiles, "PS1 mode accepted a missing active profile");
            }
        }
        {
            test::Environment redirect_environment;
            redirect_environment.set("XDG_DATA_HOME", (root / "directory-anchor").string());
            Settings directories;
            auto original_root = directories.root;
            atomic_write(directories.saves / "keep.srm", "keep", 4);
            auto new_data = root / "new-data";
            fs::create_directories(new_data);
            directories.system = root / "custom-firmware";
            directories.saves = root / "custom-saves";
            directories.next_data = Settings::checked_directory(new_data);
            directories.write();
            check(directories.root == original_root && fs::exists(original_root / "saves/keep.srm"), "data change moved files or applied immediately");
            Settings explicit_data(original_root);
            check(explicit_data.root == original_root && explicit_data.system == directories.system &&
                  explicit_data.saves == directories.saves, "explicit data root followed a redirect or reset custom paths");
            Settings redirected;
            check(redirected.root == new_data && !fs::exists(new_data / "saves/keep.srm"), "next-launch data redirect or no-migration behavior");
            redirected.next_data = original_root; redirected.write();
            Settings returned;
            check(returned.root == original_root && returned.system == directories.system && returned.saves == directories.saves,
                "directory settings persistence or return-to-original data path");
        }
        const std::vector<std::pair<std::string, std::string>> formats{
            {"bsnes_hd_beta_libretro.so", "smc sfc swc fig gb gbc bs"},
            {"np2kai_libretro.so", "d98 zip 98d fdi fdd 2hd tfd d88 88d hdm xdf dup cmd hdi thd nhd hdd hdn"},
            {"swanstation_libretro.so", "exe psexe cue bin img iso chd pbp ecm mds psf m3u"},
            {"dolphin_libretro.so", "gcm iso wbfs ciso gcz elf dol dff tgc wad rvz m3u wia"},
            {"melondsds_libretro.so", "nds ids dsi"},
            {"mesen_libretro.so", "nes fds unf unif"},
            {"mgba_libretro.so", "gba gb gbc sgb"},
            {"mupen64plus_next_libretro.so", "n64 v64 z64 ndd bin u1"},
            {"pcsx2_libretro.so", "elf iso ciso cue bin gz chd cso zso mdf nrg dump img m3u"},
            {"picodrive_libretro.so", "bin gen smd md 32x cue iso chd sms gg sg sc m3u 68k sgd pco"},
            {"stella2023_libretro.so", "a26 bin"},
        };
        std::map<std::string, std::vector<std::string>> expected;
        for (const auto& [core, extensions] : formats) {
            std::istringstream in(extensions);
            for (std::string extension; in >> extension;) expected[extension].push_back(core);
        }
        for (const auto& [extension, cores] : expected) {
            auto result = suggested_core(root / ("game." + extension));
            check(result == cores, "core suggestion format coverage/priority");
            check(std::set<std::string>(result.begin(), result.end()).size() == result.size(), "duplicate core suggestion");
        }
        check(suggested_core("A.SFC") == std::vector<std::string>{"bsnes_hd_beta_libretro.so"}, "case-insensitive extension");
        check(suggested_core("A.NdS") == std::vector<std::string>{"melondsds_libretro.so"}, "mixed-case DS extension");
        check(suggested_core("A.GbA") == std::vector<std::string>{"mgba_libretro.so"}, "mixed-case GBA extension");
        check(suggested_core("A.GBC") == std::vector<std::string>{
            "bsnes_hd_beta_libretro.so", "mgba_libretro.so"}, "GB family suggestions preserve existing priority");
        check(suggested_core("A.iso") == std::vector<std::string>{
            "swanstation_libretro.so", "dolphin_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"},
            "ambiguous ISO must offer all candidates in priority order");
        check(suggested_core("A.cue") == std::vector<std::string>{
            "swanstation_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"}, "shared CUE suggestions");
        check(suggested_core("A.chd") == suggested_core("A.cue"), "shared CHD suggestions");
        check(suggested_core("A.m3u") == suggested_core("A.iso"), "shared playlist suggestions");
        for (const auto& path : {fs::path{}, fs::path("no-extension"), fs::path("A.sfc.bak"),
                                 fs::path("a.nds/game.unknown"), fs::path("game.png"), fs::path(".nds")})
            check(suggested_core(path).empty(), "unknown/sidecar path was suggested a core");
        // Only delete this test's uniquely named fixture directory.
        fs::remove_all(root);
        std::cout << "All storage tests passed.\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
