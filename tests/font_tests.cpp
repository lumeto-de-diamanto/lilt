#include "menu_fonts.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        // Rebuild repeatedly, as Menu::update_fonts does when changing DPI.
        ImFontAtlas atlas;
        for (float density : {.5f, 1.f, 1.5f, 2.f, 3.f, 6.f, 1.f}) {
            atlas.Clear();
            auto* regular = add_menu_font(atlas, 17 * density, false);
            auto* bold = add_menu_font(atlas, 17 * density, true);
            auto* small = add_menu_font(atlas, 12 * density, false);
            auto* heading = add_menu_font(atlas, 32 * density, true);
            check(atlas.Build() && atlas.Fonts.Size == 4, "font atlas build/merge failed");
            for (auto* font : {regular, bold, small, heading}) {
                check(std::string(font->GetDebugName()).starts_with("Lato "), "menu face is not Lato");
                for (unsigned code = 0x20; code <= 0xff; ++code)
                    if (code < 0x7f || code >= 0xa0)
                        check(font->FindGlyphNoFallback(ImWchar(code)), "missing Latin-1 menu glyph");
                for (unsigned code : {0x2014u, 0x2026u, 0x2039u, 0x203au, 0x2190u, 0x2192u})
                    check(font->FindGlyphNoFallback(ImWchar(code)), "missing menu punctuation/arrow");
                check(font->CalcTextSizeA(font->FontSize, 10000, 0, "Controller mode").x > 0,
                      "font did not measure menu text");
            }
            // This pinned ImGui truncates both config and raster sizes to whole
            // pixels in AddFont(), just as it did for the approved previews.
            check(std::abs(regular->FontSize - std::floor(17 * density)) < .01f &&
                  std::abs(heading->FontSize - std::floor(32 * density)) < .01f, "menu font sizes changed");
            // Lato 2.015 at 17px, not the previous DejaVu face. Verify actual
            // Latin glyph metrics as well as the config's descriptive name.
            auto* glyph = regular->FindGlyphNoFallback('M');
            check(glyph && glyph->AdvanceX / regular->FontSize * 17 > 12 &&
                  glyph->AdvanceX / regular->FontSize * 17 < 16,
                  "unexpected Lato glyph metrics");
            check(regular->FindGlyphNoFallback('A')->AdvanceX != bold->FindGlyphNoFallback('A')->AdvanceX ||
                  regular->FindGlyphNoFallback('A')->X1 != bold->FindGlyphNoFallback('A')->X1,
                  "regular and bold fonts are identical");
        }
        std::cout << "Bundled Lato, Latin-1, symbols, weights and DPI rebuilds passed.\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
