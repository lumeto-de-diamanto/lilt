#include "menu.hpp"
#include "menu_palette.hpp"
#include "cursor.hpp"
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <initializer_list>
#include <iostream>
#include <stdexcept>

// Test-only linker wrapping lets startup/hotplug queries report a battery on a
// virtual pad. All other gamepad power queries still go to the real SDL API.
static std::map<SDL_JoystickID, std::pair<SDL_PowerState, int>> power_reports;
extern "C" SDL_PowerState SDLCALL __real_SDL_GetGamepadPowerInfo(SDL_Gamepad*, int*);
extern "C" SDL_PowerState SDLCALL __wrap_SDL_GetGamepadPowerInfo(SDL_Gamepad* pad, int* percent) {
    auto found = power_reports.find(SDL_GetGamepadID(pad));
    if (found == power_reports.end()) return __real_SDL_GetGamepadPowerInfo(pad, percent);
    if (percent) *percent = found->second.second;
    return found->second.first;
}

static bool fail_audio_resume = false;
extern "C" bool SDLCALL __real_SDL_ResumeAudioStreamDevice(SDL_AudioStream*);
extern "C" bool SDLCALL __wrap_SDL_ResumeAudioStreamDevice(SDL_AudioStream* stream) {
    if (fail_audio_resume) return SDL_SetError("Injected audio device resume failure");
    return __real_SDL_ResumeAudioStreamDevice(stream);
}

static void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

static std::array<Uint16, 2> rumble_output{};
static unsigned rumble_calls = 0;
static bool record_rumble(void*, Uint16 low, Uint16 high) {
    rumble_output = {low, high}; ++rumble_calls;
    return true;
}

