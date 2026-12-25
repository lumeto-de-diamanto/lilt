#include "geometry.hpp"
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
            check(menu.x_scale > 0 && menu.scale > 0, "menu has a non-positive scale");
            check(near(menu.x(menu.left), 0) && near(menu.x(menu.right), width) &&
                  near(menu.y(menu.viewport_bottom), height), "screen anchors do not match viewport");
        }
        std::cout << "PASS: video fit, base geometry, rotation, portrait/ultrawide menus and screen anchors\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Geometry test: " << e.what() << '\n'; return 1;
    }
}
