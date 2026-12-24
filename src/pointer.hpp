#pragma once
#include "geometry.hpp"
#include <array>
#include <charconv>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>

struct PointerState {
    int16_t x = 0, y = 0;
    bool pressed = false, offscreen = true;
};

inline int16_t pointer_axis(float unit) {
    return int16_t(std::lround(std::clamp(unit, 0.f, 1.f) * 65534 - 32767));
}

inline PointerState pointer_in_view(float x, float y, const VideoLayout& view, bool pressed) {
    if (!(view.width > 0 && view.height > 0) || !std::isfinite(x) || !std::isfinite(y)) return {};
    bool outside = x < view.x || y < view.y || x >= view.x + view.width || y >= view.y + view.height;
    return {pointer_axis((x - view.x) / view.width), pointer_axis((y - view.y) / view.height),
            pressed && !outside, outside};
}

// Processed gyro rates are player-space turn and local pitch (radians/second).
// Positive turn points left; positive pitch points up. Integrate in displayed
// space, independent of resolution/core FPS. Deadzones apply after projection.
struct MotionPointer {
    float x = .5f, y = .5f;
    bool initialized = false;

    void center(float px, float py) { x = px; y = py; initialized = true; }
    bool advance(const std::array<float, 2>& gyro, double seconds, std::array<float, 2> sensitivity = {1, 1},
                 std::array<float, 2> stick = {}) {
        if (!std::isfinite(seconds) || seconds <= 0 || seconds > .25) return false;
        for (float sample : gyro) if (!std::isfinite(sample)) return false;
        for (unsigned axis = 0; axis < 2; ++axis)
            if (!std::isfinite(sensitivity[axis]) || sensitivity[axis] <= 0 || !std::isfinite(stick[axis])) return false;
        auto rate = [](float value) {
            constexpr float deadzone = .02f;
            return std::copysign(std::max(0.f, std::abs(value) - deadzone), value);
        };
        // The core's mapped pointer joystick nudges this same displayed-space
        // cursor. Neutral holds its position; stick speed is independent of gyro
        // sensitivity, and a deadzone prevents idle analog drift.
        auto joystick = [](float value) {
            constexpr float deadzone = .15f;
            return std::copysign(std::max(0.f, std::min(1.f, std::abs(value)) - deadzone) / (1 - deadzone), value);
        };
        float dx = -rate(gyro[0]) * .8f * sensitivity[0] + joystick(stick[0]);
        float dy = -rate(gyro[1]) * .8f * sensitivity[1] + joystick(stick[1]);
        float distance = float(std::min(seconds, .05));
        // Keep quantized coordinates inside the half-open display rectangle.
        constexpr float edge = 65533.f / 65534;
        x = std::clamp(x + dx * distance, 0.f, edge);
        y = std::clamp(y + dy * distance, 0.f, edge);
        return dx != 0 || dy != 0;
    }
    PointerState state(bool pressed) const {
        return {pointer_axis(x), pointer_axis(y), pressed, false};
    }
};

struct TouchRect {
    float x = 0, y = 0, width = 0, height = 0;
    bool contains(float px, float py) const {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
};

// Libretro exposes the composite frame, not the DS touch-screen rectangle.
// This small adapter describes melonDS DS's public screen-layout options.
// Coordinates stay in displayed pointer space: the core handles its rotation.
// Layout conventions: JesseTG/melonds-ds v1.2.0, src/libretro/screenlayout.*.
struct DsTouchLayout {
    bool enabled = false, next_held = false;
    unsigned index = 0, count = 1, rotation = 0, region_count = 0;
    unsigned revision = 0;
    std::string name;
    std::array<TouchRect, 2> regions{};
    float image_width = 256, image_height = 384;
    std::map<std::string, std::string> options;

    std::string value(const std::string& key, const char* fallback) const {
        auto it = options.find(key);
        return it == options.end() ? fallback : it->second;
    }
    unsigned number(const std::string& key, unsigned fallback, unsigned low, unsigned high) const {
        auto text = value(key, "");
        unsigned result = 0;
        auto parsed = std::from_chars(text.data(), text.data() + text.size(), result);
        return parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() &&
               result >= low && result <= high ? result : fallback;
    }
    void configure(const std::map<std::string, std::string>& values) {
        if (options == values && !name.empty()) return;
        options = values;
        count = number("melonds_number_of_screen_layouts", 2, 1, 8);
        index = std::min(index, count - 1);
        rebuild();
    }
    void finish_frame(bool next) {
        if (enabled && next && !next_held) { index = (index + 1) % count; rebuild(); }
        next_held = next;
    }
    void rebuild() {
        ++revision;
        static constexpr const char* defaults[]{"top-bottom", "left-right", "bottom", "top",
            "hybrid-top", "hybrid-bottom", "bottom-top", "right-left"};
        name = value("melonds_screen_layout" + std::to_string(index + 1), defaults[index]);
        float gap = float(number("melonds_screen_gap", 0, 0, 126));
        float ratio = float(number("melonds_hybrid_ratio", 2, 2, 3));
        rotation = name == "rotate-left" ? 1 : name == "upside-down" ? 2 : name == "rotate-right" ? 3 : 0;
        region_count = 1;
        image_width = 256; image_height = 192;
        regions = {};
        TouchRect bottom{0, 0, 256, 192};
        if (name == "top-bottom" || name == "bottom-top" || rotation) {
            image_height = 384 + gap;
            if (name != "bottom-top") bottom.y = 192 + gap;
        } else if (name == "left-right" || name == "right-left") {
            image_width = 512;
            if (name == "left-right") bottom.x = 256;
        } else if (name == "hybrid-top" || name == "hybrid-bottom" ||
                   name == "flipped-hybrid-top" || name == "flipped-hybrid-bottom") {
            bool flipped = name.starts_with("flipped-");
            bool large_bottom = name.ends_with("-bottom");
            image_width = 256 * (ratio + 1); image_height = 192 * ratio;
            TouchRect small{flipped ? 0.f : 256 * ratio, 192 * (ratio - 1), 256, 192};
            TouchRect large{flipped ? 256.f : 0.f, 0, 256 * ratio, 192 * ratio};
            if (large_bottom) {
                bottom = large;
                if (value("melonds_hybrid_small_screen", "both") == "both") regions[region_count++] = small;
            } else bottom = small;
        } else if (name == "top") region_count = 0; // No visible touch screen.
        else if (name != "bottom") region_count = 0; // Unknown future layouts: don't guess.
        regions[0] = bottom;
    }
    std::pair<float, float> to_display(float x, float y) const {
        x /= image_width; y /= image_height;
        switch (rotation) {
            case 1: return {y, 1 - x};
            case 2: return {1 - x, 1 - y};
            case 3: return {1 - y, x};
            default: return {x, y};
        }
    }
    std::pair<float, float> from_display(float x, float y) const {
        switch (rotation) {
            case 1: { float old = x; x = 1 - y; y = old; break; }
            case 2: x = 1 - x; y = 1 - y; break;
            case 3: { float old = x; x = y; y = 1 - old; break; }
        }
        return {x * image_width, y * image_height};
    }
    bool accepts(const PointerState& pointer) const {
        if (!enabled) return true;
        auto [x, y] = from_display((pointer.x + 32767.f) / 65534, (pointer.y + 32767.f) / 65534);
        for (unsigned i = 0; i < region_count; ++i) if (regions[i].contains(x, y)) return true;
        return false;
    }
};
