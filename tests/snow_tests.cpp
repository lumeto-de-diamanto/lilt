#include "snow.hpp"
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static bool near(float a, float b) { return std::abs(a - b) < .002f; }

static void snowfall(float width, float height) {
    Snowfield snow(12345);
    snow.advance(0, width, height);
    auto initial = snow.flakes();
    // Project-head tuning: 480 flakes, half the old radius (quarter the area).
    // Keep independent expected values rather than deriving them from the implementation.
    check(initial.size() == 480, "approved 480-particle count changed");
    check(near(Snowfield::size_scale, .5f), "approved half-radius scale changed");
    check(near(Snowfield::min_radius, .25f) && near(Snowfield::max_radius, 2.75f),
          "approved radius bounds changed");
    float smallest = Snowfield::max_radius, largest = 0;
    unsigned occupied[16]{};
    for (const auto& f : initial) {
        smallest = std::min(smallest, f.radius); largest = std::max(largest, f.radius);
        int x = std::clamp(int(f.x * 4), 0, 3);
        int y = std::clamp(int(f.y * 4), 0, 3);
        ++occupied[y * 4 + x];
        check(f.radius >= Snowfield::min_radius && f.radius <= Snowfield::max_radius, "radius range");
        check(near(f.speed, 55 + f.radius / Snowfield::size_scale * 32), "particle speed changed with size scaling");
        check(f.speed > 70, "snow is still too slow");
    }
    check(smallest < .6f * Snowfield::size_scale && largest > 5 * Snowfield::size_scale, "size range not represented");
    check(std::count_if(std::begin(occupied), std::end(occupied), [](auto n) { return n > 0; }) >= 14,
          "initial snowfall is clustered at an entry edge");
    Snowfield other(67890);
    other.advance(0, width, height);
    check(initial[0].x != other.flakes()[0].x && initial[0].y != other.flakes()[0].y,
          "different seeds produced the same pattern");

    unsigned top = 0, left = 0;
    for (unsigned frame = 0; frame < 7200; ++frame) {
        auto before = snow.flakes();
        snow.advance(1.f / 60, width, height);
        for (size_t i = 0; i < before.size(); ++i) {
            const auto& old = before[i];
            const auto& f = snow.flakes()[i];
            float x = old.x + old.speed * Snowfield::drift_x / (width * 60);
            float y = old.y + old.speed * Snowfield::drift_y / (height * 60);
            bool exited = x > 1 + Snowfield::normalized_edge(old.radius) ||
                          y > 1 + Snowfield::normalized_edge(old.radius);
            if (exited) {
                // Normalized margins come from the 720 px minimum logical viewport.
                check(x * width - old.radius > width || y * height - old.radius > height,
                      "despawned before fully off-screen");
                check(f.x + f.radius / width < 0 || f.y + f.radius / height < 0,
                      "spawned on-screen");
                check(f.x != old.x && f.y != old.y && f.radius != old.radius,
                      "flake wrapped instead of being randomized");
                if (f.y < -f.radius / height) ++top;
                else if (f.x < -f.radius / width) ++left;
            } else {
                check(near(f.x, x) && near(f.y, y), "flake jumped or wrapped before leaving viewport");
                check(f.radius == old.radius && f.opacity == old.opacity, "visible flake changed appearance");
                // Convert normalized displacement back to logical pixels before checking drift.
                check(near(((f.x - old.x) * width) / ((f.y - old.y) * height),
                           Snowfield::drift_x / Snowfield::drift_y),
                      "drift is not 30 degrees from vertical");
            }
        }
    }
    check(top > 100 && left > 100, "both upstream edges must receive snow");
}

static void resizing() {
    // Like a shader UV field, resizing rescales the exact same flakes. No flake
    // is spawned, despawned, or re-randomized by a viewport size change.
    Snowfield snow(12345);
    snow.advance(0, 1280, 720);
    snow.advance(1.f / 60, 1280, 720);
    const auto before = snow.flakes();
    for (auto [width, height] : {std::array<float, 2>{1920, 1080}, {640, 360}, {3840, 540}, {720, 1280}}) {
        snow.advance(0, width, height);
        for (size_t i = 0; i < before.size(); ++i) {
            const auto& old = before[i];
            const auto& f = snow.flakes()[i];
            check(f.x == old.x && f.y == old.y && f.radius == old.radius &&
                  f.speed == old.speed && f.opacity == old.opacity,
                  "resize moved or respawned snow");
        }
    }
    // The same normalized coordinates also continue at the new logical scale.
    snow.advance(0, 1280, 720);
    snow.advance(1.f / 60, 1280, 720);
    for (size_t i = 0; i < before.size(); ++i) {
        const auto& old = before[i];
        const auto& f = snow.flakes()[i];
        float x = old.x + old.speed * Snowfield::drift_x / (1280 * 60);
        float y = old.y + old.speed * Snowfield::drift_y / (720 * 60);
        if (old.x <= 1 + Snowfield::normalized_edge(old.radius) &&
            old.y <= 1 + Snowfield::normalized_edge(old.radius) &&
            x <= 1 + Snowfield::normalized_edge(old.radius) &&
            y <= 1 + Snowfield::normalized_edge(old.radius))
            check(near(f.x, x) && near(f.y, y), "resize roundtrip changed snow trajectory");
    }
}

int main() {
    try {
        snowfall(1280, 720);
        snowfall(1280, 800); // No popping at the centered menu's top/bottom margins.
        snowfall(2560, 720); // Or at its side margins.
        resizing();
        Snowfield normal(321), stalled(321);
        normal.advance(0, 1280, 720); stalled.advance(0, 1280, 720);
        normal.advance(.05f, 1280, 720); stalled.advance(10, 1280, 720);
        for (size_t i = 0; i < normal.flakes().size(); ++i)
            check(normal.flakes()[i].x == stalled.flakes()[i].x &&
                  normal.flakes()[i].y == stalled.flakes()[i].y, "stall caused a visible leap");
        std::cout << "PASS: random snow, size/speed range, drift, off-screen recycling and resize-stable UV field\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Snow test: " << e.what() << '\n'; return 1;
    }
}
