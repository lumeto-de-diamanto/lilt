#include "motion.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
static bool near(float a, float b, float tolerance = .00001f) { return std::abs(a - b) <= tolerance; }

int main() {
    try {
        constexpr float g = 9.80665f;
        constexpr float diagonal = .70710678118f;
        auto project = PlayerSpaceMotion::project;
        auto flat = project({.5f, 1, 0}, {0, -1, 0});
        auto upright = project({.5f, 0, 1}, {0, 0, -1});
        auto diagonal_turn = project({.5f, diagonal, diagonal}, {0, -diagonal, -diagonal});
        check(near(flat[0], 1) && near(upright[0], 1) && near(diagonal_turn[0], 1),
              "player-space turn speed depends on holding flat/upright/diagonal");
        check(near(flat[1], .5f) && near(upright[1], .5f) && near(diagonal_turn[1], .5f),
              "player-space pitch is not local pitch");
        check(project({0, 0, 1}, {0, -1, 0}) == std::array<float, 2>{},
              "flat pure lean should not turn");
        check(project({0, 1, 0}, {0, 0, -1}) == std::array<float, 2>{},
              "upright off-axis input should not turn");
        auto sideways = project({.3f, 1, 1}, {1, 0, 0});
        check(sideways[0] == 0 && near(sideways[1], .3f), "sideways gravity should pinch turn, not local pitch");
        auto down = project({0, diagonal, -diagonal}, {0, -diagonal, diagonal});
        check(near(down[0], 1), "pitched-down yaw/roll should reinforce, not cancel");
        check(near(project({0, -1, 0}, {0, 1, 0})[0], 1), "upside-down gravity did not invert local yaw");
        check(near(project({0, 0, -1}, {0, 0, 1})[0], 1), "reversed upright gravity did not invert local roll");
        auto both = project({0, 1, 1}, {0, -diagonal, -diagonal});
        check(near(both[0], std::sqrt(2.f)), "player-space magnitude is a vector length, not yaw+roll");
        auto pinch = project({0, .1f, 1}, {0, -1, 0});
        check(near(pinch[0], .2f), "JSM's relaxation factor of 2 was not applied");
        check(near(project({0, -.1f, 1}, {0, -1, 0})[0], -.2f), "pinching lost its turn sign");
        check(near(project({0, 1, 0}, {0, -9.8f, 0})[0], 1), "gravity was not normalized");

        // Broad deterministic comparison against the reference formula, in
        // radians rather than the upstream helper's degrees.
        for (float angle : {-3.f, -1.5f, -.8f, 0.f, .6f, 1.5f, 3.f})
            for (float yaw : {-2.f, -.2f, 0.f, .4f, 2.f})
                for (float roll : {-2.f, -.2f, 0.f, .4f, 2.f}) {
                    float gy = -std::cos(angle), gz = -std::sin(angle);
                    float world = -(gy * yaw + gz * roll);
                    float expected = std::copysign(std::min(std::abs(world) * 2, std::hypot(yaw, roll)), world);
                    auto rates = project({.3f, yaw, roll}, {0, gy, gz});
                    check(near(rates[0], expected) && near(rates[1], .3f), "player-space reference mismatch");
                }

        PlayerSpaceMotion motion;
        auto rates = motion.process({.2f, .3f, .4f}, {}, .016);
        check(!motion.ready() && near(rates[0], .3f) && near(rates[1], .2f), "gyro-only local fallback");
        rates = motion.process({.2f, .3f, .4f}, {0, g, 0}, 0);
        check(motion.ready() && near(motion.gravity()[1], -1) && near(rates[1], .2f), "SI accel gravity seed");
        check(near(rates[0], .5f), "SI gyro conversion changed player-space magnitude");
        motion.reset();
        check(!motion.ready(), "reset retained gravity");
        motion.process({}, {0, 0, g}, 0);
        check(near(motion.gravity()[2], -1), "upright seed did not adapt after reset");
        motion.reset(); motion.process({}, {0, g, 0}, 0);

        // Predict 90 degrees of pitch with consistent accelerometer samples.
        // Gravity should rotate by the gyro without lagging behind orientation.
        constexpr float speed = std::numbers::pi_v<float> / 2;
        for (int i = 1; i <= 100; ++i) {
            float angle = speed * i * .01f;
            motion.process({speed, 0, 0}, {0, g * std::cos(angle), -g * std::sin(angle)}, .01);
        }
        check(std::abs(motion.gravity()[1]) < .03f && motion.gravity()[2] > .99f,
              "sensor fusion did not track pitch with correct units");

        // A translation impulse must not instantly become a new gravity axis.
        motion.reset(); motion.process({}, {0, g, 0}, 0);
        motion.process({}, {g * 2, g, 0}, .016);
        check(std::abs(motion.gravity()[0]) < .02f && motion.gravity()[1] < -.99f,
              "acceleration impulse was mistaken for controller tilt");
        motion.process({1, 0, 0}, {}, .02);
        check(motion.gravity()[2] > .01f, "temporary accelerometer dropout stopped gyro prediction");
        motion.process({}, {}, 1);
        check(!motion.ready(), "long frame gap did not reset fusion");
        motion.process({}, {}, .016);
        check(!motion.ready(), "zero accel invented a gravity direction");
        auto nan = std::numeric_limits<float>::quiet_NaN();
        check(project({nan, 0, 0}, {0, -1, 0}) == std::array<float, 2>{}, "invalid gyro accepted");
        check(project({}, {0, nan, 0}) == std::array<float, 2>{}, "invalid gravity accepted");
        check(project({1, 1, 1}, {}) == std::array<float, 2>{}, "zero gravity accepted");
        motion.process({}, {nan, 0, 0}, .016);
        check(!motion.ready(), "invalid accelerometer seeded fusion");
        motion.process({}, {0, g, 0}, .016);
        auto before = motion.gravity();
        motion.process({nan, 0, 0}, {0, g, 0}, .016);
        check(motion.gravity() == before, "invalid gyro corrupted fusion");
        std::cout << "PASS: JSM player-space geometry, units, gravity fusion, impulses/dropouts and reset\n";
    } catch (const std::exception& error) {
        std::cerr << "Motion test: " << error.what() << '\n'; return 1;
    }
}
