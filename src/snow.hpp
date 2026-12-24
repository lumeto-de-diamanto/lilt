#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <random>

// Viewport-wide particles in normalized screen space, scaled to menu logical
// pixels only for speed and margins. Resizing therefore rescales the existing
// snowfall instead of spawning or despawning flakes at the new boundaries.
class Snowfield {
public:
    struct Flake {
        float x = 0, y = 0; // Normalized viewport coordinates (pseudo-shader UV).
        float radius = 0, speed = 0;
        unsigned opacity = 0;
    };
    static constexpr float drift_x = .5f, drift_y = .8660254f; // 30° from vertical.
    static constexpr float size_scale = .5f;
    static constexpr float min_radius = .5f * size_scale, max_radius = 5.5f * size_scale;
    static constexpr float margin = 2.f; // Keep antialiased edges off-screen too.
    // MenuLayout keeps each logical viewport axis at least 720 px, so this
    // normalized margin is fully off-screen for every possible window shape.
    static constexpr float min_viewport = 720.f;

    explicit Snowfield(uint32_t seed = std::random_device{}()) : random(seed) {}

    static constexpr float normalized_edge(float radius) {
        return (radius + margin) / min_viewport;
    }

    void advance(float seconds, float width, float height) {
        if (!(width > 0 && height > 0)) return;
        if (!initialized) {
            // Start upstream, then pre-age before the first draw: an established,
            // random snowfall rather than a synchronized curtain at startup.
            for (auto& flake : particles) {
                spawn(flake, width, height);
                float edge = normalized_edge(flake.radius);
                float lifetime = std::min((1 + edge - flake.x) * width / (flake.speed * drift_x),
                                          (1 + edge - flake.y) * height / (flake.speed * drift_y));
                move(flake, uniform(0, lifetime), width, height);
            }
            initialized = true;
        }
        // No teleporting across the screen after a stall or returning from gameplay.
        float delta = std::clamp(seconds, 0.f, .05f);
        for (auto& flake : particles) {
            move(flake, delta, width, height);
            float edge = normalized_edge(flake.radius);
            if (flake.x > 1 + edge || flake.y > 1 + edge)
                spawn(flake, width, height);
        }
    }

    const auto& flakes() const { return particles; }

private:
    std::mt19937 random;
    std::array<Flake, 480> particles{};
    bool initialized = false;

    float uniform(float low, float high) {
        return std::uniform_real_distribution<float>(low, high)(random);
    }

    static void move(Flake& flake, float delta, float width, float height) {
        flake.x += flake.speed * drift_x * delta / width;
        flake.y += flake.speed * drift_y * delta / height;
    }

    void spawn(Flake& flake, float width, float height) {
        float depth = uniform(0, 1);
        // Shrink the visual size without changing the existing speed/opacity range.
        float radius = .5f + 5.f * depth * depth;
        flake.radius = radius * size_scale;
        flake.speed = 55 + radius * 32;
        flake.opacity = unsigned(45 + radius * 11);
        float edge = normalized_edge(flake.radius);
        // Weight incoming edges by their logical length and velocity across the edge.
        // Every replacement is a new random flake, never an opposite-edge wrap.
        float top_flow = (width / min_viewport + 2 * edge) * drift_y;
        float left_flow = (height / min_viewport + 2 * edge) * drift_x;
        if (uniform(0, top_flow + left_flow) < top_flow) {
            flake.x = uniform(-edge, 1 + edge);
            flake.y = -edge;
        } else {
            flake.x = -edge;
            flake.y = uniform(-edge, 1 + edge);
        }
    }
};
