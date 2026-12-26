#include "menu.hpp"
#include "menu_fonts.hpp"
#include "menu_palette.hpp"
#include "description_ticker.hpp"
#include <imgui_impl_opengl3.h>
#include <algorithm>
#include <cfloat>
#include <cmath>

namespace {
constexpr ImU32 ink = IM_COL32(229, 240, 244, 255), muted = IM_COL32(147, 173, 185, 255),
                highlight = MenuPalette::accent;
using MenuPalette::surface_alpha;
// Readable screen swatches, not hardware LED bytes. Keep all player badges on
// the same palette without changing the actual controller lightbar output.
constexpr std::array<ImU32, 8> player_previews{
    IM_COL32(98, 140, 255, 255), IM_COL32(255, 119, 119, 255), IM_COL32(108, 222, 148, 255),
    IM_COL32(238, 142, 219, 255), IM_COL32(237, 179, 117, 255), IM_COL32(104, 217, 205, 255),
    IM_COL32(229, 240, 244, 255), IM_COL32(237, 237, 117, 255)};
const char* core_message_prefix(retro_log_level level) {
    switch (level) {
        case RETRO_LOG_DEBUG: return "Core debug: ";
        case RETRO_LOG_INFO: return "Core info: ";
        case RETRO_LOG_WARN: return "Core warning: ";
        case RETRO_LOG_ERROR: return "Core error: ";
        default: return "Core: ";
    }
}
}

void Menu::update_fonts() {
    int w, h, pw, ph; SDL_GetWindowSize(video.window, &w, &h); SDL_GetWindowSizeInPixels(video.window, &pw, &ph);
    float logical = MenuLayout::fit(float(w), float(h)).scale;
    float density = std::clamp(logical * (w ? float(pw) / w : 1.f), .5f, 6.f);
    if (std::abs(density - font_density) < .02f) return;
    auto& io = ImGui::GetIO();
    ImGui_ImplOpenGL3_DestroyFontsTexture(); io.Fonts->Clear();
    auto load = [&](float size, bool weight) {
        return add_menu_font(*io.Fonts, size * density, weight);
    };
    regular = load(17, false); bold = load(17, true); small = load(12, false); heading = load(32, true);
    io.FontDefault = regular; io.FontGlobalScale = 1;
    font_density = density;
    reveal_selection = true;
}

void Menu::update_layout() {
    auto size = ImGui::GetIO().DisplaySize;
    auto next = MenuLayout::fit(size.x, size.y);
    if (next.scale != layout.scale || next.x_scale != layout.x_scale || next.ox != layout.ox ||
        next.oy != layout.oy || next.bottom != layout.bottom) {
        reveal_selection = true;
        dragging = 0;
    }
    layout = next;
    scale = layout.scale; ox = layout.ox; oy = layout.oy;
}

ImVec2 Menu::point(float x, float y) const { return {layout.x(x), layout.y(y)}; }

void Menu::rect(ImDrawList* d, float x, float y, float w, float h, ImU32 color, float radius) const {
    d->AddRectFilled(point(x, y), point(x + w, y + h), color, radius * scale);
}

void Menu::arrow(ImDrawList* d, float y, float height, MenuArrow direction, ImU32 color) const {
    auto center = point(1013, y + height / 2);
    auto path = menu_chevron(direction, scale * layout.x_scale, scale);
    for (unsigned n = 1; n < path.size(); ++n)
        d->AddLine({center.x + path[n - 1].x, center.y + path[n - 1].y},
                   {center.x + path[n].x, center.y + path[n].y}, color, scale);
}

float Menu::player_badge_width(unsigned player, float size) const {
    return (2 * size * .35f + 7) / layout.x_scale +
        text_width("P" + std::to_string(player + 1), size, true);
}

float Menu::player_indicator(ImDrawList* d, float x, float y, float height, unsigned player, float size) const {
    if (player >= player_previews.size()) return 0;
    const float radius = size * .35f;
    const float label_offset = (2 * radius + 7) / layout.x_scale;
    auto center = point(x, y + height / 2);
    center.x += (radius + 1) * scale;
    // Concentric fills keep the black rim outside the color even at small
    // sizes, without the half-pixel radius bias of ImGui's stroked circles.
    d->AddCircleFilled(center, (radius + .6f) * scale, IM_COL32(0, 0, 0, 255));
    d->AddCircleFilled(center, (radius - .6f) * scale, player_previews[player]);
    return label_offset;
}

