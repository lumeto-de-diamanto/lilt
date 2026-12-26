// Core callback and save-buffer interoperability, using only a fixture.
#include "runtime.hpp"
#include "test_support.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <limits>
#include <memory>
#include <stdexcept>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static bool fail_audio_open = false, fail_audio_resume = false, fail_audio_put = false;
static bool memory_audio_resume = false;
static std::set<SDL_AudioStream*> audio_streams;
extern "C" SDL_AudioStream* SDLCALL __real_SDL_OpenAudioDeviceStream(
    SDL_AudioDeviceID, const SDL_AudioSpec*, SDL_AudioStreamCallback, void*);
extern "C" bool SDLCALL __real_SDL_ResumeAudioStreamDevice(SDL_AudioStream*);
extern "C" void SDLCALL __real_SDL_DestroyAudioStream(SDL_AudioStream*);
extern "C" bool SDLCALL __real_SDL_PutAudioStreamData(SDL_AudioStream*, const void*, int);
extern "C" SDL_AudioStream* SDLCALL __wrap_SDL_OpenAudioDeviceStream(
    SDL_AudioDeviceID device, const SDL_AudioSpec* spec, SDL_AudioStreamCallback callback, void* userdata) {
    if (fail_audio_open) { SDL_SetError("Injected audio device open failure"); return nullptr; }
    auto* stream = __real_SDL_OpenAudioDeviceStream(device, spec, callback, userdata);
    if (stream) audio_streams.insert(stream);
    return stream;
}
extern "C" bool SDLCALL __wrap_SDL_ResumeAudioStreamDevice(SDL_AudioStream* stream) {
    if (fail_audio_resume) return SDL_SetError("Injected audio device resume failure");
    if (memory_audio_resume && !SDL_GetAudioStreamDevice(stream)) return true;
    return __real_SDL_ResumeAudioStreamDevice(stream);
}
extern "C" bool SDLCALL __wrap_SDL_PutAudioStreamData(SDL_AudioStream* stream, const void* data, int bytes) {
    if (fail_audio_put) return SDL_SetError("Injected audio submission failure");
    return __real_SDL_PutAudioStreamData(stream, data, bytes);
}
extern "C" void SDLCALL __wrap_SDL_DestroyAudioStream(SDL_AudioStream* stream) {
    audio_streams.erase(stream);
    __real_SDL_DestroyAudioStream(stream);
}

static void audio_open_tests() {
    {
        Audio audio;
        for (bool resume : {false, true}) {
            fail_audio_open = !resume; fail_audio_resume = resume;
            bool failed = false;
            try { audio.open(44100); } catch (const std::runtime_error&) { failed = true; }
            fail_audio_open = fail_audio_resume = false;
            check(failed && !audio.stream && audio_streams.empty(),
                  "initial audio failure published state or leaked a stream");
        }
        audio.open(44100);
        auto* original = audio.stream;
        audio.pause(true);
        std::array<int16_t, 1024> queued{};
        check(SDL_PutAudioStreamData(original, queued.data(), sizeof(queued)), "queue paused audio fixture");
        int bytes = SDL_GetAudioStreamQueued(original);
        check(bytes > 0 && SDL_AudioStreamDevicePaused(original), "audio fixture not paused/queued");
        fail_audio_open = true;
        bool failed = false;
        try { audio.open(48000); } catch (const std::runtime_error&) { failed = true; }
        fail_audio_open = false;
        check(failed && audio.stream && audio.rate == 44100 && audio.muted &&
              SDL_AudioStreamDevicePaused(audio.stream) && SDL_GetAudioStreamQueued(audio.stream) == bytes,
              "failed reopen changed queued playback or its paused state");
        fail_audio_open = fail_audio_resume = true;
        audio.open(44100);
        fail_audio_open = fail_audio_resume = false;
        check(audio.stream && SDL_GetAudioStreamQueued(audio.stream) == bytes,
              "unchanged audio rate cleared queued playback");
        for (double rate : {0., 7999., 384001., std::numeric_limits<double>::infinity(),
                            std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::max()}) {
            failed = false;
            try { audio.open(rate); } catch (const std::runtime_error&) { failed = true; }
            check(failed && audio.stream && audio.rate == 44100 && SDL_GetAudioStreamQueued(audio.stream) == bytes,
                  "invalid audio rate changed live playback");
        }
        audio.submitted = 17; audio.overflows = 3;
        audio.open(48000);
        check(audio.rate == 48000 && audio.muted && SDL_AudioStreamDevicePaused(audio.stream) &&
              audio.submitted == 17 && audio.overflows == 3,
              "paused reopen resumed playback or reset statistics");
        fail_audio_resume = true;
        failed = false;
        try { audio.pause(false); } catch (const std::runtime_error&) { failed = true; }
        fail_audio_resume = false;
        check(failed && audio.muted && SDL_AudioStreamDevicePaused(audio.stream),
              "failed playback resume published an unmuted state");
        audio.pause(false);
        fail_audio_resume = true;
        failed = false;
        try { audio.open(32000); } catch (const std::runtime_error&) { failed = true; }
        fail_audio_resume = false;
        check(failed && audio.stream && audio.rate == 48000 && !audio.muted &&
              !SDL_AudioStreamDevicePaused(audio.stream), "resume failure stopped working playback");
        audio.open(32000);
        check(audio.rate == 32000 && !SDL_AudioStreamDevicePaused(audio.stream),
              "audio reopen did not recover after a device failure");
        check(SDL_PauseAudioStreamDevice(audio.stream), "freeze private audio output");
        for (int n = 0; n < 7; ++n) check(audio.sample(int16_t(n), int16_t(-n)), "stage audio before replacement");
        double pending_ms = audio.queued_ms();
        for (bool resume : {false, true}) {
            fail_audio_open = !resume; fail_audio_resume = resume;
            bool failed = false;
            try { audio.open(44100); } catch (const std::runtime_error&) { failed = true; }
            fail_audio_open = fail_audio_resume = false;
            check(failed && audio.rate == 32000 && std::abs(audio.queued_ms() - pending_ms) < .0001,
                  "failed replacement lost pending individual samples");
        }
        audio.open(32000);
        check(std::abs(audio.queued_ms() - pending_ms) < .0001, "unchanged audio rate discarded pending samples");
        audio.open(44100);
        check(audio.queued_ms() == 0, "replacement reinterpreted old samples at a new rate");
    }
    check(audio_streams.empty(), "audio destruction leaked a stream");
    std::cout << "PASS: audio open/resume failure rollback, rate validation, paused state, retry and stream cleanup\n";
}

