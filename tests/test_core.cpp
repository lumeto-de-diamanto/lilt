// Deterministic fixture; no commercial ROM or firmware needed.
#include <libretro.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <GL/gl.h>
#include <GL/glext.h>

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_input_poll_t poll;
static retro_input_state_t input;
static std::array<unsigned char, 32> ram{};
static unsigned frame, format;
static std::array<uint32_t, 68 * 48> pixels32;
static std::array<uint16_t, 68 * 48> pixels16;
static retro_hw_render_callback hw{};
static bool hardware = false, context_live = false;
static bool initialized = false;
static std::array<unsigned, 2> devices{};
static unsigned disc_index = 0;
static bool disc_ejected = false;

static void require_initialized() {
    // Like Mesen, callback setters depend on objects created during retro_init.
    // Keep this active in release builds so every runtime smoke test covers order.
    if (!initialized) {
        std::fputs("Fixture: callback registered before retro_init\n", stderr);
        std::abort();
    }
}

static void menu_options() {
    static retro_core_option_v2_category categories[]{
        {"display", "Display Settings", "Configure fixture video."},
        {"port", "Port Settings", "Configure fixture controllers."},
        {"extras", "Extra Settings", "A scrolling list."}, {}};
    static std::array<std::string, 22> keys, titles;
    static std::array<retro_core_option_v2_definition, 27> definitions{};
    static std::array<std::string, 16> scales, scale_labels;
    definitions[0] = {"fixture_color", "Fixture color", nullptr, "Choose a fixture color.", nullptr, "display",
                      {{"red", "Red"}, {"green", "Green"}}, "red"};
    definitions[1] = {"swanstation_Controller1_ForceAnalog", "P1 force analog", nullptr, "Force analog mode.", nullptr, "port",
                      {{"false", "Off"}, {"true", "On"}}, "false"};
    definitions[2] = {"swanstation_Controller2_ForceAnalog", "P2 force analog", nullptr, "Force analog mode.", nullptr, "port",
                      {{"false", "Off"}, {"true", "On"}}, "false"};
    for (unsigned n = 0; n < keys.size(); ++n) {
        keys[n] = "fixture_extra_" + std::to_string(n);
        titles[n] = "Extra option " + std::to_string(n);
        definitions[3 + n] = {keys[n].c_str(), titles[n].c_str(), nullptr, "A scrolling fixture choice.", nullptr, "extras",
                              {{"off", "Off"}, {"on", "On"}}, "off"};
    }
    definitions[25] = {};
    definitions[25].key = "fixture_resolution";
    definitions[25].desc = "Internal Resolution Scale";
    definitions[25].info = "A long dropdown.";
    definitions[25].category_key = "display";
    definitions[25].default_value = "1";
    for (unsigned n = 0; n < scales.size(); ++n) {
        scales[n] = std::to_string(n + 1); scale_labels[n] = scales[n] + "x";
        definitions[25].values[n] = {scales[n].c_str(), scale_labels[n].c_str()};
    }
    static retro_core_options_v2 options{categories, definitions.data()};
    environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2, &options);
    static retro_disk_control_callback disk{};
    disk.get_num_images = []() -> unsigned { return 2; };
    disk.get_image_index = []() -> unsigned { return disc_index; };
    disk.get_eject_state = []() { return disc_ejected; };
    disk.set_eject_state = [](bool ejected) { disc_ejected = ejected; return true; };
    disk.set_image_index = [](unsigned index) {
        if (!disc_ejected || index >= 2) return false;
        disc_index = index; return true;
    };
    environment(RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE, &disk);
}