float Menu::player_badge(ImDrawList* d, float x, float y, float height, unsigned player, float size) const {
    if (player >= player_previews.size()) return 0;
    float label_offset = player_indicator(d, x, y, height, player, size);
    auto label = "P" + std::to_string(player + 1);
    text(d, x + label_offset, centered_text_y(y, height, size), label, size, ink, true);
    return player_badge_width(player, size);
}

void Menu::battery_status(ImDrawList* d, float y, unsigned player) const {
    ControllerBatteryStatus status;
    auto* pad = input.pads[player];
    if (pad && SDL_GamepadConnected(pad)) {
        int percent = -1;
        // SDL returns its cached reading; drawing never changes the alert latch.
        auto state = SDL_GetGamepadPowerInfo(pad, &percent);
        status = ControllerBatteryStatus::from(state, percent);
    }
    using Icon = ControllerBatteryStatus::Icon;
    if (status.icon == Icon::None) {
        boxed_text(d, 815, y, 115, 35, "—", 13, muted);
        return;
    }
    // Native approved Outline assets; no added black rim or separate bolt.
    std::string_view glyph = status.icon == Icon::Charging ? "battery-vertical-charging" :
        status.percent < 20 ? "battery-vertical-1" : status.percent < 40 ? "battery-vertical-2" :
        status.percent < 70 ? "battery-vertical-3" : "battery-vertical-4";
    ImU32 color = status.icon == Icon::Charging ? IM_COL32(255, 255, 255, 255) :
        status.icon == Icon::Red ? IM_COL32(255, 119, 119, 255) :
        status.icon == Icon::Yellow ? IM_COL32(237, 237, 117, 255) : IM_COL32(98, 140, 255, 255);
    draw_menu_icon(d, glyph, point(815, y + 5.5f), 24 * scale, color);
    if (status.percent >= 0) {
        float x = 815 + 31 / layout.x_scale;
        boxed_text(d, x, y, 930 - x, 35, std::to_string(status.percent) + "%", 13, ink);
    }
}

void Menu::text(ImDrawList* d, float x, float y, const std::string& value, float size, ImU32 color, bool weight) const {
    auto position = point(x, y);
    position.y = std::round(position.y);
    d->AddText(text_font(size, weight), size * scale, position, color, value.c_str());
}

ImFont* Menu::text_font(float size, bool weight) const {
    return size >= 30 ? heading : weight ? bold : size <= 12 ? small : regular;
}

float Menu::centered_text_y(float y, float height, float size) const {
    float center = size * .5f;
    return y + height * .5f - center;
}

void Menu::boxed_text(ImDrawList* d, float x, float y, float width, float height, const std::string& value,
                      float size, ImU32 color, bool weight) const {
    d->PushClipRect(point(x, y), point(x + width, y + height), true);
    text(d, x, centered_text_y(y, height, size), value, size, color, weight);
    d->PopClipRect();
}

float Menu::text_width(const std::string& value, float size, bool weight) const {
    auto face = text_font(size, weight);
    return face->CalcTextSizeA(size, FLT_MAX, 0, value.c_str()).x / layout.x_scale;
}

void Menu::clipped_text(ImDrawList* d, float x, float y, float width, const std::string& value,
                        float size, ImU32 color, bool weight) const {
    d->PushClipRect(point(x, y - 2), point(x + width, y + size * 1.6f), true);
    text(d, x, y, value, size, color, weight);
    d->PopClipRect();
}

bool Menu::hit(float x, float y, float w, float h) const {
    auto mouse = ImGui::GetIO().MousePos;
    auto start = point(x, y), end = point(x + w, y + h);
    return mouse.x >= start.x && mouse.y >= start.y && mouse.x < end.x && mouse.y < end.y;
}