static std::vector<int16_t> audio_pattern(size_t frames, unsigned seed = 1) {
    std::vector<int16_t> samples(frames * 2);
    for (size_t n = 0; n < frames; ++n) {
        samples[n * 2] = int16_t(int((n * 37 + seed) % 20001) - 10000);
        samples[n * 2 + 1] = int16_t(int((n * 53 + seed * 7) % 18001) - 9000);
    }
    return samples;
}

static void memory_audio(Audio& audio, int rate = 48000) {
    SDL_AudioSpec spec{SDL_AUDIO_S16, 2, rate};
    audio.stream = SDL_CreateAudioStream(&spec, &spec);
    check(audio.stream, "create private memory audio output");
    audio.rate = rate;
}

static std::vector<int16_t> read_audio(Audio& audio) {
    check(SDL_FlushAudioStream(audio.stream), "finish memory audio output");
    int bytes = SDL_GetAudioStreamAvailable(audio.stream);
    check(bytes >= 0 && bytes % 4 == 0, "invalid stereo output size");
    std::vector<int16_t> samples(size_t(bytes) / sizeof(int16_t));
    if (bytes) check(SDL_GetAudioStreamData(audio.stream, samples.data(), bytes) == bytes, "read memory audio output");
    return samples;
}

static void audio_data_tests() {
    for (int rate : {8000, 44100, 48000, 192000, 384000}) {
        Audio audio; memory_audio(audio, rate);
        auto mixed = audio_pattern(901);
        for (size_t n = 0; n < 303; ++n) check(audio.sample(mixed[n * 2], mixed[n * 2 + 1]), "queue individual samples");
        check(audio.push(mixed.data() + 303 * 2, 317) == 317, "queue interleaved audio batch");
        for (size_t n = 620; n < mixed.size() / 2; ++n)
            check(audio.sample(mixed[n * 2], mixed[n * 2 + 1]), "queue trailing individual samples");
        check(std::abs(audio.queued_ms() - 901000.0 / rate) < .0001, "audio queue report omitted pending samples");
        check(audio.flush() && audio.flush() && read_audio(audio) == mixed,
              "mixed callbacks lost/repeated a tail or changed sample order/channel routing");
        check(audio.push(nullptr, 1) == 0 && audio.push(nullptr, 0) == 0, "invalid or empty audio batch was consumed");
        auto prefix = audio_pattern(size_t(rate) * 80 / 1000);
        auto burst = audio_pattern(size_t(rate), 13);
        check(audio.push(prefix.data(), prefix.size() / 2) == prefix.size() / 2 &&
              audio.push(burst.data(), burst.size() / 2) == burst.size() / 2,
              "bounded audio did not consume its input");
        check(audio.queued_ms() <= 120.001, "oversized core batch exceeded the audio latency bound");
        auto output = read_audio(audio);
        auto expected = prefix;
        expected.insert(expected.end(), burst.begin(), burst.begin() + size_t(rate) * 40 / 1000 * 2);
        check(output == expected, "overflow changed sample order, channel routing or already queued audio");
        check(audio.dropped_frames == burst.size() / 2 - size_t(rate) * 40 / 1000,
              "audio overflow report did not account for discarded samples");
        auto recovered = audio_pattern(23, 29);
        check(audio.push(recovered.data(), recovered.size() / 2) == recovered.size() / 2 &&
              read_audio(audio) == recovered, "audio did not recover after a stalled output drained");
        for (size_t n = 0; n < recovered.size() / 2; ++n)
            check(audio.sample(recovered[n * 2], recovered[n * 2 + 1]), "stage pause fixture");
        audio.pause(true);
        check(audio.queued_ms() == 0 && audio.sample(100, -100) &&
              audio.push(recovered.data(), recovered.size() / 2) == recovered.size() / 2 &&
              audio.flush() && read_audio(audio).empty(), "paused audio retained or submitted stale samples");
        audio.muted = false; // This destination is an unbound memory stream.
        check(audio.push(recovered.data(), recovered.size() / 2) == recovered.size() / 2 &&
              read_audio(audio) == recovered, "audio resumed with stale samples");
    }
    {
        Audio audio; memory_audio(audio);
        auto first = audio_pattern(19), second = audio_pattern(37, 43);
        for (size_t n = 0; n < first.size() / 2; ++n)
            check(audio.sample(first[n * 2], first[n * 2 + 1]), "stage submission failure fixture");
        fail_audio_put = true;
        bool preserved = !audio.flush() && audio.push(second.data(), second.size() / 2) == 0;
        fail_audio_put = false;
        check(preserved, "audio submission failure was not reported");
        auto expected = first; expected.insert(expected.end(), second.begin(), second.end());
        check(audio.push(second.data(), second.size() / 2) == second.size() / 2 &&
              audio.flush() && read_audio(audio) == expected, "audio retry lost or duplicated pending samples");
    }
    std::cout << "PASS: sample/batch stereo equivalence, bounded latency, overflow accounting, pause and submission recovery\n";
}

