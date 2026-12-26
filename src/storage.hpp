#pragma once
#include "bindings.hpp"
#include <array>
#include <filesystem>
#include <map>
#include <ranges>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using Json = nlohmann::json;

inline constexpr int ds_gyro_preset_min = 25, ds_gyro_preset_max = 400, ds_gyro_preset_step = 5;
inline constexpr auto ds_gyro_sensitivities =
    std::views::iota(0, (ds_gyro_preset_max - ds_gyro_preset_min) / ds_gyro_preset_step + 1) |
    std::views::transform([](int index) { return ds_gyro_preset_min + index * ds_gyro_preset_step; });
inline constexpr std::array<const char*, 2> ds_gyro_sensitivity_keys{
    "ds_gyro_sensitivity_x", "ds_gyro_sensitivity_y"};

struct Settings {
    fs::path root, config, cores, system, saves, browse, game_directory, location_file, next_data;
    // Runtime fallbacks must not replace the user's configured paths on disk.
    std::map<std::string, fs::path> directory_fallbacks;
    std::map<std::string, std::string> directory_warnings;
    // Launch-only values take precedence at runtime, but are never serialized.
    std::map<std::string, Json> launch_frontend;
    std::map<std::string, std::string> launch_options;
    std::map<std::string, fs::path> launch_directories;
    std::string display;
    bool fullscreen = true, fps = false, multitap = false, linear = false;
    bool pause_on_controller_disconnect = true;
    bool rumble = true;
    std::string core_notifications = "info";
    bool ds_motion_pointer = false;
    std::array<int, 2> ds_gyro_sensitivity{100, 100};
    std::string nes_multitap = "auto";
    std::array<bool, 2> ps1_analog{false, false};
    // Saved global choices may be absent from a core's current option list.
    std::map<std::string, std::string> options;
    std::map<std::string, std::string> preferred_cores;
    Json profiles = Json::object();
    Json keyboard_bindings = Json::object(), core_bindings = Json::object();
    std::string active_game;
    // An explicit data root bypasses saved data-location redirects.
    explicit Settings(fs::path data = {});
    void write() const;
    fs::path directory(const std::string& key) const;
    fs::path effective_directory(const std::string& key) const;
    void override_directory(const std::string& key, const fs::path& path);
    void remember_browser(const fs::path& path);
    void set_directory(const std::string& key, const fs::path& path);
    fs::path resolve_directory(const std::string& key, const fs::path& path, bool create, bool warn_missing = true);
    fs::path browser_start() const;
    void set_game_directory(const fs::path& directory);
    static fs::path checked_directory(const fs::path& directory);
    static std::string game_identity(const fs::path& game);
    void activate_game(const fs::path& game);
    Json general_value(const std::string& key) const;
    Json value(const std::string& key) const;
    bool overridden(const std::string& key, bool option = false) const;
    bool launch_overridden(const std::string& key, bool option = false) const;
    void set_value(const std::string& key, const Json& value, bool per_game = false);
    void inherit(const std::string& key, bool option = false);
    std::string option_value(const std::string& key) const;
    void set_option(const std::string& key, const std::string& value, bool per_game = false);
    std::string keyboard_binding(unsigned input, bool per_game = true) const;
    bool keyboard_binding_overridden(unsigned input) const;
    void set_keyboard_binding(unsigned input, const std::string& key, bool inherit = false, bool per_game = false);
    std::string core_binding(const std::string& core, unsigned input, bool per_game = true) const;
    bool binding_overridden(const std::string& core, unsigned input) const;
    void set_core_binding(const std::string& core, unsigned input, const std::string& destination,
                          bool per_game = false, bool inherit = false);
};

std::string lower(std::string text);
// Libretro severity order (debug through error); the next threshold means none.
unsigned core_notification_threshold(const std::string& level);
std::string console_name(const fs::path& core);
// Extension-based hints in priority order, not guaranteed content detection.
std::vector<std::string> suggested_core(const fs::path& game);
// Replaces the resolved regular-file target, preserving file symlinks and
// existing POSIX mode bits. New targets start private.
void atomic_write(const fs::path& path, const void* data, size_t size);

struct ImportResult { size_t copied = 0, skipped = 0; };
// Never replaces destination files or follows symlinks.
ImportResult copy_missing(const fs::path& source, const fs::path& destination,
    const std::vector<std::pair<std::string, std::string>>& relocate = {});
