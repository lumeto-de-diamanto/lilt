#pragma once
#include <imgui.h>

// Bundled Lato.
// The atlas owns the decompressed data; this also works after Clear()/DPI changes.
ImFont* add_menu_font(ImFontAtlas& atlas, float pixels, bool bold);