static void audio_sample_callback_tests(Core& core, const fs::path& fixture, const fs::path& root) {
    memory_audio_resume = true;
    struct Guard { ~Guard() { memory_audio_resume = fail_audio_put = false; } } guard;
    auto destination = [&] {
        core.audio.pause(true);
        SDL_DestroyAudioStream(core.audio.stream); core.audio.stream = nullptr;
        memory_audio(core.audio, int(core.av.timing.sample_rate));
        core.audio.muted = false;
    };
    for (const char* mode : {".audio-single", ".audio-mixed"}) {
        auto game = root / ("samples" + std::string(mode));
        std::ofstream(game) << "fixture";
        core.load(fixture, game); destination();
        for (unsigned frame = 0; frame < 3; ++frame) {
            core.run();
            check(read_audio(core.audio) == audio_pattern(782, frame + 1),
                  "core callback output lost a frame tail or changed sample order/channels");
        }
        check(core.audio.sample(121, -121), "stage pre-reset sample");
        core.reset(); core.run();
        check(read_audio(core.audio) == audio_pattern(782), "reset replayed pending pre-reset audio");
        auto staged = audio_pattern(17, 29);
        for (size_t n = 0; n < staged.size() / 2; ++n)
            check(core.audio.sample(staged[n * 2], staged[n * 2 + 1]), "stage AV change audio");
        auto next = core.av; next.timing.sample_rate = 48000;
        fail_audio_open = true;
        bool rejected = !Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &next);
        fail_audio_open = false;
        check(rejected && core.audio.flush() && read_audio(core.audio) == staged,
              "rejected AV update discarded pending audio");
        check(core.audio.sample(123, -123), "stage accepted AV change audio");
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &next) && core.audio.queued_ms() == 0,
              "AV rate change reinterpreted pending samples in its new stream");
        destination();
        fail_audio_put = true;
        bool failed = false;
        try { core.run(); } catch (const std::runtime_error&) { failed = true; }
        fail_audio_put = false;
        check(failed && !core.callback_error.empty() && SDL_GL_GetCurrentContext() == core.video.frontend,
              "individual-sample output failure was not recoverable/reported");
        core.reset(); core.run();
        check(read_audio(core.audio) == audio_pattern(782), "reset did not recover cleanly from audio submission failure");
        core.unload();
        SDL_DestroyAudioStream(core.audio.stream); core.audio.stream = nullptr; core.audio.rate = 0;
    }
    std::cout << "PASS: real single/mixed Libretro callbacks, frame tails, reset, AV rollback and submission failure recovery\n";
}

