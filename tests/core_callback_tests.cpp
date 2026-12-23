// Core callback and save-buffer interoperability, using only a fixture.
#include "runtime.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static unsigned reports = 0;
static bool valid_report = true;
static void buffer_report(bool active, unsigned occupancy, bool) {
    ++reports;
    valid_report &= active && occupancy <= 100;
}

static std::array<unsigned char, 128 * 1024> save_ram;
static std::array<unsigned char, 16> rtc_ram;
static size_t save_ram_size = save_ram.size();

static void mgba_save_tests(Core& core, const fs::path& root) {
    struct Restore {
        Core& core;
        fs::path path = core.path, game = core.game;
        std::string directory = core.save_dir;
        retro_system_info info = core.info;
        retro_system_av_info av = core.av;
        uint64_t frames = core.frames;
        decltype(&retro_get_memory_data) data = core.retro_get_memory_data;
        decltype(&retro_get_memory_size) size = core.retro_get_memory_size;
        ~Restore() {
            core.path = path; core.game = game; core.save_dir = directory;
            core.info = info; core.av = av; core.frames = frames;
            core.retro_get_memory_data = data; core.retro_get_memory_size = size;
        }
    } restore{core};
    core.path = root / "MGBA_LIBRETRO.SO";
    core.game = root / "save-test.gba"; core.save_dir = (root / "mgba-saves").string();
    fs::create_directories(core.save_dir);
    core.info.library_name = "mGBA";
    core.av.geometry.base_width = 240; core.av.geometry.base_height = 160;
    core.frames = 0;
    core.retro_get_memory_data = [](unsigned type) -> void* {
        return type == RETRO_MEMORY_SAVE_RAM ? save_ram.data() :
               type == RETRO_MEMORY_RTC ? rtc_ram.data() : nullptr;
    };
    core.retro_get_memory_size = [](unsigned type) -> size_t {
        return type == RETRO_MEMORY_SAVE_RAM ? save_ram_size :
               type == RETRO_MEMORY_RTC ? rtc_ram.size() : 0;
    };
    auto file = fs::path(core.save_dir) / "save-test.srm";
    auto write_save = [&](size_t size) {
        std::vector<char> bytes(size, char(0xad));
        atomic_write(file, bytes.data(), bytes.size());
    };
    for (size_t size : {512u, 8192u, 32768u, 65536u, 131072u}) {
        write_save(size); save_ram.fill(0x55);
        core.save_memory(true);
        check(std::all_of(save_ram.begin(), save_ram.begin() + size, [](auto b) { return b == 0xad; }),
              "mGBA SRAM/EEPROM prefix not restored");
        check(std::all_of(save_ram.begin() + size, save_ram.end(), [](auto b) { return b == 0xff; }),
              "mGBA autodetect tail not padded as erased");
        check(fs::file_size(file) == size, "restore resized the existing save");
    }
    auto rejected = [&](size_t size) {
        write_save(size); save_ram.fill(0x55);
        bool failed = false;
        try { core.save_memory(true); } catch (const std::runtime_error&) { failed = true; }
        check(failed && fs::file_size(file) == size &&
              std::all_of(save_ram.begin(), save_ram.end(), [](auto b) { return b == 0x55; }),
              "mismatched save was accepted or changed");
    };
    for (size_t size : {0u, 513u, 32769u, 131073u}) rejected(size);
    core.path = root / "other_libretro.so"; rejected(32768);
    core.path = root / "mgba_libretro.so";
    core.info.library_name = "Other"; rejected(32768);
    core.info.library_name = "mGBA";
    core.av.geometry.base_width = 160; core.av.geometry.base_height = 144; rejected(32768);
    core.av.geometry.base_width = 240; core.av.geometry.base_height = 160;
    save_ram_size = 65536; rejected(32768); save_ram_size = save_ram.size();
    core.frames = 1; rejected(32768); core.frames = 0;
    write_save(save_ram.size());
    auto rtc_file = fs::path(core.save_dir) / "save-test.rtc";
    atomic_write(rtc_file, "bad", 3); rtc_ram.fill(0x55);
    bool failed = false;
    try { core.save_memory(true); } catch (const std::runtime_error&) { failed = true; }
    check(failed && fs::file_size(rtc_file) == 3 &&
          std::all_of(rtc_ram.begin(), rtc_ram.end(), [](auto b) { return b == 0x55; }),
          "mGBA RTC mismatch protection changed");
    // Once detected, save exactly the core's current size, not a padded file.
    save_ram_size = 32768; core.save_memory(); save_ram_size = save_ram.size();
    check(fs::file_size(file) == 32768, "mGBA detected-size save was padded on disk");
}

