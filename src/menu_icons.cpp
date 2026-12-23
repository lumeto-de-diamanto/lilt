#include "menu_icons.hpp"
#include "menu_icon_data.hpp"
#include <imgui.h>
#include <algorithm>
#include <cctype>
#include <vector>

namespace {
std::string core_id(std::string_view filename) {
    auto slash = filename.find_last_of("/\\");
    std::string result(filename.substr(slash == filename.npos ? 0 : slash + 1));
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    if (result.ends_with(".so")) result.resize(result.size() - 3);
    return result;
}

template<size_t N>
std::string_view lookup(const menu_icon_data::Mapping (&mapping)[N],
                        std::string_view core, std::string_view key, std::string_view fallback) {
    for (const auto& item : mapping)
        if (item.core == core && item.key == key) return item.icon;
    return fallback;
}
}

std::string_view menu_frontend_icon(std::string_view key) {
    return lookup(menu_icon_data::frontend, "", key, "");
}

std::string_view menu_option_icon(std::string_view filename, std::string_view key) {
    return lookup(menu_icon_data::options, core_id(filename), key, "adjustments");
}

std::string_view menu_category_icon(std::string_view filename, std::string_view key) {
    return lookup(menu_icon_data::categories, core_id(filename), key, "adjustments");
}

bool menu_has_icon(std::string_view name) {
    for (const auto& glyph : menu_icon_data::glyphs)
        if (glyph.name == name) return true;
    return false;
}

void draw_menu_icon(ImDrawList* draw, std::string_view name, const ImVec2& origin,
                    float size, unsigned color) {
    if (size <= 0 || !(color & IM_COL32_A_MASK)) return;
    const auto* found = std::find_if(std::begin(menu_icon_data::glyphs), std::end(menu_icon_data::glyphs),
                                    [&](const auto& glyph) { return glyph.name == name; });
    if (found == std::end(menu_icon_data::glyphs)) return;
    const float scale = size / 24;
    std::vector<ImVec2> vertices;
    for (unsigned n = found->first; n < found->first + found->count; ++n) {
        const auto& contour = menu_icon_data::contours[n];
        vertices.clear();
        vertices.reserve(contour.count);
        for (unsigned p = contour.first; p < contour.first + contour.count; ++p) {
            const auto& point = menu_icon_data::points[p];
            vertices.push_back({origin.x + point.x * scale, origin.y + point.y * scale});
        }
        if (contour.stroke == 0) {
            // The generator normalizes winding after SVG transforms.
            draw->AddConcavePolyFilled(vertices.data(), int(vertices.size()), color);
        } else {
            float stroke = contour.stroke * scale;
            draw->AddPolyline(vertices.data(), int(vertices.size()), color, 0, stroke);
            draw->AddCircleFilled(vertices.front(), stroke / 2, color);
            draw->AddCircleFilled(vertices.back(), stroke / 2, color);
        }
    }
}
