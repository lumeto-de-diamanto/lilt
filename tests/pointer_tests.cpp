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

        MotionPointer motion;
        motion.center(.5f, .75f);
        check(!motion.advance({-.01f, .01f}, .016) && motion.x == .5f && motion.y == .75f, "gyro deadzone");
        check(motion.advance({-1, 1}, .02) && motion.x > .5f && motion.y < .75f, "gyro turn/pitch directions");
        auto x = motion.x, y = motion.y;
        check(!motion.advance({1, 1}, 2) && motion.x == x && motion.y == y, "gyro pause gap");
        for (double time : {0., -1., std::numeric_limits<double>::infinity()})
            check(!motion.advance({1, 1}, time) && motion.x == x && motion.y == y, "invalid gyro interval");
        for (unsigned axis = 0; axis < 2; ++axis) {
            std::array<float, 2> invalid{1, 1};
            invalid[axis] = std::numeric_limits<float>::quiet_NaN();
            check(!motion.advance(invalid, .02) && motion.x == x && motion.y == y, "invalid gyro rate");
        }
        check(motion.advance({1, 0}, .02) && motion.x < x && motion.y == y,
              "positive turn must move left without vertical motion");
        MotionPointer split, whole;
        split.center(.5f, .5f); whole.center(.5f, .5f);
        for (unsigned i = 0; i < 4; ++i) split.advance({1, 1}, .01);
        whole.advance({1, 1}, .04);
        check(std::abs(split.x - whole.x) < .00001f && std::abs(split.y - whole.y) < .00001f,
              "gyro sensitivity depends on frame rate");
        for (float sensitivity : {.25f, .5f, 1.f, 2.f, 4.f}) {
            motion.center(.5f, .5f);
            motion.advance({-1, 1}, .02, {sensitivity, sensitivity});
            check(std::abs(motion.x - (.5f + .98f * .02f * .8f * sensitivity)) < .000001f &&
                  std::abs(motion.y - (.5f - .98f * .02f * .8f * sensitivity)) < .000001f,
                  "gyro sensitivity multiplier");
            auto x = motion.x, y = motion.y;
            check(!motion.advance({-.01f, .01f}, .02, {sensitivity, sensitivity}) && motion.x == x && motion.y == y,
                  "sensitivity changed the gyro deadzone");
        }
        auto unchanged = motion.state(false);
        for (unsigned axis = 0; axis < 2; ++axis)
            for (float invalid : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                                   std::numeric_limits<float>::quiet_NaN()}) {
                std::array<float, 2> sensitivity{1, 1}; sensitivity[axis] = invalid;
                check(!motion.advance({1, 1}, .02, sensitivity) && motion.state(false).x == unchanged.x &&
                      motion.state(false).y == unchanged.y, "invalid axis gyro sensitivity");
            }
        motion.center(.5f, .5f);
        motion.advance({-1, 1}, .02, {2, .5f});
        check(std::abs(motion.x - (.5f + .98f * .02f * .8f * 2)) < .000001f &&
              std::abs(motion.y - (.5f - .98f * .02f * .8f * .5f)) < .000001f, "gyro axes not independent");
        split.center(.5f, .5f); whole.center(.5f, .5f);
        split.advance({1, 1}, .2); whole.advance({1, 1}, .05);
        check(split.x == whole.x && split.y == whole.y, "gyro dt cap");
        motion.advance({-1000, 1000}, .05);
        check(motion.state(true).x == 32766 && motion.state(true).y == -32767 &&
              motion.state(true).pressed && !motion.state(true).offscreen, "gyro bounds");
        motion.center(.5f, .5f);
        check(motion.state(false).x == 0 && motion.state(false).y == 0 && !motion.state(false).pressed, "gyro recenter/release");
        check(!motion.advance({}, .05, {1, 1}, {.1f, -.1f}), "pointer stick deadzone");
        motion.center(.55f, .45f);
        check(motion.advance({}, .05, {4, .25f}, {-1, 1}) &&
              std::abs(motion.x - .5f) < .000001f && std::abs(motion.y - .5f) < .000001f,
              "pointer stick could not steer back to center independently of gyro sensitivity");
        motion.advance({}, .05, {1, 1}, {1, 0});
        auto parked = motion.state(false);
        check(!motion.advance({}, .05) && motion.state(false).x == parked.x &&
              motion.state(false).y == parked.y, "releasing pointer stick snapped cursor");
        motion.center(.5f, .5f);
        motion.advance({-1, 1}, .02, {2, .5f}, {1, -1});
        check(std::abs(motion.x - (.5f + .02f * (.98f * .8f * 2 + 1))) < .000001f &&
              std::abs(motion.y - (.5f - .02f * (.98f * .8f * .5f + 1))) < .000001f,
              "gyro and joystick did not move the same cursor");
        split.center(.5f, .5f); whole.center(.5f, .5f);
        for (unsigned i = 0; i < 4; ++i) split.advance({}, .01, {1, 1}, {.5f, -.5f});
        whole.advance({}, .04, {1, 1}, {.5f, -.5f});
        check(std::abs(split.x - whole.x) < .000001f && std::abs(split.y - whole.y) < .000001f,
              "pointer stick depends on core frame rate");
        parked = motion.state(false);
        check(!motion.advance({}, 2, {1, 1}, {1, 1}) && motion.state(false).x == parked.x &&
              motion.state(false).y == parked.y, "pointer stick jumped after a pause gap");
        check(!motion.advance({}, .02, {1, 1}, {std::numeric_limits<float>::quiet_NaN(), 0}) &&
              motion.state(false).x == parked.x && motion.state(false).y == parked.y, "invalid pointer stick input");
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
                        const auto& primary = ds.regions[0];
                        auto center = ds.to_display(primary.x + primary.width / 2, primary.y + primary.height / 2);
                        motion.center(center.first, center.second);
                        check(ds.accepts(motion.state(true)), "gyro center outside visible touch region");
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
