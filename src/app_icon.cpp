#include "app_icon.hpp"
#include "app_icon_data.hpp"
#include <iostream>
#include <memory>

void set_app_icon(SDL_Window* window) {
    std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> icon(
        SDL_LoadBMP_IO(SDL_IOFromConstMem(LiltIcon_data, LiltIcon_size), true), SDL_DestroySurface);
    if (!icon) {
        std::cerr << "Window icon: " << SDL_GetError() << '\n';
        SDL_ClearError();
        return;
    }
    // Some Wayland compositors do not implement xdg_toplevel_icon_v1. They use
    // the installed desktop icon matched by the application ID instead.
    if (!SDL_SetWindowIcon(window, icon.get())) SDL_ClearError();
}
