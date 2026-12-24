#include "menu_icons.hpp"
#include "menu_icon_data.hpp"
#include <imgui.h>
#include <algorithm>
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
        check(menu_frontend_icon("controller-settings") == "device-gamepad-2", "Controller settings category");
        check(menu_frontend_icon("rumble") == "rumble", "Global rumble");
        check(menu_frontend_icon("ds_motion_pointer") == "motion-control", "DS motion adapter");
        for (auto key : {"ds_gyro_sensitivity_x", "ds_gyro_sensitivity_y"})
            check(menu_frontend_icon(key) == "motion-control", "DS gyro axis sensitivity");
        check(menu_option_icon("mgba_libretro.so", "mgba_force_gbp") == "rumble", "Core rumble");
        check(menu_frontend_icon("unknown").empty(), "Unknown frontend action");
        check(menu_category_icon("/cores/DOLPHIN_LIBRETRO.SO", "interface") == "file-text", "Dolphin interface");
        check(menu_category_icon("dolphin_libretro.so", "core") == "cpu-2", "Processor category");
        check(menu_category_icon("dolphin_libretro.so", "graphics_hardware") == "brush", "General graphics category");
        check(menu_category_icon("dolphin_libretro.so", "retroarch_core") == "cpu", "Libretro core category");
        check(menu_frontend_icon("pause_on_controller_disconnect") == "device-gamepad-2", "Disconnect setting");
        check(menu_option_icon("bsnes_hd_beta_libretro.so", "bsnes_mode7_supersample") == "brush", "Mode 7");
        check(menu_option_icon("melondsds_libretro.so", "melonds_show_cursor") == "hand-click", "Stylus cursor");
        check(menu_option_icon("melondsds_libretro.so", "melonds_cursor_timeout") == "hand-click", "Stylus timeout");
        check(menu_option_icon("melondsds_libretro.so", "melonds_battery_update_interval") == "battery-vertical", "Battery polling");
        check(menu_option_icon("melondsds_libretro.so", "melonds_ds_battery_ok_threshold") == "battery-vertical", "Emulated battery");
        check(menu_option_icon("np2kai_libretro.so", "np2kai_keyrepeat_delay") == "keyboard", "Key-repeat delay");
        check(menu_option_icon("np2kai_libretro.so", "np2kai_keyrepeat_interval") == "keyboard", "Key-repeat interval");
        check(menu_option_icon("mupen64plus_next_libretro.so", "mupen64plus-ForceDisableExtraMem") == "memory", "Added RAM");
        check(menu_option_icon("mupen64plus_next_libretro.so", "mupen64plus-pak1") == "controller-port", "Controller port");
        check(menu_option_icon("stella2023_libretro.so", "stella_lightgun_crosshair") == "light-gun", "Light-gun crosshair");
        check(menu_option_icon("dolphin_libretro.so", "dolphin_ir_mode") == "motion-control", "Motion/IR control");
        check(menu_option_icon("dolphin_libretro.so", "dolphin_cheats_enabled") == "wand", "Dolphin cheats");
        check(menu_option_icon("dolphin_libretro.so", "dolphin_cheats_import") == "wand", "Dolphin cheat import");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_enable_cheats") == "wand", "PCSX2 cheats");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_renderer") == "box", "3D renderer");
        check(menu_option_icon("melondsds_libretro.so", "melonds_boot_mode") == "console", "Console boot mode");
        check(menu_has_icon("battery-vertical") && menu_has_icon("wand") && !menu_has_icon("stopwatch") &&
              !menu_has_icon("box-margin-removed") && !menu_has_icon("gizmo") && !menu_has_icon("bow") &&
              !menu_has_icon("usb") && !menu_has_icon("hand-move"), "Current icon vocabulary");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_skip") == "cpu-2", "Cycle stealing");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_rate") == "dashboard", "Cycle rate");
        check(menu_category_icon("/cores/MGBA_LIBRETRO.SO", "system") == "console", "mGBA console model");
        check(menu_category_icon("mgba_libretro.so", "performance") == "cpu-2", "mGBA execution category");
        check(menu_option_icon("mgba_libretro.so", "mgba_use_bios") == "binary", "mGBA BIOS");
        check(menu_option_icon("mgba_libretro.so", "mgba_gb_colors_preset") == "palette", "mGBA palette presets");
        check(menu_option_icon("mgba_libretro.so", "mgba_interframe_blending") == "device-tv", "mGBA LCD ghosting");
        check(menu_option_icon("mgba_libretro.so", "mgba_frameskip_threshold") == "keyframes", "mGBA frame scheduling");
        check(menu_option_icon("mgba_libretro.so", "mgba_idle_optimization") == "cpu-2", "mGBA idle loops");
        check(menu_option_icon("unreviewed_libretro.so", "pcsx2_ee_cycle_rate") == "adjustments", "Core scoping");
        check(menu_option_icon("pcsx2_libretro.so", "pcsx2_ee_cycle_rate_new") == "adjustments", "Exact option ID");
        check(menu_category_icon("unreviewed_libretro.so", "video") == "adjustments", "Unknown category");
        check(std::size(menu_icon_data::options) == 617, "Complete option inventory");
        for (const auto& item : menu_icon_data::options) {
            check(menu_option_icon(item.core, item.key) == item.icon, "Option mapping");
            check(menu_has_icon(item.icon), "Missing option artwork");
            check(!item.icon.starts_with("battery-vertical-"), "Status icon used for a setting");
        }
        for (const auto& item : menu_icon_data::frontend)
            check(menu_frontend_icon(item.key) == item.icon && menu_has_icon(item.icon), "Frontend mapping");
        for (const auto& item : menu_icon_data::categories)
            check(menu_category_icon(item.core, item.key) == item.icon && menu_has_icon(item.icon), "Category mapping");
        for (std::string_view core : {"mesen_libretro", "picodrive_libretro", "swanstation_libretro",
                                     "melondsds_libretro", "pcsx2_libretro"}) {
            std::set<std::string_view> used;
            for (const auto& item : menu_icon_data::categories) if (item.core == core) {
                check(used.insert(item.icon).second, "Category uniqueness");
            }
        }
        auto glyph = [](std::string_view name) {
            return std::find_if(std::begin(menu_icon_data::glyphs), std::end(menu_icon_data::glyphs),
                [name](const auto& item) { return item.name == name; });
        };
        auto settings_battery = glyph("battery-vertical"), level_battery = glyph("battery-vertical-1");
        check(settings_battery != std::end(menu_icon_data::glyphs) &&
              level_battery != std::end(menu_icon_data::glyphs) &&
              settings_battery->first == level_battery->first &&
              settings_battery->count + 1 == level_battery->count, "Settings battery must not show a charge level");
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
        std::cout << "PASS: scoped option IDs, guide semantics, category constraints and all "
                  << std::size(menu_icon_data::glyphs) << " vectors at six scales\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
