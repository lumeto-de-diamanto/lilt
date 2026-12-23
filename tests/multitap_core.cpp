// Public-API fixture with deliberately nonstandard subclass IDs. No game/BIOS needed.
#include <libretro.h>
#include <array>
#include <cstring>
#include <string>

namespace {
retro_environment_t environment = nullptr;
retro_video_refresh_t video = nullptr;
retro_input_poll_t poll = nullptr;
retro_input_state_t input = nullptr;
std::array<unsigned char, 96> ram{};
std::array<unsigned, 8> devices{};
enum class System { Nes, Snes, Ps1 } console = System::Ps1;
bool auto_four = false;
constexpr unsigned standard = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 12);
constexpr unsigned digital = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 5);
constexpr unsigned analog = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 13);
constexpr unsigned tap = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_JOYPAD, 55);
constexpr unsigned famicom = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_NONE, 17);

void metadata(bool limited) {
    static retro_controller_description nes[]{{"Auto", RETRO_DEVICE_JOYPAD}, {"Standard Controller", standard}};
    static retro_controller_description expansion[]{{"Auto", RETRO_DEVICE_JOYPAD}, {"Four Player Adapter", famicom}};
    static retro_controller_description snes1[]{{"SNES Joypad", standard}};
    static retro_controller_description snes2[]{{"SNES Joypad", standard}, {"Multitap", tap}};
    static retro_controller_description ps1[]{{nullptr, RETRO_DEVICE_NONE}, {"Digital Controller (Gamepad)", digital},
                                             {"Analog Controller (DualShock)", analog}};
    std::array<retro_controller_info, 9> ports{};
    if (console == System::Nes) {
        for (unsigned p = 0; p < 4; ++p) ports[p] = {nes, 2};
        ports[4] = {expansion, 2};
    } else if (console == System::Snes) {
        ports[0] = {snes1, 1}; ports[1] = {snes2, 2};
    } else {
        for (unsigned p = 0; p < (limited ? 2u : 8u); ++p) ports[p] = {ps1, 3};
    }
    environment(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, ports.data());
}
}

extern "C" {
unsigned retro_api_version() { return RETRO_API_VERSION; }
void retro_set_environment(retro_environment_t callback) {
    environment = callback;
    static retro_core_option_v2_category categories[]{{"port", "Controllers", "Controller fixture."}, {}};
    static retro_core_option_v2_definition definitions[]{
        {"swanstation_ControllerPorts_MultitapMode", "Multitap Mode", nullptr, "Select an adapter.", nullptr, "port",
         {{"Disabled", "Disabled"}, {"Port1Only", "Enable on Port 1 Only"}, {"Port2Only", "Enable on Port 2 Only"},
          {"BothPorts", "Enable on Ports 1 and 2"}}, "Disabled"},
        {"swanstation_Controller1_ForceAnalog", "Force analog", nullptr, "", nullptr, "port",
         {{"false", "Off"}, {"true", "On"}}, "false"},
        {"swanstation_Controller2_ForceAnalog", "Force analog", nullptr, "", nullptr, "port",
         {{"false", "Off"}, {"true", "On"}}, "false"},
        {"swanstation_Controller_AnalogCombo", "Analog Mode Combo", nullptr, "Choose the analog-mode shortcut.", nullptr, "port",
         {{"0", "Disabled"}, {"3", "L1 + R1 + Select"}}, "3"}, {}};
    static retro_core_options_v2 options{categories, definitions};
    environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options);
}
void retro_set_video_refresh(retro_video_refresh_t callback) { video = callback; }
void retro_set_audio_sample(retro_audio_sample_t) {}
void retro_set_audio_sample_batch(retro_audio_sample_batch_t) {}
void retro_set_input_poll(retro_input_poll_t callback) { poll = callback; }
void retro_set_input_state(retro_input_state_t callback) { input = callback; }
void retro_init() { ram.fill(0); devices.fill(RETRO_DEVICE_NONE); }
void retro_deinit() {}
void retro_get_system_info(retro_system_info* info) {
    *info = {"Lilt multitap fixture", "1", "nes|sfc|cue", true, false};
}
void retro_get_system_av_info(retro_system_av_info* info) { *info = {{16, 16, 16, 16, 1}, {60, 44100}}; }
bool retro_load_game(const retro_game_info* game) {
    console = std::strstr(game->path, ".nes") ? System::Nes : std::strstr(game->path, ".sfc") ? System::Snes : System::Ps1;
    auto_four = std::strstr(game->path, "auto-four") != nullptr;
    metadata(std::strstr(game->path, "limited") != nullptr);
    auto format = RETRO_PIXEL_FORMAT_XRGB8888;
    return environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format);
}
void retro_unload_game() {}
void retro_reset() {}
void retro_set_controller_port_device(unsigned port, unsigned device) {
    if (port < devices.size()) devices[port] = device;
}
void* retro_get_memory_data(unsigned type) { return type == RETRO_MEMORY_SAVE_RAM ? ram.data() : nullptr; }
size_t retro_get_memory_size(unsigned type) { return type == RETRO_MEMORY_SAVE_RAM ? ram.size() : 0; }
void retro_run() {
    poll();
    bool updated = false; environment(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &updated);
    unsigned active = 2;
    if (console == System::Ps1) {
        retro_variable mode{"swanstation_ControllerPorts_MultitapMode", nullptr};
        environment(RETRO_ENVIRONMENT_GET_VARIABLE, &mode);
        std::string value = mode.value ? mode.value : "";
        if (value == "BothPorts") active = 8;
        else if (value == "Port1Only" || value == "Port2Only") active = 5;
    } else if (console == System::Nes) {
        if (devices[2] == standard || devices[3] == standard || devices[4] == famicom ||
            (auto_four && devices[2] == RETRO_DEVICE_JOYPAD)) active = 4;
    } else if (devices[1] == tap) active = 5;
    ram[64] = active;
    ram[65] = devices[4] == famicom;
    for (unsigned p = 0; p < 2; ++p) {
        auto key = "swanstation_Controller" + std::to_string(p + 1) + "_ForceAnalog";
        retro_variable force{key.c_str(), nullptr};
        environment(RETRO_ENVIRONMENT_GET_VARIABLE, &force);
        ram[66 + p] = force.value && std::strcmp(force.value, "true") == 0;
    }
    for (unsigned p = 0; p < 8; ++p) {
        for (unsigned b = 0; b < 4; ++b) ram[p * 4 + b] = (devices[p] >> (b * 8)) & 255;
        uint16_t buttons = p < active ? uint16_t(input(p, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_MASK)) : 0;
        ram[32 + p * 2] = buttons & 255; ram[33 + p * 2] = buttons >> 8;
        int16_t x = p < active && devices[p] == analog ?
            input(p, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X) : 0;
        ram[48 + p * 2] = uint16_t(x) & 255; ram[49 + p * 2] = uint16_t(x) >> 8;
    }
    static std::array<uint32_t, 256> pixels{};
    video(pixels.data(), 16, 16, 64);
}
}
