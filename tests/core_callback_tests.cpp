// Reproduces PicoDrive's legal null audio-buffer callback, using only a fixture.
#include "runtime.hpp"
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
        Video video(settings, true);
        Input input;
        Core core(settings, video, input);
        auto game = temporary.path / "audio.buffer";
        std::ofstream(game) << "fixture";
        auto profiles = settings.profiles, bindings = settings.core_bindings;
        core.load(argv[1], game); // Used to fault inside the fixture's retro_load_game.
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
        core.load(argv[1], game);
        core.run();
        check(reports == 2 && !core.buffer_status.callback && core.loaded, "reload retained stale callback");
        core.unload();
        check(settings.profiles == profiles && settings.core_bindings == bindings &&
              settings.options == options, "callback changes altered saved preferences");
        check(SDL_GL_GetCurrentContext() == video.frontend, "frontend context not restored");
        std::cout << "PASS: NULL audio callback on load, repeated unregister, dispatch, reregister, empty callback and reload\n";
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