void Menu::draw_background(ImDrawList* d) {
    auto size = ImGui::GetIO().DisplaySize;
    unsigned alpha = core.loaded ? 163 : 255;
    d->AddRectFilledMultiColor({0, 0}, size, IM_COL32(5, 12, 35, alpha), IM_COL32(8, 20, 63, alpha), IM_COL32(6, 15, 48, alpha), IM_COL32(5, 15, 47, alpha));
    if (scale <= 0) return;
    // Use the entire viewport, not the centered 1280×720 layout: otherwise flakes
    // appear/disappear visibly inside the margins of tall or ultrawide windows.
    // Flakes live in normalized viewport coordinates, so a resize rescales the
    // same snowfall without causing viewport-boundary spawns or despawns.
    snow.advance(ImGui::GetIO().DeltaTime, size.x / scale, size.y / scale);
    for (const auto& flake : snow.flakes())
        d->AddCircleFilled({flake.x * size.x, flake.y * size.y}, flake.radius * scale,
                           IM_COL32(221, 241, 248, flake.opacity));
}

void Menu::draw_row(ImDrawList* d, const Row& row, float y, bool focused) {
    float height = row.table ? 35.f : 44.f;
    const bool immediate = !row.table && !row.back && row.choices.empty() &&
        (row.id == "resume" || row.id == "reset" || row.id == "stop" ||
         row.id == "quit" || row.id == "select-directory" || row.id == "retry-save" ||
         row.id == "cancel-save" || row.id == "confirm-discard-save");
    ImU32 accent = row.back ? IM_COL32(184, 203, 212, 255) : highlight;
    using Role = MenuPalette::Role;
    // Reuse the immediate-action classification for both color and chevrons.
    auto role = !row.enabled ? Role::Disabled : row.back ? Role::Back :
        immediate ? Role::Action : row.table || !row.choices.empty() ? Role::Setting : Role::Navigation;
    ImU32 fill = MenuPalette::row(role, focused);
    rect(d, 240, y, 800, height, fill, row.table ? 5 : 8);
    if (row.table) {
        player_badge(d, 255, y, height, unsigned(row.player), 14);
        boxed_text(d, 347, y, 448, height, row.label, 13, input.pads[row.player] ? ink : muted);
        battery_status(d, y, unsigned(row.player));
        if (row.enabled) {
            rect(d, 946, y + 3, 82, 29,
                 focused ? MenuPalette::move_focus : MenuPalette::move, 5);
            boxed_text(d, 965, y + 3, 38, 29, "Move", 12, focused ? highlight : ink);
            arrow(d, y, height, MenuArrow::Down, focused ? highlight : muted);
        }
        return;
    }
    float value_width = row.value.empty() ? 0 : std::min(390.f, text_width(row.value, 14));
    float label_x = 262, label_width = row.value.empty() ? 725.f : 710 - value_width;
    if (row.player >= 0) {
        float prefix_width = player_badge(d, label_x, y, height, unsigned(row.player), 17) + 10 / layout.x_scale;
        label_x += prefix_width; label_width -= prefix_width;
    } else if (!row.icon.empty()) {
        // Fixed screen-space slot/gap: portrait must not squash the artwork.
        auto origin = point(label_x, y + (height - 20) / 2);
        origin.x += 2 * scale;
        draw_menu_icon(d, row.icon, origin, 20 * scale, row.enabled && focused ? highlight : muted);
        float prefix_width = 36 / layout.x_scale;
        label_x += prefix_width; label_width -= prefix_width;
    }
    boxed_text(d, label_x, y, label_width, height,
               row.label, 17, row.enabled ? ink : muted, false);
    if (!row.value.empty())
        boxed_text(d, 992 - value_width, y, value_width, height, row.value, 14, focused ? accent : muted);
    if (!row.choices.empty()) arrow(d, y, height, MenuArrow::Down, accent);
    else if (row.back) arrow(d, y, height, MenuArrow::Left, focused ? accent : muted);
    else if (!immediate)
        arrow(d, y, height, MenuArrow::Right, focused ? accent : muted);
}

void Menu::ensure_visible(int index, int capacity, int pinned, int& scroll) const {
    if (index < pinned) return;
    int offset = index - pinned, visible = capacity - pinned;
    if (offset < scroll) scroll = offset;
    if (offset >= scroll + visible) scroll = offset - visible + 1;
}

