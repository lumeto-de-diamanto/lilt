#pragma once
#include <SDL3/SDL_joystick.h>
#include <set>

// Display policy is deliberately separate from warning hysteresis: 20% is
// yellow in the table, but still qualifies for the existing low-battery alert.
struct ControllerBatteryStatus {
    enum class Icon { None, Red, Yellow, Blue, Charging };
    Icon icon = Icon::None;
    int percent = -1;

    static ControllerBatteryStatus from(SDL_PowerState state, int percent) {
        bool valid = percent >= 0 && percent <= 100;
        if (state == SDL_POWERSTATE_CHARGING)
            return {Icon::Charging, valid ? percent : -1};
        if ((state != SDL_POWERSTATE_ON_BATTERY && state != SDL_POWERSTATE_CHARGED) || !valid)
            return {};
        return {percent < 20 ? Icon::Red : percent < 40 ? Icon::Yellow : Icon::Blue, percent};
    }
};

// One warning per connected controller's low-battery episode, not per player
// slot. Hysteresis prevents noisy readings near the threshold from repeating it.
class ControllerBatteryAlerts {
public:
    static constexpr int low_percent = 20, recovered_percent = 25;

    bool observe(SDL_JoystickID id, SDL_PowerState state, int percent) {
        if (!id) return false;
        if (state == SDL_POWERSTATE_CHARGING || state == SDL_POWERSTATE_CHARGED ||
            state == SDL_POWERSTATE_NO_BATTERY) {
            warned.erase(id);
            return false;
        }
        // Unknown/error reports must not warn or re-arm a previous warning.
        if (state != SDL_POWERSTATE_ON_BATTERY || percent < 0 || percent > 100) return false;
        if (percent >= recovered_percent) warned.erase(id);
        if (percent > low_percent) return false;
        return warned.insert(id).second;
    }

    void forget(SDL_JoystickID id) { warned.erase(id); }

private:
    std::set<SDL_JoystickID> warned;
};