static void audio_av_tests(Core& core, const fs::path& fixture, const fs::path& root) {
    auto& video = core.video;
    for (const char* suffix : {".8888", ".hw-resize", ".hw-resize-cached"}) {
        auto game = root / ("audio-failure" + std::string(suffix));
        std::ofstream(game) << "fixture";
        bool hardware = std::string_view(suffix) != ".8888";
        for (bool resume : {false, true}) {
            core.load(fixture, game);
            if (hardware) core.change_option("fixture_hw_size", "initial");
            core.run();
            auto previous = core.av;
            auto* ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            auto resets = ram[8], destroys = ram[9];
            auto next = previous;
            next.geometry = {160, 120, 192, 160, 4.f / 3.f};
            next.timing = {50, 48000};
            fail_audio_open = !resume; fail_audio_resume = resume;
            bool accepted = false;
            if (hardware) {
                core.change_option("fixture_hw_size", "combined");
                core.run(); // The fixture must still render its OLD frame in this call.
                accepted = ram[10];
            } else accepted = Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &next);
            fail_audio_open = fail_audio_resume = false;
            check(!accepted && core.loaded && core.callback_error.empty() && core.audio.stream &&
                  core.audio.rate == 44100 && !core.audio.muted && !SDL_AudioStreamDevicePaused(core.audio.stream),
                  "audio failure stopped emulation or changed the live stream");
            check(core.av.timing.fps == previous.timing.fps &&
                  core.av.timing.sample_rate == previous.timing.sample_rate &&
                  core.av.geometry.base_width == previous.geometry.base_width &&
                  core.av.geometry.max_width == previous.geometry.max_width &&
                  video.width == 64 && video.height == 48 &&
                  ram[8] == resets && ram[9] == destroys && SDL_GL_GetCurrentContext() == video.frontend,
                  "rejected AV update resized/reset hardware or published new timing/geometry");
            if (hardware) {
                check(ram[11], "failed AV resize leaked core-owned GL state");
                auto invalid = next; invalid.geometry.max_width = ~0u;
                check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &invalid) &&
                      core.audio.stream && core.audio.rate == 44100,
                      "framebuffer rejection committed/leaked the prepared audio stream");
                core.change_option("fixture_hw_size", "initial"); core.run();
                core.change_option("fixture_hw_size", "combined"); core.run();
                check(ram[10] && ram[11] && video.width == 160 && video.height == 120 &&
                      video.texture_w >= 192 && video.texture_h >= 160,
                      "same-call AV resize did not recover after audio failure");
            } else check(Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &next),
                         "software AV update did not recover after audio failure");
            check(core.audio.rate == 48000 && core.av.timing.fps == 50 &&
                  core.av.timing.sample_rate == 48000 &&
                  core.callback_error.empty() && glGetError() == GL_NO_ERROR, "successful AV/audio retry state");
            auto submitted = core.audio.submitted;
            core.run();
            check(core.audio.submitted > submitted, "audio did not continue after recovery");
            core.audio.pause(true);
            auto paused_av = core.av;
            paused_av.timing.sample_rate = 32000;
            fail_audio_open = true;
            check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &paused_av) &&
                  core.audio.stream && core.audio.rate == 48000 && core.audio.muted &&
                  SDL_AudioStreamDevicePaused(core.audio.stream) && core.callback_error.empty(),
                  "paused AV audio failure did not preserve its stream/paused state");
            fail_audio_open = false;
            check(Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &paused_av) &&
                  core.audio.rate == 32000 && core.audio.muted &&
                  SDL_AudioStreamDevicePaused(core.audio.stream),
                  "paused AV audio replacement resumed playback or leaked a stream");
            fail_audio_open = fail_audio_resume = true;
            check(Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &paused_av) &&
                  core.audio.stream && core.audio.rate == 32000 && core.audio.muted,
                  "unchanged AV audio rate depended on opening a new device");
            fail_audio_open = fail_audio_resume = false;
            core.unload();
        }
    }
    // An initial load failure must unwind cleanly and allow a later load.
    core.audio.open(32000);
    auto game = root / "audio-load-failure.8888";
    std::ofstream(game) << "fixture";
    for (bool resume : {false, true}) {
        fail_audio_open = !resume; fail_audio_resume = resume;
        bool failed = false;
        try { core.load(fixture, game); } catch (const std::runtime_error&) { failed = true; }
        fail_audio_open = fail_audio_resume = false;
        check(failed && !core.loaded && !core.handle &&
              core.audio.muted && SDL_GL_GetCurrentContext() == video.frontend, "failed audio load cleanup");
        core.load(fixture, game); core.run(); core.unload();
    }
    std::cout << "PASS: software/hardware AV audio failure rollback, same-call recovery and load-failure cleanup\n";
}

static void geometry_timing_tests(Core& core, const fs::path& fixture, const fs::path& root) {
    auto game = root / "boot.timing-settle.8888";
    std::ofstream(game) << "fixture";
    for (const char* name : {"dolphin-emu", "Lilt fixture"}) {
        core.load(fixture, game);
        // Same synthetic callbacks, varying the core identity. Ordinary
        // SET_GEOMETRY must not silently import unrelated AV state.
        core.info.library_name = name;
        core.run();
        check(core.av.timing.fps == 120, "full AV update did not select the requested frame rate");
        core.run(); core.run(); core.run();
        check(core.av.timing.fps == (std::string_view(name) == "dolphin-emu" ? 60 : 120),
              "geometry-only timing settlement left Dolphin running at double speed or changed another core");
        check(core.audio.rate == 44100 && core.av.timing.sample_rate == 44100 &&
              core.av.geometry.max_width == 96 && core.av.geometry.max_height == 80,
              "geometry timing recovery changed audio or maximum framebuffer dimensions");
        core.unload();
    }
    game = root / "geometry-clock.8888";
    std::ofstream(game) << "fixture";
    core.load(fixture, game);
    core.info.library_name = "dolphin-emu";
    auto query = core.retro_get_system_av_info;
    static retro_system_av_info reported;
    core.retro_get_system_av_info = [](retro_system_av_info* result) { *result = reported; };
    core.audio.pause(true);
    auto original = core.av;
    auto geometry = original.geometry;
    geometry.base_width = 32; geometry.base_height = 24;
    geometry.max_width = 4096; geometry.max_height = 4096; // Must be ignored.
    reported = {{1000, 1000, 4096, 4096, 1}, {120, 32000}};
    for (double fps : {120.0, 50.0, 59.94, 240.0, 0.0, -1.0, 1001.0,
                       std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        double expected = std::isfinite(fps) && fps >= 1 && fps <= 1000 ? fps : core.av.timing.fps;
        reported.timing.fps = fps;
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry), "accept clock probe geometry");
        core.run();
        check(core.av.timing.fps == expected, "Dolphin timing recovery clamped a valid clock or accepted an invalid one");
        check(core.av.geometry.base_width == 32 && core.av.geometry.base_height == 24 &&
              core.av.geometry.max_width == original.geometry.max_width &&
              core.av.geometry.max_height == original.geometry.max_height &&
              core.av.timing.sample_rate == original.timing.sample_rate && core.audio.rate == 44100 &&
              core.audio.muted && SDL_AudioStreamDevicePaused(core.audio.stream),
              "clock-only recovery imported unrelated AV state or resumed paused audio");
    }
    auto update = core.av; update.timing.fps = 120;
    check(Core::environment_cb(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &update), "accept legitimate high frame rate");
    reported.timing.fps = 60;
    core.run();
    check(core.av.timing.fps == 120, "timing recovery capped a full AV update without a geometry notification");
    core.retro_get_system_av_info = query;
    core.unload();
    std::cout << "PASS: Dolphin boot-rate settlement and ordinary geometry-only timing isolation\n";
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

