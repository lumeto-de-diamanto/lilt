#include "battery.hpp"
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        using Icon = ControllerBatteryStatus::Icon;
        for (auto state : {SDL_POWERSTATE_ERROR, SDL_POWERSTATE_UNKNOWN, SDL_POWERSTATE_ON_BATTERY,
                           SDL_POWERSTATE_NO_BATTERY, SDL_POWERSTATE_CHARGING, SDL_POWERSTATE_CHARGED})
            for (int percent = -2; percent <= 102; ++percent) {
                auto status = ControllerBatteryStatus::from(state, percent);
                bool valid = percent >= 0 && percent <= 100;
                bool battery = state == SDL_POWERSTATE_ON_BATTERY || state == SDL_POWERSTATE_CHARGED;
                Icon expected = state == SDL_POWERSTATE_CHARGING ? Icon::Charging :
                    !battery || !valid ? Icon::None :
                    percent < 20 ? Icon::Red : percent < 40 ? Icon::Yellow : Icon::Blue;
                check(status.icon == expected, "battery table state/color boundaries");
                check(status.percent == (valid && (battery || state == SDL_POWERSTATE_CHARGING) ? percent : -1),
                      "battery table exposed an unsupported/invalid percentage");
            }
        for (auto state : {SDL_POWERSTATE_ERROR, SDL_POWERSTATE_UNKNOWN, SDL_POWERSTATE_ON_BATTERY,
                           SDL_POWERSTATE_NO_BATTERY, SDL_POWERSTATE_CHARGING, SDL_POWERSTATE_CHARGED})
            for (int percent = -2; percent <= 102; ++percent) {
                ControllerBatteryAlerts alerts;
                bool expected = state == SDL_POWERSTATE_ON_BATTERY && percent >= 0 && percent <= 20;
                check(alerts.observe(1, state, percent) == expected, "battery threshold/state validation");
                check(!alerts.observe(1, state, percent), "duplicate battery warning");
            }
        ControllerBatteryAlerts alerts;
        check(!alerts.observe(0, SDL_POWERSTATE_ON_BATTERY, 0), "invalid device warned");
        check(alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 20), "20 percent did not warn");
        for (int percent : {19, 0, 20, 21, 24, 20})
            check(!alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, percent), "noisy/declining battery repeated");
        for (auto state : {SDL_POWERSTATE_ERROR, SDL_POWERSTATE_UNKNOWN})
            for (int percent : {-1, 0, 100})
                check(!alerts.observe(1, state, percent), "unknown power warned");
        for (int percent : {-1, 101, 1000})
            check(!alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, percent), "invalid percent warned");
        check(!alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 5), "unknown/error/invalid report rearmed");
        check(alerts.observe(2, SDL_POWERSTATE_ON_BATTERY, 0), "second controller warning suppressed");
        check(!alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 25), "recovery warned");
        check(alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 20), "recovery did not rearm");
        for (auto state : {SDL_POWERSTATE_CHARGING, SDL_POWERSTATE_CHARGED, SDL_POWERSTATE_NO_BATTERY}) {
            check(!alerts.observe(1, state, -1), "external power warned");
            check(alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 15), "external power did not rearm");
        }
        alerts.forget(1);
        check(alerts.observe(1, SDL_POWERSTATE_ON_BATTERY, 10), "disconnect did not rearm");
        check(!alerts.observe(2, SDL_POWERSTATE_ON_BATTERY, 0), "other device latch was cleared");
        std::cout << "Battery thresholds, hysteresis, power states and per-device latches passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