struct Harness {
    Settings& settings;
    Video& video;
    Core& core;
    Menu& menu;
    GLuint render_target = 0;
    void frame(std::function<void()> inject = {}, bool notifications = true) {
        menu.events();
        menu.update_fonts();
        ImGui_ImplOpenGL3_NewFrame();
        update_gameplay_cursor(core.loaded && !menu.menu);
        ImGui_ImplSDL3_NewFrame();
        if (inject) inject();
        ImGui::NewFrame();
        if (menu.menu) menu.draw();
        if (notifications) menu.draw_notifications();
        ImGui::Render();
        int w, h; SDL_GetWindowSizeInPixels(video.window, &w, &h);
        glBindFramebuffer(GL_FRAMEBUFFER, render_target); glViewport(0, 0, w, h);
        glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
        video.draw(core.av.geometry, settings.value("linear").get<bool>());
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        check(glGetError() == GL_NO_ERROR, "GL error while rendering menu");
    }
    void key(SDL_Scancode code) {
        SDL_Event event{}; event.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = SDL_GetWindowID(video.window); event.key.scancode = code; event.key.down = true;
        check(SDL_PushEvent(&event), "push key down");
        event.type = SDL_EVENT_KEY_UP; event.key.down = false;
        check(SDL_PushEvent(&event), "push key up");
        frame();
    }
    void button(SDL_JoystickID pad, SDL_GamepadButton button) {
        SDL_Event event{}; event.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        event.gbutton.which = pad; event.gbutton.button = button; event.gbutton.down = true;
        check(SDL_PushEvent(&event), "push pad down");
        event.type = SDL_EVENT_GAMEPAD_BUTTON_UP; event.gbutton.down = false;
        check(SDL_PushEvent(&event), "push pad up");
        frame();
    }
    void window_focus(bool focused) {
        SDL_Event event{}; event.type = focused ? SDL_EVENT_WINDOW_FOCUS_GAINED : SDL_EVENT_WINDOW_FOCUS_LOST;
        event.window.windowID = SDL_GetWindowID(video.window);
        check(SDL_PushEvent(&event), "push window focus event");
        frame();
    }
    void battery(SDL_JoystickID pad, SDL_PowerState state, int percent) {
        power_reports[pad] = {state, percent};
        SDL_Event event{}; event.type = SDL_EVENT_JOYSTICK_BATTERY_UPDATED;
        event.jbattery.which = pad; event.jbattery.state = state; event.jbattery.percent = percent;
        check(SDL_PushEvent(&event), "push battery update");
        frame();
    }
    void preserve_menu_focus() {
        check(menu.menu, "focus preservation test needs an open menu");
        auto before = state();
        auto frames = core.frames;
        auto profiles = settings.profiles, bindings = settings.core_bindings, keys = settings.keyboard_bindings;
        auto options = core.active_options;
        const bool muted = core.audio.muted;
        for (bool focused : {false, false, true}) {
            window_focus(focused);
            auto after = state();
            for (const char* key : {"title", "trail", "breadcrumbs", "rows", "ids", "values", "enabled", "players", "layout", "selection",
                                   "scroll", "dropdown", "dropdown_selection", "dropdown_scroll", "dropdown_bounds", "dropdown_players",
                                   "icons", "dropdown_icons", "per_game"})
                check(after[key] == before[key], std::string("focus changed paused menu ") + key);
            check(menu.menu && core.frames == frames && core.audio.muted == muted &&
                  settings.profiles == profiles && settings.core_bindings == bindings &&
                  settings.keyboard_bindings == keys && core.active_options == options,
                  "focus changed pause, frame, profile or preference state");
        }
    }
    Json state() const { return menu.diagnostics(); }
    void breadcrumbs(std::initializer_list<std::string> labels) const {
        auto current = state();
        std::vector<std::string> expected(labels);
        check(current["breadcrumbs"] == expected, "breadcrumb stack mismatch: " + current["breadcrumbs"].dump());
        std::string trail;
        if (expected.size() > 1) for (const auto& label : expected) {
            if (!trail.empty()) trail += " / ";
            trail += label;
        }
        check(current["trail"] == trail, "breadcrumb text mismatch: " + current["trail"].dump());
        if (!trail.empty()) {
            auto layout = MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
            ImDrawList mesh(ImGui::GetDrawListSharedData());
            mesh._ResetForNewFrame(); mesh.PushTextureID(ImGui::GetIO().Fonts->TexID);
            mesh.PushClipRect({layout.x(240), layout.y(77)}, {layout.x(1040), layout.y(96.6f)});
            mesh.AddText(ImGui::GetIO().Fonts->Fonts[2], 11 * layout.scale,
                         {layout.x(240), std::round(layout.y(79))},
                         IM_COL32(147, 173, 185, 255), trail.c_str());
            check(mesh.VtxBuffer.Size > 0 && has_mesh(mesh), "breadcrumb text was not drawn/clipped correctly");
        }
    }
    void mouse(float x, float y, bool down, float wheel = 0) {
        auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        frame([&] {
            io.AddMousePosEvent(layout.x(x), layout.y(y));
            io.AddMouseButtonEvent(0, down);
            if (wheel) io.AddMouseWheelEvent(0, wheel);
        });
    }
    void click(float x, float y) { mouse(x, y, true); mouse(x, y, false); }
    void hide_pointer() { frame([] { ImGui::GetIO().AddMousePosEvent(-1000, -1000); }); }
    void focus(const std::string& id) {
        auto before = state();
        check(std::find(before["ids"].begin(), before["ids"].end(), Json(id)) != before["ids"].end(),
              "missing row " + id + " in " + before.dump());
        for (size_t n = 0; n <= before["ids"].size(); ++n) {
            if (state()["selection"] == id) return;
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("unreachable row " + id);
    }
    void choose(const std::string& id) { focus(id); key(SDL_SCANCODE_RETURN); }
    void choice(const std::string& label) {
        check(!state()["dropdown"].empty(), "dropdown is not open");
        auto options = state()["dropdown"];
        auto found = std::find(options.begin(), options.end(), Json(label));
        check(found != options.end(), "missing dropdown choice " + label);
        int desired = int(found - options.begin());
        for (size_t n = 0; n <= options.size(); ++n) {
            if (state()["dropdown_selection"] == desired) { key(SDL_SCANCODE_RETURN); return; }
            key(SDL_SCANCODE_DOWN);
        }
        throw std::runtime_error("unreachable dropdown choice");
    }
    void move_pad(unsigned source, unsigned target) {
        choose("player" + std::to_string(source));
        auto labels = state()["dropdown"];
        check(labels.size() == 8 && state()["dropdown_selection"] == source &&
              labels[source] == "P" + std::to_string(source + 1) + " (current)", "Move picker inventory/current slot");
        for (unsigned p = 0; p < 8; ++p)
            check(labels[p].get<std::string>().starts_with("P" + std::to_string(p + 1)) &&
                  state()["dropdown_players"][p] == p, "Move picker lost its player label/indicator");
        dropdown_size();
        choice(labels[target].get<std::string>());
    }
    void main_menu() { menu.pause(true); frame(); }
    Json dropdown_size() {
        auto current = state();
        check(!current["dropdown"].empty(), "dropdown size without an open dropdown");
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        float longest = 0;
        for (unsigned index = 0; index < current["dropdown"].size(); ++index) {
            const auto& label = current["dropdown"][index];
            auto value = label.get<std::string>();
            float width = io.FontDefault->CalcTextSizeA(14 * layout.scale, FLT_MAX, 0, value.c_str()).x;
            if (current["dropdown_players"][index].get<int>() >= 0)
                width += (2 * 14 * .35f + 7) * layout.scale;
            else if (!current["dropdown_icons"][index].get<std::string>().empty())
                width += 30 * layout.scale;
            longest = std::max(longest, width / (layout.scale * layout.x_scale));
        }
        auto bounds = current["dropdown_bounds"];
        float x = bounds["x"], width = bounds["width"];
        check(std::abs(width - std::min(800.f, std::ceil(longest + 65))) <= 1,
              "dropdown does not fit its longest option");
        check(std::abs(x + width - 1040) < .01f && x >= 240,
              "dropdown lost its parent-row anchor or width limit");
        check(layout.x(x) >= 0 && layout.x(x + width + 5) <= io.DisplaySize.x &&
              layout.y(bounds["y"]) >= 0 &&
              layout.y(bounds["y"].get<float>() + bounds["height"].get<float>() + 7) <= io.DisplaySize.y,
              "dropdown or shadow escaped viewport");
        int scroll = current["dropdown_scroll"];
        for (int n = 0; n < std::min(5, int(current["dropdown"].size())); ++n) {
            int index = n + scroll;
            int player = current["dropdown_players"][index];
            std::string icon = current["dropdown_icons"][index];
            if (player < 0 && !icon.empty()) {
                float ry = bounds["y"].get<float>() + 6 + n * 39;
                ImDrawList expected(ImGui::GetDrawListSharedData());
                expected._ResetForNewFrame(); expected.PushClipRectFullScreen(); expected.PushTextureID(io.Fonts->TexID);
                draw_menu_icon(&expected, icon, {layout.x(x + 18), layout.y(ry + 9.5f)}, 18 * layout.scale,
                               index == current["dropdown_selection"].get<int>() ?
                               MenuPalette::accent : IM_COL32(229, 240, 244, 255));
                check(has_mesh(expected), "missing dropdown glyph: " + icon);
            }
            if (player < 0) continue;
            float ry = bounds["y"].get<float>() + 6 + n * 39;
            badge(x + 18, ry, 37, unsigned(player), 14, true, false);
            float text_x = x + 18 + (2 * 14 * .35f + 7) / layout.x_scale;
            ImDrawList label_mesh(ImGui::GetDrawListSharedData());
            label_mesh._ResetForNewFrame(); label_mesh.PushTextureID(io.Fonts->TexID);
            label_mesh.PushClipRect({layout.x(text_x), layout.y(ry)}, {layout.x(x + width - 47), layout.y(ry + 37)});
            auto label = current["dropdown"][index].get<std::string>();
            label_mesh.AddText(io.FontDefault, 14 * layout.scale,
                {layout.x(text_x), std::round(layout.y(ry + 11.5f))},
                index == current["dropdown_selection"].get<int>() ? MenuPalette::accent : IM_COL32(229, 240, 244, 255),
                label.c_str());
            check(has_mesh(label_mesh), "Move player label is not correctly positioned beside its indicator");
        }
        return bounds;
    }
    bool has_mesh(const ImDrawList& expected) const {
        for (auto* list : ImGui::GetDrawData()->CmdLists)
            for (int first = 0; first + expected.VtxBuffer.Size <= list->VtxBuffer.Size; ++first) {
                if (list->VtxBuffer[first].col != expected.VtxBuffer[0].col) continue;
                bool match = true;
                for (int n = 0; n < expected.VtxBuffer.Size && match; ++n) {
                    const auto& a = list->VtxBuffer[first + n];
                    const auto& b = expected.VtxBuffer[n];
                    match = std::abs(a.pos.x - b.pos.x) < .001f && std::abs(a.pos.y - b.pos.y) < .001f &&
                            a.col == b.col && a.uv.x == b.uv.x && a.uv.y == b.uv.y;
                }
                if (match) return true;
            }
        return false;
    }
    void semantic_icons() const {
        const auto current = state();
        auto layout = MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
        bool table = current["title"] == "Controllers";
        int pinned = !current["ids"].empty() && current["ids"][0] == "back" ? 1 : 0;
        float start = table ? 278.f : 190 + pinned * 50.f;
        float step = table ? 38.f : 50.f;
        int visible = std::max(1, int((layout.bottom - start + (table ? 3 : 6)) / step));
        for (unsigned n = 0; n < current["ids"].size(); ++n) {
            std::string icon = current["icons"][n];
            if (icon.empty()) continue;
            check(menu_has_icon(icon), "row refers to unbundled icon");
            if (int(n) < pinned) continue;
            int offset = int(n) - pinned - current["scroll"].get<int>();
            if (offset < 0 || offset >= visible) continue;
            float y = start + offset * step;
            ImDrawList expected(ImGui::GetDrawListSharedData());
            expected._ResetForNewFrame(); expected.PushClipRectFullScreen();
            expected.PushTextureID(ImGui::GetIO().Fonts->TexID);
            bool focused = current["ids"][n] == current["selection"];
            ImU32 color = focused && current["enabled"][n].get<bool>() ?
                MenuPalette::accent : IM_COL32(147, 173, 185, 255);
            draw_menu_icon(&expected, icon, {layout.x(262) + 2*layout.scale, layout.y(y + 12)},
                           20*layout.scale, color);
            check(has_mesh(expected), "missing/incorrect semantic row vector: " + icon);
        }
    }
    void dropdown_checkmark(float x, float y) const {
        auto layout = MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
        ImDrawList expected(ImGui::GetDrawListSharedData());
        expected._ResetForNewFrame(); expected.PushClipRectFullScreen();
        expected.PushTextureID(ImGui::GetIO().Fonts->TexID);
        draw_menu_icon(&expected, "check", {layout.x(x) - 8 * layout.scale, layout.y(y) - 8 * layout.scale},
                       16 * layout.scale, MenuPalette::accent);
        check(expected.VtxBuffer.Size > 0 && has_mesh(expected), "missing/misaligned vector dropdown checkmark");
    }
    void badge(float x, float y, float height, unsigned player, float size, bool present = true, bool with_label = true) {
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        constexpr ImU32 colors[]{
            IM_COL32(98, 140, 255, 255), IM_COL32(255, 119, 119, 255), IM_COL32(108, 222, 148, 255),
            IM_COL32(238, 142, 219, 255), IM_COL32(237, 179, 117, 255), IM_COL32(104, 217, 205, 255),
            IM_COL32(229, 240, 244, 255), IM_COL32(237, 237, 117, 255)};
        const float radius = size * .35f;
        ImVec2 center{layout.x(x) + (radius + 1) * layout.scale, layout.y(y + height / 2)};
        ImDrawList expected(ImGui::GetDrawListSharedData());
        expected._ResetForNewFrame(); expected.PushClipRectFullScreen(); expected.PushTextureID(io.Fonts->TexID);
        expected.AddCircleFilled(center, (radius + .6f) * layout.scale, IM_COL32(0, 0, 0, 255));
        expected.AddCircleFilled(center, (radius - .6f) * layout.scale, colors[player]);
        ImVec2 label{layout.x(x) + (2 * radius + 7) * layout.scale,
                     std::round(layout.y(y + (height - size) / 2))};
        auto value = "P" + std::to_string(player + 1);
        if (with_label)
            expected.AddText(io.Fonts->Fonts[1], size * layout.scale, label,
                             IM_COL32(229, 240, 244, 255), value.c_str());
        check(has_mesh(expected) == present, present ? "missing/mismatched player badge" : "unexpected player badge");
    }
    void battery_cell(unsigned player, SDL_PowerState state, int percent) {
        auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        float y = 278 + 38 * player;
        bool valid = percent >= 0 && percent <= 100;
        bool charging = state == SDL_POWERSTATE_CHARGING;
        bool battery = valid && (state == SDL_POWERSTATE_ON_BATTERY || state == SDL_POWERSTATE_CHARGED);
        auto prepare = [&](ImDrawList& list) {
            list._ResetForNewFrame(); list.PushClipRectFullScreen(); list.PushTextureID(io.Fonts->TexID);
        };
        // All five approved native Outline variants, no old black rim/bolt.
        std::string wanted = charging ? "battery-vertical-charging" :
            percent < 20 ? "battery-vertical-1" : percent < 40 ? "battery-vertical-2" :
            percent < 70 ? "battery-vertical-3" : "battery-vertical-4";
        for (const auto* glyph : {"battery-vertical-1", "battery-vertical-2", "battery-vertical-3",
                                  "battery-vertical-4", "battery-vertical-charging"}) {
            ImDrawList icon(ImGui::GetDrawListSharedData()); prepare(icon);
            ImU32 color = charging ? IM_COL32_WHITE : percent < 20 ? IM_COL32(255, 119, 119, 255) :
                percent < 40 ? IM_COL32(237, 237, 117, 255) : IM_COL32(98, 140, 255, 255);
            draw_menu_icon(&icon, glyph, {layout.x(815), layout.y(y + 5.5f)}, 24 * layout.scale, color);
            if ((battery || charging) && wanted == glyph) {
                check(has_mesh(icon), "missing native battery glyph/color/band: " + wanted);
                // Lower-band artwork is a prefix of higher-band artwork.
                // Count the complete cell mesh as well, to reject extra bars.
                int count = 0;
                for (auto* list : ImGui::GetDrawData()->CmdLists)
                    for (const auto& v : list->VtxBuffer)
                        if ((v.col & 0xffffff) == (color & 0xffffff) &&
                            v.pos.x >= layout.x(815) - layout.scale &&
                            v.pos.x <= layout.x(815) + 26*layout.scale &&
                            v.pos.y >= layout.y(y) && v.pos.y <= layout.y(y + 35))
                            ++count;
                check(count == icon.VtxBuffer.Size, "battery has extra/missing bars or outline");
            }
        }
        ImDrawList rim(ImGui::GetDrawListSharedData()); prepare(rim);
        ImVec2 at{layout.x(815), layout.y(y + 8.5f)};
        rim.AddRectFilled(at, {at.x + 10*layout.scale, at.y + 20*layout.scale},
                          IM_COL32(0, 0, 0, 255), layout.scale);
        check(!has_mesh(rim), "old extra black battery rim remains");
        ImDrawList dash(ImGui::GetDrawListSharedData()); prepare(dash);
        dash.AddText(io.Fonts->Fonts[0], 13 * layout.scale,
                     {layout.x(815), std::round(layout.y(y + 11))}, IM_COL32(147, 173, 185, 255), "—");
        check(has_mesh(dash) == (!battery && !charging), "unavailable battery dash");
        if (valid && (battery || charging)) {
            float x = 815 + 31 / layout.x_scale;
            centered(x, y, 930 - x, 35, IM_COL32(229, 240, 244, 255), "battery percentage");
            ImDrawList number(ImGui::GetDrawListSharedData()); prepare(number);
            auto label = std::to_string(percent) + "%";
            number.AddText(io.Fonts->Fonts[0], 13 * layout.scale,
                           {layout.x(x), std::round(layout.y(y + 11))}, IM_COL32(229, 240, 244, 255), label.c_str());
            check(has_mesh(number), "battery percentage value");
            check(layout.x(x) + io.Fonts->Fonts[0]->CalcTextSizeA(13 * layout.scale, FLT_MAX, 0, label.c_str()).x <
                  layout.x(946), "battery percentage overlaps Move");
        }
    }
    void player_table() {
        check(state()["title"] == "Controllers", "player table test outside Controllers");
        for (unsigned p = 0; p < 8; ++p) {
            check(state()["players"][p + 1] == p, "table player metadata changed");
            badge(255, 278 + 38 * p, 35, p, 14);
            bool connected = core.input.pads[p] && SDL_GamepadConnected(core.input.pads[p]);
            int percent = -1;
            auto power = connected ? SDL_GetGamepadPowerInfo(core.input.pads[p], &percent) : SDL_POWERSTATE_UNKNOWN;
            battery_cell(p, power, percent);
            check(state()["enabled"][p + 1] == connected, "Move is not available for every connected player");
            bool focused = state()["selection"] == "player" + std::to_string(p);
            if (connected) centered(965, 281 + 38 * p, 38, 29, focused ? MenuPalette::accent :
                                   IM_COL32(229, 240, 244, 255), "Move button");
            arrow(278 + 38 * p, MenuArrow::Down, focused ? MenuPalette::accent :
                  IM_COL32(147, 173, 185, 255), connected, 35);
        }
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        ImDrawList old_heading(ImGui::GetDrawListSharedData());
        old_heading._ResetForNewFrame(); old_heading.PushClipRectFullScreen(); old_heading.PushTextureID(io.Fonts->TexID);
        old_heading.AddText(io.Fonts->Fonts[1], 10 * layout.scale,
            {layout.x(770), std::round(layout.y(251))}, IM_COL32(147, 173, 185, 255), "LIGHTBAR");
        check(!has_mesh(old_heading), "redundant Lightbar column remains");
        ImDrawList heading(ImGui::GetDrawListSharedData());
        heading._ResetForNewFrame(); heading.PushClipRectFullScreen(); heading.PushTextureID(io.Fonts->TexID);
        heading.AddText(io.Fonts->Fonts[1], 10 * layout.scale,
            {layout.x(967), std::round(layout.y(251))}, IM_COL32(147, 173, 185, 255), "MOVE");
        check(has_mesh(heading), "Move column heading missing");
        auto battery_heading = ImDrawList(ImGui::GetDrawListSharedData());
        battery_heading._ResetForNewFrame(); battery_heading.PushClipRectFullScreen(); battery_heading.PushTextureID(io.Fonts->TexID);
        battery_heading.AddText(io.Fonts->Fonts[1], 10 * layout.scale,
            {layout.x(815), std::round(layout.y(251))}, IM_COL32(147, 173, 185, 255), "BATTERY");
        check(has_mesh(battery_heading), "Battery column heading missing");
    }
    void notification_badges() {
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        auto notices = state()["notification_details"];
        float y = layout.viewport_bottom - 70;
        for (auto it = notices.rbegin(); it != notices.rend() && y >= 24; ++it, y -= 53) {
            int p = (*it)["player"];
            if (p >= 0) badge(layout.left + 50, y, 44, unsigned(p), 13);
            else for (unsigned candidate = 0; candidate < 8; ++candidate)
                badge(layout.left + 50, y, 44, candidate, 13, false);
        }
    }
    void arrow(float y, MenuArrow direction, ImU32 color, bool present = true, float height = 44) {
        // Compare the actual draw mesh to the original dropdown's vector path
        // rotated in screen space. This also detects accidental font-glyph
        // arrows, different stroke widths and layout-dependent misalignment.
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        ImVec2 center{layout.x(1013), layout.y(y + height / 2)};
        std::array<ImVec2, 3> path{{
            {-5 * layout.scale * layout.x_scale, -2.5f * layout.scale},
            {0, 2.5f * layout.scale},
            {5 * layout.scale * layout.x_scale, -2.5f * layout.scale}}};
        for (auto& p : path) {
            if (direction == MenuArrow::Left) p = {-p.y, p.x};
            else if (direction == MenuArrow::Right) p = {p.y, -p.x};
            p.x += center.x; p.y += center.y;
        }
        ImDrawList expected(ImGui::GetDrawListSharedData());
        expected._ResetForNewFrame();
        expected.PushClipRectFullScreen();
        expected.PushTextureID(io.Fonts->TexID);
        expected.AddLine(path[0], path[1], color, layout.scale);
        expected.AddLine(path[1], path[2], color, layout.scale);
        bool found = false;
        for (auto* list : ImGui::GetDrawData()->CmdLists)
            for (int start = 0; start + expected.VtxBuffer.Size <= list->VtxBuffer.Size; ++start) {
                bool match = true;
                for (int n = 0; n < expected.VtxBuffer.Size && match; ++n) {
                    const auto& a = list->VtxBuffer[start + n];
                    const auto& b = expected.VtxBuffer[n];
                    match = std::abs(a.pos.x - b.pos.x) < .001f && std::abs(a.pos.y - b.pos.y) < .001f &&
                            a.col == b.col && a.uv.x == b.uv.x && a.uv.y == b.uv.y;
                }
                found |= match;
            }
        check(found == present, present ? "missing/mismatched vector arrow" : "action row has a navigation arrow");
    }
    void centered(float x, float y, float width, float height, ImU32 color, const std::string& label,
                  bool foreground = false) {
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        unsigned matched = 0;
        // Respect the human's current font-line centering, rather than reverting
        // it to the previous glyph-ink centering. Recover line positions from the
        // actual text quads and atlas glyphs; this works across fonts and DPI.
        for (auto* list : ImGui::GetDrawData()->CmdLists) {
            // Stacked notifications can overlap the menu's rows. Measure the
            // intended layer, not unrelated text drawn over it.
            if (list != (foreground ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList())) continue;
            for (int index = 0; index + 3 < list->VtxBuffer.Size; ++index) {
                const auto& a = list->VtxBuffer[index];
                const auto& b = list->VtxBuffer[index + 1];
                const auto& c = list->VtxBuffer[index + 2];
                const auto& d = list->VtxBuffer[index + 3];
                if (a.col != color || b.col != color || c.col != color || d.col != color ||
                    a.pos.x < layout.x(x) || a.pos.x > layout.x(x + width) ||
                    a.pos.y < layout.y(y - 6) || a.pos.y > layout.y(y + height + 6) ||
                    a.uv.x == c.uv.x || a.uv.y == c.uv.y ||
                    a.uv.y != b.uv.y || a.uv.x != d.uv.x || b.uv.x != c.uv.x || c.uv.y != d.uv.y) continue;
                for (auto* font : io.Fonts->Fonts)
                    for (const auto& glyph : font->Glyphs)
                        if (glyph.Visible && a.uv.x == glyph.U0 && a.uv.y == glyph.V0 &&
                            c.uv.x == glyph.U1 && c.uv.y == glyph.V1 && glyph.Y1 > glyph.Y0) {
                            float glyph_scale = (c.pos.y - a.pos.y) / (glyph.Y1 - glyph.Y0);
                            float line_y = a.pos.y - glyph.Y0 * glyph_scale;
                            float line_height = font->FontSize * glyph_scale;
                            float center = line_y + line_height / 2;
                            check(std::abs(center - layout.y(y + height / 2)) <= 1.1f,
                                  "text line is not vertically centered: " + label);
                            ++matched;
                        }
                }
        }
        check(matched > 0, "missing rendered text: " + label);
    }
    void description(const std::string& value) {
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        const ImU32 color = IM_COL32(185, 217, 221, 255);
        ImVec2 start{layout.x(240), std::round(layout.y(137 + (41 - 16) / 2.f))};
        ImVec2 clip_min{layout.x(240), layout.y(137)}, clip_max{layout.x(1040), layout.y(178)};
        check(clip_min.x >= 0 && clip_min.y >= 0 && clip_max.x <= io.DisplaySize.x &&
              clip_min.y >= layout.y(103 + 32) && clip_max.y < layout.y(190),
              "description overlaps title/rows or viewport edges");
        ImDrawList expected(ImGui::GetDrawListSharedData());
        expected._ResetForNewFrame();
        expected.PushTextureID(io.Fonts->TexID);
        expected.PushClipRect(clip_min, clip_max);
        expected.AddText(io.FontDefault, 16 * layout.scale, start, color, value.c_str());
        check(expected.VtxBuffer.Size > 0, "empty description test fixture");
        bool found = false, clipped = false;
        for (auto* list : ImGui::GetDrawData()->CmdLists) {
            for (int first = 0; first + expected.VtxBuffer.Size <= list->VtxBuffer.Size; ++first) {
                if (list->VtxBuffer[first].col != color) continue;
                bool match = true;
                for (int n = 0; n < expected.VtxBuffer.Size && match; ++n) {
                    const auto& a = list->VtxBuffer[first + n];
                    const auto& b = expected.VtxBuffer[n];
                    match = std::abs(a.pos.x - b.pos.x) < .001f && std::abs(a.pos.y - b.pos.y) < .001f &&
                            a.col == b.col && a.uv.x == b.uv.x && a.uv.y == b.uv.y;
                }
                found |= match;
            }
            for (const auto& cmd : list->CmdBuffer) {
                if (cmd.ClipRect.x != clip_min.x || cmd.ClipRect.y != clip_min.y ||
                    cmd.ClipRect.z != clip_max.x || cmd.ClipRect.w != clip_max.y) continue;
                for (unsigned n = 0; n < cmd.ElemCount; ++n)
                    clipped |= list->VtxBuffer[cmd.VtxOffset + list->IdxBuffer[cmd.IdxOffset + n]].col == color;
            }
        }
        check(found && clipped, "description text/font/size or ticker clipping changed");
        centered(240, 137, 800, 41, color, "title-aligned description");
        fill(IM_COL32(16, 47, 61, 215), "removed description backdrop", false);
    }
    void fill(ImU32 color, const std::string& label, bool present = true) {
        bool found = false;
        for (auto* list : ImGui::GetDrawData()->CmdLists)
            for (const auto& vertex : list->VtxBuffer)
                found |= vertex.col == color;
        check(found == present, (present ? "missing menu surface: " : "unexpected menu surface: ") + label);
    }
    void row_fill(float y, ImU32 color) {
        const auto& io = ImGui::GetIO();
        auto layout = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y);
        ImDrawList expected(ImGui::GetDrawListSharedData());
        expected._ResetForNewFrame(); expected.PushClipRectFullScreen();
        expected.PushTextureID(io.Fonts->TexID);
        expected.AddRectFilled({layout.x(240), layout.y(y)}, {layout.x(1040), layout.y(y + 44)},
                               color, 8 * layout.scale);
        check(has_mesh(expected), "wrong row background at " + std::to_string(y));
    }
    void shot(const fs::path& path) {
        if (const char* filter = std::getenv("LILT_TEST_SHOT_FILTER"))
            if (path.filename().string().find(filter) == std::string::npos) return;
        int w, h; SDL_GetWindowSizeInPixels(video.window, &w, &h);
        std::vector<unsigned char> pixels(size_t(w) * h * 3);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
        std::ofstream file(path, std::ios::binary);
        file << "P6\n" << w << ' ' << h << "\n255\n";
        for (int y = h - 1; y >= 0; --y)
            file.write(reinterpret_cast<char*>(pixels.data() + size_t(y) * w * 3), w * 3);
        check(bool(file), "write screenshot");
    }
};

