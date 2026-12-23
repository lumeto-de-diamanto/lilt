#pragma once
#include <array>
#include <string>
#include <string_view>

struct ImDrawList;
struct ImVec2;

// Exact core/category/option IDs; meanings follow docs/ICON_GUIDE.md.
// Unknown options/categories stay neutral.
std::string_view menu_frontend_icon(std::string_view key);
std::string_view menu_option_icon(std::string_view core_filename, std::string_view key);
std::string_view menu_category_icon(std::string_view core_filename, std::string_view key);
bool menu_has_icon(std::string_view name);
void draw_menu_icon(ImDrawList*, std::string_view name, const ImVec2& top_left,
                    float size, unsigned color);

enum class MenuArrow { Left, Right, Down };
struct MenuIconPoint { float x, y; };

// The original dropdown's two-stroke vector path. Rotate after applying the
// layout scale so every direction has identical proportions, even in portrait.
inline std::array<MenuIconPoint, 3> menu_chevron(MenuArrow direction, float x_scale, float y_scale) {
    std::array<MenuIconPoint, 3> points{{{-5 * x_scale, -2.5f * y_scale},
                                      {0, 2.5f * y_scale},
                                      {5 * x_scale, -2.5f * y_scale}}};
    for (auto& p : points) {
        if (direction == MenuArrow::Left) p = {-p.y, p.x};
        else if (direction == MenuArrow::Right) p = {p.y, -p.x};
    }
    return points;
}
