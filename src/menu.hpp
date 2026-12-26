#pragma once
#include "runtime.hpp"
#include "battery.hpp"
#include "snow.hpp"
#include "geometry.hpp"
#include "menu_icons.hpp"
#include <imgui.h>
#include <deque>
#include <optional>

// Explicit navigation state avoids ImGui child-panel focus ambiguities. The same
// rows and dropdowns are used by D-pad, keyboard and mouse.
class Menu {
public:
    bool menu = true, quit = false;
    Menu(Settings&, Video&, Input&, Core&);
    void events();
    void pause(bool);
    void stop_game();
    void request_quit();
    void draw();
    void draw_notifications();
    void update_fonts();
    void apply_settings(bool controllers = false);
    void notify(const std::string&, bool error = false, int player = -1);
    fs::path game_browser_path() const;
    Json diagnostics() const;

private:
    enum class Page { Main, Browser, Cores, Controllers, Settings, Display, Directories,
                      Console, Options, PerGame, InputMapping, KeyboardMapping, ControllerSettings,
                      SaveFailure, DiscardSave };
    struct Location {
        Page page = Page::Main;
        bool per_game = false;
        std::string category, directory_key, selected, breadcrumb;
        fs::path directory;
        int scroll = 0;
    };
    struct Choice {
        std::string label; Json value; bool inherit = false; int player = -1;
        std::string icon = {};
    };
    struct Row {
        std::string id, label, value, description, icon;
        bool back = false, enabled = true, table = false, focusable = true;
        int player = -1;
        std::function<void()> action;
        std::vector<Choice> choices;
        std::function<void(const Choice&)> commit;
        int choice = 0;
    };
    struct Dropdown { Row row; int selected = 0, scroll = 0; ImVec4 bounds{}; };
    struct Notification {
        std::string text;
        bool error;
        double expires;
        int player = -1;
        bool from_core = false;
        bool status_update = false;
        unsigned priority = 0;
        retro_log_level level = RETRO_LOG_INFO;
        ImVec4 bounds{}, text_bounds{};
        unsigned line_count = 0;
        bool visible = false;
    };
    Settings& settings;
    Video& video;
    Input& input;
    Core& core;
    Location location;
    std::vector<Location> history;
    std::vector<Row> rows;
    std::optional<Dropdown> dropdown;
    std::map<std::string, ImVec4> row_bounds;
    std::map<unsigned, ImVec4> choice_bounds;
    std::deque<Notification> notifications;
    ControllerBatteryAlerts battery_alerts;
    fs::path last_game_browser, pending_game;
    std::string title, trail, ticker_key, applied_display;
    bool applied_fullscreen = false;
    bool save_failure_quit = false;
    double ticker_since = 0, held_since = 0, held_next = 0;
    Snowfield snow;
    int held_direction = 0;
    SDL_JoystickID held_pad = 0;
    float scale = 1, ox = 0, oy = 0, font_density = 0;
    MenuLayout layout;
    ImFont *regular = nullptr, *bold = nullptr, *small = nullptr, *heading = nullptr;
    ImVec2 previous_mouse{-10000, -10000};
    int dragging = 0;
    bool reveal_selection = true;

    static double now();
    static std::string single_line(const std::string&);
    static std::string core_name(const fs::path&);
    std::string system_name() const;
    bool has_discs() const;
    std::vector<std::string> breadcrumbs() const;
    void rebuild();
    void go(Page, bool per_game = false, const std::string& category = "");
    void back();
    void move(int);
    void select();
    void command(int);
    void browse(const fs::path&);
    void choose_directory(const std::string&);
    void launch(const fs::path&);
    void finish_game(bool quitting, bool discard_save = false);
    void report_error(const std::string&, const std::exception&);
    void enqueue_notification(Notification notification);
    void check_batteries();
    void battery_update(SDL_JoystickID, SDL_PowerState, int percent);
    void add_back();
    void add_navigation(const std::string&, const std::string&, const std::string&, Page, bool = false);
    void add_frontend(const std::string&, const std::string&, const std::string&, bool,
                      std::vector<Choice> = {});
    void add_option(const Option&, bool);
    void add_system_options(bool per_game);
    void add_binding(unsigned input, bool keyboard, bool per_game);
    void add_disc();
    int selected_index() const;
    void ensure_visible(int index, int capacity, int pinned, int& scroll) const;
    ImVec2 point(float, float) const;
    void rect(ImDrawList*, float, float, float, float, ImU32, float = 8) const;
    void arrow(ImDrawList*, float y, float height, MenuArrow, ImU32) const;
    float player_badge_width(unsigned player, float size) const;
    float player_indicator(ImDrawList*, float x, float y, float height, unsigned player, float size) const;
    float player_badge(ImDrawList*, float x, float y, float height, unsigned player, float size) const;
    void battery_status(ImDrawList*, float y, unsigned player) const;
    void text(ImDrawList*, float, float, const std::string&, float = 17,
              ImU32 = IM_COL32(229, 240, 244, 255), bool = false) const;
    ImFont* text_font(float size, bool weight) const;
    float centered_text_y(float y, float height, float size) const;
    void boxed_text(ImDrawList*, float x, float y, float width, float height, const std::string&,
                    float size, ImU32 color, bool weight = false) const;
    float text_width(const std::string&, float = 17, bool = false) const;
    void clipped_text(ImDrawList*, float, float, float, const std::string&, float, ImU32, bool = false) const;
    bool hit(float, float, float, float) const;
    void draw_background(ImDrawList*);
    void update_layout();
    void draw_row(ImDrawList*, const Row&, float y, bool focused);
    void scrollbar(ImDrawList*, float, float, float, int visible, int total, int& scroll, int id);
};
