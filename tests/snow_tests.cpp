#include "snow.hpp"
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }

static void resizing(float width, float height) {
    Snowfield snow(12345);
    snow.advance(0, width, height);
    auto before = snow.flakes();
    for (auto size : {std::array<float, 2>{1920, 1080}, {720, 1280}, {2560, 720}, {640, 360}}) {
        snow.advance(0, size[0], size[1]);
        for (const auto& old : before) {
            if (old.x <= 0 || old.x >= 1 || old.y <= 0 || old.y >= 1) continue;
            check(std::any_of(snow.flakes().begin(), snow.flakes().end(), [&](const auto& current) {
                return std::abs(old.x - current.x) < .0001f && std::abs(old.y - current.y) < .0001f;
            }), "resizing made a visible flake jump");
        }
    }
    for (unsigned frame = 0; frame < 1200; ++frame) {
        snow.advance(1.f / 60, width, height);
        for (const auto& flake : snow.flakes())
            check(std::isfinite(flake.x) && std::isfinite(flake.y) && std::isfinite(flake.radius) &&
                  flake.radius > 0 && flake.opacity <= 255, "animation produced invalid drawing data");
    }
}

int main() {
    try {
        for (auto size : {std::array<float, 2>{1280, 720}, {1280, 800}, {2560, 720}, {720, 1280}})
            resizing(size[0], size[1]);
        Snowfield snow(321);
        snow.advance(0, 1280, 720);
        auto before = snow.flakes();
        snow.advance(10, 1280, 720);
        for (const auto& old : before) {
            if (old.x < .1f || old.x > .9f || old.y < .1f || old.y > .9f) continue;
            check(std::any_of(snow.flakes().begin(), snow.flakes().end(), [&](const auto& current) {
                return std::hypot(current.x - old.x, current.y - old.y) < .1f;
            }), "returning from a stall made visible snow leap across the screen");
        }
        std::cout << "PASS: resize continuity and valid animation after stalls\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
}
