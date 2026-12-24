#pragma once
#include <GamepadMotion.hpp>
#include <array>
#include <cmath>
#include <numbers>

// JibbSmart's PLAYER_TURN: GamepadMotionHelpers sensor fusion supplies gravity;
// its player-space conversion supplies local pitch and gravity-directed turn.
// See docs/MOTION_CONTROLS.md for pinned references, units and sign conventions.
class PlayerSpaceMotion {
    GamepadMotionSettings settings;
    GamepadMotionHelpers::Motion fusion;
    bool gravity_ready = false;
    static constexpr float to_degrees = 180.f / std::numbers::pi_v<float>;
    static constexpr float standard_gravity = 9.80665f;

public:
    PlayerSpaceMotion() { fusion.SetSettings(&settings); }
    // The upstream fusion object holds a pointer to settings in this instance.
    PlayerSpaceMotion(const PlayerSpaceMotion&) = delete;
    PlayerSpaceMotion& operator=(const PlayerSpaceMotion&) = delete;

    void reset() { fusion.Reset(); gravity_ready = false; }
    bool ready() const { return gravity_ready; }
    std::array<float, 3> gravity() const {
        auto direction = fusion.Grav.Normalized();
        return {direction.x, direction.y, direction.z};
    }

    // Input/output angular rates are radians/second. Gravity may have any
    // nonzero length. Returned order is horizontal turn, vertical local pitch.
    static std::array<float, 2> project(const std::array<float, 3>& gyro,
                                      const std::array<float, 3>& gravity) {
        for (float value : gyro) if (!std::isfinite(value)) return {};
        for (float value : gravity) if (!std::isfinite(value)) return {};
        float length = std::hypot(gravity[0], gravity[1], gravity[2]);
        if (!(length > .000001f) || !std::isfinite(length)) return {};
        float pitch = 0, turn = 0;
        GamepadMotion::CalculatePlayerSpaceGyro(pitch, turn,
            gyro[0] * to_degrees, gyro[1] * to_degrees, gyro[2] * to_degrees,
            gravity[0] / length, gravity[1] / length, gravity[2] / length,
            2.f); // JoyShockMapper PLAYER_TURN's 60-degree relaxation buffer.
        return {turn / to_degrees, pitch / to_degrees};
    }

    std::array<float, 2> process(const std::array<float, 3>& gyro,
                               const std::array<float, 3>& accel, double seconds) {
        for (float value : gyro) if (!std::isfinite(value)) return {};
        if (!std::isfinite(seconds) || seconds < 0) return {};
        if (seconds > .25) { reset(); return {}; } // Don't integrate a pause.
        bool valid_accel = true;
        for (float value : accel) valid_accel &= std::isfinite(value);
        std::array<float, 3> g{};
        if (valid_accel) for (unsigned axis = 0; axis < 3; ++axis) g[axis] = accel[axis] / standard_gravity;
        float length = std::hypot(g[0], g[1], g[2]);
        if (!std::isfinite(length)) { g = {}; length = 0; }
        if (!gravity_ready && length >= .5f && length <= 1.5f) {
            // Seed from a plausible first reading, rather than starting with a
            // zero gravity vector and slowly growing it. Thereafter the upstream
            // gyro-compensated, shake-aware correction tracks orientation.
            fusion.Grav.Set(-g[0] / length, -g[1] / length, -g[2] / length);
            gravity_ready = true;
        }
        if (!gravity_ready) return {gyro[1], gyro[0]}; // No accel: local yaw/pitch.
        if (seconds > 0)
            fusion.Update(gyro[0] * to_degrees, gyro[1] * to_degrees, gyro[2] * to_degrees,
                          g[0], g[1], g[2], 1.f, float(seconds));
        return project(gyro, gravity());
    }
};