void Menu::scrollbar(ImDrawList* d, float x, float top, float bottom, int visible, int total, int& scroll, int id) {
    if (total <= visible) return;
    float height = bottom - top, thumb = std::max(22.f, height * visible / total);
    float position = top + (height - thumb) * scroll / (total - visible);
    rect(d, x, top, 5, height, MenuPalette::scroll_track, 2);
    rect(d, x, position, 5, thumb, MenuPalette::scroll_thumb, 2);
    if (ImGui::IsMouseClicked(0) && hit(x - 5, top, 15, height)) dragging = id;
    if (dragging == id) {
        if (!ImGui::IsMouseDown(0)) dragging = 0;
        else {
            float y = (ImGui::GetIO().MousePos.y - oy) / scale;
            scroll = std::clamp(int(std::round((y - top - thumb / 2) / (height - thumb) * (total - visible))), 0, total - visible);
        }
    }
}

void Menu::draw() {
    row_bounds.clear(); choice_bounds.clear();
    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    update_layout();
    constexpr float description_top = 137, description_width = 800, menu_top = 190;
    auto* d = ImGui::GetBackgroundDrawList();
    draw_background(d);
    std::string status = core.loaded ? core.game.stem().string() + " · " + core_name(core.path) : "No game loaded";
    float width = std::min({1150.f, layout.right - layout.left - 100, text_width(status, 16, true)});
    float status_right = layout.right - 50;
    rect(d, status_right - width - 32, 24, width + 32, 41, IM_COL32(0, 0, 0, surface_alpha));
    //d->AddRect(point(1198 - width, 24), point(1230, 65), IM_COL32(60, 86, 107, 255), 8 * scale);
    boxed_text(d, status_right - width - 16, 24, width, 41, status, 16, ink, true);
    if (!trail.empty()) clipped_text(d, 240, 79, 800, trail, 11, muted);
    clipped_text(d, 240, 103, 800, title, 32, ink, true);
    if (!rows.empty()) {
        const auto& row = rows[selected_index()];
        auto key = row.id + row.description + location.category + std::to_string(int(location.page));
        if (key != ticker_key) { ticker_key = key; ticker_since = now(); }
        constexpr float description_size = 16;
        float length = text_width(row.description, description_size);
        float offset = DescriptionTicker::offset(now() - ticker_since, length - description_width);
        d->PushClipRect(point(240, description_top), point(240 + description_width, description_top + 41), true);
        text(d, 240 - offset, centered_text_y(description_top, 41, description_size),
             row.description, description_size, IM_COL32(185, 217, 221, 255));
        d->PopClipRect();
    }
    bool mouse_moved = std::abs(io.MousePos.x - previous_mouse.x) + std::abs(io.MousePos.y - previous_mouse.y) > 1;
    previous_mouse = io.MousePos;
    bool table = location.page == Page::Controllers;
    int pinned = !rows.empty() && rows[0].back ? 1 : 0;
    float start = table ? menu_top + 88 : menu_top + pinned * 50;
    float step = table ? 38.f : 50.f;
    int visible = std::max(1, int((layout.bottom - start + (table ? 3 : 6)) / step));
    int total = int(rows.size()) - pinned;
    location.scroll = std::clamp(location.scroll, 0, std::max(0, total - visible));
    if (!dropdown && reveal_selection) {
        ensure_visible(selected_index(), visible + pinned, pinned, location.scroll);
        reveal_selection = false;
    }
    if (!dropdown && hit(240, menu_top, 825, layout.bottom - menu_top) && io.MouseWheel != 0)
        location.scroll = std::clamp(location.scroll - int(io.MouseWheel * 3), 0, std::max(0, total - visible));
    std::optional<int> clicked;
    auto render_row = [&](int index, float y) {
        const auto& row = rows[index];
        auto first = point(240, y), last = point(1040, y + (row.table ? 35 : 44));
        row_bounds[row.id] = {first.x, first.y, last.x, last.y};
        if (!dropdown && hit(240, y, 800, row.table ? 35 : 44)) {
            if ((mouse_moved || ImGui::IsMouseClicked(0)) && row.focusable) location.selected = row.id;
            if (ImGui::IsMouseClicked(0) && row.enabled) clicked = index;
        }
        draw_row(d, row, y, row.id == location.selected);
    };
    if (pinned) render_row(0, menu_top);
    if (table) {
        text(d, 255, menu_top + 61, "PLAYER", 10, muted, true); text(d, 347, menu_top + 61, "CONTROLLER", 10, muted, true);
        text(d, 815, menu_top + 61, "BATTERY", 10, muted, true);
        text(d, 967, menu_top + 61, "MOVE", 10, muted, true);
    }
    for (int n = 0; n < visible && n + location.scroll < total; ++n)
        render_row(pinned + n + location.scroll, start + n * step);
    scrollbar(d, 1053, start, start + visible * step - (table ? 3 : 6), visible, total, location.scroll, 1);
    if (location.page == Page::Browser)
        clipped_text(d, 240, layout.bottom + 5, 800, location.directory.string(), 12, muted);
    if (dropdown) {
        auto& drop = *dropdown;
        int parent = selected_index();
        float parent_y = parent < pinned ? menu_top : start + (parent - pinned - location.scroll) * step;
        int count = int(drop.row.choices.size());
        int count_visible = std::min(5, count);
        float height = count_visible * 39.f + 12;
        float longest = 0;
        for (const auto& choice : drop.row.choices) {
            float indicator = choice.player >= 0 ? (2 * 14 * .35f + 7) / layout.x_scale :
                              choice.icon.empty() ? 0 : 30 / layout.x_scale;
            longest = std::max(longest, indicator + text_width(choice.label, 14));
        }
        // Match the label's actual font and reserve the existing padding,
        // checkmark and scrollbar gutter. Measure every option, not just the
        // visible/selected one, so scrolling cannot resize the popup.
        float w = std::min(800.f, std::ceil(longest + 65));
        float x = 1040 - w, y = std::min(parent_y + (table ? 38 : 47), layout.bottom - height);
        drop.bounds = {x, y, w, height};
        drop.scroll = std::clamp(drop.scroll, 0, count - count_visible);
        if (reveal_selection) {
            ensure_visible(drop.selected, count_visible, 0, drop.scroll);
            reveal_selection = false;
        }
        if (hit(x, y, w, height) && io.MouseWheel != 0)
            drop.scroll = std::clamp(drop.scroll - int(io.MouseWheel * 3), 0, count - count_visible);
        rect(d, x + 5, y + 7, w, height, MenuPalette::popup_shadow, 10);
        rect(d, x, y, w, height, MenuPalette::popup, 10);
        d->AddRect(point(x, y), point(x + w, y + height), MenuPalette::popup_border, 10 * scale);
        bool choose = false;
        for (int n = 0; n < count_visible; ++n) {
            int index = n + drop.scroll;
            float ry = y + 6 + n * 39;
            auto first = point(x + 6, ry), last = point(x + w - 16, ry + 37);
            choice_bounds[unsigned(index)] = {first.x, first.y, last.x, last.y};
            if (hit(x + 6, ry, w - 22, 37)) {
                if (mouse_moved || ImGui::IsMouseClicked(0)) drop.selected = index;
                if (ImGui::IsMouseClicked(0)) choose = true;
            }
            if (index == drop.selected) rect(d, x + 6, ry, w - 12, 37, MenuPalette::popup_focus, 6);
            const auto& choice = drop.row.choices[index];
            float indicator = choice.player >= 0 ? player_indicator(d, x + 18, ry, 37, unsigned(choice.player), 14) : 0;
            if (choice.player < 0 && !choice.icon.empty()) {
                draw_menu_icon(d, choice.icon, point(x + 18, ry + 9.5f), 18 * scale,
                               index == drop.selected ? highlight : ink);
                indicator = 30 / layout.x_scale;
            }
            boxed_text(d, x + 18 + indicator, ry, w - 65 - indicator, 37, choice.label, 14, index == drop.selected ? highlight : ink);
            if (index == drop.row.choice) {
                // The Lato-only bundle has no U+2713. Use the bundled vector,
                // keeping it centered and unsquashed in portrait layouts.
                auto center = point(x + w - 18, ry + 18.5f);
                draw_menu_icon(d, "check", {center.x - 8 * scale, center.y - 8 * scale}, 16 * scale, highlight);
            }
        }
        scrollbar(d, x + w - 10, y + 8, y + height - 8, count_visible, count, drop.scroll, 2);
        if (choose) select();
        else if (ImGui::IsMouseClicked(0) && !hit(x, y, w, height)) dropdown.reset();
    } else if (clicked) select();
}