static void vfs_tests(const fs::path& root) {
    retro_vfs_interface_info request{3, nullptr};
    check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &request) && request.iface,
          "VFS interface unavailable");
    auto& vfs = *request.iface;
    auto open = [&](const fs::path& path, unsigned mode) {
        return std::unique_ptr<retro_vfs_file_handle, retro_vfs_close_t>(
            vfs.open(path.c_str(), mode, RETRO_VFS_FILE_ACCESS_HINT_NONE), vfs.close);
    };
    auto directory = root / "vfs"; fs::create_directories(directory);
    auto path = directory / "save.bin";
    const std::string original{"ab\0cdef", 7};
    auto file = open(path, RETRO_VFS_FILE_ACCESS_READ_WRITE);
    check(bool(file) && vfs.size(file.get()) == 0, "new VFS file not empty");
    check(vfs.write(file.get(), original.data(), original.size()) == int64_t(original.size()) &&
          vfs.size(file.get()) == int64_t(original.size()) && vfs.tell(file.get()) == int64_t(original.size()),
          "VFS size did not include unflushed writes or moved the cursor");
    check(vfs.seek(file.get(), 2, RETRO_VFS_SEEK_POSITION_START) == 0 && vfs.tell(file.get()) == 2 &&
          vfs.seek(file.get(), 1, RETRO_VFS_SEEK_POSITION_CURRENT) == 0 && vfs.tell(file.get()) == 3,
          "VFS seek did not return success and position the stream");
    std::array<char, 16> buffer{};
    check(vfs.read(file.get(), buffer.data(), 2) == 2 && std::string(buffer.data(), 2) == "cd" &&
          vfs.size(file.get()) == 7 && vfs.tell(file.get()) == 5, "VFS size disturbed buffered input");
    check(vfs.seek(file.get(), -2, RETRO_VFS_SEEK_POSITION_END) == 0 && vfs.tell(file.get()) == 5 &&
          vfs.read(file.get(), buffer.data(), buffer.size()) == 2 && std::string(buffer.data(), 2) == "ef" &&
          vfs.read(file.get(), buffer.data(), buffer.size()) == 0, "VFS end-relative seek or EOF handling");
    check(vfs.seek(file.get(), 20, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.size(file.get()) == 7 && vfs.tell(file.get()) == 20, "seeking beyond EOF changed file size");
    check(vfs.seek(file.get(), -1, RETRO_VFS_SEEK_POSITION_START) == -1 &&
          vfs.seek(file.get(), 0, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.read(file.get(), buffer.data(), original.size()) == int64_t(original.size()) &&
          std::string(buffer.data(), original.size()) == original, "failed seek damaged file data or prevented recovery");
    check(vfs.close(file.release()) == 0 && test::read(path) == original, "VFS close did not preserve written bytes");

    // Updating an existing file must preserve bytes outside the written range.
    file = open(path, RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING);
    check(bool(file) && vfs.size(file.get()) == 7 &&
          vfs.seek(file.get(), 3, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.write(file.get(), "XY", 2) == 2 && vfs.size(file.get()) == 7, "VFS update discarded existing data");
    auto changed = original; changed.replace(3, 2, "XY");
    check(vfs.flush(file.get()) == 0 && test::read(path) == changed, "VFS update or flush corrupted preserved bytes");
    check(vfs.seek(file.get(), 0, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.read(file.get(), buffer.data(), 2) == 2, "prepare buffered read before truncate");
    check(vfs.truncate(file.get(), 3) == 0 && vfs.size(file.get()) == 3 &&
          vfs.read(file.get(), buffer.data(), buffer.size()) == 1 && buffer[0] == '\0',
          "VFS truncate retained stale buffered bytes or reported the wrong size/status");
    check(vfs.truncate(file.get(), 9) == 0 && vfs.size(file.get()) == 9 &&
          vfs.seek(file.get(), 0, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.read(file.get(), buffer.data(), buffer.size()) == 9 &&
          std::string(buffer.data(), 3) == original.substr(0, 3), "VFS extension lost existing data");
    // Padding after extension is unspecified; only check the preserved prefix.
    check(vfs.truncate(file.get(), -1) == -1 && vfs.size(file.get()) == 9 &&
          vfs.seek(file.get(), 0, RETRO_VFS_SEEK_POSITION_START) == 0 &&
          vfs.write(file.get(), "Z", 1) == 1 && vfs.flush(file.get()) == 0,
          "failed VFS truncate damaged the file or prevented further writes");
    check(vfs.close(file.release()) == 0, "close updated VFS file");
    auto preserved = test::read(path);
    file = open(path, RETRO_VFS_FILE_ACCESS_READ);
    check(bool(file) && vfs.truncate(file.get(), 1) == -1 &&
          vfs.read(file.get(), buffer.data(), buffer.size()) == int64_t(preserved.size()) &&
          std::string(buffer.data(), preserved.size()) == preserved,
          "read-only truncate modified the file or prevented reading");
    check(vfs.close(file.release()) == 0 && test::read(path) == preserved, "failed truncate changed saved bytes");

    // Truncate pending output too, without requiring the core to flush first.
    file = open(path, RETRO_VFS_FILE_ACCESS_WRITE);
    check(bool(file) && vfs.size(file.get()) == 0 && vfs.write(file.get(), original.data(), original.size()) == 7 &&
          vfs.truncate(file.get(), 4) == 0 && vfs.size(file.get()) == 4 &&
          vfs.close(file.release()) == 0 && test::read(path) == original.substr(0, 4),
          "VFS truncate did not account for pending writes");

    for (unsigned mode : {unsigned(RETRO_VFS_FILE_ACCESS_READ), unsigned(RETRO_VFS_FILE_ACCESS_WRITE),
                          unsigned(RETRO_VFS_FILE_ACCESS_READ_WRITE),
                          unsigned(RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING)})
        check(!open(directory, mode), "VFS opened a directory as a file");
    auto missing = directory / "missing.bin";
    check(!open(missing, RETRO_VFS_FILE_ACCESS_READ) &&
          !open(missing, RETRO_VFS_FILE_ACCESS_READ_WRITE | RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING) &&
          !fs::exists(missing), "VFS created a file for a non-creating open mode");
    int32_t size = 0;
    check((vfs.stat(path.c_str(), &size) & RETRO_VFS_STAT_IS_VALID) && size == 4, "VFS stat did not reflect the saved file");
    auto renamed = directory / "renamed.bin";
    check(vfs.rename(path.c_str(), renamed.c_str()) == 0 && !fs::exists(path) &&
          test::read(renamed) == original.substr(0, 4) && vfs.remove(renamed.c_str()) == 0 &&
          vfs.stat(renamed.c_str(), nullptr) == 0, "VFS rename/remove did not preserve and then remove the file");
    std::cout << "PASS: VFS sizes, seek/truncate status, buffered IO, preservation, failures and directory rejection\n";
}

static void null_argument_tests(Core& core, const fs::path& fixture, const fs::path& root) {
    for (unsigned command : {RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE,
                             RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE})
        check(Core::environment_cb(command, nullptr), "unregistering an absent disk interface failed");
    check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, nullptr),
          "NULL hardware request was not rejected");
    check(Core::environment_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, nullptr),
          "NULL AV-enable support probe failed");

    retro_vfs_interface_info request{3, nullptr};
    check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VFS_INTERFACE, &request) && request.iface,
          "VFS interface unavailable");
    auto& vfs = *request.iface;
    check(vfs.close(nullptr) == -1, "closing a NULL VFS handle did not report failure");
    auto path = root / "null-close.bin";
    std::unique_ptr<retro_vfs_file_handle, retro_vfs_close_t> file(
        vfs.open(path.c_str(), RETRO_VFS_FILE_ACCESS_WRITE, RETRO_VFS_FILE_ACCESS_HINT_NONE), vfs.close);
    check(bool(file), "open private VFS file");
    check(vfs.close(nullptr) == -1 && vfs.write(file.get(), "fixture", 7) == 7,
          "NULL close disrupted a live VFS file");
    check(vfs.close(file.release()) == 0 && vfs.close(nullptr) == -1 && test::read(path) == "fixture",
          "VFS did not recover after a NULL close");

    for (const char* name : {"null-arguments.8888", "null-arguments.hw"}) {
        auto game = root / name; test::write(game, "fixture");
        core.load(fixture, game); core.run();
        auto frames = core.frames, video_frames = core.video_frames, submitted = core.audio.submitted;
        bool hardware = core.video.hardware;
        int before = 0, after = 0;
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &before), "get AV-enable flags");
        check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_HW_RENDER, nullptr) &&
              Core::environment_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, nullptr) &&
              Core::environment_cb(RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE, &after) && after == before,
              "NULL requests changed a running core's AV configuration");
        core.run();
        check(core.frames == frames + 1 && core.video_frames > video_frames && core.audio.submitted > submitted &&
              core.video.hardware == hardware && core.callback_error.empty(),
              "NULL requests interrupted software/hardware emulation");
        core.unload();
    }
    check(core.callback_error.empty(), "expected NULL handling left a fatal callback error");
    std::cout << "PASS: NULL disk unregister, hardware rejection, AV support probes and VFS close recovery\n";
}