int main(int argc, char** argv) {
    try {
        check(argc == 2 || argc == 3, "usage: menu_tests fixture.so [screenshot-directory]");
        auto name = (fs::temp_directory_path() / "lilt-menu-XXXXXX").string();
        auto directory = mkdtemp(name.data());
        check(directory != nullptr, "create isolated test directory");
        struct DirectoryGuard {
            fs::path path;
            ~DirectoryGuard() { std::error_code error; fs::remove_all(path, error); }
        } temporary{directory};
        fs::path root = temporary.path, anchor = root / "data", games = root / "games";
        fs::create_directories(games / "Folder");
        fs::create_directories(root / "cores");
        fs::create_directories(root / "another-data");
        auto fixture = root / "cores/swanstation_libretro.so";
        fs::create_symlink(fs::absolute(argv[1]), fixture);
        auto game = games / "Alpha.menu";
        std::ofstream(game) << "fixture";
        for (unsigned n = 0; n < 24; ++n) std::ofstream(games / ("Other" + std::to_string(n) + ".menu")) << "fixture";
        std::ofstream(games / "Standalone.bin") << "fixture ROM";
        for (const char* file : {"cover.png", "settings.cfg", "save.srm", "save.sav", "clock.rtc"})
            std::ofstream(games / file) << "sidecar";
        std::ofstream(games / ".hidden.menu") << "hidden";
        if (std::getenv("WAYLAND_DISPLAY")) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland,x11");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(anchor); settings.fullscreen = false; settings.cores = root / "cores";
        settings.set_game_directory(games);
        Video video(settings, true); Input input; Core core(settings, video, input);
        ImGui::CreateContext(); ImGui::GetIO().IniFilename = nullptr;
        check(ImGui_ImplSDL3_InitForOpenGL(video.window, video.frontend), "SDL UI init");
        check(ImGui_ImplOpenGL3_Init("#version 330 core"), "GL UI init");
        struct UIGuard {
            ~UIGuard() { ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext(); }
        } ui;
        Menu menu(settings, video, input, core); Harness h{settings, video, core, menu};
        h.frame([] { ImGui::GetIO().AddMousePosEvent(-1000, -1000); });
        check(ImGui::GetIO().Fonts->Fonts.Size == 4, "menu font roles changed");
        for (auto* font : ImGui::GetIO().Fonts->Fonts) {
            check(std::string(font->GetDebugName()).starts_with("Lato "), "menu did not select bundled Lato");
        }
        check(menu_has_icon("check"), "missing bundled dropdown checkmark");
        check(h.state()["title"] == "Main menu" && h.state()["rows"].size() == 4, "no-game main menu");
        h.breadcrumbs({"Main menu"});
        check(h.state()["icons"] == Json::array({"player-play", "device-gamepad-2", "settings", "power"}),
              "approved main menu mappings");
        h.semantic_icons();
        auto unloaded_ids = h.state()["ids"];
        check(std::find(unloaded_ids.begin(), unloaded_ids.end(), Json("reset")) == unloaded_ids.end(),
              "reset offered without a loaded game");
        using Role = MenuPalette::Role;
        constexpr ImU32 ink = IM_COL32(229, 240, 244, 255), muted = IM_COL32(147, 173, 185, 255),
                         highlight = MenuPalette::accent,
                         action_idle = MenuPalette::row(Role::Action, false),
                         action_focus = MenuPalette::row(Role::Action, true),
                         nav_idle = MenuPalette::row(Role::Navigation, false),
                         nav_focus = MenuPalette::row(Role::Navigation, true);
        float icon_prefix = 36 / MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y).x_scale;
        h.centered(262 + icon_prefix, 190, 725 - icon_prefix, 44, ink, "focused main row");
        h.centered(262 + icon_prefix, 240, 725 - icon_prefix, 44, ink, "unfocused main row");
        h.arrow(190, MenuArrow::Right, highlight);
        h.arrow(240, MenuArrow::Right, muted);
        h.arrow(340, MenuArrow::Right, muted, false); // Quit is an action.
        h.centered(1040, 24, 190, 41, ink, "game status");
        h.description("Start a game from your games directory.");
        h.fill(nav_focus, "focused row");
        h.fill(nav_idle, "unfocused row");
        h.row_fill(190, nav_focus); // Start navigates; it is not an immediate action.
        h.row_fill(240, nav_idle);
        h.row_fill(340, action_idle);
        h.click(600, 262); check(h.state()["title"] == "Controllers", "mouse controller navigation");
        h.breadcrumbs({"Main menu", "Controllers"});
        h.centered(262, 190, 725, 44, ink, "Back row");
        h.arrow(190, MenuArrow::Left, IM_COL32(184, 203, 212, 255));
        h.row_fill(190, MenuPalette::row(Role::Back, true)); // Back keeps its own treatment.
        h.fill(MenuPalette::row(Role::Disabled, false), "disconnected controller");
        h.player_table();
        h.centered(347, 278, 448, 35, muted, "controller name");
        h.click(600, 212); check(h.state()["title"] == "Main menu", "mouse back navigation");
        h.breadcrumbs({"Main menu"});
        h.click(600, 312); h.click(600, 262);
        check(h.state()["title"] == "Display", "mouse display navigation");
        h.breadcrumbs({"Main menu", "Global settings", "Display"});
        h.centered(600, 240, 392, 44, muted, "setting value");
        h.row_fill(240, MenuPalette::row(Role::Setting, false));
        h.click(600, 362); check(!h.state()["dropdown"].empty(), "mouse dropdown activation");
        h.arrow(190, MenuArrow::Left, muted);
        h.arrow(340, MenuArrow::Down, highlight);
        auto short_drop = h.dropdown_size();
        check(short_drop["width"].get<float>() < 150, "short dropdown retained excessive empty width");
        h.centered(short_drop["x"].get<float>() + 18, 432, short_drop["width"].get<float>() - 65,
                   37, highlight, "selected dropdown choice");
        h.dropdown_checkmark(short_drop["x"].get<float>() + short_drop["width"].get<float>() - 18, 432 + 18.5f);
        h.fill(MenuPalette::popup, "dropdown");
        h.fill(MenuPalette::popup_focus, "focused dropdown choice");
        h.fill(MenuPalette::popup_border, "dropdown border");
        h.row_fill(340, MenuPalette::row(Role::Setting, true));
        h.click(800, 432); check(h.state()["dropdown"].empty() && !settings.fps,
                                 "old dropdown area still intercepted clicks");
        h.choose("fps"); auto mouse_drop = h.dropdown_size();
        h.click(mouse_drop["x"].get<float>() + 20, mouse_drop["y"].get<float>() + 6 + 39 + 18);
        check(h.state()["dropdown"].empty() && !settings.fps, "snug dropdown mouse choice");
        h.breadcrumbs({"Main menu", "Global settings", "Display"});
        h.main_menu(); h.hide_pointer();
        h.choose("settings");
        check(h.state()["ids"] == Json::array({"back", "display", "directories", "controller-settings"}),
              "global controller settings were not grouped");
        h.choose("controller-settings");
        check(h.state()["title"] == "Controller settings" &&
              h.state()["ids"] == Json::array({"back", "rumble", "pause_on_controller_disconnect", "keyboard-mapping"}) &&
              h.state()["icons"] == Json::array({"", "rumble", "device-gamepad-2", "keyboard"}),
              "controller settings layout or distinct semantic icons");
        h.semantic_icons(); h.breadcrumbs({"Main menu", "Global settings", "Controllers"});
        h.choose("rumble");
        check(h.state()["dropdown"] == Json::array({"On", "Off"}) && h.state()["dropdown_selection"] == 0,
              "rumble default/choices");
        h.choice("Off");
        check(!settings.rumble && !Settings(anchor).rumble && !input.rumble_enabled, "unloaded rumble Off persistence");
        h.choose("rumble"); h.choice("On");
        check(settings.rumble && Settings(anchor).rumble && input.rumble_enabled, "unloaded rumble On persistence");
        h.choose("pause_on_controller_disconnect");
        check(h.state()["dropdown"] == Json::array({"On", "Off"}) && h.state()["dropdown_selection"] == 0,
              "disconnect pause default/choices");
        h.choice("Off");
        check(!settings.pause_on_controller_disconnect && !Settings(anchor).pause_on_controller_disconnect,
              "disconnect pause Off did not persist from unloaded menu");
        h.choose("pause_on_controller_disconnect"); h.choice("On");
        check(settings.pause_on_controller_disconnect && Settings(anchor).pause_on_controller_disconnect,
              "disconnect pause On did not persist from unloaded menu");
        h.main_menu(); h.hide_pointer();
        h.key(SDL_SCANCODE_UP); check(h.state()["selection"] == "quit", "menu wrap upward");
        h.row_fill(340, action_focus);
        h.key(SDL_SCANCODE_DOWN); check(h.state()["selection"] == "start", "menu wrap downward");
        h.row_fill(340, action_idle);
        h.choose("settings"); h.choose("controller-settings"); h.choose("keyboard-mapping"); h.choose("keybinding:r_right");
        h.breadcrumbs({"Main menu", "Global settings", "Controllers", "Keyboard to RetroPad"});
        h.key(SDL_SCANCODE_UP);
        check(h.state()["scroll"].get<int>() > 0 && h.state()["dropdown_scroll"].get<int>() > 0,
              "unloaded focus test needs scrolled menu and dropdown");
        h.preserve_menu_focus();
        h.key(SDL_SCANCODE_LEFT); h.choose("back");
        check(h.state()["title"] == "Controller settings" && h.state()["selection"] == "keyboard-mapping",
              "unloaded focus lost parent navigation history");
        h.breadcrumbs({"Main menu", "Global settings", "Controllers"});
        h.choose("back");
        h.breadcrumbs({"Main menu", "Global settings"});
        h.choose("back"); h.hide_pointer();
        h.breadcrumbs({"Main menu"});
        {
            // A picker adds one menu frame. Traversing directories does not
            // invent extra Back steps or alter the label of that frame.
            h.choose("settings"); h.choose("directories");
            h.breadcrumbs({"Main menu", "Global settings", "Directories"});
            for (const auto& [key, label] : std::vector<std::pair<std::string, std::string>>{
                     {"cores", "Cores"}, {"games", "Games"}, {"data", "Data"},
                     {"system", "Firmware"}, {"saves", "Saves"}}) {
                h.focus(key); auto before = h.state();
                h.choose(key);
                h.breadcrumbs({"Main menu", "Global settings", "Directories", label});
                h.choose("parent");
                h.breadcrumbs({"Main menu", "Global settings", "Directories", label});
                h.choose("back");
                h.breadcrumbs({"Main menu", "Global settings", "Directories"});
                check(h.state()["selection"] == key && h.state()["scroll"] == before["scroll"],
                      "picker Back lost directory selection/scroll");
            }
            h.choose("back"); h.breadcrumbs({"Main menu", "Global settings"});
            h.choose("back"); h.breadcrumbs({"Main menu"});
        }
        auto suggestion_directory = root / "suggested-cores";
        auto suggestion_games = root / "suggestion-games";
        fs::create_directories(suggestion_directory); fs::create_directories(suggestion_games);
        const std::vector<std::string> known_cores{
            "bsnes_hd_beta_libretro.so", "dolphin_libretro.so", "melondsds_libretro.so", "mesen_libretro.so",
            "mgba_libretro.so", "mupen64plus_next_libretro.so", "np2kai_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so",
            "stella2023_libretro.so", "swanstation_libretro.so", "aaa_manual_libretro.so", "zz_manual_libretro.so",
        };
        for (const auto& file : known_cores) fs::create_symlink(fs::absolute(argv[1]), suggestion_directory / file);
        fs::create_directory(suggestion_directory / "not-a-core.so");
        std::ofstream(suggestion_directory / "notes.txt") << "not a core";
        const std::vector<std::pair<std::string, std::vector<std::string>>> suggestion_cases{
            {"SNES.SFC", {"bsnes_hd_beta_libretro.so"}},
            {"DS.NdS", {"melondsds_libretro.so"}},
            {"NES.nes", {"mesen_libretro.so"}},
            {"N64.z64", {"mupen64plus_next_libretro.so"}},
            {"PS2.cso", {"pcsx2_libretro.so"}},
            {"Sega.gen", {"picodrive_libretro.so"}},
            {"Atari.a26", {"stella2023_libretro.so"}},
            {"PC98.hdi", {"np2kai_libretro.so"}},
            {"PS1.pbp", {"swanstation_libretro.so"}},
            {"GameCube.rvz", {"dolphin_libretro.so"}},
            {"CD.cue", {"swanstation_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"}},
            {"Compressed.chd", {"swanstation_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"}},
            {"Shared.iso", {"swanstation_libretro.so", "dolphin_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"}},
            {"Playlist.m3u", {"swanstation_libretro.so", "dolphin_libretro.so", "pcsx2_libretro.so", "picodrive_libretro.so"}},
            {"Shared.ciso", {"dolphin_libretro.so", "pcsx2_libretro.so"}},
            {"Unknown.menu", {}},
            {"GBA.GbA", {"mgba_libretro.so"}},
            {"GB.gb", {"bsnes_hd_beta_libretro.so", "mgba_libretro.so"}},
            {"GBC.GBC", {"bsnes_hd_beta_libretro.so", "mgba_libretro.so"}},
            {"SGB.sgb", {"mgba_libretro.so"}},
        };
        for (const auto& [file, unused] : suggestion_cases) std::ofstream(suggestion_games / file) << "fixture";
        auto open_suggestions = [&](const std::string& file) {
            h.main_menu(); h.hide_pointer(); h.choose("start"); h.choose((suggestion_games / file).string());
            check(h.state()["title"] == "Choose core", "suggestion core picker");
            h.breadcrumbs({"Main menu", "Start game", file});
        };
        auto verify_suggestions = [&](const std::vector<std::string>& suggested) {
            auto state = h.state();
            std::vector<std::string> expected = suggested;
            for (const auto& file : known_cores)
                if (std::find(suggested.begin(), suggested.end(), file) == suggested.end()) expected.push_back(file);
            std::sort(expected.begin() + suggested.size(), expected.end());
            check(state["ids"].size() == expected.size() + 1 && state["ids"][0] == "back", "core picker inventory/Back");
            for (unsigned n = 0; n < expected.size(); ++n) {
                check(state["ids"][n + 1] == (suggestion_directory / expected[n]).string(), "suggested core ordering/manual fallback");
                auto label = state["rows"][n + 1].get<std::string>();
                check(label.ends_with(" (Suggested)") == (n < suggested.size()), "suggestion suffix on wrong core name");
                check(state["values"][n + 1] == console_name(expected[n]) && label.find("Preferred") == std::string::npos,
                      "Preferred/suggestion marker leaked into console column");
            }
        };
        {
            Settings previous = settings;
            settings.cores = suggestion_directory; settings.game_directory = suggestion_games;
            auto preferences = settings.preferred_cores;
            for (const auto& [file, expected] : suggestion_cases) {
                open_suggestions(file); verify_suggestions(expected);
                auto first = expected.empty() ? "aaa_manual_libretro.so" : expected.front();
                check(h.state()["selection"] == (suggestion_directory / first).string(), "first installed suggestion not preselected");
            }
            check(settings.preferred_cores == preferences, "browsing suggestions wrote remembered core choices");
            for (const auto& [file, label] : std::vector<std::pair<std::string, std::string>>{
                    {"DS.NdS", "melonDS DS (Suggested)"}, {"NES.nes", "Mesen (Suggested)"},
                    {"GBA.GbA", "mGBA (Suggested)"},
                    {"N64.z64", "Mupen64Plus-Next (Suggested)"}, {"PS2.cso", "PCSX2 (Suggested)"},
                    {"Sega.gen", "PicoDrive (Suggested)"}, {"Atari.a26", "Stella 2023 (Suggested)"}}) {
                open_suggestions(file);
                check(h.state()["rows"][1] == label, "remaining core name/suggestion label");
            }
            auto shared = suggestion_games / "Shared.iso";
            auto key = Settings::game_identity(shared);
            settings.preferred_cores[key] = (suggestion_directory / "missing_libretro.so").string();
            open_suggestions("Shared.iso");
            check(h.state()["selection"] == (suggestion_directory / "swanstation_libretro.so").string(),
                  "missing remembered core did not fall back to first installed suggestion");
            auto manual = suggestion_directory / "zz_manual_libretro.so";
            settings.preferred_cores[key] = manual.string();
            open_suggestions("Shared.iso"); verify_suggestions(suggestion_cases[12].second);
            check(h.state()["selection"] == manual.string() && h.state()["scroll"].get<int>() > 0,
                  "remembered non-suggested core lost preselection/reveal");
            h.preserve_menu_focus();
            if (argc == 3) {
                fs::create_directories(argv[2]); h.frame({}, false);
                h.shot(fs::path(argv[2]) / "suggested-remembered.ppm");
            }
            h.key(SDL_SCANCODE_RETURN);
            check(core.loaded && !menu.menu && core.path == manual, "remembered manual core did not launch");
            core.run();
            Settings restored(anchor);
            check(restored.preferred_cores.at(key) == manual.string(), "successful choice did not persist");
            menu.stop_game(); h.frame();
            open_suggestions("Shared.iso");
            check(h.state()["selection"] == manual.string(), "remembered core not selected after stop/reopen");
            auto broken = suggestion_directory / "broken_libretro.so"; std::ofstream(broken) << "not a library";
            open_suggestions("Shared.iso"); preferences = settings.preferred_cores;
            h.choose(broken.string());
            check(!core.loaded && menu.menu && settings.preferred_cores == preferences, "failed manual choice changed remembered core");
            h.breadcrumbs({"Main menu", "Start game", "Shared.iso"});
            check(fs::remove(broken), "remove test's broken core fixture");
            auto subset = root / "suggested-subset"; fs::create_directories(subset);
            fs::create_symlink(fs::absolute(argv[1]), subset / "picodrive_libretro.so");
            fs::create_symlink(fs::absolute(argv[1]), subset / "aaa_manual_libretro.so");
            settings.cores = subset;
            open_suggestions("Shared.iso");
            check(h.state()["rows"].size() == 3 && h.state()["rows"][1] == "PicoDrive (Suggested)" &&
                  h.state()["selection"] == (subset / "picodrive_libretro.so").string(), "uninstalled suggestions were listed/preselected");
            open_suggestions("SNES.SFC");
            check(h.state()["selection"] == (subset / "aaa_manual_libretro.so").string() &&
                  h.state()["rows"][1] == "aaa_manual_libretro" && h.state()["rows"][2] == "PicoDrive",
                  "no installed matching core did not fall back to the unmarked alphabetical list");
            auto mixed = root / "suggested-mixed-case"; fs::create_directories(mixed);
            fs::create_symlink(fs::absolute(argv[1]), mixed / "SWANSTATION_LIBRETRO.SO");
            settings.cores = mixed; open_suggestions("Shared.iso");
            check(h.state()["rows"][1] == "SwanStation (Suggested)" &&
                  h.state()["selection"] == (mixed / "SWANSTATION_LIBRETRO.SO").string(), "case-insensitive installed core matching");
            auto empty = root / "empty-cores"; fs::create_directories(empty);
            settings.cores = empty; open_suggestions("Shared.iso");
            check(h.state()["ids"] == Json::array({"back"}) && h.state()["selection"] == "back", "empty core folder lost Back");
            check(settings.preferred_cores == preferences, "fallback/missing core menu rewrote preferences");
            // A failed page transition must roll back the breadcrumb frame too.
            settings.cores = root / "missing-core-directory";
            h.main_menu(); h.choose("start");
            auto browser_trail = h.state()["trail"];
            h.choose(shared.string());
            h.breadcrumbs({"Main menu", "Start game"});
            check(h.state()["trail"] == browser_trail && h.state()["selection"] == shared.string(),
                  "failed core picker lost the browser frame/selection");
            h.choose("back"); h.breadcrumbs({"Main menu"});
            settings = previous; settings.write(); h.main_menu(); h.hide_pointer();
        }
        SDL_VirtualJoystickDesc pad{}; SDL_INIT_INTERFACE(&pad);
        pad.type = SDL_JOYSTICK_TYPE_GAMEPAD; pad.name = "Lilt menu test controller";
        pad.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; pad.naxes = SDL_GAMEPAD_AXIS_COUNT;
        pad.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
        pad.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        pad.Rumble = record_rumble;
        auto id = SDL_AttachVirtualJoystick(&pad); check(id != 0, "attach pad");
        h.frame();
        check(h.state()["notifications"].get<int>() >= 1, "connection notification");
        auto lifetime = h.state()["notification_remaining"].back().get<double>();
        check(lifetime > 3 && lifetime <= 4, "connection duration");
        check(h.state()["notification_details"].back()["player"] == 0 &&
              h.state()["notification_details"].back()["text"] == "Lilt menu test controller connected.",
              "connection notification lost its typed player identity");
        auto original_connection_notice = h.state()["notification_details"].back();
        h.notification_badges();
        h.main_menu(); h.choose("controllers");
        for (auto state : {SDL_POWERSTATE_ON_BATTERY, SDL_POWERSTATE_CHARGING, SDL_POWERSTATE_CHARGED,
                           SDL_POWERSTATE_NO_BATTERY, SDL_POWERSTATE_UNKNOWN, SDL_POWERSTATE_ERROR})
            for (int percent : {-1, 0, 19, 20, 39, 40, 69, 70, 100, 101}) {
                power_reports[id] = {state, percent};
                h.frame(); h.player_table();
            }
        h.choose("player0"); h.key(SDL_SCANCODE_UP);
        auto open_move = h.state();
        h.battery(id, SDL_POWERSTATE_CHARGING, 55);
        for (const char* key : {"title", "trail", "breadcrumbs", "selection", "scroll", "dropdown", "dropdown_selection", "dropdown_scroll"})
            check(h.state()[key] == open_move[key], std::string("battery display update changed ") + key);
        h.key(SDL_SCANCODE_LEFT);
        power_reports[id] = {SDL_POWERSTATE_ON_BATTERY, 39};
        h.move_pad(0, 7); h.player_table();
        check(input.pads[7] && !input.pads[0], "battery test move");
        h.move_pad(7, 0); h.player_table();
        power_reports.clear();
        auto battery_gallery = [&] {
            std::vector<SDL_JoystickID> extra;
            for (unsigned n = 1; n < 8; ++n) {
                auto desc = pad; desc.name = "Battery display test controller";
                auto added = SDL_AttachVirtualJoystick(&desc); check(added != 0, "attach battery gallery controller");
                extra.push_back(added);
            }
            h.frame();
            const std::pair<SDL_PowerState, int> reports[]{
                {SDL_POWERSTATE_ON_BATTERY, 19}, {SDL_POWERSTATE_ON_BATTERY, 20},
                {SDL_POWERSTATE_ON_BATTERY, 39}, {SDL_POWERSTATE_ON_BATTERY, 40},
                {SDL_POWERSTATE_CHARGED, 100}, {SDL_POWERSTATE_CHARGING, 55},
                {SDL_POWERSTATE_CHARGING, -1}, {SDL_POWERSTATE_NO_BATTERY, -1},
            };
            for (unsigned p = 0; p < 8; ++p) power_reports[SDL_GetGamepadID(input.pads[p])] = reports[p];
            h.frame({}, false); h.player_table();
            return extra;
        };
        auto clear_gallery = [&](const std::vector<SDL_JoystickID>& extra) {
            for (auto added : extra) check(SDL_DetachVirtualJoystick(added), "detach battery gallery controller");
            power_reports.clear(); h.frame();
        };
        {
            auto extra = battery_gallery();
            if (argc == 3) {
                fs::create_directories(argv[2]);
                h.shot(fs::path(argv[2]) / "controller-battery.ppm");
            }
            clear_gallery(extra);
        }
        h.main_menu(); h.choose("controllers"); h.choose("player0");
        auto assignments = input.pads;
        check(h.state()["dropdown"].size() == 8 && h.state()["dropdown_selection"] == 0,
              "P1 Move button or all eight destinations missing");
        h.choice("P1 (current)");
        check(input.pads == assignments && h.state()["selection"] == "player0", "current slot changed assignment");
        h.choose("player0"); h.key(SDL_SCANCODE_DOWN); h.key(SDL_SCANCODE_LEFT);
        check(input.pads == assignments && h.state()["dropdown"].empty(), "Left did not cancel Move");
        h.choose("player0"); h.key(SDL_SCANCODE_ESCAPE);
        check(input.pads == assignments && h.state()["title"] == "Controllers" && h.state()["dropdown"].empty(),
              "Escape did not cancel Move");
        h.choose("player0"); h.click(150, 212); h.hide_pointer();
        check(input.pads == assignments && h.state()["dropdown"].empty(), "outside click did not cancel Move");
        h.focus("player0"); h.button(id, SDL_GAMEPAD_BUTTON_SOUTH); h.key(SDL_SCANCODE_UP);
        check(h.state()["dropdown_selection"] == 7 && h.state()["dropdown_scroll"].get<int>() > 0, "Move wrap/scroll to P8");
        h.dropdown_size(); h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
        check(input.pads[7] && SDL_GetGamepadID(input.pads[7]) == id && !input.pads[0] &&
              h.state()["selection"] == "player7", "controller Move to P8/follow selection");
        h.choose("player7"); h.choice("P7 (empty)");
        check(input.pads[6] && SDL_GetGamepadID(input.pads[6]) == id && !input.pads[7],
              "keyboard Move to empty slot");
        h.player_table(); h.notification_badges();
        auto current_notices = h.state()["notification_details"];
        check(std::find(current_notices.begin(), current_notices.end(), original_connection_notice) != current_notices.end(),
              "historical connection notice changed after reassignment");
        h.click(970, 278 + 6 * 38 + 17);
        auto move_popup = h.dropdown_size();
        int popup_scroll = h.state()["dropdown_scroll"];
        h.click(move_popup["x"].get<float>() + 20, move_popup["y"].get<float>() + 6 + (5 - popup_scroll) * 39 + 18);
        check(input.pads[5] && SDL_GetGamepadID(input.pads[5]) == id && !input.pads[6],
              "mouse Move to empty slot");
        h.hide_pointer(); h.move_pad(5, 0);
        {
            auto second_pad = pad; second_pad.name = "Move swap test controller";
            auto second = SDL_AttachVirtualJoystick(&second_pad); check(second != 0, "attach Move swap controller");
            h.frame();
            power_reports[id] = {SDL_POWERSTATE_ON_BATTERY, 39};
            power_reports[second] = {SDL_POWERSTATE_CHARGING, 76};
            if (argc == 3) {
                fs::create_directories(argv[2]); h.choose("player0"); h.dropdown_size();
                h.frame({}, false);
                h.shot(fs::path(argv[2]) / "move-picker.ppm");
                h.key(SDL_SCANCODE_UP); h.preserve_menu_focus();
                h.frame({}, false);
                h.shot(fs::path(argv[2]) / "move-picker-scrolled.ppm"); h.key(SDL_SCANCODE_LEFT);
            }
            auto locate = [&](SDL_JoystickID wanted) {
                for (unsigned p = 0; p < input.pads.size(); ++p)
                    if (input.pads[p] && SDL_GetGamepadID(input.pads[p]) == wanted) return p;
                throw std::runtime_error("Move test lost a controller");
            };
            auto profiles = settings.profiles; auto preferences = settings.options;
            auto bindings = settings.core_bindings; auto keys = settings.keyboard_bindings;
            for (unsigned target = 0; target < 8; ++target) {
                unsigned source = locate(id);
                auto expected = input.pads; auto identities = input.identities;
                std::swap(expected[source], expected[target]); std::swap(identities[source], identities[target]);
                h.main_menu(); h.choose("controllers"); h.move_pad(source, target);
                check(input.pads == expected && input.identities == identities &&
                      h.state()["selection"] == "player" + std::to_string(target), "Move destination/swap/focus");
                h.player_table();
            }
            h.move_pad(locate(id), locate(second));
            check(locate(id) == 0 && locate(second) == 7, "occupied destination did not swap both controllers");
            h.move_pad(7, 0);
            check(locate(second) == 0 && locate(id) == 7, "second controller Move did not swap");
            input.swap_players(locate(id), 0); input.swap_players(locate(second), 1);
            h.main_menu(); h.choose("controllers"); h.choose("player0");
            auto notices = h.state()["notifications"].get<unsigned>();
            input.removed(id); input.swap_players(1, 0);
            h.choice("P8 (empty)");
            check(input.pads[0] && SDL_GetGamepadID(input.pads[0]) == second && !input.pads[7] &&
                  h.state()["notifications"] == notices + 1, "stale Move reassigned the replacement controller");
            input.added(id); h.main_menu(); h.choose("controllers"); h.move_pad(locate(id), 0);
            h.choose("player0");
            auto third_pad = pad; third_pad.name = "Move hotplug test controller";
            auto third = SDL_AttachVirtualJoystick(&third_pad); check(third != 0, "attach Move hotplug controller");
            h.frame();
            check(h.state()["dropdown"].empty() && locate(id) == 0 && locate(second) == 1, "hotplug did not safely cancel Move");
            h.choose("player" + std::to_string(locate(third)));
            check(SDL_DetachVirtualJoystick(third), "detach Move source"); h.frame();
            check(h.state()["dropdown"].empty() && h.state()["title"] == "Controllers" &&
                  locate(id) == 0 && locate(second) == 1, "source unplug did not cancel Move");
            check(h.state()["notification_details"].back() == Json{{"text", "Move hotplug test controller disconnected."},
                  {"error", true}, {"player", 2}}, "unloaded disconnect popup identity");
            h.notification_badges();
            h.choose("player0");
            check(SDL_DetachVirtualJoystick(second), "detach Move target"); h.frame();
            check(h.state()["dropdown"].empty() && locate(id) == 0, "target unplug did not cancel Move");
            check(settings.profiles == profiles && settings.options == preferences &&
                  settings.core_bindings == bindings && settings.keyboard_bindings == keys,
                  "Move changed saved preferences or bindings");
            power_reports.clear();
        }
        h.main_menu(); h.hide_pointer();
        {
            auto count = [&] { return h.state()["notifications"].get<unsigned>(); };
            auto notices = count();
            power_reports[id] = {SDL_POWERSTATE_ON_BATTERY, 20};
            {
                Menu startup(settings, video, input, core);
                auto state = startup.diagnostics();
                check(state["notifications"] == 1 && state["notification_details"][0]["player"] == 0 &&
                      state["notification_details"][0]["text"] == "Low battery (20%): Lilt menu test controller.",
                      "already-connected low battery was not checked at startup");
            }
            for (auto state : {SDL_POWERSTATE_UNKNOWN, SDL_POWERSTATE_CHARGING, SDL_POWERSTATE_NO_BATTERY}) {
                power_reports[id] = {state, 5};
                Menu startup(settings, video, input, core);
                check(startup.diagnostics()["notifications"] == 0, "startup warned for unknown/charging/wired power");
            }
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 20);
            check(count() == notices + 1 && h.state()["notification_details"].back()["error"] == true &&
                  h.state()["notification_details"].back()["player"] == 0 &&
                  h.state()["notification_remaining"].back().get<double>() > 7, "low battery badge/lifetime/severity");
            h.notification_badges();
            for (int percent : {20, 19, 0, 21, 24, 20})
                h.battery(id, SDL_POWERSTATE_ON_BATTERY, percent);
            for (auto state : {SDL_POWERSTATE_UNKNOWN, SDL_POWERSTATE_ERROR})
                h.battery(id, state, 0);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, -1);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 101);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 15);
            h.battery(0x7fffffffu, SDL_POWERSTATE_ON_BATTERY, 0);
            check(count() == notices + 1, "duplicate/noisy/unsupported battery notifications");

            input.swap_players(0, 7);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 10);
            check(count() == notices + 1, "player reassignment rearmed low battery");
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 25);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 20);
            check(count() == notices + 2 && h.state()["notification_details"].back()["player"] == 7 &&
                  h.state()["notification_details"][notices]["player"] == 0,
                  "battery recovery/current badge or historical badge changed");
            input.swap_players(7, 0);
            h.battery(id, SDL_POWERSTATE_CHARGING, 5);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 15);
            check(count() == notices + 3, "charging did not rearm low battery");

            auto second_pad = pad; second_pad.name = "Second battery test controller";
            auto second = SDL_AttachVirtualJoystick(&second_pad);
            check(second != 0, "attach second battery controller");
            power_reports[second] = {SDL_POWERSTATE_ON_BATTERY, 10};
            h.frame();
            check(count() == notices + 5 && h.state()["notification_details"].back()["player"] == 1 &&
                  h.state()["notification_details"].back()["text"] == "Low battery (10%): Second battery test controller.",
                  "hotplug low battery query/second controller alert");
            h.battery(second, SDL_POWERSTATE_ON_BATTERY, 0);
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 0);
            check(count() == notices + 5, "controller latches interfered");
            SDL_Event removed{}; removed.type = SDL_EVENT_GAMEPAD_REMOVED; removed.gdevice.which = second;
            check(SDL_PushEvent(&removed), "push controller removal"); h.frame();
            h.battery(second, SDL_POWERSTATE_ON_BATTERY, 0);
            check(count() == notices + 6, "removed controller battery event was shown");
            SDL_Event readded{}; readded.type = SDL_EVENT_GAMEPAD_ADDED; readded.gdevice.which = second;
            check(SDL_PushEvent(&readded), "push controller reconnect"); h.frame();
            check(count() == notices + 8 && h.state()["notification_details"].back()["player"] == 1,
                  "controller removal did not clear its battery latch");
            check(SDL_DetachVirtualJoystick(second), "detach second battery controller"); h.frame();
            h.battery(second, SDL_POWERSTATE_ON_BATTERY, 0);
            check(count() == notices + 9, "late disconnected battery event was shown");
            power_reports.erase(second);

            // A duplicate add also checks cached battery status, without
            // repeating the connection notice or a latched low-battery warning.
            SDL_Event added{}; added.type = SDL_EVENT_GAMEPAD_ADDED; added.gdevice.which = id;
            check(SDL_PushEvent(&added), "push duplicate controller add"); h.frame();
            check(count() == notices + 9, "duplicate add repeated battery warning");
            h.battery(id, SDL_POWERSTATE_CHARGED, 100);
            h.battery(id, SDL_POWERSTATE_NO_BATTERY, -1);
            check(count() == notices + 9, "charged/wired controller warned");
            power_reports.clear();
            h.main_menu(); h.hide_pointer();
        }
        h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
        check(h.state()["title"] == "Start game - games", "one-button browser entry");
        h.breadcrumbs({"Main menu", "Start game"});
        h.choose((games / "Folder").string());
        h.breadcrumbs({"Main menu", "Start game"});
        check(h.state()["title"] == "Start game - Folder", "browser folder title");
        h.choose("parent");
        h.breadcrumbs({"Main menu", "Start game"});
        check(h.state()["rows"][0] == "Back", "browser back row");
        auto browser_state = h.state();
        check(std::find(browser_state["ids"].begin(), browser_state["ids"].end(), Json((games / "Standalone.bin").string())) !=
              browser_state["ids"].end(), "standalone BIN ROM hidden");
        for (const char* file : {"cover.png", "settings.cfg", "save.srm", "save.sav", "clock.rtc", ".hidden.menu"})
            check(std::find(browser_state["ids"].begin(), browser_state["ids"].end(), Json((games / file).string())) ==
                  browser_state["ids"].end(), "sidecar/hidden file visible");
        h.mouse(1055, 580, false);
        h.mouse(1055, 580, false, -2);
        check(h.state()["scroll"].get<int>() > 0, "mouse wheel did not scroll");
        int wheel_scroll = h.state()["scroll"];
        h.frame(); check(h.state()["scroll"] == wheel_scroll, "wheel scrolling snapped back");
        h.click(1055, 590); check(h.state()["scroll"].get<int>() > 0, "scrollbar drag");
        h.hide_pointer();
        h.choose((games / "Other9.menu").string());
        check(h.state()["title"] == "Choose core", "core selection screen");
        h.breadcrumbs({"Main menu", "Start game", "Other9.menu"});
        h.choose("back"); check(h.state()["scroll"].get<int>() > 0, "browser scrolling/history");
        h.breadcrumbs({"Main menu", "Start game"});
        h.choose(game.string()); check(h.state()["selection"] == fixture.string(), "preferred core preselection");
        h.breadcrumbs({"Main menu", "Start game", "Alpha.menu"});
        h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
        check(core.loaded && !menu.menu, "one-button core launch");
        core.run(); h.main_menu();
        h.breadcrumbs({"Main menu"});
        check(h.state()["rows"].size() == 8 && h.state()["ids"][1] == "reset", "loaded main menu/reset row");
        check(h.state()["ids"] == Json::array({"resume", "reset", "stop", "console", "pergame", "controllers", "settings", "quit"}),
              "main menu did not replace both settings entries with one");
        h.arrow(190, MenuArrow::Right, highlight, false); // Resume.
        h.arrow(240, MenuArrow::Right, muted, false); // Reset.
        h.arrow(290, MenuArrow::Right, muted, false); // Stop.
        h.arrow(340, MenuArrow::Right, muted); // Combined console settings.
        h.row_fill(190, action_focus);
        for (float y : {240.f, 290.f, 540.f}) h.row_fill(y, action_idle);
        h.row_fill(340, nav_idle);
        h.focus("reset"); h.row_fill(240, action_focus); h.row_fill(190, action_idle);
        h.focus("stop"); h.row_fill(290, action_focus);
        h.focus("console"); h.row_fill(340, nav_focus);
        for (float y : {190.f, 240.f, 290.f, 540.f}) h.row_fill(y, action_idle);
        h.focus("resume");
        check(settings.preferred_cores.at(Settings::game_identity(game)) == fixture.string(), "remembered core");
        {
            retro_rumble_interface rumble{};
            check(core.environment(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble) && rumble.set_rumble_state,
                  "core rumble interface");
            h.choose("settings"); h.choose("controller-settings"); h.choose("rumble");
            check(rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 12000) &&
                  rumble.set_rumble_state(0, RETRO_RUMBLE_WEAK, 6000), "core rumble output");
            h.choice("Off");
            check(!input.rumble_enabled && rumble_output == std::array<Uint16, 2>{} &&
                  input.rumble_strength[0] == std::array<uint16_t, 2>{} && !Settings(anchor).rumble,
                  "loaded rumble Off did not stop/persist immediately");
            auto calls = rumble_calls;
            check(rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 65535) && rumble_calls == calls,
                  "core callback bypassed disabled rumble");
            h.choose("rumble"); h.choice("On");
            check(input.rumble_enabled && rumble_calls == calls, "rumble On replayed old motor strengths");
            auto config = settings.config;
            auto blocked = settings.root / "blocked-rumble-write"; fs::create_directories(blocked);
            settings.config = blocked;
            auto notices = h.state()["notifications"].get<unsigned>();
            h.choose("rumble");
            check(rumble.set_rumble_state(0, RETRO_RUMBLE_WEAK, 3000), "rumble before failed setting write");
            h.choice("Off");
            settings.config = config;
            check(settings.rumble && input.rumble_enabled && rumble_output == std::array<Uint16, 2>{} &&
                  input.rumble_strength[0] == std::array<uint16_t, 2>{} &&
                  h.state()["notifications"] == notices + 1, "rumble rollback changed policy or replayed vibration");
            check(rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 4000), "rumble after rollback");
            h.main_menu();
            check(rumble_output == std::array<Uint16, 2>{}, "pausing left rumble active");
        }
        {
            auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
            h.choose("controllers"); h.move_pad(0, 1);
            input.resume_block = false;
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "press moved controller");
            SDL_UpdateGamepads(); core.run();
            auto memory = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            check(memory[1] == 0 && input.state(1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B),
                  "Move did not change actual core input routing");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "release moved controller");
            SDL_UpdateGamepads(); SDL_FlushEvents(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP);
            h.move_pad(1, 0);
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "press returned controller");
            SDL_UpdateGamepads(); core.run();
            check(memory[1] == 1, "return Move did not restore actual P1 core input");
            check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "release returned controller");
            SDL_UpdateGamepads(); SDL_FlushEvents(SDL_EVENT_GAMEPAD_BUTTON_DOWN, SDL_EVENT_GAMEPAD_BUTTON_UP);
            input.release_keys(); h.main_menu(); h.hide_pointer();
        }
        {
            h.choose("pergame"); h.choose("console"); h.choose("input-mapping"); h.choose("binding:r_right");
            auto before = h.state(); auto profiles = settings.profiles;
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 20);
            auto after = h.state();
            for (const char* key : {"title", "trail", "breadcrumbs", "selection", "scroll", "dropdown", "dropdown_selection", "dropdown_scroll"})
                check(before[key] == after[key], std::string("battery alert changed menu ") + key);
            check(settings.profiles == profiles && after["notifications"] == before["notifications"].get<unsigned>() + 1,
                  "battery alert changed preferences or did not show");
            h.notification_badges();
            if (argc == 3) {
                fs::create_directories(argv[2]); h.shot(fs::path(argv[2]) / "battery-menu.ppm");
            }
            h.key(SDL_SCANCODE_LEFT); h.main_menu(); h.choose("resume");
            h.battery(id, SDL_POWERSTATE_CHARGING, 10);
            input.keys[RETROK_z] = true;
            auto frames = core.frames; auto notices = h.state()["notifications"].get<unsigned>();
            h.battery(id, SDL_POWERSTATE_ON_BATTERY, 15);
            check(!menu.menu && !core.audio.muted && !SDL_CursorVisible() && core.frames == frames &&
                  input.keys[RETROK_z] && h.state()["notifications"] == notices + 1,
                  "gameplay battery warning paused, muted, released input or changed cursor");
            h.notification_badges();
            if (argc == 3) h.shot(fs::path(argv[2]) / "battery-gameplay.ppm");
            input.release_keys(); power_reports.clear();
            h.main_menu(); h.hide_pointer();
        }
        {
            auto profiles = settings.profiles;
            auto options = settings.options;
            auto bindings = settings.core_bindings, keys = settings.keyboard_bindings;
            auto primary = input.pads[0];
            auto memory = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            auto saved_byte = memory[20];
            h.choose("pergame"); h.choose("general");
            auto per_game_ids = h.state()["ids"];
            check(std::find(per_game_ids.begin(), per_game_ids.end(), Json("pause_on_controller_disconnect")) == per_game_ids.end(),
                   "disconnect preference exposed as a per-game setting");
            for (const char* key : {"controller-settings", "rumble", "keyboard-mapping"})
                check(std::find(per_game_ids.begin(), per_game_ids.end(), Json(key)) == per_game_ids.end(),
                      "global controller setting exposed per game");
            h.main_menu();
            auto desc = pad; desc.name = "Disconnect test controller";
            auto attach = [&] {
                auto second = SDL_AttachVirtualJoystick(&desc);
                check(second != 0, "attach disconnect controller");
                h.frame();
                check(input.pads[1] && SDL_GetGamepadID(input.pads[1]) == second, "disconnect test P2 assignment");
                return second;
            };
            auto removal = [&](SDL_JoystickID which) {
                SDL_Event event{}; event.type = SDL_EVENT_GAMEPAD_REMOVED; event.gdevice.which = which;
                check(SDL_PushEvent(&event), "push duplicate/unknown removal"); h.frame();
            };
            // P8 after Move: attribution uses the current slot, not connection order.
            auto second = attach();
            h.choose("controllers"); h.move_pad(1, 7);
            h.main_menu(); h.choose("resume");
            input.buttons[0] = 1; input.axes[0][0] = 24000;
            input.keys[RETROK_z] = input.previous_keys[RETROK_z] = true;
            core.last_frame_ns = 123;
            auto frames = core.frames;
            auto notices = h.state()["notifications"].get<unsigned>();
            check(SDL_DetachVirtualJoystick(second), "detach P8 during gameplay"); h.frame();
            check(menu.menu && core.audio.muted && core.audio.queued_ms() == 0 && SDL_CursorVisible() &&
                  core.frames == frames && core.last_frame_ns == 0 && !input.buttons[0] && !input.axes[0][0] &&
                  !input.keys[RETROK_z] && !input.previous_keys[RETROK_z], "disconnect did not safely pause gameplay");
            check(h.state()["notifications"] == notices + 1 &&
                  h.state()["notification_details"].back() == Json{{"text", "Disconnect test controller disconnected. Game paused."},
                  {"error", true}, {"player", 7}} && h.state()["notification_remaining"].back().get<double>() > 7,
                  "disconnect pause popup player/text/severity/lifetime");
            h.notification_badges();
            if (argc == 3) h.shot(fs::path(argv[2]) / "disconnect-paused.ppm");
            auto disconnect_notice = h.state()["notification_details"].back();
            second = attach();
            check(menu.menu && core.audio.muted && core.frames == frames, "reconnect automatically resumed gameplay");
            check(h.state()["notification_details"][notices] == disconnect_notice, "reconnect changed historical player badge");

            // Already paused: preserve a nested page, choice and navigation history.
            for (bool enabled : {true, false}) {
                settings.pause_on_controller_disconnect = enabled;
                h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("input-mapping");
                h.choose("binding:r_right"); h.key(SDL_SCANCODE_UP);
                auto before = h.state();
                check(SDL_DetachVirtualJoystick(second), "detach while already paused"); h.frame();
                for (const char* key : {"title", "trail", "breadcrumbs", "selection", "scroll", "dropdown", "dropdown_selection",
                                       "dropdown_scroll", "dropdown_bounds", "per_game"})
                    check(h.state()[key] == before[key], std::string("paused unplug changed ") + key);
                check(menu.menu && core.audio.muted && core.frames == frames &&
                      h.state()["notification_details"].back()["text"] == "Disconnect test controller disconnected.",
                      "paused unplug resumed or claimed a new pause");
                h.key(SDL_SCANCODE_LEFT); h.choose("back"); h.choose("back");
                check(h.state()["title"] == "Per-game settings" && h.state()["selection"] == "console",
                      "paused unplug lost parent navigation history");
                second = attach();
            }
            // Off remains global, persisted via the loaded settings menu.
            h.main_menu(); h.choose("settings"); h.choose("controller-settings"); h.choose("pause_on_controller_disconnect"); h.choice("Off");
            check(!Settings(anchor).pause_on_controller_disconnect, "loaded disconnect Off persistence");
            h.main_menu(); h.choose("resume");
            input.buttons[0] = 1; input.keys[RETROK_z] = true;
            input.buttons[1] = 1; input.axes[1][0] = 24000;
            core.last_frame_ns = 123;
            notices = h.state()["notifications"].get<unsigned>();
            check(SDL_DetachVirtualJoystick(second), "detach with pause disabled"); h.frame();
            check(!menu.menu && !core.audio.muted && !SDL_CursorVisible() && core.last_frame_ns == 123 &&
                  input.buttons[0] == 1 && input.keys[RETROK_z] && !input.buttons[1] && !input.axes[1][0] &&
                  h.state()["notifications"] == notices + 1, "Off paused play or failed to clear disconnected input");
            check(h.state()["notification_details"].back() == Json{{"text", "Disconnect test controller disconnected."},
                  {"error", true}, {"player", 1}}, "Off did not show disconnect popup");
            h.notification_badges();
            if (argc == 3) h.shot(fs::path(argv[2]) / "disconnect-playing.ppm");
            second = attach();
            check(!menu.menu && !core.audio.muted, "Off reconnect interrupted gameplay");
            // With the default restored, duplicate and unassigned-device events do nothing.
            settings.pause_on_controller_disconnect = true;
            check(SDL_DetachVirtualJoystick(second), "detach for duplicate test"); h.frame();
            h.choose("resume"); notices = h.state()["notifications"].get<unsigned>();
            removal(second); removal(0x7fffffffu);
            check(!menu.menu && !core.audio.muted && h.state()["notifications"] == notices,
                  "duplicate/unassigned removal paused or repeated popup");
            // Window-focus safety is independent of this preference.
            settings.pause_on_controller_disconnect = false;
            h.window_focus(false);
            check(menu.menu && core.audio.muted, "disconnect Off disabled focus-loss safety");
            h.window_focus(true);
            h.main_menu(); h.choose("settings"); h.choose("controller-settings"); h.choose("pause_on_controller_disconnect"); h.choice("On");
            check(Settings(anchor).pause_on_controller_disconnect && input.pads[0] == primary && !input.pads[1] &&
                  memory[20] == saved_byte && settings.profiles == profiles && settings.options == options &&
                  settings.core_bindings == bindings && settings.keyboard_bindings == keys,
                  "disconnect handling changed saves, assignments or unrelated preferences");
            h.semantic_icons();
            if (argc == 3) h.shot(fs::path(argv[2]) / "disconnect-setting.ppm");
            // The same behavior applies to P1, not just secondary players.
            second = attach();
            input.swap_players(1, 0);
            h.main_menu(); h.choose("resume");
            check(SDL_DetachVirtualJoystick(second), "detach P1 during gameplay"); h.frame();
            check(menu.menu && core.audio.muted && !input.pads[0] && input.pads[1] == primary &&
                  h.state()["notification_details"].back()["player"] == 0 &&
                  h.state()["notification_details"].back()["text"] == "Disconnect test controller disconnected. Game paused.",
                  "P1 disconnect did not pause or changed the remaining player's assignment");
            input.swap_players(1, 0);
            h.main_menu(); h.hide_pointer();
        }
        {
            h.choose("pergame"); h.choose("console"); h.choose("input-mapping"); h.choose("binding:r_right");
            h.key(SDL_SCANCODE_UP);
            check(h.state()["per_game"] == true && h.state()["scroll"].get<int>() > 0 &&
                  h.state()["dropdown_scroll"].get<int>() > 0, "loaded focus test needs scrolled game dropdown");
            if (argc == 3) {
                fs::create_directories(argv[2]); h.shot(fs::path(argv[2]) / "focus-before.ppm");
            }
            h.preserve_menu_focus();
            if (argc == 3) h.shot(fs::path(argv[2]) / "focus-after.ppm");
            h.key(SDL_SCANCODE_LEFT); h.choose("back");
            check(h.state()["title"] == "PlayStation settings" && h.state()["selection"] == "input-mapping",
                  "focus lost core-page navigation history");
            h.choose("back");
            check(h.state()["title"] == "Per-game settings" && h.state()["selection"] == "console",
                  "focus lost game-page navigation history");
            h.choose("back");
            check(h.state()["title"] == "Main menu" && h.state()["selection"] == "pergame",
                  "focus lost root navigation history");
            h.choose("resume");
            check(!menu.menu && !core.audio.muted && !SDL_CursorVisible(), "focus test did not enter gameplay");
            auto frames = core.frames;
            input.buttons[0] = 1; input.axes[0][0] = 24000;
            input.keys[RETROK_z] = input.previous_keys[RETROK_z] = true;
            input.pointer = {123, -456, true, false}; input.mouse_buttons = SDL_BUTTON_LMASK;
            core.last_frame_ns = 123;
            h.window_focus(false);
            check(menu.menu && h.state()["title"] == "Main menu" && core.audio.muted &&
                  core.audio.queued_ms() == 0 && SDL_CursorVisible() && core.last_frame_ns == 0 &&
                  core.frames == frames && input.buttons[0] == 0 && input.axes[0][0] == 0 &&
                  !input.keys[RETROK_z] && !input.previous_keys[RETROK_z] &&
                  !input.pointer.pressed && !input.mouse_buttons, "gameplay focus loss did not safely auto-pause");
            h.window_focus(true);
            check(menu.menu && core.audio.muted, "regaining focus automatically resumed gameplay");
            h.choose("settings"); h.choose("display"); h.focus("fps"); h.preserve_menu_focus();
            h.choose("back"); h.choose("back"); h.choose("resume");
            check(!menu.menu && input.resume_block && !core.audio.muted && !SDL_CursorVisible(),
                  "explicit resume after focus loss lost release guard/audio/cursor behavior");
            core.run(); h.main_menu(); h.hide_pointer();
        }
        {
            auto frames = core.frames;
            auto* stream = core.audio.stream;
            auto notices = h.state()["notifications"].get<unsigned>();
            fail_audio_resume = true;
            h.choose("resume");
            fail_audio_resume = false;
            check(menu.menu && core.loaded && core.audio.muted && core.audio.stream == stream &&
                  SDL_AudioStreamDevicePaused(stream) && SDL_CursorVisible() && core.frames == frames &&
                  h.state()["notifications"] == notices + 1 &&
                  h.state()["notification_details"].back()["text"] == "Audio could not be resumed.",
                  "audio resume failure left the menu, unmuted playback or lost its error notification");
            h.choose("resume");
            check(!menu.menu && !core.audio.muted && !SDL_CursorVisible(),
                  "menu resume did not recover after audio failure");
            core.run(); h.main_menu(); h.hide_pointer();
        }
        {
            auto reset_ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            reset_ram[20] = 173;
            auto handle = core.handle;
            auto profile = settings.profiles;
            auto options = core.active_options;
            auto frames = core.frames;
            h.choose("reset");
            check(core.loaded && !menu.menu && core.handle == handle && reset_ram[24] == 1,
                  "keyboard reset did not reset/resume the existing core");
            check(core.frames == frames && reset_ram[20] == 173 && settings.profiles == profile &&
                  core.active_options == options && settings.active_game == Settings::game_identity(game),
                  "reset changed saves, options, profile or diagnostic frame count");
            check(input.resume_block && !core.audio.muted && !SDL_CursorVisible(),
                  "reset did not restore gameplay input/audio/cursor state");
            core.run(); h.main_menu(); h.focus("reset");
            h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
            check(!menu.menu && reset_ram[24] == 2 && reset_ram[20] == 173, "controller reset");
            core.run(); h.main_menu(); h.click(600, 262);
            check(!menu.menu && reset_ram[24] == 3 && reset_ram[20] == 173, "mouse reset");
            core.run(); h.main_menu(); h.hide_pointer();
            auto original_reset = core.retro_reset;
            auto notices = h.state()["notifications"].get<unsigned>();
            core.retro_reset = [] { throw std::runtime_error("Fixture reset failure"); };
            h.choose("reset");
            core.retro_reset = original_reset;
            check(menu.menu && core.loaded && core.audio.muted && reset_ram[24] == 3 &&
                  h.state()["notifications"].get<unsigned>() == notices + 1,
                  "reset failure did not remain paused with a non-modal notification");
            h.main_menu();
        }
        h.choose("console"); check(h.state()["rows"].size() == 7, "combined console rows");
        h.breadcrumbs({"Main menu", "PlayStation settings"});
        check(h.state()["title"] == "PlayStation settings" &&
              h.state()["ids"] == Json::array({"back", "ps1_controller_0", "ps1_controller_1", "input-mapping",
                                             "category:display", "category:extras", "disc"}),
              "direct controller controls, input mapping, native categories or disc missing");
        if (argc == 3) h.shot(fs::path(argv[2]) / "combined-settings.ppm");
        {
            auto original_categories = core.categories; auto original_options = core.options;
            auto profiles = settings.profiles; auto preferences = settings.options;
            // Native category keys need their own IDs now that they share a
            // page with direct controls, input mapping and the disc selector.
            for (const char* key : {"input-mapping", "disc", "invisible", "slash-category"}) {
                auto label = std::string(key) == "slash-category" ? "Native / Renderer" : std::string("Native ") + key;
                core.categories.push_back({key, label, "A core-provided category."});
                auto option = original_options.front(); option.category = key; option.visible = std::string(key) != "invisible";
                core.options.push_back(option);
            }
            auto uncategorized = original_options.front(); uncategorized.category.clear();
            core.options.push_back(uncategorized);
            h.main_menu(); h.choose("console");
            auto ids = h.state()["ids"].get<std::vector<std::string>>();
            check(std::set<std::string>(ids.begin(), ids.end()).size() == ids.size(), "combined row IDs collide");
            for (const char* key : {"input-mapping", "category:input-mapping", "disc", "category:disc", "category:"})
                check(std::find(ids.begin(), ids.end(), key) != ids.end(), "combined category/fallback control lost");
            check(std::find(ids.begin(), ids.end(), "category:invisible") == ids.end(), "hidden category is visible");
            h.choose("disc"); h.dropdown_size();
            check(h.state()["scroll"].get<int>() > 0, "long combined list did not reveal the disc selector");
            h.key(SDL_SCANCODE_LEFT);
            h.choose("category:input-mapping");
            check(h.state()["title"] == "Native input-mapping", "native category collided with mapping editor");
            h.breadcrumbs({"Main menu", "PlayStation settings", "Native input-mapping"});
            h.choose("back"); h.choose("category:slash-category");
            h.breadcrumbs({"Main menu", "PlayStation settings", "Native / Renderer"});
            h.choose("back"); h.choose("category:");
            check(h.state()["title"] == "Options", "uncategorized option fallback lost");
            h.breadcrumbs({"Main menu", "PlayStation settings", "Options"});
            h.choose("fixture_color"); h.key(SDL_SCANCODE_LEFT);
            h.semantic_icons();
            check(h.state()["icons"][1] == "adjustments", "unreviewed native option lost neutral fallback");
            check(settings.profiles == profiles && settings.options == preferences, "reorganizing categories changed preferences");
            core.categories = original_categories; core.options = original_options;
            h.main_menu(); h.choose("console");
        }
        {
            auto before_keys = settings.keyboard_bindings, before_core = settings.core_bindings, before_profiles = settings.profiles;
            const auto core_id = lower(core.path.filename().string());
            retro_input_descriptor descriptors[]{
                {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Fixture East action"},
                {0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X, "Fixture horizontal"},
                {}};
            check(core.environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors) &&
                  core.input_label(8) == "Fixture East action" &&
                  core.input_label(19) == "Fixture horizontal · Right", "core descriptor retention");
            h.choose("input-mapping");
            check(h.state()["rows"].size() == 25 && h.state()["rows"][1] == "North", "RetroPad input inventory/order");
            h.breadcrumbs({"Main menu", "PlayStation settings", "Input mapping"});
            check(h.state()["icons"][1] == "input:north", "input glyph must follow physical source, not core label");
            h.semantic_icons();
            h.choose("binding:south"); h.dropdown_size();
            check(h.state()["dropdown_icons"][0] == "link" && h.state()["dropdown_icons"][1] == "zero-config" &&
                  h.state()["dropdown_icons"][2] == "input:north", "binding target/default/unmapped glyphs");
            h.choice("Fixture East action");
            check(settings.core_binding(core_id, 0, false) == "east", "core map commit");
            auto config = settings.config; auto notices = h.state()["notifications"].get<unsigned>();
            settings.config = anchor / "blocked-binding-write"; fs::create_directory(settings.config);
            h.choose("binding:south"); h.choice("Unmapped");
            check(settings.core_binding(core_id, 0, false) == "east" && menu.menu &&
                  h.state()["notifications"].get<unsigned>() == notices + 1, "binding write failure did not roll back non-modally");
            settings.config = config;
            h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("input-mapping");
            h.breadcrumbs({"Main menu", "Per-game settings", "PlayStation settings", "Input mapping"});
            h.choose("binding:south"); h.choice("Unmapped");
            check(settings.core_binding(core_id, 0) == "none" &&
                  settings.core_binding(core_id, 0, false) == "east", "game Unmapped leaked globally");
            settings.set_core_binding(core_id, 0, "north");
            h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("input-mapping");
            h.choose("binding:south"); h.choice("Default (North)");
            check(!settings.binding_overridden(core_id, 0) && settings.core_binding(core_id, 0) == "north",
                  "game Default does not inherit live core mapping");
            h.main_menu(); h.choose("settings"); h.choose("controller-settings"); h.choose("keyboard-mapping"); h.choose("keybinding:l_up");
            check(h.state()["dropdown_icons"][0] == "link" && h.state()["dropdown_icons"][1] == "zero-config" &&
                  h.state()["dropdown_icons"][2] == "", "keyboard destinations must remain plain text");
            auto keys = h.state()["dropdown"];
            for (const char* forbidden : {"F10", "F11", "Escape", "Guide"})
                check(std::find(keys.begin(), keys.end(), Json(forbidden)) == keys.end(), "reserved keyboard key in dropdown");
            h.key(SDL_SCANCODE_LEFT);
            check(settings.keyboard_binding(16) == "none", "cancel changed keyboard binding");
            h.choose("keybinding:l_up"); h.choice("K");
            check(settings.keyboard_binding(16) == "k", "keyboard-to-stick commit");
            if (argc == 3) {
                fs::create_directories(argv[2]); h.frame({}, false);
                h.shot(fs::path(argv[2]) / "keyboard-mapping.ppm");
                h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("input-mapping"); h.choose("binding:south");
                h.frame({}, false);
                h.shot(fs::path(argv[2]) / "core-mapping.ppm"); h.key(SDL_SCANCODE_LEFT);
            }
            Settings persisted(anchor);
            check(persisted.keyboard_binding(16) == "k", "keyboard mapping not persisted");
            settings.keyboard_bindings = before_keys; settings.core_bindings = before_core; settings.profiles = before_profiles;
            settings.write(); h.main_menu(); h.choose("console");
        }
        h.choose("category:display"); h.choose("fixture_color");
        h.breadcrumbs({"Main menu", "PlayStation settings", "Display Settings"});
        check(h.state()["dropdown"] == Json::array({"Red", "Green"}), "friendly core value labels");
        h.key(SDL_SCANCODE_DOWN); h.key(SDL_SCANCODE_LEFT);
        check(settings.options.at("fixture_color") == "red" && h.state()["dropdown"].empty(), "left-to-collapse changed value");
        h.choose("fixture_color"); h.choice("Green");
        core.run();
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[14] == 1, "core option update did not reach core");
        h.choose("fixture_resolution"); h.key(SDL_SCANCODE_UP);
        check(h.state()["dropdown_selection"] == 15 && h.state()["dropdown_scroll"].get<int>() > 0, "dropdown wrap/scroll");
        h.key(SDL_SCANCODE_LEFT); check(settings.options.at("fixture_resolution") == "1", "long dropdown cancel changed value");
        {
            auto option = std::find_if(core.options.begin(), core.options.end(),
                [](const auto& o) { return o.key == "fixture_resolution"; });
            check(option != core.options.end(), "dropdown sizing fixture option");
            auto labels = option->labels;
            option->labels.back() = "16x (Sixteen times the native resolution)";
            h.main_menu(); h.choose("console"); h.choose("category:display"); h.choose("fixture_resolution");
            auto wide = h.dropdown_size();
            check(wide["width"].get<float>() > 271 && h.state()["dropdown_scroll"] == 0,
                  "off-screen longest option did not widen dropdown");
            if (argc == 3) {
                fs::create_directories(argv[2]);
                h.shot(fs::path(argv[2]) / "dropdown-wide.ppm");
            }
            h.key(SDL_SCANCODE_UP);
            check(h.dropdown_size()["width"] == wide["width"] && h.state()["dropdown_scroll"].get<int>() > 0,
                  "dropdown resized while scrolling");
            h.key(SDL_SCANCODE_LEFT);
            // A pathological core label must not cover the screen edges,
            // checkmark or scrollbar. Keep the existing single-line clipping.
            option->labels.back() = std::string(240, 'W');
            h.main_menu(); h.choose("console"); h.choose("category:display"); h.choose("fixture_resolution");
            check(h.dropdown_size()["width"] == 800, "oversized dropdown was not constrained");
            h.key(SDL_SCANCODE_UP);
            auto bounds = h.dropdown_size();
            if (argc == 3) h.shot(fs::path(argv[2]) / "dropdown-clipped.ppm");
            float thumb_x = bounds["x"].get<float>() + bounds["width"].get<float>() - 10;
            float top = bounds["y"].get<float>() + 8, bottom = top + bounds["height"].get<float>() - 16;
            h.mouse(thumb_x, top + 2, true); h.mouse(thumb_x, bottom - 2, true); h.mouse(thumb_x, bottom - 2, false);
            check(h.state()["dropdown_scroll"].get<int>() > 0, "resized dropdown scrollbar drag");
            h.mouse(bounds["x"].get<float>() + 25, bounds["y"].get<float>() + 20, false);
            h.mouse(bounds["x"].get<float>() + 25, bounds["y"].get<float>() + 20, false, 1);
            check(h.state()["dropdown_scroll"].get<int>() < 11 && h.dropdown_size()["width"] == 800,
                  "resized dropdown wheel scrolling: " + h.state().dump());
            h.hide_pointer(); h.key(SDL_SCANCODE_LEFT);
            option->labels = labels;
            h.main_menu(); h.choose("console"); h.choose("category:display");
        }
        h.choose("back"); h.choose("category:extras"); h.choose("fixture_extra_21");
        h.key(SDL_SCANCODE_LEFT); check(h.state()["scroll"].get<int>() > 0, "core-option scrolling");
        h.main_menu(); h.choose("pergame"); h.choose("general"); h.choose("display"); h.choose("fps");
        h.breadcrumbs({"Main menu", "Per-game settings", "Global settings", "Display"});
        check(h.state()["dropdown"][0] == "Default (Off)", "per-game default label");
        check(h.dropdown_size()["width"].get<float>() > short_drop["width"].get<float>(),
              "Default label omitted from dropdown sizing");
        h.choice("On");
        check(settings.value("fps") == true && !settings.fps, "per-game FPS leaked to general");
        h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("category:display"); h.choose("fixture_color");
        h.breadcrumbs({"Main menu", "Per-game settings", "PlayStation settings", "Display Settings"});
        check(h.state()["dropdown"][0] == "Default (Green)", "default does not show current general option");
        h.choice("Red"); core.run();
        check(ram[14] == 0 && settings.options.at("fixture_color") == "green", "per-game core value isolation");
        h.main_menu(); h.choose("console"); h.choose("disc"); h.choice("Disc 2"); core.run();
        check(ram[12] == 1 && ram[13] == 0, "disc switch failed or tray left open");
        check(!settings.overridden("disc"), "disc operation was saved as preference");
        h.main_menu(); h.choose("pergame");
        check(h.state()["ids"] == Json::array({"back", "console", "general"}), "per-game settings were not combined");
        h.choose("console");
        check(h.state()["players"] == Json::array({-1, 0, 1, -1, -1, -1}), "combined PS1 rows lost their player metadata");
        check(h.state()["ids"] == Json::array({"back", "ps1_controller_0", "ps1_controller_1", "input-mapping",
                                             "category:display", "category:extras"}),
              "per-game combined layout differs or offers a disc override");
        if (argc == 3) h.shot(fs::path(argv[2]) / "combined-per-game.ppm");
        h.badge(262, 240, 44, 0, 17); h.badge(262, 290, 44, 1, 17);
        if (argc == 3) h.shot(fs::path(argv[2]) / "ps1-badges.ppm");
        h.choose("ps1_controller_0");
        check(h.state()["dropdown"] == Json::array({"Default (Digital)", "Digital", "DualShock", "DualShock — Force analog"}),
              "combined controller choices/default");
        if (argc == 3) h.shot(fs::path(argv[2]) / "ps1-controller-mode.ppm");
        h.choice("DualShock — Force analog"); core.run();
        check(ram[2] == RETRO_DEVICE_ANALOG && core.active_options.at("swanstation_Controller1_ForceAnalog") == "true",
              "combined forced mode not applied to core");
        h.choose("ps1_controller_0"); h.choice("Digital"); core.run();
        check(ram[2] == RETRO_DEVICE_JOYPAD && core.active_options.at("swanstation_Controller1_ForceAnalog") == "false",
              "combined digital mode did not clear force analog");
        h.choose("ps1_controller_0"); h.choice("Default (Digital)");
        check(!settings.overridden("ps1_controller_0"), "combined default did not clear profile keys");
        {
            auto config = settings.config; auto notices = h.state()["notifications"].get<unsigned>();
            auto profiles = settings.profiles; auto options = settings.options;
            settings.config = anchor / "blocked-mode-write"; fs::create_directory(settings.config);
            h.choose("ps1_controller_0"); h.choice("DualShock — Force analog"); core.run();
            check(settings.profiles == profiles && settings.options == options && ram[2] == RETRO_DEVICE_JOYPAD &&
                  core.active_options.at("swanstation_Controller1_ForceAnalog") == "false" && menu.menu &&
                  h.state()["notifications"].get<unsigned>() == notices + 1, "controller mode write rollback");
            settings.config = config;
        }
        h.choose("ps1_controller_1"); h.choice("DualShock — Force analog"); core.run();
        check(ram[4] == RETRO_DEVICE_ANALOG && core.active_options.at("swanstation_Controller2_ForceAnalog") == "true" &&
              ram[2] == RETRO_DEVICE_JOYPAD, "P2 mode affected P1");
        h.choose("ps1_controller_1"); h.choice("Default (Digital)"); core.run();
        h.choose("ps1_controller_0"); h.choice("DualShock");
        core.run(); check(ram[2] == RETRO_DEVICE_ANALOG && ram[3] == 1, "per-game DualShock device not selected");
        check(!settings.ps1_analog[0] && core.active_options.at("swanstation_Controller1_ForceAnalog") == "false",
              "per-game controller changed global selection or forced normal DualShock");
        h.main_menu(); h.choose("console");
        auto category_ids = h.state()["ids"];
        check(std::find(category_ids.begin(), category_ids.end(), Json("category:port")) == category_ids.end(),
              "empty ForceAnalog category remained visible");
        h.main_menu(); h.choose("settings"); h.choose("directories");
        auto locked = h.state(); check(!locked["enabled"][1].get<bool>(), "directory change allowed during game");
        h.row_fill(240, MenuPalette::row(Role::Disabled, false));
        h.main_menu(); h.choose("controllers");
        check(h.state()["rows"][0] == "Back" && h.state()["rows"].size() == 9, "controller table/back layout");
        h.player_table();
        if (argc == 3) {
            fs::path shots = argv[2]; fs::create_directories(shots);
            h.shot(shots / "controllers.ppm");
            h.main_menu(); h.shot(shots / "paused.ppm");
            h.choose("pergame"); h.choose("general"); h.choose("display"); h.choose("fps");
            h.shot(shots / "per-game.ppm"); h.key(SDL_SCANCODE_LEFT);
        }
        h.main_menu(); h.choose("stop");
        check(!core.loaded && settings.active_game.empty() && !settings.value("fps").get<bool>(), "stop did not restore general settings");
        h.breadcrumbs({"Main menu"});
        Settings saved(anchor); saved.activate_game(game);
        check(saved.value("fps") == true && saved.option_value("fixture_color") == "red", "profile persisted incorrectly");
        core.load(fixture, game); core.run();
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[14] == 0 && ram[2] == RETRO_DEVICE_ANALOG, "profile not applied before reload");
        h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("category:display"); h.choose("fixture_color");
        h.choice("Default (Green)"); core.run();
        check(ram[14] == 1 && !settings.overridden("fixture_color", true), "core inheritance reset");
        h.main_menu(); h.choose("stop");
        h.choose("settings"); h.choose("directories"); h.choose("data");
        h.breadcrumbs({"Main menu", "Global settings", "Directories", "Data"});
        h.choose("parent"); h.choose((root / "another-data").string());
        h.focus("select-directory");
        h.arrow(190, MenuArrow::Left, muted);
        h.arrow(240, MenuArrow::Right, muted);
        h.arrow(290, MenuArrow::Right, highlight, false);
        h.row_fill(290, action_focus);
        h.row_fill(240, nav_idle);
        h.focus("parent"); h.row_fill(290, action_idle); h.row_fill(240, nav_focus);
        h.focus("select-directory");
        h.choose("select-directory");
        h.breadcrumbs({"Main menu", "Global settings", "Directories"});
        check(settings.root == anchor && settings.next_data == root / "another-data", "data directory applied before restart");
        Settings redirected(anchor); check(redirected.root == root / "another-data", "data directory did not apply next launch");
        h.main_menu();
        menu.notify("Disc image is missing.", true); h.frame();
        h.fill(MenuPalette::error, "error notification");
        h.fill(MenuPalette::error_border, "error notification border");
        {
            auto layout = MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
            h.centered(layout.left + 50, layout.viewport_bottom - 70, 250, 44, ink, "error notification", true);
        }
        check(h.state()["notification_remaining"].back().get<double>() > 7, "error duration");
        check(h.state()["title"] == "Main menu", "notification changed menu focus");
        menu.notify("Player 1 in plain text is not a badge."); h.frame(); h.notification_badges();
        h.fill(MenuPalette::notice, "notification");
        h.fill(MenuPalette::notice_border, "notification border");
        check(h.state()["notification_details"].back()["player"] == -1, "notification body was parsed as a player");
        menu.notify("Invalid player metadata.", false, 99); h.frame(); h.notification_badges();
        check(h.state()["notification_details"].back()["player"] == -1, "invalid player metadata was accepted");
        check(!SDL_GetWindowMouseGrab(video.window) && !SDL_GetWindowRelativeMouseMode(video.window), "UI captured mouse");
        {
            if (argc == 3) h.shot(fs::path(argv[2]) / "main-menu.ppm");
            int logical_w, logical_h, pixel_w, pixel_h;
            SDL_GetWindowSize(video.window, &logical_w, &logical_h);
            SDL_GetWindowSizeInPixels(video.window, &pixel_w, &pixel_h);
            float density = float(pixel_w) / logical_w;
            std::vector<std::pair<int, int>> resolutions{{1280, 880}, {1280, 720}, {720, 1080}, {720, 1280}, {2560, 1080}};
            if (argc == 3) resolutions.emplace_back(3840, 2160);
            for (const auto& [w, hgt] : resolutions) {
                check(SDL_SetWindowSize(video.window, int(w / density), int(hgt / density)), "resize menu");
                check(SDL_SyncWindow(video.window), "wait for resized menu");
                // Hidden Wayland windows can retain their old EGL surface size.
                // Use an exact-size FBO to validate native-pixel UI scaling without
                // requiring a physical 4K display or showing a test window.
                GLuint texture = 0, fbo = 0;
                glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, hgt, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
                check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "resolution test framebuffer");
                h.render_target = fbo;
                h.frame();
                if (w == 1280 && hgt == 720) {
                    check(h.state()["selection"] == (games / "Other12.menu").string() &&
                          h.state()["scroll"].get<int>() > 0, "resize hid selected row without a font-size change");
                    h.main_menu(); h.hide_pointer();
                }
                float prefix = 36 / MenuLayout::fit(float(w), float(hgt)).x_scale;
                h.centered(262 + prefix, 190, 725 - prefix, 44, ink, "scaled main row");
                h.semantic_icons();
                h.arrow(190, MenuArrow::Right, highlight);
                h.description("Start a game from your games directory.");
                auto layout = MenuLayout::fit(ImGui::GetIO().DisplaySize.x, ImGui::GetIO().DisplaySize.y);
                h.centered(layout.right - 240, 24, 190, 41, ink, "screen-anchored game status");
                int actual_w, actual_h; SDL_GetWindowSizeInPixels(video.window, &actual_w, &actual_h);
                check(actual_w == w && actual_h == hgt, "unexpected native screenshot size");
                unsigned char corner[3]{};
                glReadPixels(w - 2, hgt - 2, 1, 1, GL_RGB, GL_UNSIGNED_BYTE, corner);
                check(corner[2] > 20, "resized UI did not cover its native framebuffer");
                std::string resolution = std::to_string(w) + "x" + std::to_string(hgt);
                auto shot = [&](const std::string& name) {
                    if (argc != 3) return;
                    // Keep the resolution gallery unobscured by notices from
                    // earlier hotplug tests, retaining simulated DPI settings.
                    auto size = ImGui::GetIO().DisplaySize, density = ImGui::GetIO().DisplayFramebufferScale;
                    h.frame([&] {
                        ImGui::GetIO().DisplaySize = size;
                        ImGui::GetIO().DisplayFramebufferScale = density;
                    }, false);
                    h.shot(fs::path(argv[2]) / (name + "-" + resolution + ".ppm"));
                };
                shot("main");
                h.choose("controllers"); h.player_table(); shot("controller-badges");
                auto gallery = battery_gallery(); shot("controller-battery");
                auto table_size = ImGui::GetIO().DisplaySize;
                for (float factor : {1.5f, 2.f}) {
                    h.frame([&] {
                        auto& io = ImGui::GetIO();
                        io.DisplaySize = {table_size.x / factor, table_size.y / factor};
                        io.DisplayFramebufferScale = {density * factor, density * factor};
                    });
                    h.player_table(); shot("controller-badges-dpi" + std::to_string(factor));
                }
                clear_gallery(gallery);
                h.frame(); h.choose("player0"); h.frame({}, false); h.dropdown_size(); shot("move-picker");
                h.key(SDL_SCANCODE_UP); h.frame({}, false); h.dropdown_size(); shot("move-picker-scrolled");
                h.key(SDL_SCANCODE_LEFT); h.choose("back");
                {
                    auto cores = settings.cores, directory = settings.game_directory;
                    settings.cores = suggestion_directory; settings.game_directory = suggestion_games;
                    open_suggestions("Shared.iso"); verify_suggestions(suggestion_cases[12].second);
                    h.frame({}, false); shot("suggested-cores"); h.preserve_menu_focus();
                    open_suggestions("DS.NdS"); verify_suggestions({"melondsds_libretro.so"});
                    h.frame({}, false); shot("suggested-ds");
                    settings.cores = cores; settings.game_directory = directory;
                    h.main_menu(); h.hide_pointer();
                }
                core.load(fixture, game); core.run();
                h.main_menu(); h.hide_pointer(); h.focus("console");
                for (float y : {190.f, 240.f, 290.f, 540.f}) h.row_fill(y, action_idle);
                h.row_fill(340, nav_focus);
                shot("action-rows");
                auto option = std::find_if(core.options.begin(), core.options.end(),
                    [](const auto& o) { return o.key == "fixture_resolution"; });
                check(option != core.options.end(), "long description fixture option");
                const std::string long_description =
                    "Larger descriptions stay readable without a panel. Long core-option explanations still scroll "
                    "within the description strip, including in portrait, without overlapping the title or menu rows.";
                option->description = long_description;
                h.main_menu(); h.hide_pointer(); h.choose("console"); h.choose("category:display"); h.focus("fixture_resolution");
                h.description(long_description); shot("description-long");
                auto logical_size = ImGui::GetIO().DisplaySize;
                for (float factor : {1.5f, 2.f}) {
                    h.frame([&] {
                        auto& io = ImGui::GetIO();
                        io.DisplaySize = {logical_size.x / factor, logical_size.y / factor};
                        io.DisplayFramebufferScale = {density * factor, density * factor};
                    });
                    h.description(long_description);
                    shot("description-dpi" + std::to_string(factor));
                }
                h.frame(); h.description(long_description);
                h.focus("back"); h.description("Return to the previous menu.");
                h.focus("fixture_resolution"); h.description(long_description); // Selection resets the ticker.
                h.main_menu(); h.choose("pergame"); h.choose("console");
                shot("combined-settings"); h.choose("ps1_controller_0");
                h.dropdown_size(); shot("ps1-controller-mode"); h.key(SDL_SCANCODE_LEFT);
                h.main_menu(); h.choose("console"); h.choose("input-mapping"); h.choose("binding:l_up");
                h.dropdown_size(); shot("core-input-mapping"); h.key(SDL_SCANCODE_LEFT);
                h.focus("binding:r_right");
                check(h.state()["scroll"].get<int>() > 0, "input mapping list did not reveal final source");
                menu.stop_game(); h.hide_pointer();
                h.choose("settings"); h.choose("controller-settings"); h.choose("keyboard-mapping"); h.choose("keybinding:r_right");
                h.dropdown_size(); shot("keyboard-input-mapping"); h.key(SDL_SCANCODE_LEFT);
                h.main_menu(); h.hide_pointer(); h.choose("settings"); h.choose("controller-settings");
                h.semantic_icons(); shot("controller-settings");
                h.choose("rumble"); h.dropdown_size(); shot("rumble-dropdown"); h.key(SDL_SCANCODE_LEFT);
                h.main_menu(); h.hide_pointer(); h.choose("settings"); h.choose("display"); h.choose("fps");
                h.arrow(190, MenuArrow::Left, muted);
                h.arrow(340, MenuArrow::Down, highlight);
                h.dropdown_size(); shot("dropdown-short"); h.key(SDL_SCANCODE_LEFT);
                h.choose("display"); h.dropdown_size(); shot("dropdown-monitor"); h.key(SDL_SCANCODE_LEFT);
                h.main_menu(); h.hide_pointer();
                if (w < hgt) {
                    check(h.state()["layout"]["content_bottom"].get<float>() > 900, "portrait list height not expanded");
                    h.click(600, 262); check(h.state()["title"] == "Controllers", "portrait mouse navigation");
                    h.breadcrumbs({"Main menu", "Controllers"});
                    h.player_table();
                    shot("controllers");
                    h.click(600, 212); check(h.state()["title"] == "Main menu", "portrait Back hit-testing");
                    h.breadcrumbs({"Main menu"});
                    h.click(600, 312); h.click(600, 262); h.click(600, 362);
                    check(!h.state()["dropdown"].empty(), "portrait dropdown activation");
                    h.dropdown_size();
                    shot("dropdown");
                    h.click(600, 650); check(h.state()["dropdown"].empty(), "portrait outside cancellation");
                    h.main_menu(); h.hide_pointer(); h.choose("start");
                    h.mouse(1055, 580, false); h.mouse(1055, 580, false, -2);
                    check(h.state()["scroll"].get<int>() > 0, "portrait browser scrolling");
                    shot("browser");
                    h.choose("back"); h.hide_pointer();
                    core.load(fixture, game); core.run(); menu.pause(true); h.frame();
                    shot("paused");
                    menu.stop_game(); h.hide_pointer();
                }
                if (w == 1280 && hgt == 880) {
                    h.choose("start"); h.focus((games / "Other12.menu").string());
                    check(h.state()["scroll"] == 0, "resize test row should initially fit without scrolling");
                }
                h.render_target = 0; glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &texture);
            }
            check(SDL_SetWindowSize(video.window, logical_w, logical_h), "restore test window");
            check(SDL_SyncWindow(video.window), "wait for restored test window");
        }
        {
            // Queue the full eight-player stack only after text-centering
            // probes: foreground notifications may legitimately cover rows.
            for (int p = 0; p < 8; ++p)
                menu.notify(p == 7 ? std::string(220, 'W') + " connected." : "Controller connected.", false, p);
            h.main_menu(); h.hide_pointer(); h.choose("settings"); h.choose("display"); h.choose("display");
            auto selected = h.state()["dropdown_selection"];
            int old_w, old_h; SDL_GetWindowSize(video.window, &old_w, &old_h);
            for (auto [w, hgt] : {std::pair{720, 1280}, std::pair{1280, 720}}) {
                check(SDL_SetWindowSize(video.window, w, hgt) && SDL_SyncWindow(video.window), "resize open dropdown");
                int pixel_w, pixel_h; SDL_GetWindowSizeInPixels(video.window, &pixel_w, &pixel_h);
                GLuint texture = 0, fbo = 0;
                glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pixel_w, pixel_h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
                glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
                glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
                check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "notification badge framebuffer");
                h.render_target = fbo;
                h.frame(); h.dropdown_size();
                check(h.state()["dropdown_selection"] == selected, "resize changed dropdown selection");
                h.notification_badges();
                auto native_size = ImGui::GetIO().DisplaySize;
                auto density = ImGui::GetIO().DisplayFramebufferScale;
                for (float factor : {1.5f, 2.f}) {
                    h.frame([&] {
                        auto& io = ImGui::GetIO();
                        io.DisplaySize = {native_size.x / factor, native_size.y / factor};
                        io.DisplayFramebufferScale = {density.x * factor, density.y * factor};
                    });
                    h.notification_badges();
                }
                h.frame();
                if (argc == 3)
                    h.shot(fs::path(argv[2]) / ("notification-badges-" + std::to_string(w) + "x" + std::to_string(hgt) + ".ppm"));
                h.render_target = 0; glBindFramebuffer(GL_FRAMEBUFFER, 0);
                glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &texture);
            }
            h.key(SDL_SCANCODE_LEFT);
            check(SDL_SetWindowSize(video.window, old_w, old_h) && SDL_SyncWindow(video.window), "restore dropdown test window");
        }
        {
            auto pc98 = root / "cores/np2kai_libretro.so";
            fs::create_symlink(fs::absolute(argv[1]), pc98);
            core.load(pc98, game); core.run(); h.main_menu(); h.choose("console");
            auto pc98_ids = h.state()["ids"];
            check(h.state()["title"] == "PC-98 settings" &&
                  std::find(pc98_ids.begin(), pc98_ids.end(), Json("ps1_controller_0")) == pc98_ids.end(),
                  "PC-98 combined page inherited PlayStation controls or naming");
            h.choose("input-mapping");
            check(h.state()["title"] == "RetroPad to keyboard", "PC98 mapping editor mode");
            h.breadcrumbs({"Main menu", "PC-98 settings", "Input mapping"});
            h.choose("binding:up");
            check(h.state()["dropdown"][0] == "Default (Keypad 8)", "PC98 keypad movement default");
            auto choices = h.state()["dropdown"];
            check(std::find(choices.begin(), choices.end(), Json("Escape")) != choices.end() &&
                  std::find(choices.begin(), choices.end(), Json("F10")) == choices.end(), "PC98 reserved key choices");
            h.choice("K");
            check(settings.core_binding("np2kai_libretro.so", 4) == "k", "PC98 key binding commit");
            h.choose("binding:south"); h.choice("Unmapped");
            h.main_menu(); h.button(id, SDL_GAMEPAD_BUTTON_SOUTH);
            check(!menu.menu, "gameplay remapping changed menu confirmation");
            h.button(id, SDL_GAMEPAD_BUTTON_GUIDE);
            check(menu.menu, "Guide no longer opens the menu with a remapped core");
            h.choose("console"); h.choose("input-mapping"); h.choose("binding:south");
            h.choice("Default (Z)");
            h.choose("binding:up"); h.choice("Default (Keypad 8)");
            menu.stop_game(); h.frame();
        }
        {
            // Representative mGBA v2 metadata from 0.11-199-0756cfb. Use the
            // deterministic core for UI/profile tests; no user ROM/BIOS is read.
            auto mgba = root / "cores/mgba_libretro.so";
            fs::create_symlink(fs::absolute(argv[1]), mgba);
            core.load(mgba, game); core.run();
            core.options.clear(); core.disk = {};
            static retro_core_option_v2_category categories[]{
                {"system", "System", "Base hardware and BIOS."},
                {"video", "Video", "Palettes and LCD effects."},
                {"audio", "Audio", "Audio filtering."},
                {"input", "Input & Auxiliary Devices", "Controller and sensor input."},
                {"performance", "Performance", "Idle loops and frameskip."}, {}};
            static retro_core_option_v2_definition definitions[]{
                {"mgba_gb_model", "Game Boy Model (Restart)", nullptr, "Choose the emulated model.", nullptr, "system",
                    {{"Autodetect", nullptr}, {"Game Boy", nullptr}, {"Super Game Boy", nullptr},
                     {"Game Boy Color", nullptr}, {"Super Game Boy Color", nullptr}, {"Game Boy Advance", nullptr}}, "Autodetect"},
                {"mgba_use_bios", "Use BIOS File if Found (Restart)", nullptr, "Use optional firmware.", nullptr, "system",
                    {{"ON", "enabled"}, {"OFF", "disabled"}}, "ON"},
                {"mgba_color_correction", "Color Correction", nullptr, "Calibrate display colors.", nullptr, "video",
                    {{"OFF", "disabled"}, {"GBA", "Game Boy Advance"}, {"GBC", "Game Boy Color"}, {"Auto", nullptr}}, "OFF"},
                {"mgba_audio_low_pass_filter", "Audio Filter", "Low Pass Filter", "Filter audio.", nullptr, "audio",
                    {{"disabled", nullptr}, {"enabled", nullptr}}, "disabled"},
                {"mgba_solar_sensor_level", "Solar Sensor Level", nullptr, "Set ambient sunlight intensity.", nullptr, "input",
                    {{"sensor", "Use device sensor if available"}, {"0", nullptr}, {"1", nullptr}, {"2", nullptr},
                     {"3", nullptr}, {"4", nullptr}, {"5", nullptr}, {"6", nullptr}, {"7", nullptr},
                     {"8", nullptr}, {"9", nullptr}, {"10", nullptr}}, "0"},
                {"mgba_force_gbp", "Game Boy Player Rumble (Restart)", nullptr, "Enable supported-game rumble.", nullptr, "input",
                    {{"OFF", "disabled"}, {"ON", "enabled"}}, "OFF"},
                {"mgba_idle_optimization", "Idle Loop Removal", nullptr, "Optimize idle CPU loops.", nullptr, "performance",
                    {{"Remove Known", nullptr}, {"Detect and Remove", nullptr}, {"Don't Remove", nullptr}}, "Remove Known"},
                {"mgba_frameskip", "Frameskip", nullptr, "Skip frames.", nullptr, "performance",
                    {{"disabled", nullptr}, {"auto", "Auto"}, {"auto_threshold", "Auto (Threshold)"},
                     {"fixed_interval", "Fixed Interval"}}, "disabled"}, {}};
            retro_core_options_v2 options{categories, definitions};
            check(core.environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options), "mGBA v2 registration");
            static retro_input_descriptor descriptors[]{
                {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "A"},
                {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "B"}, {}};
            check(core.environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, descriptors), "mGBA input descriptors");
            h.main_menu(); h.choose("console");
            const std::string system = "Game Boy / Color / Advance settings";
            check(h.state()["title"] == system &&
                  h.state()["ids"] == Json::array({"back", "input-mapping", "category:system",
                      "category:video", "category:audio", "category:input", "category:performance"}),
                  "mGBA categories inherited another console's controls or disc picker");
            check(h.state()["icons"] == Json::array({"", "device-gamepad-2", "console", "device-tv",
                                                    "volume", "device-gamepad-2", "cpu-2"}), "mGBA category artwork");
            h.breadcrumbs({"Main menu", system});
            h.choose("category:system");
            check(h.state()["icons"] == Json::array({"", "console", "binary"}), "mGBA system-option artwork");
            h.choose("mgba_gb_model"); h.dropdown_size();
            check(h.state()["dropdown"].size() == 6 && h.state()["dropdown"][0] == "Autodetect",
                  "mGBA global model choices/default");
            h.choice("Game Boy Color");
            check(settings.option_value("mgba_gb_model") == "Game Boy Color", "mGBA global model commit");
            h.choose("back"); h.choose("category:input");
            h.choose("mgba_solar_sensor_level"); h.choice("10");
            check(core.active_options.at("mgba_solar_sensor_level") == "10" &&
                  settings.option_value("mgba_solar_sensor_level") == "10",
                  "mGBA manual solar level commit");
            h.breadcrumbs({"Main menu", system, "Input & Auxiliary Devices"});
            h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("category:system"); h.choose("mgba_gb_model");
            check(h.state()["dropdown"].size() == 7 && h.state()["dropdown"][0] == "Default (Game Boy Color)",
                  "mGBA per-game model inheritance");
            h.choice("Game Boy Advance");
            check(settings.overridden("mgba_gb_model", true) &&
                  core.active_options.at("mgba_gb_model") == "Game Boy Advance" &&
                  settings.options.at("mgba_gb_model") == "Game Boy Color", "mGBA per-game model isolation");
            // The directory-picker test scheduled a data-root change for next
            // launch; inspect the current process's config, not the future root.
            Json persisted; std::ifstream(settings.config) >> persisted;
            check(persisted["profiles"][settings.active_game]["options"]["mgba_gb_model"] == "Game Boy Advance",
                  "mGBA profile persistence");
            h.choose("mgba_gb_model"); h.choice("Default (Game Boy Color)");
            check(!settings.overridden("mgba_gb_model", true) &&
                  core.active_options.at("mgba_gb_model") == "Game Boy Color", "mGBA inherited model reset");
            h.main_menu(); h.choose("console"); h.choose("category:performance");
            check(h.state()["icons"] == Json::array({"", "cpu-2", "keyframes"}), "mGBA performance subjects");
            h.main_menu(); h.choose("console"); h.choose("input-mapping"); h.choose("binding:south");
            check(h.state()["title"] == "RetroPad to core" && h.state()["dropdown"][0] == "Default (B)",
                  "mGBA input mapping inherited PC-98 mode or ignored core labels");
            h.key(SDL_SCANCODE_LEFT);
            check(input.rumble(0, RETRO_RUMBLE_STRONG, 4000), "rumble before stopping core");
            menu.stop_game(); h.frame();
            check(rumble_output == std::array<Uint16, 2>{} &&
                  input.rumble_strength[0] == std::array<uint16_t, 2>{}, "core unload retained vibration");
        }
        {
            auto ds = root / "cores/melondsds_libretro.so";
            fs::create_symlink(fs::absolute(argv[1]), ds);
            core.load(ds, game); core.disk = {};
            h.main_menu(); h.choose("console");
            auto state = h.state();
            auto found = std::find(state["ids"].begin(), state["ids"].end(), Json("ds_motion_pointer"));
            check(found != state["ids"].end(), "missing DS motion setting");
            auto index = size_t(found - state["ids"].begin());
            check(state["title"] == "Nintendo DS settings" &&
                  state["icons"][index] == "motion-control" && state["values"][index] == "Off",
                  "DS motion label/icon/default");
            h.choose("ds_motion_pointer");
            check(h.state()["dropdown"] == Json::array({"On", "Off"}), "DS motion choices");
            h.choice("On");
            Json persisted; std::ifstream(settings.config) >> persisted;
            check(settings.ds_motion_pointer && persisted["ds_motion_pointer"] == true, "DS motion global persistence");
            for (unsigned axis = 0; axis < 2; ++axis) {
                auto key = ds_gyro_sensitivity_keys[axis];
                auto other = ds_gyro_sensitivity_keys[1 - axis];
                h.main_menu(); h.choose("console");
                state = h.state();
                found = std::find(state["ids"].begin(), state["ids"].end(), Json(key));
                check(found != state["ids"].end(), "missing gyro axis sensitivity setting");
                index = size_t(found - state["ids"].begin());
                check(state["icons"][index] == "motion-control" && state["values"][index] == "100%" &&
                      state["rows"][index] == (axis == 0 ? "Gyro sensitivity — X-axis" : "Gyro sensitivity — Y-axis"),
                      "axis sensitivity default/icon/label");
                h.choose(key); h.dropdown_size();
                Json expected = Json::array();
                for (int percent : ds_gyro_sensitivities) expected.push_back(std::to_string(percent) + "%");
                check(h.state()["dropdown"] == expected,
                      "gyro sensitivity choices");
                int general = axis == 0 ? 120 : 160, per_game = axis == 0 ? 60 : 180;
                auto before = settings.ds_gyro_sensitivity;
                h.choice(std::to_string(general) + "%");
                std::ifstream(settings.config) >> persisted;
                check(settings.ds_gyro_sensitivity[axis] == general && persisted[key] == general &&
                      settings.ds_gyro_sensitivity[1 - axis] == before[1 - axis], "axis sensitivity global isolation/persistence");
                h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose(key);
                auto inherited = "Default (" + std::to_string(general) + "%)";
                check(h.state()["dropdown"][0] == inherited, "axis sensitivity inherited label");
                h.choice(std::to_string(per_game) + "%");
                check(settings.value(key) == per_game && settings.ds_gyro_sensitivity[axis] == general &&
                      settings.value(other) == before[1 - axis], "axis sensitivity profile isolation");
                std::ifstream(settings.config) >> persisted;
                check(persisted["profiles"][settings.active_game]["frontend"][key] == per_game,
                      "axis sensitivity profile persistence");
                h.choose(key); h.choice(inherited);
                check(!settings.overridden(key) && settings.value(key) == general, "axis sensitivity Default inheritance");
            }
            settings.set_value("ds_gyro_sensitivity_x", 127);
            settings.set_value("ds_gyro_sensitivity_y", 77, true);
            auto verify_saved = [&](const char* key, const char* label) {
                auto state = h.state();
                auto found = std::find(state["ids"].begin(), state["ids"].end(), Json(key));
                check(found != state["ids"].end() && state["values"][size_t(found - state["ids"].begin())] == label,
                      "saved non-preset sensitivity displayed the wrong value");
                h.choose(key);
                state = h.state();
                check(state["dropdown"][state["dropdown_selection"].get<int>()] == label,
                      "saved sensitivity was missing or not selected in dropdown");
                h.key(SDL_SCANCODE_LEFT);
            };
            h.main_menu(); h.choose("console");
            verify_saved("ds_gyro_sensitivity_x", "127%");
            h.main_menu(); h.choose("pergame"); h.choose("console");
            verify_saved("ds_gyro_sensitivity_x", "Default (127%)");
            verify_saved("ds_gyro_sensitivity_y", "77%");
            check(settings.ds_gyro_sensitivity[0] == 127 && settings.value("ds_gyro_sensitivity_y") == 77,
                  "viewing saved sensitivity changed it");
            settings.inherit("ds_gyro_sensitivity_y");
            h.main_menu(); h.choose("pergame"); h.choose("console"); h.choose("ds_motion_pointer");
            check(h.state()["dropdown"] == Json::array({"Default (On)", "On", "Off"}), "DS motion inheritance choices");
            h.choice("Off");
            check(settings.value("ds_motion_pointer") == false && settings.ds_motion_pointer &&
                  settings.overridden("ds_motion_pointer"), "DS motion profile isolation");
            std::ifstream(settings.config) >> persisted;
            check(persisted["profiles"][settings.active_game]["frontend"]["ds_motion_pointer"] == false,
                  "DS motion profile persistence");
            h.choose("ds_motion_pointer"); h.choice("Default (On)");
            check(!settings.overridden("ds_motion_pointer") && settings.value("ds_motion_pointer") == true,
                  "DS motion Default inheritance");
            h.main_menu(); h.choose("console"); h.choose("ds_motion_pointer"); h.choice("Off");
            menu.stop_game(); h.frame();
            check(!input.motion_pad && !input.motion_active, "stop retained motion state");
        }
        input.removed(id); SDL_DetachVirtualJoystick(id);
        {
            auto data = root / "directory-recovery";
            auto missing = root / "unavailable-cores";
            Settings initial(data); initial.cores = missing; initial.write();
            Settings recovered(data);
            Menu recovery(recovered, video, input, core);
            Harness r{recovered, video, core, recovery};
            r.frame();
            auto notices = r.state()["notification_details"];
            check(notices.size() == 1 && notices[0]["error"] == true &&
                  notices[0]["text"] == recovered.directory_warnings.at("cores"),
                  "directory fallback warning was not shown");
            r.choose("settings"); r.choose("directories");
            auto state = r.state();
            auto found = std::find(state["ids"].begin(), state["ids"].end(), Json("cores"));
            check(found != state["ids"].end() &&
                  state["values"][size_t(found - state["ids"].begin())] == missing.string(),
                  "directory page hid the configured path behind its runtime fallback");
            r.choose("cores");
            r.choose("select-directory"); // The picker starts at the active HOME fallback.
            check(recovered.cores == fs::path(std::getenv("HOME")) &&
                  !recovered.directory_fallbacks.contains("cores") && !recovered.directory_warnings.contains("cores"),
                  "directory picker did not clear the old fallback preference");
            Settings saved(data);
            check(saved.cores == recovered.cores && saved.directory_warnings.empty(),
                  "directory picker replacement did not survive restart");
        }
        std::cout << "PASS: menu centering/translucency, player badges, larger unboxed descriptions, navigation, dropdowns, profiles, discs, directories and notifications\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Menu test: " << e.what() << '\n';
        return 1;
    }
}
