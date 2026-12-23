#include "menu_icons.hpp"
#include "menu_icon_data.hpp"
#include <imgui.h>
#include <cmath>
#include <iostream>
#include <set>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

int main() {
    try {
        check(menu_frontend_icon("start") == "player-play", "Start");
        check(menu_frontend_icon("resume") == "player-play", "Resume");
        check(menu_frontend_icon("stop") == "player-stop", "Stop");
        check(menu_frontend_icon("reset") == "reload", "Reset");
        check(menu_frontend_icon("quit") == "power", "Quit");
        check(menu_frontend_icon("unknown").empty(), "Unknown frontend action");
        check(menu_category_icon("/cores/DOLPHIN_LIBRETRO.SO", "interface") == "file-text", "Dolphin interface");
        check(menu_category_icon("dolphin_libretro.so", "graphics_hardware") == "cpu-2", "Dolphin hardware");
        check(menu_category_icon("dolphin_libretro.so", "retroarch_core") == "adjustments", "Dolphin frontend");
        check(menu_option_icon("bsnes_hd_beta_libretro.so", "bsnes_mode7_supersample") == "brush", "Mode 7");
        check(menu_option_icon("melondsds_libretro.so", "melonds_show_cursor") == "hand-click", "Stylus cursor");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_skip") == "cpu-2", "Cycle stealing");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_rate") == "dashboard", "Cycle rate");
        check(menu_option_icon("unreviewed_libretro.so", "pcsx2_ee_cycle_rate") == "adjustments", "Core scoping");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_rate_new") == "adjustments", "Exact option ID");
        check(menu_category_icon("unreviewed_libretro.so", "video") == "adjustments", "Unknown category");
        check(std::size(menu_icon_data::options) == 600, "Complete option inventory");
        for (const auto& item : menu_icon_data::options) {
            check(menu_option_icon(item.core, item.key) == item.icon, "Option mapping");
            check(menu_has_icon(item.icon), "Missing option artwork");
        }
        for (std::string_view core : {"mesen_libretro", "picodrive_libretro", "swanstation_libretro",
                                     "melondsds_libretro", "pcsx2_libretro", "dolphin_libretro"}) {
            std::set<std::string_view> used;
            unsigned count = 0;
            for (const auto& item : menu_icon_data::categories) if (item.core == core) {
                ++count;
                bool unique = used.insert(item.icon).second;
                check(unique || (core == "dolphin_libretro" && item.icon == "box" &&
                      (item.key == "sysconf" || item.key == "sysconf_gc")), "Category uniqueness");
            }
            if (core == "dolphin_libretro") check(count == 13 && used.size() == 12, "Dolphin complete set");
        }
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.DisplaySize = {1280, 720};
        io.Fonts->AddFontDefault();
        io.Fonts->Build();
        ImGui::NewFrame();
        for (const auto& glyph : menu_icon_data::glyphs) {
            for (float size : {10.f, 18.f, 20.f, 24.f, 60.f, 144.f}) {
                ImDrawList draw(ImGui::GetDrawListSharedData());
                draw._ResetForNewFrame(); draw.PushClipRectFullScreen(); draw.PushTextureID(io.Fonts->TexID);
                draw_menu_icon(&draw, glyph.name, {20, 30}, size, IM_COL32_WHITE);
                check(draw.VtxBuffer.Size > 0, "Empty glyph");
                for (const auto& vertex : draw.VtxBuffer) {
                    check(std::isfinite(vertex.pos.x) && std::isfinite(vertex.pos.y), "Nonfinite geometry");
                    check(vertex.pos.x >= 20 - size/12 - 2 && vertex.pos.x <= 20 + size*1.1f + 2 &&
                          vertex.pos.y >= 30 - size/12 - 2 && vertex.pos.y <= 30 + size*1.1f + 2, "Escaped glyph bounds");
                }
            }
        }
        ImGui::EndFrame();
        ImGui::DestroyContext();
        std::cout << "PASS: 600 scoped option IDs, category constraints and all 85 vectors at six scales\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
