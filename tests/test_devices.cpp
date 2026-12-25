#include <SDL3/SDL.h>

// A real device with missing VID/PID must not slip through the fixture allowlist.
extern "C" SDL_Gamepad* SDLCALL __real_SDL_OpenGamepad(SDL_JoystickID);
extern "C" SDL_Gamepad* SDLCALL __wrap_SDL_OpenGamepad(SDL_JoystickID id) {
    if (!SDL_IsJoystickVirtual(id)) {
        SDL_SetError("Physical controllers are excluded from automated tests");
        return nullptr;
    }
    return __real_SDL_OpenGamepad(id);
}
