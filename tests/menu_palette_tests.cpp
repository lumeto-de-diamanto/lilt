#include "menu_palette.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

using Color = std::array<double, 3>;
static Color rgb(ImU32 color) {
    return {double((color >> IM_COL32_R_SHIFT) & 255), double((color >> IM_COL32_G_SHIFT) & 255),
            double((color >> IM_COL32_B_SHIFT) & 255)};
}
static double alpha(ImU32 color) { return double((color >> IM_COL32_A_SHIFT) & 255) / 255; }
static Color over(ImU32 color, Color background) {
    auto result = rgb(color);
    for (unsigned n = 0; n < result.size(); ++n)
        result[n] = result[n] * alpha(color) + background[n] * (1 - alpha(color));
    return result;
}
static double luminance(Color color) {
    for (auto& channel : color) {
        channel /= 255;
        channel = channel <= .04045 ? channel / 12.92 : std::pow((channel + .055) / 1.055, 2.4);
    }
    return .2126 * color[0] + .7152 * color[1] + .0722 * color[2];
}
static double contrast(Color a, Color b) {
    double x = luminance(a), y = luminance(b);
    return (std::max(x, y) + .05) / (std::min(x, y) + .05);
}
static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        using namespace MenuPalette;
        constexpr std::array roles{Role::Navigation, Role::Setting, Role::Action, Role::Back, Role::Disabled};
        const Color ink{229, 240, 244}, muted{147, 173, 185}, highlight = rgb(accent);
        // Include black/white gameplay behind the existing translucent menu
        // overlay, plus the unloaded background. Do not assume opaque surfaces.
        for (Color background : {Color{5, 12, 35}, over(IM_COL32(8, 20, 63, 163), {0, 0, 0}),
                                 over(IM_COL32(8, 20, 63, 163), {255, 255, 255})}) {
            for (auto role : roles) {
                auto idle = row(role, false), focused = row(role, true);
                check(alpha(idle) == surface_alpha / 255., "idle surface lost translucency");
                check(alpha(focused) == 1, "focused surface must suppress distracting background detail");
                for (auto fill : {idle, focused})
                    check(contrast(role == Role::Disabled ? muted : ink, over(fill, background)) >= 4.5,
                          "row label contrast below 4.5:1");
                if (role != Role::Disabled)
                    check(contrast(over(idle, background), rgb(focused)) >= 1.5, "focus too similar to idle");
                check(contrast(muted, over(idle, background)) >= 3, "secondary text/icon contrast below 3:1");
            }
            for (auto a : roles) for (auto b : roles)
                if (a != b) check(row(a, false) != row(b, false), "idle roles share a color");
            for (auto role : {Role::Navigation, Role::Setting})
                check(contrast(highlight, rgb(row(role, true))) >= 4.5, "selected value contrast below 4.5:1");
            check(contrast(ink, over(popup, background)) >= 4.5, "popup label contrast below 4.5:1");
        }
        check(alpha(popup) == popup_alpha / 255., "popup lost translucency");
        check(contrast(highlight, rgb(popup_focus)) >= 4.5, "selected popup label contrast below 4.5:1");
        check(contrast(rgb(popup), rgb(popup_focus)) >= 1.5, "popup selection too similar to its panel");
        check(contrast(ink, rgb(notice)) >= 4.5 && contrast(ink, rgb(error)) >= 4.5,
              "notification text contrast below 4.5:1");
        check(notice != error && notice_border != error_border, "notification severity is indistinguishable");
        std::cout << "PASS: menu role colors, focus, translucency and text contrast\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