extern "C" {
void retro_set_environment(retro_environment_t callback) {
    environment = callback;
    static retro_variable vars[]{{"fixture_color", "Fixture color; red|green"}, {nullptr, nullptr}};
    environment(RETRO_ENVIRONMENT_SET_VARIABLES, vars);
    // A "None" device with a null description is legal in real-world cores.
    static retro_controller_description descriptions[]{
        {nullptr, 0}, {"RetroPad", RETRO_DEVICE_JOYPAD},
        {"Analog Controller (DualShock)", RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0)}};
    static retro_controller_info ports[]{{descriptions, 3}, {descriptions, 3}, {nullptr, 0}};
    environment(RETRO_ENVIRONMENT_SET_CONTROLLER_INFO, ports);
}
void retro_set_video_refresh(retro_video_refresh_t callback) { require_initialized(); video = callback; }
void retro_set_audio_sample(retro_audio_sample_t) { require_initialized(); }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t callback) { require_initialized(); audio = callback; }
void retro_set_input_poll(retro_input_poll_t callback) { require_initialized(); poll = callback; }
void retro_set_input_state(retro_input_state_t callback) { require_initialized(); input = callback; }
void retro_init() {
    initialized = true;
    video = nullptr; audio = nullptr; poll = nullptr; input = nullptr;
    frame = 0; ram.fill(0); devices.fill(0); hardware = context_live = false; disc_index = 0; disc_ejected = false;
}
void retro_deinit() { initialized = false; }
unsigned retro_api_version() { return RETRO_API_VERSION; }
void retro_get_system_info(retro_system_info* info) {
    *info = {"Lilt fixture", "1", "test|menu|565|1555|8888|hw|buffer", true, false};
}
void retro_get_system_av_info(retro_system_av_info* info) {
    // Hardware cores often render only a subrectangle of their maximum FBO.
    *info = {{64, 48, 96, 80, 4.f / 3.f}, {56.4, 44100}};
}
bool retro_load_game(const retro_game_info* game) {
    // PicoDrive's default (frameskip off) unregisters this callback on load.
    if (std::strstr(game->path, ".buffer") &&
        !environment(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, nullptr))
        return false;
    if (std::strstr(game->path, ".menu")) menu_options();
    if (std::strstr(game->path, ".hw")) {
        hardware = true;
        hw = {};
        hw.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
        hw.version_major = 3; hw.version_minor = 3; hw.bottom_left_origin = true;
        hw.depth = true; hw.stencil = true;
        hw.context_reset = []() { context_live = true; };
        hw.context_destroy = []() { context_live = false; };
        return environment(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw);
    }
    format = std::strstr(game->path, ".565") ? RETRO_PIXEL_FORMAT_RGB565 :
        std::strstr(game->path, ".1555") ? RETRO_PIXEL_FORMAT_0RGB1555 : RETRO_PIXEL_FORMAT_XRGB8888;
    retro_pixel_format pixel_format = retro_pixel_format(format);
    return environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &pixel_format);
}
void retro_unload_game() {}
void retro_reset() {
    frame = 0;
    ++ram[24]; // Reset count; init/load clears it, reset must not clear SRAM.
    for (unsigned i = 25; i < 29; ++i) ram[i] = 0;
    // FBO names are context-local: this also detects resetting a hardware core
    // while the frontend's context (rather than the core's) is current.
    ram[29] = hardware && context_live && glIsFramebuffer(GLuint(hw.get_current_framebuffer()));
}
void retro_set_controller_port_device(unsigned port, unsigned device) {
    if (port < devices.size()) devices[port] = device;
}
void* retro_get_memory_data(unsigned type) { return type == RETRO_MEMORY_SAVE_RAM ? ram.data() : nullptr; }
size_t retro_get_memory_size(unsigned type) { return type == RETRO_MEMORY_SAVE_RAM ? ram.size() : 0; }
void retro_run() {
    poll();
    for (unsigned i = 0; i < 4; ++i) ram[25 + i] = (frame >> (i * 8)) & 255;
    ram[0] = 42;
    ram[1] = input(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B);
    for (unsigned p = 0; p < devices.size(); ++p) {
        ram[2 + p * 2] = devices[p] & 255;
        ram[3 + p * 2] = devices[p] >> 8;
    }
    const int16_t axis = (devices[0] & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG ?
        input(0, RETRO_DEVICE_ANALOG, RETRO_DEVICE_INDEX_ANALOG_LEFT, RETRO_DEVICE_ID_ANALOG_X) : 0;
    ram[6] = uint16_t(axis) & 255;
    ram[7] = uint16_t(axis) >> 8;
    ram[12] = disc_index; ram[13] = disc_ejected;
    retro_variable color{"fixture_color", nullptr}; environment(RETRO_ENVIRONMENT_GET_VARIABLE, &color);
    bool green = color.value && std::strcmp(color.value, "green") == 0;
    ram[14] = green;
    // Record the real frontend pointer callback without changing video fixtures.
    int16_t px = input(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_X);
    int16_t py = input(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_Y);
    ram[16] = uint16_t(px) & 255; ram[17] = uint16_t(px) >> 8;
    ram[18] = uint16_t(py) & 255; ram[19] = uint16_t(py) >> 8;
    // Byte 20 is reserved by the independent SRAM-restoration smoke test.
    ram[22] = input(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_PRESSED);
    ram[23] = input(0, RETRO_DEVICE_POINTER, 0, RETRO_DEVICE_ID_POINTER_COUNT);
    ram[30] = input(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_c);
    ram[31] = input(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_x);
    ram[21] = input(0, RETRO_DEVICE_KEYBOARD, 0, RETROK_KP8);
    if (hardware) {
        if (!context_live) return;
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(hw.get_current_framebuffer()));
        glViewport(0, 0, 64, 48);
        glDisable(GL_SCISSOR_TEST);
        // Poison the unused FBO area. Sampling outside 64x48 must never reveal it.
        glClearColor(1, 0, 1, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST); glScissor(0, 0, 64, 48);
        glClearColor(1, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        glScissor(0, 24, 64, 24);
        glClearColor(0, 1, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        video(RETRO_HW_FRAME_BUFFER_VALID, 64, 48, 0);
        std::array<int16_t, 1564> sound{};
        audio(sound.data(), 782);
        ++frame;
        return;
    }
    // Padded rows catch frontends that ignore pitch. Alpha is intentionally zero.
    for (unsigned y = 0; y < 48; ++y) for (unsigned x = 0; x < 68; ++x) {
        pixels32[y * 68 + x] = x >= 64 ? 0xff : green ? 0x0000ff00 : 0x00ff0000;
        pixels16[y * 68 + x] = x >= 64 ? 0x001f :
            format == RETRO_PIXEL_FORMAT_RGB565 ? (green ? 0x07e0 : 0xf800) : (green ? 0x03e0 : 0x7c00);
    }
    video(format == RETRO_PIXEL_FORMAT_XRGB8888 ? static_cast<void*>(pixels32.data()) : pixels16.data(),
          64, 48, 68 * (format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2));
    std::array<int16_t, 1564> sound{};
    audio(sound.data(), 782);
    ++frame;
}
}