void Menu::draw_notifications() {
    auto policy = settings.value("core_notifications").get<std::string>();
    core.set_notification_level(policy);
    auto minimum = core_notification_threshold(policy);
    std::erase_if(notifications, [minimum](const auto& n) { return n.from_core && unsigned(n.level) < minimum; });
    auto& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return;
    update_layout();
    double time = now();
    std::erase_if(notifications, [time](const auto& n) { return n.expires <= time; });
    // Do not clear pending messages on unload: a core may stop precisely to
    // explain a load error. Their display lifetime begins when the UI gets them.
    for (auto& message : core.take_notifications()) {
        double fps = std::isfinite(core.av.timing.fps) && core.av.timing.fps > 0 ? core.av.timing.fps : 60;
        double duration = message.frame_duration ? message.duration / fps : message.duration / 1000.0;
        // Live OSDs often request only a few milliseconds because they expect
        // continuous refresh. Changed values need a readable transient lifetime.
        if (message.status_update()) duration = std::max(duration, 2.0);
        Notification notification{core_message_prefix(message.level) + message.text,
                                  message.level >= RETRO_LOG_WARN, time + duration};
        notification.from_core = true;
        notification.status_update = message.status_update();
        notification.priority = message.priority;
        notification.level = message.level;
        enqueue_notification(std::move(notification));
    }
    auto* d = ImGui::GetForegroundDrawList();
    std::vector<Notification*> ordered;
    for (auto it = notifications.rbegin(); it != notifications.rend(); ++it) {
        it->visible = false;
        ordered.push_back(&*it);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* a, const auto* b) { return a->priority > b->priority; });
    float bottom = layout.viewport_bottom - 26;
    float top = -layout.oy / scale + 24;
    float x = layout.left + 32;
    float max_width = std::min(1100.f, layout.right - layout.left - 64);
    constexpr float text_size = 13;
    auto face = text_font(text_size, true);
    for (auto* notification : ordered) {
        auto& n = *notification;
        if (bottom - top < 44) break;
        // Reserve the complete badge before clipping an unusually long device
        // name. Never infer slot metadata from arbitrary notification text.
        float badge_width = n.player >= 0 ?
            player_badge_width(unsigned(n.player), text_size) + 10 / layout.x_scale : 0;
        float width = std::clamp(badge_width + text_width(n.text, text_size, true) + 40,
                                 std::min(300.f, max_width), max_width);
        float wrap = (width - 36 - badge_width) * scale * layout.x_scale;
        auto measured = face->CalcTextSizeA(text_size * scale, FLT_MAX, wrap, n.text.c_str());
        float height = std::max(44.f, measured.y / scale + 24);
        height = std::min(height, bottom - top);
        float y = bottom - height;
        auto first = point(x, y), last = point(x + width, bottom);
        n.bounds = {first.x, first.y, last.x, last.y};
        n.line_count = std::max(1u, unsigned(std::ceil(measured.y / (text_size * scale))));
        n.visible = true;
        rect(d, x, y, width, height, n.error ? MenuPalette::error : MenuPalette::notice);
        d->AddRect(first, last, n.error ? MenuPalette::error_border : MenuPalette::notice_border, 8 * scale);
        if (n.player >= 0) player_badge(d, x + 18, y, height, unsigned(n.player), text_size);
        // Use the same font, pixel alignment and centered block layout for
        // frontend and core messages, including wrapped/multiline text.
        auto position = point(x + 18 + badge_width, y), end = point(x + width - 18, bottom);
        position.y = std::round(first.y + std::max(0.f, (last.y - first.y - measured.y) / 2));
        n.text_bounds = {position.x, position.y, position.x + measured.x, position.y + measured.y};
        d->PushClipRect({position.x, first.y}, end, true);
        d->AddText(face, text_size * scale, position, ink, n.text.c_str(), nullptr, wrap);
        d->PopClipRect();
        bottom = y - 9;
    }
}
