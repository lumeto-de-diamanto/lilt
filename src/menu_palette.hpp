#pragma once
#include <imgui.h>

// Color carries hierarchy, not player identity. Keep controller/battery status
// colors independent, and keep the snow visible through idle menu surfaces.
namespace MenuPalette {
constexpr unsigned surface_alpha = 215, popup_alpha = 235;
constexpr ImU32 accent = IM_COL32(124, 220, 244, 255);
enum class Role { Navigation, Setting, Action, Back, Disabled };

constexpr ImU32 row(Role role, bool focused) {
    switch (role) {
        case Role::Navigation:
            return focused ? IM_COL32(16, 88, 118, 255) : IM_COL32(21, 39, 71, surface_alpha);
        case Role::Setting:
            return focused ? IM_COL32(16, 88, 118, 255) : IM_COL32(12, 43, 61, surface_alpha);
        case Role::Action:
            return focused ? IM_COL32(68, 106, 128, 255) : IM_COL32(51, 71, 90, surface_alpha);
        case Role::Back:
            return focused ? IM_COL32(69, 82, 96, 255) : IM_COL32(36, 43, 53, surface_alpha);
        case Role::Disabled:
            return focused ? IM_COL32(36, 45, 59, 255) : IM_COL32(25, 32, 43, surface_alpha);
    }
    return 0;
}

constexpr ImU32 popup = IM_COL32(35, 57, 78, popup_alpha),
                popup_border = IM_COL32(103, 156, 181, 255),
                popup_focus = IM_COL32(16, 88, 118, 255),
                popup_shadow = IM_COL32(0, 0, 0, 96),
                move = row(Role::Action, false),
                move_focus = IM_COL32(12, 65, 88, 255),
                scroll_track = IM_COL32(30, 46, 65, 255),
                scroll_thumb = IM_COL32(105, 201, 221, 255),
                notice = IM_COL32(12, 58, 78, 255),
                notice_border = accent,
                error = IM_COL32(40, 67, 99, 255),
                error_border = IM_COL32(229, 240, 244, 255);
}
