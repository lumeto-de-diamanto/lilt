#include "menu.hpp"
#include <iostream>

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
    location.selected = "parent"; location.scroll = 0;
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

fs::path Menu::game_browser_path() const { return last_game_browser; }