static void option_api_tests(Core& core, const fs::path& fixture, const fs::path& game) {
    core.load(fixture, game);
    for (unsigned version = 0; version < 5; ++version) {
        auto key = "probe_option_" + std::to_string(version);
        // Deliberately unrelated prose: behavior is driven by keys and values.
        retro_variable legacy[]{{key.c_str(), "arbitrary heading; two|one"}, {}};
        retro_core_option_definition v1[]{
            {key.c_str(), "another heading", "arbitrary description", {{"one", "label A"}, {"two", "label B"}}, "two"}, {}};
        retro_core_option_v2_category categories[]{{"probe", "arbitrary category", ""}, {}};
        retro_core_option_v2_definition definitions[]{
            {key.c_str(), "different heading", nullptr, "", nullptr, "probe",
                {{"one", "label C"}, {"two", "label D"}}, "two"}, {}};
        retro_core_options_intl intl1{v1, nullptr};
        retro_core_options_v2 v2{categories, definitions};
        retro_core_options_v2_intl intl2{&v2, nullptr};
        unsigned commands[]{RETRO_ENVIRONMENT_SET_VARIABLES, RETRO_ENVIRONMENT_SET_CORE_OPTIONS,
            RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,
            RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL};
        void* data[]{legacy, v1, &intl1, &v2, &intl2};
        check(Core::environment_cb(commands[version], data[version]), "option API registration failed");
        retro_variable value{key.c_str(), nullptr};
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &value) && value.value &&
              std::string_view(value.value) == "two", "option default did not reach the core");
        bool changed = false;
        Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed);
        retro_variable update{key.c_str(), "one"};
        check(Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &update), "core option change rejected");
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && changed,
              "changed option was not reported");
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &value) && value.value &&
              std::string_view(value.value) == "one", "option value was replaced by its display label");
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed) && !changed,
              "option update remained latched after observation");
    }
    core.unload();
    std::cout << "PASS: legacy/v1/v2/international option defaults, machine values and update notifications\n";
}

