#include "runtime.hpp"
#include <algorithm>
#include <cstdarg>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <dirent.h>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

struct retro_vfs_file_handle { FILE* file; std::string path; };
struct retro_vfs_dir_handle { DIR* directory; std::string path, name; bool hidden, is_dir = false; };

namespace {
retro_vfs_interface make_vfs() {
    retro_vfs_interface v{};
    v.get_path = [](retro_vfs_file_handle* f) { return f->path.c_str(); };
    v.open = [](const char* p, unsigned mode, unsigned) -> retro_vfs_file_handle* {
        const bool write = mode & RETRO_VFS_FILE_ACCESS_WRITE;
        const bool read = mode & RETRO_VFS_FILE_ACCESS_READ;
        const bool existing = mode & RETRO_VFS_FILE_ACCESS_UPDATE_EXISTING;
        FILE* file = fopen(p, write ? (existing ? "r+b" : (read ? "w+b" : "wb")) : "rb");
        if (!file) return nullptr;
        struct stat st{};
        if (fstat(fileno(file), &st) != 0 || S_ISDIR(st.st_mode)) { fclose(file); return nullptr; }
        try { return new retro_vfs_file_handle{file, p}; }
        catch (...) { fclose(file); return nullptr; }
    };
    v.close = [](retro_vfs_file_handle* f) {
        if (!f) return -1;
        int r = fclose(f->file); delete f; return r;
    };
    v.size = [](retro_vfs_file_handle* f) -> int64_t {
        // Include stdio's pending writes without moving the logical cursor.
        if (fflush(f->file) != 0) return -1;
        struct stat st{};
        return fstat(fileno(f->file), &st) == 0 ? st.st_size : -1;
    };
    v.tell = [](retro_vfs_file_handle* f) -> int64_t { return ftello(f->file); };
    v.seek = [](retro_vfs_file_handle* f, int64_t offset, int whence) -> int64_t {
        int origin = whence == RETRO_VFS_SEEK_POSITION_START ? SEEK_SET :
            whence == RETRO_VFS_SEEK_POSITION_CURRENT ? SEEK_CUR : SEEK_END;
        return fseeko(f->file, offset, origin) == 0 ? 0 : -1;
    };
    v.read = [](retro_vfs_file_handle* f, void* data, uint64_t size) -> int64_t {
        size_t n = fread(data, 1, size, f->file);
        return ferror(f->file) ? -1 : int64_t(n);
    };
    v.write = [](retro_vfs_file_handle* f, const void* data, uint64_t size) -> int64_t {
        size_t n = fwrite(data, 1, size, f->file);
        return ferror(f->file) ? -1 : int64_t(n);
    };
    v.flush = [](retro_vfs_file_handle* f) { return fflush(f->file); };
    v.remove = [](const char* path) { return ::remove(path); };
    v.rename = [](const char* a, const char* b) { return ::rename(a, b); };
    v.truncate = [](retro_vfs_file_handle* f, int64_t length) -> int64_t {
        if (length < 0 || fflush(f->file) != 0 || ftruncate(fileno(f->file), length) != 0) return -1;
        return 0;
    };
    v.stat = [](const char* path, int32_t* size) {
        struct stat st{};
        if (::stat(path, &st) != 0) return 0;
        if (size) *size = int32_t(std::min<int64_t>(st.st_size, INT32_MAX));
        return RETRO_VFS_STAT_IS_VALID | (S_ISDIR(st.st_mode) ? RETRO_VFS_STAT_IS_DIRECTORY : 0) |
            (S_ISCHR(st.st_mode) ? RETRO_VFS_STAT_IS_CHARACTER_SPECIAL : 0);
    };
    v.mkdir = [](const char* path) {
        if (::mkdir(path, 0755) == 0) return 0;
        return errno == EEXIST ? -2 : -1;
    };
    v.opendir = [](const char* path, bool hidden) -> retro_vfs_dir_handle* {
        DIR* dir = ::opendir(path);
        if (!dir) return nullptr;
        try { return new retro_vfs_dir_handle{dir, path, "", hidden}; }
        catch (...) { ::closedir(dir); return nullptr; }
    };
    v.readdir = [](retro_vfs_dir_handle* d) -> bool {
        try {
            while (auto entry = ::readdir(d->directory)) {
                d->name = entry->d_name;
                if (d->name == "." || d->name == ".." || (!d->hidden && d->name[0] == '.')) continue;
                struct stat st{};
                d->is_dir = ::stat((d->path + "/" + d->name).c_str(), &st) == 0 && S_ISDIR(st.st_mode);
                return true;
            }
        } catch (...) {}
        return false;
    };
    v.dirent_get_name = [](retro_vfs_dir_handle* d) { return d->name.c_str(); };
    v.dirent_is_dir = [](retro_vfs_dir_handle* d) { return d->is_dir; };
    v.closedir = [](retro_vfs_dir_handle* d) { int r = ::closedir(d->directory); delete d; return r; };
    return v;
}
retro_vfs_interface vfs = make_vfs();

uint64_t cpu_features() {
    uint64_t flags = 0;
    if (SDL_HasSSE()) flags |= RETRO_SIMD_SSE;
    if (SDL_HasSSE2()) flags |= RETRO_SIMD_SSE2;
    if (SDL_HasSSE3()) flags |= RETRO_SIMD_SSE3;
    if (SDL_HasSSE41()) flags |= RETRO_SIMD_SSE4;
    if (SDL_HasSSE42()) flags |= RETRO_SIMD_SSE42;
    if (SDL_HasAVX()) flags |= RETRO_SIMD_AVX;
    if (SDL_HasAVX2()) flags |= RETRO_SIMD_AVX2;
    return flags;
}

void perf_register(retro_perf_counter* c) { c->registered = true; }
void perf_start(retro_perf_counter* c) { c->start = SDL_GetPerformanceCounter(); }
void perf_stop(retro_perf_counter* c) { c->total += SDL_GetPerformanceCounter() - c->start; ++c->call_cnt; }
}

