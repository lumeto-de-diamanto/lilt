#pragma once
#include <algorithm>
#include <cmath>

struct DescriptionTicker {
    static constexpr double speed = 60; // Reference-layout units per second.
    static constexpr double start_pause = 1.4, end_pause = 2;

    static float offset(double elapsed, float overflow) {
        if (!std::isfinite(elapsed) || !std::isfinite(overflow) || overflow <= 0) return 0;
        const double cycle = start_pause + double(overflow) / speed + end_pause;
        const double phase = std::fmod(std::max(0.0, elapsed), cycle);
        // The start pause is part of every cycle, not just the initial delay.
        return float(std::clamp((phase - start_pause) * speed, 0.0, double(overflow)));
    }
};
