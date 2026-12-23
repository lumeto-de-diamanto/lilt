#include "pointer.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static bool near(float a, float b) { return std::abs(a - b) < .03f; }

int main() {
    try {
        auto view = fit_video(2560, 1600, 2.f / 3, 256, 384, 256, 384);
        auto p = pointer_in_view(view.x + view.width / 2, 800, view, true);
        check(p.x == 0 && p.y == 0 && p.pressed && !p.offscreen, "pointer center");
        p = pointer_in_view(0, 800, view, true);
        check(p.x == -32767 && p.y == 0 && !p.pressed && p.offscreen, "pillarbox must not touch");
        p = pointer_in_view(view.x + view.width, 800, view, true);
        check(p.x == 32767 && !p.pressed && p.offscreen, "right edge must not overflow");
        p = pointer_in_view(view.x, 0, view, true);
        check(p.x == -32767 && p.y == -32767 && p.pressed, "top-left coordinates");
        check(!pointer_in_view(1, 1, {}, true).pressed, "empty viewport");
        check(!pointer_in_view(std::numeric_limits<float>::quiet_NaN(), 1, view, true).pressed, "NaN mouse");
        auto landscape = fit_video(1280, 720, 8.f / 3, 512, 192, 512, 192);
        check(!pointer_in_view(640, 0, landscape, true).pressed, "letterbox must not touch");

        DsTouchLayout ds;
        ds.enabled = true;
        std::map<std::string, std::string> options{{"melonds_number_of_screen_layouts", "1"}};
        for (const char* layout : {"top-bottom", "bottom-top", "left-right", "right-left", "bottom",
                                  "hybrid-top", "hybrid-bottom", "flipped-hybrid-top", "flipped-hybrid-bottom",
                                  "rotate-left", "rotate-right", "upside-down"}) {
            options["melonds_screen_layout1"] = layout;
            for (const char* ratio : {"2", "3"})
                for (const char* gap : {"0", "32", "126"})
                    for (const char* small : {"both", "one"}) {
                        options["melonds_hybrid_ratio"] = ratio; options["melonds_screen_gap"] = gap;
                        options["melonds_hybrid_small_screen"] = small;
                        ds.configure(options);
                        check(ds.region_count > 0, "known layout has no touch region");
                        for (float y : {0.f, .25f, .5f, .75f, 1.f})
                            for (float x : {0.f, .25f, .5f, .75f, 1.f}) {
                                const auto& region = ds.regions[0];
                                auto position = ds.to_display(region.x + region.width * (.5f + x * 255) / 256,
                                                              region.y + region.height * (.5f + y * 191) / 192);
                                PointerState mouse{pointer_axis(position.first), pointer_axis(position.second), true, false};
                                check(ds.accepts(mouse), "mouse position left touch region");
                                auto [tx, ty] = ds.from_display((mouse.x + 32767.f) / 65534,
                                                               (mouse.y + 32767.f) / 65534);
                                float native_x = (tx - region.x) * 256 / region.width;
                                float native_y = (ty - region.y) * 192 / region.height;
                                check(near(native_x, .5f + x * 255) && near(native_y, .5f + y * 191),
                                      "mouse coordinates/rotation changed DS position");
                            }
                    }
        }
        options = {{"melonds_screen_layout1", "top-bottom"}, {"melonds_number_of_screen_layouts", "2"},
                   {"melonds_screen_layout2", "left-right"}, {"melonds_screen_gap", "32"}};
        ds.configure(options);
        check(!ds.accepts({0, -16384, true, false}), "top screen must not touch");
        auto gap = ds.to_display(128, 208);
        check(!ds.accepts({pointer_axis(gap.first), pointer_axis(gap.second), true, false}), "screen gap must not touch");
        ds.finish_frame(true);
        check(ds.index == 1 && ds.name == "left-right", "cycle layout rising edge");
        ds.finish_frame(true);
        check(ds.index == 1, "held cycle button repeated");
        ds.configure(options);
        check(ds.index == 1, "options reset live layout index");
        options["melonds_number_of_screen_layouts"] = "1";
        ds.configure(options);
        check(ds.index == 0, "layout count reduction did not clamp index");
        ds.finish_frame(false);
        for (const char* name : {"top", "unknown-layout"}) {
            options["melonds_screen_layout1"] = name; ds.configure(options);
            check(!ds.accepts({0, 0, true, false}),
                  "hidden/unknown touch screen must not guess");
        }
        std::cout << "PASS: pointer fitting/borders, DS layouts/gaps/rotation, mouse coverage and layout cycling\n";
    } catch (const std::exception& error) {
        std::cerr << "Pointer test: " << error.what() << '\n'; return 1;
    }
}
