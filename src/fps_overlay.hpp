#pragma once
#include "geometry.hpp"
#include <imgui.h>
#include <cfloat>
#include <string_view>

struct FpsOverlayLayout {
    ImVec2 position{}, size{}, text_position{}, text_size{};
    float font_size = 0, scale = 0;
};

inline FpsOverlayLayout draw_fps_overlay(std::string_view text) {
    FpsOverlayLayout result;
    const auto& io = ImGui::GetIO();
    if (text.empty() || io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) return result;
    result.scale = MenuLayout::fit(io.DisplaySize.x, io.DisplaySize.y).scale;
    const float margin = 10 * result.scale;
    const ImVec2 padding{8 * result.scale, 6 * result.scale};
    auto* font = ImGui::GetFont();
    result.font_size = 17 * result.scale;
    auto measure = [&] {
        return font->CalcTextSizeA(result.font_size, FLT_MAX, 0, text.data(), text.data() + text.size());
    };
    result.text_size = measure();
    // A pathological counter value must still fit the viewport. Ordinary
    // values retain the reference 17-unit font, without double-applying DPI
    // through the atlas's baked FontSize.
    const float available_width = io.DisplaySize.x - 2 * (margin + padding.x) - 1;
    const float available_height = io.DisplaySize.y - 2 * (margin + padding.y) - 1;
    if (available_width <= 0 || available_height <= 0) return {};
    float fit = std::min({1.f, available_width / std::max(1.f, result.text_size.x),
                         available_height / std::max(1.f, result.text_size.y)});
    if (fit < 1) { result.font_size *= fit; result.text_size = measure(); }
    result.position = {margin, margin};
    result.size = {std::ceil(result.text_size.x) + 2 * padding.x,
                   std::ceil(result.text_size.y) + 2 * padding.y};
    result.text_position = {margin + padding.x, margin + padding.y};
    const ImVec2 end{result.position.x + result.size.x, result.position.y + result.size.y};
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(result.position, end, IM_COL32(0, 0, 0, 175), 6 * result.scale);
    draw->PushClipRect(result.position, end, true);
    draw->AddText(font, result.font_size, result.text_position, IM_COL32_WHITE,
                  text.data(), text.data() + text.size());
    draw->PopClipRect();
    return result;
}