int main(int argc, char** argv) {
    try {
        check(argc == 2 || argc == 4, "usage: core_callback_tests fixture.so [picodrive.so generated-test.md]");
        auto name = (fs::temp_directory_path() / "lilt-callbacks-XXXXXX").string();
        auto directory = mkdtemp(name.data());
        check(directory != nullptr, "create isolated test directory");
        struct DirectoryGuard {
            fs::path path;
            ~DirectoryGuard() { std::error_code error; fs::remove_all(path, error); }
        } temporary{directory};
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(temporary.path);
        settings.fullscreen = false;
        settings.rumble = false;
        Video video(settings, true);
        Input input;
        Core core(settings, video, input);
        check(!input.rumble_enabled, "persisted rumble Off not applied without a menu");
        auto game = temporary.path / "audio.buffer";
        std::ofstream(game) << "fixture";
        auto profiles = settings.profiles, bindings = settings.core_bindings;
        core.load(argv[1], game); // Used to fault inside the fixture's retro_load_game.
        check(!input.rumble_enabled, "core load reenabled disabled rumble");
        auto options = settings.options; // Option registration itself installs fixture defaults.
        check(core.loaded && !core.buffer_status.callback, "null-on-load did not unregister");
        retro_audio_buffer_status_callback callback{buffer_report};
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &callback),
              "register buffer callback");
        core.run();
        check(reports == 1 && valid_report, "registered callback did not run with valid status");
        auto submitted = core.audio.submitted;
        for (unsigned n = 0; n < 3; ++n)
            check(Core::environment_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, nullptr),
                  "NULL must return success even without an existing callback");
        check(!core.buffer_status.callback && core.callback_error.empty(), "NULL did not clear callback cleanly");
        core.run(); core.run();
        check(reports == 1 && core.frames == 3 && core.audio.submitted > submitted,
              "unregister invoked stale callback or stopped emulation/audio");
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &callback),
              "reregister buffer callback");
        core.run();
        check(reports == 2 && valid_report, "reregistered callback did not resume");
        retro_audio_buffer_status_callback empty{};
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &empty),
              "empty callback registration rejected");
        core.run();
        check(reports == 2, "empty registration retained old callback");
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK, &callback),
              "register before reload");
        core.unload();
        settings.rumble = true;
        core.load(argv[1], game);
        check(input.rumble_enabled, "core reload ignored the global rumble policy");
        core.run();
        check(reports == 2 && !core.buffer_status.callback && core.loaded, "reload retained stale callback");
        core.unload();
        check(settings.profiles == profiles && settings.core_bindings == bindings &&
              settings.options == options, "callback changes altered saved preferences");
        check(SDL_GL_GetCurrentContext() == video.frontend, "frontend context not restored");
        std::cout << "PASS: NULL audio callback on load, repeated unregister, dispatch, reregister, empty callback and reload\n";
        core.load(argv[1], game);
        mgba_save_tests(core, temporary.path);
        core.unload();
        std::cout << "PASS: mGBA SRAM/EEPROM restore sizes, erased padding and scoped mismatch protection\n";
        if (argc == 4) {
            // Optional real-core compatibility check: all writes still go to
            // this harness's private system/save directories, never user data.
            for (unsigned session = 0; session < 2; ++session) {
                core.load(argv[2], argv[3]);
                check(core.info.library_name && std::string_view(core.info.library_name) == "PicoDrive",
                      "optional core must be PicoDrive");
                for (const char* mode : {"disabled", "auto", "manual", "disabled", "auto", "disabled"}) {
                    core.change_option("picodrive_frameskip", mode);
                    for (unsigned n = 0; n < 65; ++n) core.run();
                    check(bool(core.buffer_status.callback) == (std::string_view(mode) != "disabled"),
                          "PicoDrive frameskip registration/unregistration mismatch");
                    core.reset();
                    core.run();
                }
                check(core.frames == 396 && core.video_frames > 0 && core.audio.submitted > 0 &&
                      core.callback_error.empty(), "real-core execution/audio/video failed");
                core.unload();
            }
            std::cout << "PASS: real PicoDrive load, live frameskip off/auto/manual toggles, reset and reload\n";
        }
    } catch (const std::exception& error) {
        std::cerr << "Core callback test: " << error.what() << '\n';
        return 1;
    }
}
