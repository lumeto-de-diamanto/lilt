#include "description_ticker.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static bool near(float a, float b) { return std::abs(a - b) < .002f; }

int main() {
    try {
        constexpr auto start = DescriptionTicker::start_pause;
        constexpr auto hold = DescriptionTicker::end_pause;
        constexpr auto speed = DescriptionTicker::speed;
        check(speed == 60 && start == 1.4 && hold == 2, "approved ticker timings changed");
        for (float overflow : {1.f, 60.f, 120.f, 800.f, 10000.f}) {
            double travel = overflow / speed;
            double cycle = start + travel + hold;
            for (unsigned loop : {0u, 1u, 2u, 100u}) {
                double base = loop * cycle;
                check(near(DescriptionTicker::offset(base + .001, overflow), 0), "cycle did not restart at beginning");
                check(near(DescriptionTicker::offset(base + start / 2, overflow), 0), "beginning pause was skipped");
                check(near(DescriptionTicker::offset(base + start - .001, overflow), 0), "beginning pause ended early");
                check(near(DescriptionTicker::offset(base + start + travel / 2, overflow), overflow / 2),
                      "ticker speed/direction changed");
                check(near(DescriptionTicker::offset(base + start + travel + hold / 2, overflow), overflow),
                      "end was not held");
                check(near(DescriptionTicker::offset(base + cycle - .001, overflow), overflow), "end hold ended early");
                check(near(DescriptionTicker::offset(base + cycle + start / 2, overflow), 0),
                      "return to beginning did not pause again");
            }
            for (unsigned frame = 0; frame < 10000; ++frame) {
                float offset = DescriptionTicker::offset(frame / 60.0, overflow);
                check(offset >= 0 && offset <= overflow, "ticker escaped its text bounds");
            }
        }
        check(near(DescriptionTicker::offset(start + 1, 600), 60), "scroll is not twice the former 30-unit speed");
        check(near(DescriptionTicker::offset(start + 2, 600), 120), "scroll speed is not linear");
        check(DescriptionTicker::offset(-1, 100) == 0, "negative elapsed time scrolled");
        for (float overflow : {-100.f, 0.f, std::numeric_limits<float>::infinity(),
                               std::numeric_limits<float>::quiet_NaN()})
            check(DescriptionTicker::offset(10, overflow) == 0, "fitting/invalid text scrolled");
        for (double elapsed : {std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()})
            check(DescriptionTicker::offset(elapsed, 100) == 0, "invalid clock produced an invalid offset");
        std::cout << "Ticker speed, repeated start pauses, end holds and bounds passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
