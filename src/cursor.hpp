#pragma once
#include <SDL3/SDL.h>
#include <imgui.h>

// Call before the SDL ImGui backend's NewFrame. Otherwise the backend can undo
// SDL_HideCursor() on every gameplay frame. Never capture or confine the mouse.
inline void update_gameplay_cursor(bool playing) {
    auto& io = ImGui::GetIO();
    if (playing) {
        io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
        io.MouseDrawCursor = false;
        SDL_HideCursor();
    } else {
        io.ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
    }
}