Core* Core::current = nullptr;

Core::Core(Settings& s, Video& v, Input& i) : settings(s), video(v), input(i) {
    if (current) throw std::runtime_error("Only one core may be active.");
    current = this;
    input.set_rumble_enabled(settings.value("rumble").get<bool>());
    set_notification_level(settings.value("core_notifications").get<std::string>());
}

Core::~Core() {
    try { unload(); }
    catch (const std::exception& e) {
        // Interactive stop/quit never destroys Core on a failed save. At forced
        // process teardown, however, its worker threads must still be stopped.
        std::cerr << "Shutdown could not save progress: " << e.what() << '\n';
        try { unload(true); } catch (const std::exception& cleanup) { std::cerr << "Shutdown: " << cleanup.what() << '\n'; }
    }
    current = nullptr;
}

void Core::load(const fs::path& core_file, const fs::path& content_path) {
    unload();
    path = fs::absolute(core_file).lexically_normal();
    game = fs::absolute(content_path).lexically_normal();
    if (!fs::is_regular_file(game)) throw std::runtime_error("Game file not found: " + game.string());
    core_path = path.string();
    system_dir = settings.effective_directory("system").string();
    save_dir = settings.saves.string();
    content_dir = game.parent_path().string();
    options.clear(); categories.clear(); active_options.clear(); unsupported.clear(); controllers.clear();
    input_descriptors.clear();
    options_dirty = false; updating_options = false; controllers_dirty = false; geometry_timing_dirty = false;
    settings.activate_game(game);
    info = {}; av = {}; frame_time = {}; buffer_status = {}; display_callback = {}; disk = {};
    callback_error.clear(); input.keyboard = {};
    input.key_pulses.fill(0);
    shutdown_requested = false; frames = video_frames = 0; last_frame_ns = 0; saves_valid = false;
    video.clear_frame();
    input.pc98 = lower(path.filename().string()).find("np2kai") != std::string::npos;
    input.binding_settings = &settings; input.binding_core = lower(path.filename().string());
    try {
        // Apply the game's policies before init/load callbacks can emit output.
        input.set_rumble_enabled(settings.value("rumble").get<bool>());
        set_notification_level(settings.value("core_notifications").get<std::string>());
        handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!handle) throw std::runtime_error("Cannot load core " + path.string() + ": " + dlerror());
#define LILT_LOAD(name) \
        name = reinterpret_cast<decltype(name)>(dlsym(handle, #name)); \
        if (!name) throw std::runtime_error("Core is missing " #name);
        LILT_CORE_FUNCTIONS(LILT_LOAD)
#undef LILT_LOAD
        if (retro_api_version() != RETRO_API_VERSION) throw std::runtime_error("Unsupported Libretro API version.");
        retro_get_system_info(&info);
        input.ds_touch = {};
        input.ds_touch.enabled = info.library_name && std::string_view(info.library_name) == "melonDS DS";
        // melonDS DS's ScreenLayoutData::BufferAspectRatio already incorporates
        // sideways rotation. Leave other cores' existing aspect convention alone.
        video.aspect_already_rotated = input.ds_touch.enabled;
        std::cerr << "Core: " << info.library_name << ' ' << info.library_version << '\n';
        std::string folder = info.library_name ? info.library_name : path.stem().string();
        for (char& c : folder) if (c == '/' || c == '\\') c = '_';
        if (folder == "." || folder == ".." || folder.empty()) folder = "unknown";
        // Match RetroArch's sorted-by-core save layout, including dolphin-emu/User.
        save_dir = (settings.saves / folder).string();
        fs::create_directories(save_dir);
        // Also accept imports from installations with unsorted SRAM saves.
        for (const char* ext : {".srm", ".rtc"}) {
            auto from = settings.saves / (game.stem().string() + ext);
            auto to = fs::path(save_dir) / from.filename();
            if (from != to && fs::is_regular_file(from) && !fs::exists(to))
                fs::copy_file(from, to, fs::copy_options::skip_existing);
        }
        retro_set_environment(environment_cb);
        // Mesen's callback setters access objects created by retro_init().
        // The environment must precede init; the remaining callbacks need only
        // be installed before running content.
        retro_init(); initialized = true;
        retro_set_video_refresh([](const void* pixels, unsigned w, unsigned h, size_t pitch) {
            try { current->video.refresh(pixels, w, h, pitch); ++current->video_frames; }
            catch (const std::exception& e) { current->callback_error = e.what(); }
        });
        retro_set_audio_sample([](int16_t l, int16_t r) {
            if (!current->audio.sample(l, r) && current->callback_error.empty())
                current->callback_error = std::string("Audio: ") + SDL_GetError();
        });
        retro_set_audio_sample_batch([](const int16_t* samples, size_t frames) {
            return current->audio.push(samples, frames);
        });
        retro_set_input_poll([]() { current->poll_pointer(); });
        retro_set_input_state([](unsigned p, unsigned d, unsigned i, unsigned id) -> int16_t {
            return current->input.state(p, d, i, id);
        });
        // Hardware context requests may occur in init or load_game. Do not invoke
        // context_reset until the content and its max geometry are known.
        if (!info.need_fullpath) {
            auto size = fs::file_size(game);
            if (size > 512 * 1024 * 1024) throw std::runtime_error("Core requested in-memory content over 512 MiB.");
            content.resize(size);
            std::ifstream in(game, std::ios::binary);
            if (!in.read(content.data(), std::streamsize(size))) throw std::runtime_error("Cannot read game.");
        }
        game_path = game.string();
        retro_game_info gi{game_path.c_str(), content.empty() ? nullptr : content.data(), content.size(), nullptr};
        video.begin_core();
        loaded = retro_load_game(&gi);
        video.end_core();
        if (!loaded) throw std::runtime_error("Core refused the game. Check firmware/system files and the log.");
        retro_get_system_av_info(&av);
        if (!std::isfinite(av.timing.fps) || av.timing.fps < 1 || av.timing.fps > 1000)
            throw std::runtime_error("Core reported an invalid frame rate.");
        video.start_hardware(av.geometry);
        audio.open(av.timing.sample_rate);
        audio.pause(false);
        configure_controllers();
        save_memory(true);
        saves_valid = true;
        if (!callback_error.empty()) throw std::runtime_error(callback_error);
        // A core may replace placeholder choices during init/load/context_reset.
        // Validate CLI choices against its final list, not an intermediate one.
        for (const auto& option : options) {
            auto launch = settings.launch_options.find(option.key);
            if (launch != settings.launch_options.end() &&
                std::find(option.values.begin(), option.values.end(), launch->second) == option.values.end())
                throw std::runtime_error("Invalid launch core option value.");
        }
        // Reassert the existing slot colors after core/content initialization:
        // controllers can lose their lightbar state between game launches.
        input.leds();
        std::cerr << "Content: " << game << "\nTiming: " << av.timing.fps
                  << " Hz, " << av.timing.sample_rate << " samples/s\n";
    } catch (...) { unload(); throw; }
}

void Core::unload(bool discard_save) {
    // Do not change input, audio, callbacks, profiles or core lifetime until the
    // current SRAM/RTC has been persisted. A failed stop/switch can be retried.
    if (loaded && saves_valid && !discard_save) save_memory();
    autosave_error.clear(); pending_autosave_error.clear();
    geometry_timing_dirty = false;
    {
        std::lock_guard lock(notification_mutex);
        last_status_notification.reset();
    }
    input.set_motion_enabled(false);
    input.stop_rumble();
    input.binding_settings = nullptr; input.binding_core.clear();
    if (!handle) {
        settings.activate_game({});
        input.set_rumble_enabled(settings.value("rumble").get<bool>());
        set_notification_level(settings.value("core_notifications").get<std::string>());
        return;
    }
    input.release_keys();
    video.begin_core();
    // Destroy graphics while emulated system objects still exist. SwanStation's
    // callback can switch renderers and must not run after retro_unload_game.
    if (video.hardware && video.framebuffer && video.hw.context_destroy) video.hw.context_destroy();
    if (loaded) { retro_unload_game(); loaded = false; }
    if (initialized) { retro_deinit(); initialized = false; }
    // Teardown callbacks can submit motor updates after the initial stop.
    input.stop_rumble();
    input.keyboard = {};
    video.end_core();
    video.stop_hardware();
    audio.pause(true);
    dlclose(handle); handle = nullptr;
    content.clear(); options.clear(); categories.clear(); active_options.clear(); controllers.clear();
    input_descriptors.clear();
    settings.activate_game({});
    input.set_rumble_enabled(settings.value("rumble").get<bool>());
    set_notification_level(settings.value("core_notifications").get<std::string>());
    info = {}; av = {}; input.pc98 = false;
    controllers_dirty = false;
    input.ds_touch = {};
}

void Core::reset() {
    if (!loaded) return;
    {
        std::lock_guard lock(notification_mutex);
        last_status_notification.reset();
    }
    bool muted = audio.muted;
    audio.pause(true); // Discard pre-reset audio, including samples from reset callbacks.
    input.release_keys();
    input.key_pulses.fill(0);
    input.resume_block = true;
    last_frame_ns = 0;
    callback_error.clear();
    video.begin_core();
    try { retro_reset(); }
    catch (...) { video.end_core(); throw; }
    video.end_core();
    if (!callback_error.empty()) throw std::runtime_error(callback_error);
    audio.pause(muted);
    // Do not reload content or restore SRAM from disk: the core owns reset
    // semantics, and its current battery-backed memory must remain in place.
}

void Core::run(bool paced) {
    if (!loaded) return;
    if (controllers_dirty) configure_controllers();
    if (input.ds_touch.enabled) {
        input.ds_touch.configure(active_options);
        for (unsigned axis = 0; axis < 2; ++axis)
            input.motion_sensitivity[axis] = settings.value(ds_gyro_sensitivity_keys[axis]).get<int>() / 100.f;
    }
    input.set_motion_enabled(input.ds_touch.enabled && settings.value("ds_motion_pointer").get<bool>() &&
        input.ds_touch.value("melonds_touch_mode", "auto") != "joystick" &&
        (SDL_GetWindowFlags(video.window) & SDL_WINDOW_INPUT_FOCUS));
    input.snapshot();
    uint64_t start = SDL_GetTicksNS();
    audio.begin_frame(av.timing.fps, paced);
    if (frame_time.callback) {
        int64_t delta = last_frame_ns ? int64_t((start - last_frame_ns) / 1000) : frame_time.reference;
        frame_time.callback(delta);
    }
    last_frame_ns = start;
    if (buffer_status.callback) {
        double queued = audio.queued_ms();
        unsigned occupancy = unsigned(std::clamp(queued / Audio::max_queue_ms * 100, 0.0, 100.0));
        buffer_status.callback(true, occupancy, queued < 8);
    }
    video.begin_core();
    retro_run();
    video.end_core();
    if (geometry_timing_dirty) {
        geometry_timing_dirty = false;
        // Dolphin 2612 can publish a transient ~120 Hz boot rate through
        // SET_SYSTEM_AV_INFO, then settle to ~60 Hz using SET_GEOMETRY alone.
        // Requery after retro_run (not reentrantly in its geometry callback).
        // Recover only its clock; geometry, audio and framebuffer allocations
        // still follow their normal Libretro update/rollback contracts.
        retro_system_av_info reported{};
        retro_get_system_av_info(&reported);
        if (std::isfinite(reported.timing.fps) && reported.timing.fps >= 1 && reported.timing.fps <= 1000 &&
            reported.timing.fps != av.timing.fps) {
            av.timing.fps = reported.timing.fps;
            std::cerr << "Timing: " << av.timing.fps << " Hz (Dolphin geometry update)\n";
        }
    }
    if (!audio.flush() && callback_error.empty())
        callback_error = std::string("Audio: ") + SDL_GetError();
    input.ds_touch.finish_frame(input.state(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_R2));
    core_ms = double(SDL_GetTicksNS() - start) / 1e6;
    ++frames;
    if (!callback_error.empty()) throw std::runtime_error(callback_error);
    if (frames % 1800 == 0) {
        try { save_memory(); }
        catch (const std::exception& e) {
            // A storage outage is not an emulation failure. Retry at the next
            // interval, notifying once per outage rather than every attempt.
            if (autosave_error.empty()) pending_autosave_error = e.what();
            autosave_error = e.what();
        }
    }
}

std::string Core::take_autosave_error() { return std::exchange(pending_autosave_error, {}); }

void Core::configure_controllers() {
    if (!loaded) return;
    auto system = console_name(path);
    bool ps1 = system == "PlayStation";
    bool nes = system == "Nintendo Entertainment System / Famicom";
    auto named_device = [&](unsigned port, const std::string& name) {
        auto found = controllers.find(port);
        if (found != controllers.end())
            for (const auto& [label, type] : found->second)
                if (lower(label) == lower(name)) return type;
        throw std::runtime_error("This core did not advertise " + name + " on controller port " + std::to_string(port + 1) + ".");
    };
    auto default_device = [&](unsigned port) {
        unsigned type = RETRO_DEVICE_JOYPAD;
        if (controllers.contains(port))
            for (const auto& [name, id] : controllers[port]) {
                if ((id & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD ||
                    (id & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG) { type = id; break; }
            }
        return type;
    };
    // Validate the whole plan before changing a live core. Device subclass IDs
    // belong to each core; use its advertised names instead of copying enums.
    std::map<unsigned, unsigned> devices;
    if (nes) {
        auto mode = settings.value("nes_multitap").get<std::string>();
        if (mode != "auto" && mode != "off" && mode != "four_score" && mode != "famicom")
            throw std::runtime_error("Invalid NES multiplayer adapter.");
        for (unsigned port = 0; port < 5; ++port) {
            if (mode == "auto") devices[port] = named_device(port, "Auto");
            else if (port < (mode == "off" ? 2u : 4u))
                devices[port] = named_device(port, "Standard Controller");
            else devices[port] = RETRO_DEVICE_NONE;
        }
        if (mode == "famicom") devices[4] = named_device(4, "Four Player Adapter");
    } else {
        unsigned active = 2;
        if (ps1) {
            auto mode = active_options.find("swanstation_ControllerPorts_MultitapMode");
            if (mode != active_options.end()) {
                if (mode->second == "Port1Only" || mode->second == "Port2Only") active = 5;
                else if (mode->second == "BothPorts") active = 8;
            }
        }
        unsigned count = ps1 ? 8 : 2;
        for (unsigned port = 0; port < count; ++port) {
            if (port >= 2 && !controllers.contains(port)) {
                if (port < active) throw std::runtime_error("This core did not advertise enough controllers for this multitap mode.");
                continue;
            }
            unsigned type = port < active ? default_device(port) : RETRO_DEVICE_NONE;
            if (settings.value("multitap").get<bool>() && port == 1 && system == "Super Nintendo")
                for (const auto& [name, id] : controllers[port])
                    if (lower(name).find("multitap") != std::string::npos) type = id;
            if (ps1 && port < settings.ps1_analog.size() &&
                settings.value("ps1_analog_" + std::to_string(port)).get<bool>()) {
                auto dualshock = std::find_if(controllers[port].begin(), controllers[port].end(),
                    [](const auto& controller) {
                        return (controller.second & RETRO_DEVICE_MASK) == RETRO_DEVICE_ANALOG &&
                            lower(controller.first).find("dualshock") != std::string::npos;
                    });
                if (dualshock == controllers[port].end()) {
                    throw std::runtime_error("This core did not advertise a DualShock controller for player " +
                        std::to_string(port + 1) + ".");
                }
                type = dualshock->second;
            }
            devices[port] = type;
        }
    }
    video.begin_core();
    try {
        for (const auto& [port, type] : devices) retro_set_controller_port_device(port, type);
    } catch (...) { video.end_core(); throw; }
    video.end_core();
    controllers_dirty = false;
}

void Core::set_ps1_analog(unsigned port, bool enabled) {
    if (port >= settings.ps1_analog.size()) throw std::runtime_error("Invalid PS1 controller port.");
    bool previous = settings.ps1_analog[port];
    settings.ps1_analog[port] = enabled;
    try {
        if (loaded && console_name(path) == "PlayStation") configure_controllers();
    } catch (...) {
        settings.ps1_analog[port] = previous;
        throw;
    }
}

void Core::save_memory(bool restore) {
    if (!loaded) return;
    for (unsigned type : {RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC}) {
        auto size = retro_get_memory_size(type);
        auto data = retro_get_memory_data(type);
        if (!data || !size || size > 128 * 1024 * 1024) continue;
        auto file = fs::path(save_dir) / (game.stem().string() + (type == RETRO_MEMORY_RTC ? ".rtc" : ".srm"));
        if (restore) {
            if (!fs::exists(file)) continue;
            auto stored_size = fs::file_size(file);
            bool mgba_gba = type == RETRO_MEMORY_SAVE_RAM && size == 128 * 1024 && frames == 0 &&
                lower(path.filename().string()) == "mgba_libretro.so" && info.library_name &&
                std::string_view(info.library_name) == "mGBA" &&
                av.geometry.base_width == 240 && av.geometry.base_height == 160;
            bool smaller_mgba_save = mgba_gba &&
                (stored_size == 512 || stored_size == 8 * 1024 ||
                 stored_size == 32 * 1024 || stored_size == 64 * 1024);
            if (stored_size != size && !smaller_mgba_save) {
                std::cerr << "Save size differs; leaving existing save untouched: " << file << '\n';
                // Never overwrite an unrecognized imported save during shutdown.
                throw std::runtime_error("Save size does not match this core: " + file.string());
            }
            std::ifstream in(file, std::ios::binary);
            if (!in.read(static_cast<char*>(data), stored_size)) throw std::runtime_error("Cannot read save.");
            if (smaller_mgba_save)
                std::memset(static_cast<char*>(data) + stored_size, 0xff, size - stored_size);
        } else atomic_write(file, data, size);
    }
    if (!restore) { autosave_error.clear(); pending_autosave_error.clear(); }
}

void Core::register_options(std::vector<Option> definitions, std::vector<OptionCategory> groups) {
    // SET_* supplies a complete replacement, not a patch. Build it before
    // publishing so the menu and GET_VARIABLE see the same set of options.
    std::erase_if(definitions, [](const auto& option) {
        return option.values.empty() ||
            std::find(option.values.begin(), option.values.end(), option.default_value) == option.values.end();
    });
    auto defaults = settings.options;
    std::map<std::string, std::string> values;
    for (const auto& option : definitions) {
        // Initialize new keys, but do not erase a saved choice merely because
        // this core version or a temporary registration cannot currently use it.
        defaults.try_emplace(option.key, option.default_value);
        values[option.key] = resolved_option(option);
    }
    auto multitap = [](const auto& values) {
        auto found = values.find("swanstation_ControllerPorts_MultitapMode");
        return found == values.end() ? std::string{} : found->second;
    };
    if (loaded && console_name(path) == "PlayStation" && multitap(values) != multitap(active_options))
        controllers_dirty = true;
    options_dirty |= values != active_options;
    settings.options.swap(defaults);
    options.swap(definitions);
    categories.swap(groups);
    active_options.swap(values);
}

std::string Core::resolved_option(const Option& option, bool per_game) const {
    auto valid = [&](const auto& value) {
        return std::find(option.values.begin(), option.values.end(), value) != option.values.end();
    };
    auto saved = settings.options.find(option.key);
    auto general = saved != settings.options.end() && valid(saved->second) ? saved->second : option.default_value;
    if (!per_game) return general;
    auto requested = settings.option_value(option.key);
    return valid(requested) ? requested : general;
}

void Core::change_option(const std::string& key, const std::string& value, bool per_game, bool temporary) {
    auto option = std::find_if(options.begin(), options.end(), [&](const auto& o) { return o.key == key; });
    if (option != options.end() && std::find(option->values.begin(), option->values.end(), value) == option->values.end())
        throw std::runtime_error("Invalid core option value.");
    if (temporary) settings.launch_options[key] = value;
    else settings.set_option(key, value, per_game);
    refresh_options();
}

void Core::refresh_options() {
    bool changed = false, topology_changed = false;
    for (const auto& option : options) {
        auto value = resolved_option(option);
        if (active_options[option.key] != value) {
            active_options[option.key] = value;
            changed = true;
            topology_changed |= option.key == "swanstation_ControllerPorts_MultitapMode";
        }
    }
    options_dirty |= changed;
    if (topology_changed && loaded && console_name(path) == "PlayStation") controllers_dirty = true;
    if (changed && display_callback.callback && !updating_options) {
        updating_options = true;
        display_callback.callback();
        updating_options = false;
    }
}

void Core::poll_pointer() {
    if (input.ds_touch.enabled) input.ds_touch.configure(active_options);
    input.update_pointer(video.window, av.geometry, video.rotation, video.aspect_already_rotated);
}

std::string Core::input_label(unsigned input_id) const {
    unsigned device = input_id < 16 ? RETRO_DEVICE_JOYPAD : RETRO_DEVICE_ANALOG;
    unsigned index = input_id < 16 ? 0 : (input_id - 16) / 4;
    unsigned id = input_id < 16 ? input_id : ((input_id - 16) % 4 < 2 ? RETRO_DEVICE_ID_ANALOG_Y : RETRO_DEVICE_ID_ANALOG_X);
    for (unsigned port = 0; port < 8; ++port) {
        auto it = input_descriptors.find({port, device, index, id});
        if (it != input_descriptors.end()) {
            if (input_id < 16) return it->second;
            static constexpr const char* directions[]{"Up", "Down", "Left", "Right"};
            return it->second + " · " + directions[(input_id - 16) % 4];
        }
    }
    return binding_labels.at(input_id);
}

bool Core::environment_cb(unsigned command, void* data) noexcept {
    try { return current && current->environment(command, data); }
    catch (const std::exception& e) {
        std::cerr << "Environment request " << command << " failed: " << e.what() << '\n';
        if (current) current->callback_error = e.what();
    }
    catch (...) { if (current) current->callback_error = "Unexpected core environment error."; }
    return false;
}

void Core::log(retro_log_level level, const char* format, ...) {
    if (level < RETRO_LOG_INFO) return;
    va_list args; va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}

void Core::set_notification_level(const std::string& level) {
    auto minimum = core_notification_threshold(level);
    std::lock_guard lock(notification_mutex);
    if (notification_minimum != minimum) last_status_notification.reset();
    notification_minimum = minimum;
    std::erase_if(pending_notifications, [minimum](const auto& n) { return unsigned(n.level) < minimum; });
}

void Core::post_notification(CoreNotification notification) {
    if (notification.text.empty() || !notification.duration) return;
    // Cores may report loading progress from worker threads. Own the text and
    // hand it to the UI without calling any UI code from a core callback.
    std::lock_guard lock(notification_mutex);
    if (notification.level < RETRO_LOG_DEBUG || notification.level > RETRO_LOG_ERROR ||
        unsigned(notification.level) < notification_minimum) return;
    if (notification.status_update()) {
        // Some cores refresh a live OSD every frame. Show a value when it
        // changes, not on every refresh, and rearm after a pause in the stream.
        // Warnings/errors and ordinary notifications keep their normal routing.
        auto time = SDL_GetTicksNS();
        bool repeated = last_status_notification &&
            time - last_status_ns <= 2 * SDL_NS_PER_SECOND &&
            last_status_notification->text == notification.text &&
            last_status_notification->priority == notification.priority &&
            last_status_notification->level == notification.level;
        last_status_notification = notification;
        last_status_ns = time;
        if (repeated) return;
        // A live status has one slot; intermediate updates between UI frames
        // must not fill the queue or displace important notifications.
        std::erase_if(pending_notifications, [](const auto& n) { return n.status_update(); });
    }
    if (pending_notifications.size() >= 128) {
        auto lowest = std::min_element(pending_notifications.begin(), pending_notifications.end(),
            [](const auto& a, const auto& b) { return a.priority < b.priority; });
        if (lowest->priority > notification.priority) return;
        pending_notifications.erase(lowest);
    }
    pending_notifications.push_back(std::move(notification));
}

std::deque<CoreNotification> Core::take_notifications() {
    std::lock_guard lock(notification_mutex);
    std::deque<CoreNotification> result;
    result.swap(pending_notifications);
    return result;
}

bool Core::environment(unsigned cmd, void* data) {
    switch (cmd) {
        case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
            static_cast<retro_log_callback*>(data)->log = log; return true;
        case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
            *static_cast<const char**>(data) = system_dir.c_str(); return true;
        case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
            *static_cast<const char**>(data) = save_dir.c_str(); return true;
        case RETRO_ENVIRONMENT_GET_CORE_ASSETS_DIRECTORY:
            *static_cast<const char**>(data) = content_dir.c_str(); return true;
        case RETRO_ENVIRONMENT_GET_LIBRETRO_PATH:
            *static_cast<const char**>(data) = core_path.c_str(); return true;
        case RETRO_ENVIRONMENT_GET_CAN_DUPE:
            *static_cast<bool*>(data) = true; return true;
        case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: {
            auto format = *static_cast<retro_pixel_format*>(data);
            if (format > RETRO_PIXEL_FORMAT_RGB565) return false;
            video.format = format; return true;
        }
        case RETRO_ENVIRONMENT_SET_ROTATION:
            video.rotation = *static_cast<unsigned*>(data); return true;
        case RETRO_ENVIRONMENT_GET_LANGUAGE:
            *static_cast<unsigned*>(data) = RETRO_LANGUAGE_ENGLISH; return true;
        case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
        case RETRO_ENVIRONMENT_GET_INPUT_DEVICE_CAPABILITIES:
            *static_cast<uint64_t*>(data) = (1ull << RETRO_DEVICE_JOYPAD) | (1ull << RETRO_DEVICE_ANALOG) |
                (1ull << RETRO_DEVICE_KEYBOARD) | (1ull << RETRO_DEVICE_MOUSE) |
                (1ull << RETRO_DEVICE_POINTER); return true;
        case RETRO_ENVIRONMENT_GET_INPUT_MAX_USERS:
            *static_cast<unsigned*>(data) = 8; return true;
        case RETRO_ENVIRONMENT_SET_KEYBOARD_CALLBACK:
            input.keyboard = *static_cast<retro_keyboard_callback*>(data); return true;
        case RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE:
            static_cast<retro_rumble_interface*>(data)->set_rumble_state =
                [](unsigned p, retro_rumble_effect e, uint16_t s) { return current->input.rumble(p, e, s); };
            return true;
        case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
            *static_cast<unsigned*>(data) = 2; return true;
        case RETRO_ENVIRONMENT_SET_VARIABLES: {
            if (!data) return true; // Legacy support probe.
            std::vector<Option> definitions;
            for (auto v = static_cast<retro_variable*>(data); v && v->key; ++v) {
                if (!v->value) continue;
                std::string text = v->value;
                auto semicolon = text.find(';');
                if (semicolon == std::string::npos) continue;
                Option o; o.key = v->key; o.title = text.substr(0, semicolon);
                size_t begin = text.find_first_not_of(' ', semicolon + 1);
                while (begin != std::string::npos) {
                    auto end = text.find('|', begin);
                    o.values.push_back(text.substr(begin, end - begin));
                    begin = end == std::string::npos ? end : end + 1;
                }
                if (!o.values.empty()) o.default_value = o.values.front();
                definitions.push_back(std::move(o));
            }
            register_options(std::move(definitions));
            return true;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL: {
            auto intl = static_cast<retro_core_options_intl*>(data);
            return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS,
                intl ? intl->us : nullptr);
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS: {
            std::vector<Option> definitions;
            for (auto v = static_cast<retro_core_option_definition*>(data); v && v->key; ++v) {
                Option o; o.key = v->key; o.title = v->desc ? v->desc : v->key;
                o.description = v->info ? v->info : "";
                for (const auto& value : v->values) {
                    if (!value.value) break;
                    o.values.emplace_back(value.value);
                    o.labels.emplace_back(value.label ? value.label : value.value);
                }
                o.default_value = v->default_value ? v->default_value : (o.values.empty() ? "" : o.values.front());
                definitions.push_back(std::move(o));
            }
            register_options(std::move(definitions));
            return true;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2_INTL: {
            auto intl = static_cast<retro_core_options_v2_intl*>(data);
            return environment(RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2,
                intl ? intl->us : nullptr);
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_V2: {
            auto source = static_cast<retro_core_options_v2*>(data);
            std::vector<Option> definitions;
            std::vector<OptionCategory> groups;
            for (auto c = source ? source->categories : nullptr; c && c->key; ++c)
                groups.push_back({c->key, c->desc ? c->desc : c->key, c->info ? c->info : ""});
            for (auto v = source ? source->definitions : nullptr; v && v->key; ++v) {
                Option o; o.key = v->key; o.title = v->desc ? v->desc : v->key;
                o.description = v->info ? v->info : "";
                if (v->category_key && std::any_of(groups.begin(), groups.end(),
                        [&](const auto& group) { return group.key == v->category_key; })) {
                    o.category = v->category_key;
                    if (v->desc_categorized && *v->desc_categorized) o.title = v->desc_categorized;
                    if (v->info_categorized && *v->info_categorized) o.description = v->info_categorized;
                }
                for (const auto& value : v->values) {
                    if (!value.value) break;
                    o.values.emplace_back(value.value);
                    o.labels.emplace_back(value.label ? value.label : value.value);
                }
                o.default_value = v->default_value ? v->default_value : (o.values.empty() ? "" : o.values.front());
                definitions.push_back(std::move(o));
            }
            register_options(std::move(definitions), std::move(groups));
            return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE: {
            if (!data) return true;
            auto v = static_cast<retro_variable*>(data);
            auto value = v->key ? active_options.find(v->key) : active_options.end();
            v->value = value == active_options.end() ? nullptr : value->second.c_str();
            return true; // Support is independent of whether this key exists.
        }
        case RETRO_ENVIRONMENT_SET_VARIABLE: {
            if (!data) return true;
            auto v = static_cast<retro_variable*>(data);
            if (!v->key || !*v->key || !v->value || !*v->value) return false;
            auto option = std::find_if(options.begin(), options.end(), [&](const auto& o) { return o.key == v->key; });
            if (option == options.end() ||
                std::find(option->values.begin(), option->values.end(), v->value) == option->values.end()) return false;
            // Core-side adjustments to a launch-only value must stay temporary.
            change_option(v->key, v->value, settings.overridden(v->key, true),
                          settings.launch_overridden(v->key, true)); return true;
        }
        case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
            *static_cast<bool*>(data) = options_dirty; options_dirty = false; return true;
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY: {
            if (!data) return true;
            auto d = static_cast<retro_core_option_display*>(data);
            for (auto& option : options) if (d->key && option.key == d->key) option.visible = d->visible;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_UPDATE_DISPLAY_CALLBACK:
            display_callback = data ? *static_cast<retro_core_options_update_display_callback*>(data) :
                retro_core_options_update_display_callback{}; return true;
        case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO: {
            controllers.clear();
            auto c = static_cast<retro_controller_info*>(data);
            for (unsigned port = 0; c && port < 8 && c[port].num_types; ++port)
                for (unsigned n = 0; n < c[port].num_types; ++n)
                    controllers[port].emplace_back(c[port].types[n].desc ? c[port].types[n].desc : "None",
                        c[port].types[n].id);
            return true;
        }
        case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
            input_descriptors.clear();
            for (auto d = static_cast<retro_input_descriptor*>(data); d && d->description; ++d)
                if (d->port < 8) input_descriptors[{d->port, d->device & RETRO_DEVICE_MASK, d->index, d->id}] = d->description;
            return true;
        case RETRO_ENVIRONMENT_SET_GEOMETRY: {
            const auto& geometry = *static_cast<const retro_game_geometry*>(data);
            // Libretro explicitly ignores max dimensions on this cheap path.
            av.geometry.base_width = geometry.base_width;
            av.geometry.base_height = geometry.base_height;
            av.geometry.aspect_ratio = geometry.aspect_ratio;
            if (loaded && info.library_name && std::string_view(info.library_name) == "dolphin-emu")
                geometry_timing_dirty = true;
            return true;
        }
        case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO: {
            if (!data || updating_av) return false;
            auto next = *static_cast<const retro_system_av_info*>(data);
            if (!std::isfinite(next.timing.fps) || next.timing.fps < 1 || next.timing.fps > 1000 ||
                !std::isfinite(next.timing.sample_rate) || next.timing.sample_rate < 8000 ||
                next.timing.sample_rate > 384000) return false;
            bool resized = false;
            if (loaded) {
                Audio pending;
                pending.muted = audio.muted;
                if (!audio.stream || audio.rate != int(next.timing.sample_rate)) {
                    try { pending.open(next.timing.sample_rate); }
                    catch (const std::runtime_error& e) {
                        // This request can be refused without stopping a core
                        // that continues using its previous AV configuration.
                        std::cerr << "AV update rejected: " << e.what() << '\n';
                        return false;
                    }
                }
                // The core may render at the new size in this very retro_run.
                // Prepare audio before resizing, then commit only if both work.
                resized = video.framebuffer &&
                    (video.framebuffer_w != std::max(next.geometry.max_width, next.geometry.base_width) ||
                     video.framebuffer_h != std::max(next.geometry.max_height, next.geometry.base_height));
                if (video.framebuffer && !video.resize_hardware(next.geometry)) return false;
                if (pending.stream) {
                    std::swap(audio.stream, pending.stream);
                    std::swap(audio.rate, pending.rate);
                    audio.discard_pending();
                    audio.reset_queue_control();
                }
            }
            av = next;
            if (resized && !video.hw.cache_context && video.hw.context_destroy && video.hw.context_reset) {
                // Destroy/reset can temporarily switch renderers and make
                // nested AV/geometry requests. Keep this resize authoritative.
                updating_av = true;
                struct Guard { bool& value; ~Guard() { value = false; } } guard{updating_av};
                video.reset_hardware_resources();
                av = next;
            }
            return true;
        }
        case RETRO_ENVIRONMENT_SET_HW_RENDER:
            return data && video.request_hardware(*static_cast<retro_hw_render_callback*>(data));
        case RETRO_ENVIRONMENT_GET_PREFERRED_HW_RENDER:
            *static_cast<retro_hw_context_type*>(data) = RETRO_HW_CONTEXT_OPENGL_CORE; return true;
        case RETRO_ENVIRONMENT_SET_HW_SHARED_CONTEXT: return true;
        case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
            if (data) *static_cast<int*>(data) = 3;
            return true;
        case RETRO_ENVIRONMENT_GET_FASTFORWARDING:
            *static_cast<bool*>(data) = false; return true;
        case RETRO_ENVIRONMENT_SET_FRAME_TIME_CALLBACK:
            frame_time = *static_cast<retro_frame_time_callback*>(data); return true;
        case RETRO_ENVIRONMENT_SET_AUDIO_BUFFER_STATUS_CALLBACK:
            // Libretro explicitly permits NULL to unregister (e.g. PicoDrive
            // with frameskip disabled, including during retro_load_game).
            buffer_status = data ? *static_cast<const retro_audio_buffer_status_callback*>(data) :
                                   retro_audio_buffer_status_callback{};
            return true;
        case RETRO_ENVIRONMENT_GET_TARGET_REFRESH_RATE: {
            const auto* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(video.window));
            *static_cast<float*>(data) = mode ? mode->refresh_rate : 60.f; return true;
        }
        case RETRO_ENVIRONMENT_GET_PERF_INTERFACE: {
            auto p = static_cast<retro_perf_callback*>(data);
            p->get_time_usec = []() -> retro_time_t { return SDL_GetTicksNS() / 1000; };
            p->get_cpu_features = cpu_features;
            p->get_perf_counter = []() -> retro_perf_tick_t { return SDL_GetPerformanceCounter(); };
            p->perf_register = perf_register; p->perf_start = perf_start; p->perf_stop = perf_stop;
            p->perf_log = []() {}; return true;
        }
        case RETRO_ENVIRONMENT_GET_VFS_INTERFACE: {
            auto request = static_cast<retro_vfs_interface_info*>(data);
            if (request->required_interface_version > 3) return false;
            request->iface = &vfs; return true;
        }
        case RETRO_ENVIRONMENT_GET_MESSAGE_INTERFACE_VERSION:
            *static_cast<unsigned*>(data) = 1; return true;
        case RETRO_ENVIRONMENT_SET_MESSAGE: {
            if (!data) return false;
            auto message = static_cast<const retro_message*>(data);
            if (!message->msg || !*message->msg) return true;
            log(RETRO_LOG_INFO, "Core message: %s\n", message->msg);
            post_notification({message->msg, message->frames, 0, RETRO_LOG_INFO, true});
            return true;
        }
        case RETRO_ENVIRONMENT_SET_MESSAGE_EXT: {
            if (!data) return false;
            auto message = static_cast<const retro_message_ext*>(data);
            if (!message->msg || !*message->msg) return true;
            if (message->target == RETRO_MESSAGE_TARGET_ALL || message->target == RETRO_MESSAGE_TARGET_LOG)
                log(message->level, "Core message: %s\n", message->msg);
            if (message->target == RETRO_MESSAGE_TARGET_ALL || message->target == RETRO_MESSAGE_TARGET_OSD)
                post_notification({message->msg, message->duration, message->priority, message->level, false, message->type});
            return true;
        }
        case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE: {
            disk = {};
            auto d = static_cast<retro_disk_control_callback*>(data);
            if (!d) return true;
            disk.set_eject_state = d->set_eject_state; disk.get_eject_state = d->get_eject_state;
            disk.get_image_index = d->get_image_index; disk.set_image_index = d->set_image_index;
            disk.get_num_images = d->get_num_images; disk.replace_image_index = d->replace_image_index;
            disk.add_image_index = d->add_image_index; return true;
        }
        case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
            *static_cast<unsigned*>(data) = 1; return true;
        case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
            disk = data ? *static_cast<retro_disk_control_ext_callback*>(data) :
                retro_disk_control_ext_callback{}; return true;
        case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME: return true;
        case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS: return true;
        case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL: return true;
        case RETRO_ENVIRONMENT_SET_MINIMUM_AUDIO_LATENCY: return false; // Not implemented; do not claim it is.
        case RETRO_ENVIRONMENT_SHUTDOWN: shutdown_requested = true; return true;
        default:
            if (unsupported.insert(cmd).second) std::cerr << "Unsupported environment request: " << cmd << '\n';
            return false;
    }
}
