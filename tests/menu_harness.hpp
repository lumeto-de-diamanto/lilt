#pragma once
#include "menu.hpp"
#include "cursor.hpp"
#include "test_support.hpp"
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl3.h>
#include <algorithm>
#include <cmath>

struct MenuHarness {
    Settings& settings;
    Video& video;
    Input& input;
    Core& core;
    Menu& menu;
    bool discard_gamepad_input = false;

    Json state() const { return menu.diagnostics(); }
    bool has(const std::string& id) const {
        auto ids = state()["ids"];
        return std::find(ids.begin(), ids.end(), Json(id)) != ids.end();
    }
    bool enabled(const std::string& id) const {
        auto current = state();
        auto found = std::find(current["ids"].begin(), current["ids"].end(), Json(id));
        test::require(found != current["ids"].end(), "missing control: " + id);
        return current["enabled"][size_t(found - current["ids"].begin())];
    }
    void frame(std::function<void()> inject = {}) {
        if (discard_gamepad_input)
            SDL_FlushEvents(SDL_EVENT_GAMEPAD_AXIS_MOTION, SDL_EVENT_GAMEPAD_BUTTON_UP);
        menu.events(); menu.update_fonts();
        ImGui_ImplOpenGL3_NewFrame();
        update_gameplay_cursor(core.loaded && !menu.menu);
        ImGui_ImplSDL3_NewFrame();
        if (inject) inject();
        ImGui::NewFrame();
        if (menu.menu) menu.draw();
        menu.draw_notifications();
        ImGui::Render();
        int w = 0, h = 0; SDL_GetWindowSizeInPixels(video.window, &w, &h);
        glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, w, h);
        glClear(GL_COLOR_BUFFER_BIT);
        video.draw(core.av.geometry, settings.value("linear").get<bool>());
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        test::require(glGetError() == GL_NO_ERROR, "menu rendering failed");
    }
    void key(SDL_Scancode code) {
        SDL_Event event{}; event.type = SDL_EVENT_KEY_DOWN; event.key.scancode = code; event.key.down = true;
        test::require(SDL_PushEvent(&event), "push keyboard input");
        event.type = SDL_EVENT_KEY_UP; event.key.down = false;
        test::require(SDL_PushEvent(&event), "release keyboard input");
        frame([] { ImGui::GetIO().AddMousePosEvent(-1000, -1000); });
    }
    void focus(const std::string& id) {
        test::require(has(id), "missing control: " + id);
        auto count = state()["ids"].size();
        for (size_t n = 0; n <= count; ++n) {
            if (state()["selection"] == id) return;
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("control is unreachable: " + id);
    }
    void choose(const std::string& id) { focus(id); key(SDL_SCANCODE_RETURN); }
    size_t choice_index(const Json& value) const {
        auto current = state();
        for (size_t n = 0; n < current["dropdown_values"].size(); ++n) {
            bool inherit = current["dropdown_inherited"][n];
            if (value.is_null() ? inherit : !inherit && current["dropdown_values"][n] == value) return n;
        }
        throw std::runtime_error("missing machine-valued choice: " + value.dump());
    }
    void focus_choice(const Json& value) {
        auto desired = choice_index(value);
        auto count = state()["dropdown_values"].size();
        for (size_t n = 0; n <= count; ++n) {
            if (state()["dropdown_selection"] == desired) return;
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("choice is unreachable");
    }
    void choice(const Json& value) { focus_choice(value); key(SDL_SCANCODE_RETURN); }
    void main() { menu.pause(true); frame([] { ImGui::GetIO().AddMousePosEvent(-1000, -1000); }); }
    void system(bool per_game = false) {
        main();
        if (per_game) choose("pergame");
        choose("console");
    }
    void display(bool per_game = false) {
        main();
        if (per_game) { choose("pergame"); choose("general"); }
        else choose("settings");
        choose("display");
    }
    void click(float x, float y) {
        frame([&] { auto& io = ImGui::GetIO(); io.AddMousePosEvent(x, y); io.AddMouseButtonEvent(0, true); });
        frame([&] { ImGui::GetIO().AddMouseButtonEvent(0, false); });
    }
    void click_row(const std::string& id) {
        focus(id);
        auto bounds = state()["row_bounds"].at(id);
        click((bounds[0].get<float>() + bounds[2].get<float>()) / 2,
              (bounds[1].get<float>() + bounds[3].get<float>()) / 2);
    }
    void click_choice(const Json& value) {
        focus_choice(value);
        auto bounds = state()["choice_bounds"].at(std::to_string(choice_index(value)));
        click((bounds[0].get<float>() + bounds[2].get<float>()) / 2,
              (bounds[1].get<float>() + bounds[3].get<float>()) / 2);
    }
    void button(SDL_JoystickID id, SDL_GamepadButton button) {
        SDL_Event event{}; event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        event.gbutton.which = id; event.gbutton.button = button; event.gbutton.down = true;
        test::require(SDL_PushEvent(&event), "push controller button");
        event.type = SDL_EVENT_GAMEPAD_BUTTON_UP; event.gbutton.down = false;
        test::require(SDL_PushEvent(&event), "release controller button");
        frame();
    }
    void focus_event(bool focused) {
        SDL_Event event{}; event.type = focused ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
        event.window.windowID = SDL_GetWindowID(video.window);
        test::require(SDL_PushEvent(&event), "push focus event"); frame();
    }
    void move_player(unsigned source, unsigned target) {
        choose("player" + std::to_string(source)); choice(target);
    }
    Json navigation() const {
        auto current = state();
        Json result;
        for (const char* key : {"ids", "enabled", "players", "selection", "scroll", "history_depth",
                               "dropdown_values", "dropdown_inherited", "dropdown_selection", "per_game"})
            result[key] = current[key];
        return result;
    }
    void visible_controls() const {
        const auto& io = ImGui::GetIO();
        for (const char* key : {"row_bounds", "choice_bounds"})
            for (const auto& bounds : state()[key]) {
                float x = bounds[0], y = bounds[1], right = bounds[2], bottom = bounds[3];
                test::require(std::isfinite(x) && std::isfinite(y) && right > x && bottom > y &&
                              x >= -1 && y >= -1 && right <= io.DisplaySize.x + 1 && bottom <= io.DisplaySize.y + 1,
                              "visible control is empty or outside the viewport");
            }
    }
};
