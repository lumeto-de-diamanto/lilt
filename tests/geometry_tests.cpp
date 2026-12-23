#include "geometry.hpp"
#include "menu_icons.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
#include <utility>
#include <vector>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static bool near(float a, float b) { return std::abs(a - b) < .02f; }

int main() {
    try {
        auto portrait = fit_video(720, 1080, 0, 256, 384, 512, 384);
        check(near(portrait.aspect, 2.f / 3) && near(portrait.width, 720) && near(portrait.height, 1080),
              "unspecified aspect must use base geometry, not upscaled frame dimensions");
        auto corrected = fit_video(1280, 720, 4.f / 3, 256, 224, 512, 448);
        check(near(corrected.width, 960) && near(corrected.height, 720) && near(corrected.x, 160),
              "explicit pixel-aspect correction lost");
        auto wide = fit_video(2560, 1600, -1, 768, 432, 768, 432);
        check(near(wide.y, 80) && near(wide.height, 1440), "16:9 on 16:10 must not be stretched or cropped");
        auto no_base = fit_video(720, 1080, 0, 0, 0, 256, 384);
        check(near(no_base.aspect, 2.f / 3), "missing base geometry fallback");
        auto ds_rotated = fit_video(720, 1080, 1.5f, 256, 384, 256, 384, 1, true);
        check(near(ds_rotated.width, 720) && near(ds_rotated.height, 480),
              "melonDS DS advertised aspect was rotated twice");
        auto rotated_fallback = fit_video(720, 1080, 0, 256, 384, 256, 384, 1, true);
        check(near(rotated_fallback.height, 480), "fallback dimensions must still rotate");
        auto invalid = fit_video(720, 1080, std::numeric_limits<float>::quiet_NaN(), 256, 384, 512, 384);
        check(near(invalid.aspect, 2.f / 3), "non-finite aspect fallback");
        check(fit_video(0, 1080, 1, 1, 1, 1, 1).width == 0 &&
              fit_video(720, 1080, 0, 0, 0, 0, 0).height == 0, "invalid dimensions not rejected");

        const std::vector<std::pair<float, float>> sizes{
            {1280, 720}, {1280, 800}, {720, 1080}, {1080, 1620}, {720, 1280},
            {600, 1200}, {720, 720}, {3840, 2160}, {2160, 3840}, {2560, 1080}};
        for (const auto& [width, height] : sizes) {
            for (float aspect : {2.f / 3, 4.f / 3, 16.f / 9, 8.f / 3})
                for (unsigned rotation = 0; rotation < 4; ++rotation) {
                    auto video = fit_video(width, height, aspect, 256, 384, 512, 384, rotation);
                    check(video.width > 0 && video.height > 0 && video.x >= -.01f && video.y >= -.01f &&
                          video.x + video.width <= width + .01f && video.y + video.height <= height + .01f,
                          "game rectangle outside viewport");
                    check(near(video.width, width) || near(video.height, height), "game fit left unnecessary space");
                    check(near(video.x * 2 + video.width, width) && near(video.y * 2 + video.height, height),
                          "game is not centered");
                    check(near(video.width / video.height, rotation & 1 ? 1 / aspect : aspect),
                          "rotation changed the game aspect incorrectly");
                }
            auto menu = MenuLayout::fit(width, height);
            auto down = menu_chevron(MenuArrow::Down, menu.scale * menu.x_scale, menu.scale);
            auto left = menu_chevron(MenuArrow::Left, menu.scale * menu.x_scale, menu.scale);
            auto right = menu_chevron(MenuArrow::Right, menu.scale * menu.x_scale, menu.scale);
            const std::array<MenuIconPoint, 3> original{{{-5 * menu.scale * menu.x_scale, -2.5f * menu.scale},
                                                       {0, 2.5f * menu.scale},
                                                       {5 * menu.scale * menu.x_scale, -2.5f * menu.scale}}};
            for (unsigned p = 0; p < down.size(); ++p) {
                check(near(down[p].x, original[p].x) && near(down[p].y, original[p].y),
                      "dropdown chevron path changed");
                check(near(left[p].x, -down[p].y) && near(left[p].y, down[p].x) &&
                      near(right[p].x, down[p].y) && near(right[p].y, -down[p].x),
                      "side chevrons are not exact rotations in screen coordinates");
                for (float density : {1.f, 1.5f, 2.f}) {
                    auto scaled = menu_chevron(MenuArrow::Right, menu.scale * menu.x_scale * density, menu.scale * density);
                    check(near(scaled[p].x, right[p].x * density) && near(scaled[p].y, right[p].y * density),
                          "chevron shape depends on pixel density");
                }
            }
            check(left[1].x < 0 && right[1].x > 0 && down[1].y > 0, "chevron points in the wrong direction");
            check(menu.x_scale >= .819f && menu.x_scale <= 1 && menu.scale > 0, "menu text compressed excessively");
            check(menu.x(240) >= 0 && menu.x(1040) <= width + .01f, "menu rows outside viewport");
            check(menu.y(24) >= 0 && menu.y(menu.bottom + 30) < height, "header/path outside viewport");
            check(near(menu.x(menu.left), 0) && near(menu.x(menu.right), width) &&
                  near(menu.y(menu.viewport_bottom), height), "screen anchors do not match viewport");
            check(menu.x(menu.right - 50) < width && menu.x(menu.left + 32) > 0,
                  "status/notification anchors outside viewport");
            float old_scale = std::min(width / 1280, height / 720);
            check(menu.scale >= old_scale - .001f, "adaptive menu made text smaller");
        }
        auto classic = MenuLayout::fit(1280, 720);
        check(classic.scale == 1 && classic.x_scale == 1 && classic.ox == 0 && classic.oy == 0 &&
              classic.bottom == 620, "landscape reference layout changed");
        auto menu_portrait = MenuLayout::fit(720, 1080);
        check(menu_portrait.scale > .8f && menu_portrait.bottom > 1000,
              "portrait menu still shrinks into a landscape canvas");
        std::cout << "PASS: video fit, base geometry, rotation, portrait/ultrawide menus and screen anchors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Geometry test: " << e.what() << '\n'; return 1;
    }
}
