#include "menu_fonts.hpp"
#include "menu_font_data.hpp"
#include <cstdio>
#include <stdexcept>

ImFont* add_menu_font(ImFontAtlas& atlas, float pixels, bool bold) {
    static const ImWchar ranges[]{0x20, 0xff, 0x2010, 0x2026, 0x2039, 0x203a, 0x2190, 0x2193, 0};
    ImFontConfig config;
    std::snprintf(config.Name, sizeof(config.Name), "Lato %s %.1fpx", bold ? "Bold" : "Regular", pixels);
    auto* font = atlas.AddFontFromMemoryCompressedTTF(
        bold ? Lato_Bold_compressed_data : Lato_Regular_compressed_data,
        int(bold ? Lato_Bold_compressed_size : Lato_Regular_compressed_size), pixels, &config, ranges);
    if (!font) throw std::runtime_error("Cannot load the bundled Lato font.");
    return font;
}
