// Deterministic fixture; no commercial ROM or firmware needed.
#include <libretro.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include <GL/gl.h>
#include <GL/glext.h>

static retro_environment_t environment;
static retro_video_refresh_t video;
static retro_audio_sample_batch_t audio;
static retro_audio_sample_t audio_sample;
static bool single_audio = false, mixed_audio = false;
static bool settling_timing = false;
static double reported_fps = 56.4;
static bool unavailable_saves = false;
static retro_input_poll_t poll;
static retro_input_state_t input;
static std::array<unsigned char, 32> ram{};
static unsigned frame, format;
static std::array<uint32_t, 68 * 48> pixels32;
static std::array<uint16_t, 68 * 48> pixels16;
static retro_hw_render_callback hw{};
static bool hardware = false, context_live = false;
static bool mixed_video = false;
static bool hardware_resize = false;
static std::string hardware_size;
static retro_system_av_info hardware_av{}, hardware_requested_av{};
static unsigned hardware_render_width = 64, hardware_render_height = 48;
static bool initialized = false;
static std::array<unsigned, 2> devices{};
static unsigned disc_index = 0;
static bool disc_ejected = false;

static void emit_audio() {
    std::array<int16_t, 1564> sound{};
    if (single_audio || mixed_audio) {
        for (unsigned n = 0; n < sound.size() / 2; ++n) {
            sound[n * 2] = int16_t(int((n * 37 + frame + 1) % 20001) - 10000);
            sound[n * 2 + 1] = int16_t(int((n * 53 + (frame + 1) * 7) % 18001) - 9000);
        }
        for (unsigned n = 0; n < sound.size() / 2;) {
            if (mixed_audio && n == 17) {
                audio(sound.data() + n * 2, 746); n += 746;
            } else {
                audio_sample(sound[n * 2], sound[n * 2 + 1]); ++n;
            }
        }
    } else audio(sound.data(), sound.size() / 2);
}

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
void retro_set_audio_sample(retro_audio_sample_t callback) { require_initialized(); audio_sample = callback; }
void retro_set_audio_sample_batch(retro_audio_sample_batch_t callback) { require_initialized(); audio = callback; }
void retro_set_input_poll(retro_input_poll_t callback) { require_initialized(); poll = callback; }
void retro_set_input_state(retro_input_state_t callback) { require_initialized(); input = callback; }
void retro_init() {
    initialized = true;
    video = nullptr; audio = nullptr; audio_sample = nullptr; poll = nullptr; input = nullptr;
    single_audio = mixed_audio = false;
    frame = 0; ram.fill(0); devices.fill(0); hardware = context_live = hardware_resize = mixed_video = false;
    settling_timing = false; reported_fps = 56.4;
    unavailable_saves = false;
    hardware_size = "initial"; hardware_av = {{64, 48, 96, 80, 4.f / 3.f}, {56.4, 44100}};
    hardware_requested_av = hardware_av; hardware_render_width = 64; hardware_render_height = 48;
    disc_index = 0; disc_ejected = false;
}
void retro_deinit() { initialized = false; }
unsigned retro_api_version() { return RETRO_API_VERSION; }
void retro_get_system_info(retro_system_info* info) {
    const char* name = std::getenv("LILT_FIXTURE_CORE_NAME");
    *info = {name ? name : "Lilt fixture", "1", "test|menu|565|1555|8888|hw|buffer", true, false};
}
void retro_get_system_av_info(retro_system_av_info* info) {
    // Hardware cores often render only a subrectangle of their maximum FBO.
    *info = {{64, 48, 96, 80, 4.f / 3.f}, {reported_fps, 44100}};
}
bool retro_load_game(const retro_game_info* game) {
    unavailable_saves = std::strstr(game->path, ".save-unavailable");
    settling_timing = std::strstr(game->path, ".timing-settle");
    single_audio = std::strstr(game->path, ".audio-single");
    mixed_audio = std::strstr(game->path, ".audio-mixed");
    if (std::strstr(game->path, ".rumble-on-load")) {
        retro_rumble_interface motors{};
        if (environment(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &motors) && motors.set_rumble_state)
            motors.set_rumble_state(0, RETRO_RUMBLE_STRONG, 12000);
    }
    if (std::strstr(game->path, ".notice")) {
        char text[] = "arbitrary core notification\nwith additional details";
        auto level = std::strstr(game->path, ".notice-info") ? RETRO_LOG_INFO : RETRO_LOG_ERROR;
        retro_message_ext message{text, 5000, 7, level, RETRO_MESSAGE_TARGET_OSD,
                                  RETRO_MESSAGE_TYPE_NOTIFICATION, -1};
        environment(RETRO_ENVIRONMENT_SET_MESSAGE_EXT, &message);
        text[0] = '\0';
        if (std::strstr(game->path, ".notice-fail")) return false;
    }
    // PicoDrive's default (frameskip off) unregisters this callback on load.
    if (std::strstr(game->path, ".buffer") &&
        !environment(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, nullptr))
        return false;
    if (std::strstr(game->path, ".menu")) menu_options();
    if (std::strstr(game->path, ".options")) {
        // Both updates retain the initial option count. The first is an
        // intermediate list, before content-dependent choices are available.
        retro_variable intermediate[]{{"fixture_color", "Intermediate color; red|blue"}, {}};
        retro_variable final[]{{"fixture_color", "Final color; red|green|blue"}, {}};
        environment(RETRO_ENVIRONMENT_SET_VARIABLES, intermediate);
        environment(RETRO_ENVIRONMENT_SET_VARIABLES, final);
    }
    format = std::strstr(game->path, ".565") ? RETRO_PIXEL_FORMAT_RGB565 :
        std::strstr(game->path, ".1555") ? RETRO_PIXEL_FORMAT_0RGB1555 : RETRO_PIXEL_FORMAT_XRGB8888;
    retro_pixel_format pixel_format = retro_pixel_format(format);
    if (!environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &pixel_format)) return false;
    if (std::strstr(game->path, ".hw")) {
        hardware = true;
        hardware_resize = std::strstr(game->path, ".hw-resize");
        mixed_video = std::strstr(game->path, ".mixed-video");
        retro_variable controls[3]{};
        unsigned count = 0;
        if (hardware_resize) controls[count++] =
            {"fixture_hw_size", "Hardware size; initial|grow|shrink|same|geometry|invalid|timing|combined"};
        if (mixed_video) controls[count++] =
            {"fixture_video_output", "Video output; hardware|software|software-large|duplicate|software-then-hardware|sequence"};
        if (count) environment(RETRO_ENVIRONMENT_SET_VARIABLES, controls);
        hw = {};
        hw.context_type = RETRO_HW_CONTEXT_OPENGL_CORE;
        hw.version_major = 3; hw.version_minor = 3;
        hw.bottom_left_origin = !std::strstr(game->path, ".top-left");
        hw.depth = true; hw.stencil = true;
        hw.cache_context = std::strstr(game->path, ".hw-resize-cached");
        hw.context_reset = []() {
            context_live = true; ++ram[8];
            hardware_render_width = hardware_requested_av.geometry.base_width;
            hardware_render_height = hardware_requested_av.geometry.base_height;
            if (hardware_resize && ram[8] > 1) {
                // Renderer rebuilding can issue temporary geometry/AV updates.
                // A nested AV resize must not recurse or replace the outer one.
                retro_game_geometry temporary{1, 1, 1, 1, 1};
                environment(RETRO_ENVIRONMENT_SET_GEOMETRY, &temporary);
                auto nested = hardware_requested_av; nested.geometry.max_width += 128;
                ram[15] |= environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &nested);
            }
        };
        hw.context_destroy = []() { context_live = false; ++ram[9]; };
        return environment(RETRO_ENVIRONMENT_SET_HW_RENDER, &hw);
    }
    return true;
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
    if (unavailable_saves && frame == 0) {
        const char* directory = nullptr;
        if (environment(RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY, &directory) && directory) {
            std::filesystem::rename(directory, std::string(directory) + ".available");
            std::ofstream(directory) << "unavailable";
        }
    }
    if (settling_timing && (frame == 0 || frame == 3)) {
        // Reproduce Dolphin's boot transient: a full AV update doubles the
        // clock, then only SET_GEOMETRY announces its settled refresh rate.
        reported_fps = frame == 0 ? 120.0 : 60.0;
        retro_system_av_info next{}; retro_get_system_av_info(&next);
        if (frame == 0) environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &next);
        else environment(RETRO_ENVIRONMENT_SET_GEOMETRY, &next.geometry);
    }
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
        if (hardware_resize) {
            retro_variable size{"fixture_hw_size", nullptr};
            environment(RETRO_ENVIRONMENT_GET_VARIABLE, &size);
            if (size.value && hardware_size != size.value) {
                hardware_size = size.value;
                auto next = hardware_av;
                bool geometry_only = hardware_size == "geometry";
                if (hardware_size == "grow") next.geometry = {160, 120, 192, 160, 4.f / 3.f};
                else if (hardware_size == "shrink") next.geometry = {32, 24, 48, 40, 4.f / 3.f};
                else if (geometry_only) next.geometry = {40, 30, 1, 1, 4.f / 3.f};
                else if (hardware_size == "invalid") next.geometry.max_width = ~0u;
                else if (hardware_size == "initial") next.geometry = {64, 48, 96, 80, 4.f / 3.f};
                else if (hardware_size == "timing") next.timing = {50, 48000};
                else if (hardware_size == "combined") {
                    next.geometry = {160, 120, 192, 160, 4.f / 3.f};
                    next.timing = {50, 48000};
                }
                // Non-default core-owned bindings catch accidental context
                // switches, leaked bindings, and allocation through a bound PBO.
                GLuint textures[1]{}, buffers[1]{}, renderbuffers[1]{}, fbos[2]{};
                GLint active = 0; glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
                glActiveTexture(GL_TEXTURE3);
                glGenTextures(1, textures); glBindTexture(GL_TEXTURE_2D, textures[0]);
                glGenBuffers(1, buffers); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffers[0]);
                glBufferData(GL_PIXEL_UNPACK_BUFFER, 1, nullptr, GL_STATIC_DRAW);
                glGenRenderbuffers(1, renderbuffers); glBindRenderbuffer(GL_RENDERBUFFER, renderbuffers[0]);
                glGenFramebuffers(2, fbos);
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbos[0]);
                glBindFramebuffer(GL_READ_FRAMEBUFFER, fbos[1]);
                if (hardware_size == "grow")
                    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(hw.get_current_framebuffer()));
                glViewport(17, 19, 23, 29);
                glEnable(GL_SCISSOR_TEST); glScissor(5, 7, 11, 13);
                auto bindings = [] {
                    std::array<GLint, 15> state{};
                    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &state[0]);
                    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &state[1]);
                    glGetIntegerv(GL_TEXTURE_BINDING_2D, &state[2]);
                    glGetIntegerv(GL_RENDERBUFFER_BINDING, &state[3]);
                    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &state[4]);
                    glGetIntegerv(GL_ACTIVE_TEXTURE, &state[5]);
                    glGetIntegerv(GL_VIEWPORT, &state[6]);
                    glGetIntegerv(GL_SCISSOR_BOX, &state[10]);
                    state[14] = glIsEnabled(GL_SCISSOR_TEST);
                    return state;
                };
                auto before = bindings();
                hardware_requested_av = next;
                bool accepted = environment(geometry_only ? RETRO_ENVIRONMENT_SET_GEOMETRY :
                    RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, geometry_only ? static_cast<void*>(&next.geometry) : &next);
                ram[10] = accepted;
                ram[11] = before == bindings() && glIsTexture(textures[0]) && context_live;
                glDeleteFramebuffers(2, fbos);
                glDeleteRenderbuffers(1, renderbuffers);
                glDeleteBuffers(1, buffers);
                glDeleteTextures(1, textures);
                glActiveTexture(GLenum(active));
                if (accepted) {
                    if (geometry_only) {
                        next.geometry.max_width = hardware_av.geometry.max_width;
                        next.geometry.max_height = hardware_av.geometry.max_height;
                    }
                    hardware_av = next;
                    if (hw.cache_context || geometry_only) {
                        hardware_render_width = next.geometry.base_width;
                        hardware_render_height = next.geometry.base_height;
                    }
                }
            }
        }
        if (mixed_video) {
            retro_variable output{"fixture_video_output", nullptr};
            environment(RETRO_ENVIRONMENT_GET_VARIABLE, &output);
            if (output.value && std::strcmp(output.value, "sequence") == 0)
                output.value = frame % 4 == 1 ? "software" : frame % 4 == 2 ? "duplicate" : "hardware";
            if (output.value && std::strcmp(output.value, "hardware") != 0) {
                bool followed_by_hardware = std::strcmp(output.value, "software-then-hardware") == 0;
                if (std::strcmp(output.value, "duplicate") == 0) video(nullptr, 999, 777, 0);
                else {
                    // Padded, unaligned rows and four corners distinguish this
                    // CPU frame from the hardware frame and expose orientation.
                    bool large = std::strcmp(output.value, "software-large") == 0;
                    unsigned w = large ? 128 : 32, h = large ? 96 : 24;
                    unsigned bpp = format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2, pitch = w * bpp + 3;
                    // Spare readable padding also makes a broken frontend's
                    // inherited unpack stride fail by pixels, not an OOB read.
                    std::vector<unsigned char> pixels(pitch * h + 8192, 0x5a);
                    constexpr std::array<uint32_t, 4> colors{0x000000ff, 0x00ffffff, 0x0000ff00, 0x00ff0000};
                    for (unsigned y = 0; y < h; ++y) for (unsigned x = 0; x < w; ++x) {
                        auto color = colors[y < h / 2 ? (x < w / 2 ? 0 : 1) : (x < w / 2 ? 3 : 2)];
                        if (bpp == 4) std::memcpy(pixels.data() + y * pitch + x * bpp, &color, bpp);
                        else {
                            uint16_t value = format == RETRO_PIXEL_FORMAT_RGB565 ?
                                uint16_t(((color >> 8) & 0xf800) | ((color >> 5) & 0x07e0) | ((color >> 3) & 0x001f)) :
                                uint16_t(((color >> 9) & 0x7c00) | ((color >> 6) & 0x03e0) | ((color >> 3) & 0x001f));
                            std::memcpy(pixels.data() + y * pitch + x * bpp, &value, bpp);
                        }
                    }
                    GLint active = 0; glGetIntegerv(GL_ACTIVE_TEXTURE, &active);
                    glActiveTexture(GL_TEXTURE3);
                    GLuint texture = 0, buffer = 0;
                    glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
                    glGenBuffers(1, &buffer); glBindBuffer(GL_PIXEL_UNPACK_BUFFER, buffer);
                    glBufferData(GL_PIXEL_UNPACK_BUFFER, 1, nullptr, GL_STATIC_DRAW);
                    glPixelStorei(GL_UNPACK_ALIGNMENT, 8); glPixelStorei(GL_UNPACK_ROW_LENGTH, 73);
                    glPixelStorei(GL_UNPACK_SKIP_ROWS, 2); glPixelStorei(GL_UNPACK_SKIP_PIXELS, 3);
                    glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_TRUE);
                    auto state = [] {
                        std::array<GLint, 8> value{};
                        constexpr GLenum names[]{GL_ACTIVE_TEXTURE, GL_TEXTURE_BINDING_2D, GL_PIXEL_UNPACK_BUFFER_BINDING,
                            GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS,
                            GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SWAP_BYTES};
                        for (unsigned i = 0; i < value.size(); ++i) glGetIntegerv(names[i], &value[i]);
                        return value;
                    };
                    auto before = state();
                    video(pixels.data(), w, h, pitch);
                    ram[11] = before == state();
                    glDeleteBuffers(1, &buffer); glDeleteTextures(1, &texture);
                    glPixelStorei(GL_UNPACK_ALIGNMENT, 4); glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
                    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0); glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
                    glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE); glActiveTexture(GLenum(active));
                }
                if (!followed_by_hardware) { emit_audio(); ++frame; return; }
            }
        }
        // Non-cached cores model SwanStation: only context_reset rebuilds the
        // internal-resolution resources after an AV maximum-size change.
        unsigned w = hardware_resize ? hardware_render_width : 64;
        unsigned h = hardware_resize ? hardware_render_height : 48;
        glBindFramebuffer(GL_FRAMEBUFFER, GLuint(hw.get_current_framebuffer()));
        glViewport(0, 0, w, h);
        glDisable(GL_SCISSOR_TEST);
        // Poison the unused FBO area. Sampling outside 64x48 must never reveal it.
        glClearColor(1, 0, 1, 0);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
        glEnable(GL_SCISSOR_TEST); glScissor(0, 0, w, h);
        glClearColor(1, 0, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        glScissor(0, hw.bottom_left_origin ? h / 2 : 0, w, hw.bottom_left_origin ? h - h / 2 : h / 2);
        glClearColor(0, 1, 0, 0); glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
        video(RETRO_HW_FRAME_BUFFER_VALID, w, h, 0);
        emit_audio();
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
    emit_audio();
    ++frame;
}
}