static void option_reregistration_tests(Core& core, const fs::path& fixture, const fs::path& game) {
    const unsigned commands[]{RETRO_ENVIRONMENT_SET_VARIABLES, RETRO_ENVIRONMENT_SET_CORE_OPTIONS,
        RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL, RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,
        RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL};
    // Use temporary definitions: the frontend must own the registered data.
    auto define = [&](unsigned version, std::string key, std::vector<std::string> values, std::string default_value) {
        std::string text = "arbitrary heading; ";
        retro_core_option_definition v1[2]{};
        retro_core_option_v2_definition definitions[2]{};
        v1[0].key = definitions[0].key = key.c_str();
        v1[0].desc = definitions[0].desc = "unrelated heading";
        v1[0].default_value = definitions[0].default_value = default_value.c_str();
        for (size_t n = 0; n < values.size(); ++n) {
            if (n) text += '|';
            text += values[n];
            v1[0].values[n] = definitions[0].values[n] = {values[n].c_str(), "arbitrary label"};
        }
        retro_variable legacy[]{{key.c_str(), text.c_str()}, {}};
        retro_core_options_intl intl1{v1, nullptr};
        retro_core_options_v2 v2{nullptr, definitions};
        retro_core_options_v2_intl intl2{&v2, nullptr};
        void* data[]{legacy, v1, &intl1, &v2, &intl2};
        check(Core::environment_cb(commands[version], data[version]), "dynamic option registration failed");
    };
    auto value = [](const std::string& key) {
        retro_variable query{key.c_str(), "not-reset"};
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE, &query), "option lookup support disappeared");
        return query.value ? std::string(query.value) : std::string{};
    };
    auto updated = [] {
        bool changed = false;
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE, &changed), "option update query failed");
        return changed;
    };
    for (unsigned version = 0; version < 5; ++version) {
        core.load(fixture, game);
        auto key = "dynamic_option_" + std::to_string(version);
        auto replacement = key + "_replacement";
        define(version, key, {"one", "two"}, "one");
        check(value("fixture_color").empty(), "replacement registration retained a stale core option");
        check(value(key) == "one", "dynamic option default not applied");
        core.change_option(key, "two");
        updated();
        define(version, key, {"three", "two", "one"}, "three");
        check(value(key) == "two", "new default reset a still-valid selection");
        check(!updated(), "metadata-only registration reported a value change");

        define(version, key, {"three", "one"}, "three");
        check(value(key) == "three" && updated() && !updated(),
              "removed choice did not fall back and notify the core");
        core.settings.write();
        Settings retained(core.settings.root);
        check(retained.options.at(key) == "two" && core.settings.options.at(key) == "two",
              "temporary option list permanently replaced the saved global preference");
        core.refresh_options();
        check(value(key) == "three", "refresh exposed an unavailable saved global value");
        define(version, key, {"one", "two", "three"}, "one");
        check(value(key) == "two" && updated() && !updated(),
              "restored choice did not automatically restore the saved global preference");
        define(version, key, {"three", "one"}, "three");
        check(value(key) == "three" && updated(), "removed global choice did not fall back again");
        core.settings.set_option(key, "four", true);
        core.refresh_options();
        check(value(key) == "three", "unavailable profile/global values escaped the core's current choices");
        core.settings.launch_options[key] = "one";
        core.refresh_options();
        check(value(key) == "one" && core.settings.options.at(key) == "two",
              "launch override did not supersede a retained unavailable global preference");
        core.settings.launch_options.erase(key);
        core.settings.write();
        Settings layered(core.settings.root); layered.activate_game(game);
        check(layered.options.at(key) == "two" && layered.option_value(key) == "four",
              "runtime fallback overwrote a saved global or per-game preference");
        core.settings.inherit(key, true);
        define(version, key, {"four", "three", "one"}, "four");
        check(value(key) == "four" && core.settings.options.at(key) == "two",
              "runtime fallback did not follow a changed core default");
        core.settings.write(); core.unload(); core.load(fixture, game);
        define(version, key, {"one", "two", "three"}, "one");
        check(value(key) == "two", "core reload forgot the retained global choice");
        define(version, key, {"three", "one"}, "three");
        updated();
        auto before = core.settings.options;
        retro_variable invalid{key.c_str(), "two"};
        check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &invalid) &&
              value(key) == "three" && core.settings.options == before && core.callback_error.empty(),
              "setting a removed choice damaged the active registration");
        // Explicitly choosing the currently effective fallback must replace the
        // old preference, even though the running value itself does not change.
        core.change_option(key, "three"); core.settings.write();
        define(version, key, {"one", "two", "three"}, "one");
        check(value(key) == "three" && Settings(core.settings.root).options.at(key) == "three",
              "an explicit edit did not replace the unavailable global preference");
        define(version, key, {"three", "one"}, "three");

        core.settings.set_option(key, "one", true);
        define(version, key, {"three", "one"}, "three");
        check(value(key) == "one", "re-registration lost a valid game override");
        core.settings.set_option(key, "one");
        core.settings.launch_options[key] = "three";
        define(version, key, {"one", "three"}, "one");
        check(value(key) == "three", "re-registration lost launch precedence over the game profile");
        core.settings.write();
        Settings saved(core.settings.root); saved.activate_game(game);
        check(saved.options.at(key) == "one" && saved.option_value(key) == "one",
              "re-registration persisted a temporary override into saved preferences");
        // A previously valid CLI value may disappear as a core rebuilds its list.
        define(version, key, {"one", "four"}, "one");
        check(value(key) == "one" && core.callback_error.empty(), "dynamic choices made a launch override fatal");
        define(version, key, {"three", "one"}, "three");
        check(value(key) == "three", "temporary choice was lost when its value became available again");
        core.settings.launch_options.erase(key);

        // Keep the option count unchanged while replacing the registered key.
        define(version, replacement, {"one", "two"}, "one");
        check(value(key).empty() && value(replacement) == "one", "old option survived a replacement definition");
        retro_variable removed{key.c_str(), "one"};
        check(!Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLE, &removed) && value(key).empty(),
              "saved preferences resurrected an unregistered option");
        if (version != 0) {
            define(version, replacement, {"one", "two"}, "not-a-choice");
            check(value(replacement).empty(), "invalid default exposed an unusable option");
        }
        define(version, replacement, {"one", "two"}, "one");
        // v1/v2 explicitly support clearing with NULL; legacy supports a probe.
        check(Core::environment_cb(commands[version], nullptr), "NULL option registration was not supported");
        if (version != 0) check(value(replacement).empty(), "NULL registration did not clear core options");
        if (version == 2) {
            retro_core_options_intl empty{};
            check(Core::environment_cb(commands[version], &empty), "empty international registration failed");
        } else if (version == 4) {
            retro_core_options_v2_intl empty{};
            check(Core::environment_cb(commands[version], &empty), "empty international registration failed");
        }
        check(Core::environment_cb(RETRO_ENVIRONMENT_GET_VARIABLE, nullptr) &&
              Core::environment_cb(RETRO_ENVIRONMENT_SET_VARIABLE, nullptr) &&
              Core::environment_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY, nullptr) &&
              Core::environment_cb(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK, nullptr),
              "option support probes failed");
        check(core.callback_error.empty(), "option replacement left a callback failure");
        core.unload();
        core.load(fixture, game);
        check(value(replacement).empty() && value("fixture_color") == core.settings.option_value("fixture_color"),
              "core reload exposed a previous registration");
        core.unload();
    }
    auto dynamic_game = game.parent_path() / "reregister.options";
    test::write(dynamic_game, "fixture");
    core.settings.launch_options["fixture_color"] = "green";
    core.load(fixture, dynamic_game); core.run();
    auto* ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    check(ram[14] == 1 && core.callback_error.empty(), "intermediate option list rejected a valid final launch choice");
    core.unload();
    core.settings.launch_options.erase("fixture_color");
    std::cout << "PASS: dynamic option replacement, choices, profiles, temporary values, clearing and reload\n";
}

int main(int argc, char** argv) {
    try {
        test::Environment environment;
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
        audio_open_tests();
        audio_data_tests();
        Settings settings(temporary.path);
        settings.fullscreen = false;
        settings.rumble = false;
        Video video(settings, true);
        Input input;
      {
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
        audio_av_tests(core, argv[1], temporary.path);
        audio_sample_callback_tests(core, argv[1], temporary.path);
        geometry_timing_tests(core, argv[1], temporary.path);
        null_argument_tests(core, argv[1], temporary.path);
        vfs_tests(temporary.path);
        option_api_tests(core, argv[1], game);
        option_reregistration_tests(core, argv[1], game);
        if (argc == 4) {
            // Optional real-core compatibility check: all writes still go to
            // this harness's private system/save directories, never user data.
            for (unsigned session = 0; session < 2; ++session) {
                core.load(argv[2], argv[3]);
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
      }
        check(audio_streams.empty(), "core lifetime leaked audio streams");
    } catch (const std::exception& error) {
        std::cerr << "Core callback test: " << error.what() << '\n';
        return 1;
    }
}
