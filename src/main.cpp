#include "runtime.hpp"
#include "cursor.hpp"
#include "menu.hpp"
#include "fps_overlay.hpp"
#include "app_identity.hpp"
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <numeric>
#include <stdexcept>

namespace {
struct Arguments {
    fs::path data, core, game, system, screenshot, report, trace, import, games;
    int64_t frames = 0, ui_frames = 0;
    bool hidden = false, windowed = false, unthrottled = false;
    std::map<std::string, std::string> options;
};

Arguments arguments(int argc, char** argv) {
    Arguments a;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        auto value = [&]() -> std::string {
            if (++i >= argc) throw std::runtime_error("Missing value for " + arg);
            return argv[i];
        };
        if (arg == "--data-dir") a.data = value();
        else if (arg == "--core") a.core = value();
        else if (arg == "--game") a.game = value();
        else if (arg == "--games-dir") a.games = value();
        else if (arg == "--system-dir") a.system = value();
        else if (arg == "--screenshot") a.screenshot = value();
        else if (arg == "--report") a.report = value();
        else if (arg == "--frame-trace") a.trace = value();
        else if (arg == "--import-retroarch") a.import = value();
        else if (arg == "--frames") {
            a.frames = std::stoll(value());
            if (a.frames < 1) throw std::runtime_error("--frames must be positive.");
        } else if (arg == "--ui-frames") {
            a.ui_frames = std::stoll(value());
            if (a.ui_frames < 1) throw std::runtime_error("--ui-frames must be positive.");
        } else if (arg == "--option") {
            auto option = value(); auto equal = option.find('=');
            if (equal == std::string::npos) throw std::runtime_error("Use --option key=value");
            a.options[option.substr(0, equal)] = option.substr(equal + 1);
        } else if (arg == "--hidden") a.hidden = true;
        else if (arg == "--windowed") a.windowed = true;
        else if (arg == "--unthrottled") a.unthrottled = true;
        else if (arg == "--help") {
            std::cout << "Lilt - personal Linux Libretro frontend\n"
                "  --core FILE --game FILE  Launch directly\n"
                "  --data-dir DIR          Use this data root, ignoring saved data redirects\n"
                "  --games-dir DIR         Override the game directory for this launch\n"
                "  --system-dir DIR        Override firmware for this launch (cores may write here)\n"
                "  --import-retroarch DIR  Copy missing system/saves from a RetroArch data root\n"
                "  --windowed              Override fullscreen for this launch\n"
                "  --option KEY=VALUE      Override a core option for this launch (repeatable)\n"
                "  --frames N --hidden     Bounded smoke test (still needs an OpenGL display)\n"
                "  --ui-frames N           Bounded menu-only test / screenshot\n"
                "  --unthrottled           Benchmark core throughput, not normal gameplay\n"
                "  --screenshot FILE.ppm   Capture final presented frame\n"
                "  --report FILE.json      Save timing and compatibility diagnostics\n"
                "  --frame-trace FILE.csv  Record CPU frame phases (not display presentation)\n";
            std::exit(0);
        } else throw std::runtime_error("Unknown argument: " + arg);
    }
    if (a.core.empty() != a.game.empty()) throw std::runtime_error("--core and --game must be used together.");
    if ((a.frames || a.unthrottled) && a.game.empty()) throw std::runtime_error("Testing flags require --core and --game.");
    if (a.ui_frames && !a.game.empty()) throw std::runtime_error("--ui-frames is for menu-only tests.");
    return a;
}

ImportResult import_retroarch(Settings& settings, const fs::path& from) {
    if (!fs::is_directory(from) ||
        (!fs::is_directory(from / "system") && !fs::is_directory(from / "saves")))
        throw std::runtime_error("Choose a RetroArch data folder containing system/ or saves/.");
    ImportResult total;
    auto system = settings.effective_directory("system");
    for (const char* folder : {"system", "saves"}) {
        if (!fs::is_directory(from / folder)) continue;
        auto result = copy_missing(from / folder, std::string(folder) == "system" ? system : settings.saves,
            {{fs::weakly_canonical(from / "system").string(), system.string()},
             {fs::weakly_canonical(from / "saves").string(), settings.saves.string()}});
        total.copied += result.copied; total.skipped += result.skipped;
    }
    return total;
}

void screenshot(const fs::path& path, SDL_Window* window) {
    int w, h; SDL_GetWindowSizeInPixels(window, &w, &h);
    std::vector<unsigned char> pixels(size_t(w) * h * 3);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glReadBuffer(GL_BACK);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
    std::ofstream file(path, std::ios::binary);
    file << "P6\n" << w << ' ' << h << "\n255\n";
    for (int y = h - 1; y >= 0; --y) file.write(reinterpret_cast<char*>(pixels.data() + size_t(y) * w * 3), w * 3);
    if (!file) throw std::runtime_error("Cannot write screenshot.");
}
}

int main(int argc, char** argv) {
    try {
        auto args = arguments(argc, argv);
        Settings settings(args.data);
        if (args.windowed) settings.launch_frontend["fullscreen"] = false;
        if (!args.system.empty()) settings.override_directory("system", args.system);
        if (!args.games.empty()) settings.override_directory("games", args.games);
        for (const auto& [key, warning] : settings.directory_warnings) std::cerr << warning << '\n';
        settings.launch_options = args.options;
        if (!args.import.empty()) {
            auto r = import_retroarch(settings, args.import);
            std::cout << "Imported " << r.copied << " files; skipped " << r.skipped << ".\n";
            if (args.game.empty()) return 0;
        }
        if (!SDL_SetAppMetadata(AppIdentity::name, AppIdentity::version, AppIdentity::id))
            throw std::runtime_error(std::string("Application metadata: ") + SDL_GetError());
        if (std::getenv("WAYLAND_DISPLAY")) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland,x11");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI_PS5_PLAYER_LED, "1");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "512");
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))
            throw std::runtime_error(std::string("SDL: ") + SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl_guard;
        Video video(settings, args.hidden);
        Input input;
        Core core(settings, video, input);
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.ConfigNavMoveSetMousePos = false;
        if (!ImGui_ImplSDL3_InitForOpenGL(video.window, video.frontend) || !ImGui_ImplOpenGL3_Init("#version 330 core"))
            throw std::runtime_error("Could not initialize menu renderer.");
        struct UIGuard {
            ~UIGuard() { ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext(); }
        } ui_guard;
        Menu app(settings, video, input, core);
        if (!args.game.empty()) {
            core.load(args.core, args.game);
            app.apply_settings(true);
            app.pause(false);
        }
        uint64_t next = SDL_GetTicksNS(), started = next, last_stats = next, last_frames = 0, missed = 0, ui_frames = 0;
        double measured_fps = 0;
        std::vector<double> timings;
        struct FrameTiming {
            double elapsed, interval, events, core, ui, render, swap, wait, target;
            double audio_queue;
            double audio_ratio, audio_target;
        };
        std::vector<FrameTiming> frame_timings;
        uint64_t previous_start = started;
        const bool trace = !args.trace.empty() || !args.report.empty();
        while (!app.quit) {
            uint64_t frame_start = trace ? SDL_GetTicksNS() : 0;
            app.events();
            uint64_t events_end = trace ? SDL_GetTicksNS() : 0;
            if (args.frames) app.menu = false;
            bool running = core.loaded && !app.menu;
            if (running) {
                try { core.run(!args.unthrottled); }
                catch (const std::exception& e) {
                    if (args.frames) throw;
                    std::cerr << "Emulation: " << e.what() << '\n';
                    app.notify("Emulation stopped unexpectedly.", true); app.stop_game();
                }
                if (auto error = core.take_autosave_error(); !error.empty()) {
                    std::cerr << "Autosave: " << error << '\n';
                    app.notify("Autosave failed. Your game is still running; do not quit until saving succeeds.", true);
                }
                timings.push_back(core.core_ms);
                if (timings.size() > 36000) timings.erase(timings.begin(), timings.begin() + 18000);
                if (core.shutdown_requested) app.stop_game();
            }
            uint64_t core_end = trace ? SDL_GetTicksNS() : 0;
            app.update_fonts();
            ImGui_ImplOpenGL3_NewFrame();
            update_gameplay_cursor(core.loaded && !app.menu);
            ImGui_ImplSDL3_NewFrame();
            ImGui::NewFrame();
            if (app.menu) app.draw();
            uint64_t now = SDL_GetTicksNS();
            if (now - last_stats > 1000000000) {
                measured_fps = double(core.frames >= last_frames ? core.frames - last_frames : core.frames) * 1e9 / double(now - last_stats);
                last_stats = now; last_frames = core.frames;
            }
            if (settings.value("fps").get<bool>() && running) {
                char text[160];
                snprintf(text, sizeof(text), "%.1f FPS  |  core %.2f ms  |  audio %.0f ms",
                    measured_fps, core.core_ms, core.audio.queued_ms());
                draw_fps_overlay(text);
            }
            app.draw_notifications();
            ImGui::Render();
            uint64_t ui_end = trace ? SDL_GetTicksNS() : 0;
            int w, h; SDL_GetWindowSizeInPixels(video.window, &w, &h);
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
            glViewport(0, 0, w, h); glDisable(GL_SCISSOR_TEST);
            glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            video.draw(core.av.geometry, settings.value("linear").get<bool>());
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
            ++ui_frames;
            bool done = (args.frames && int64_t(core.frames) >= args.frames) ||
                (args.ui_frames && int64_t(ui_frames) >= args.ui_frames);
            if (done && !args.screenshot.empty()) screenshot(args.screenshot, video.window);
            uint64_t render_end = trace ? SDL_GetTicksNS() : 0;
            SDL_GL_SwapWindow(video.window);
            uint64_t swap_end = trace ? SDL_GetTicksNS() : 0;
            double fps = running && core.av.timing.fps > 0 ? core.av.timing.fps : 60.0;
            uint64_t period = uint64_t(1e9 / fps);
            next += period;
            now = SDL_GetTicksNS();
            if (next + period < now) { ++missed; next = now; }
            if (!done && !args.unthrottled && next > now) SDL_DelayPrecise(next - now);
            if (args.unthrottled) next = SDL_GetTicksNS();
            if (trace) {
                frame_timings.push_back({double(frame_start - started) / 1e9,
                    double(frame_start - previous_start) / 1e6,
                    double(events_end - frame_start) / 1e6, double(core_end - events_end) / 1e6,
                    double(ui_end - core_end) / 1e6, double(render_end - ui_end) / 1e6,
                    double(swap_end - render_end) / 1e6, double(SDL_GetTicksNS() - swap_end) / 1e6,
                    double(period) / 1e6, core.audio.queued_ms(),
                    core.audio.playback_ratio, core.audio.target_queue_ms});
                previous_start = frame_start;
            }
            if (done) break;
        }
        uint64_t finished = SDL_GetTicksNS();
        if (!args.trace.empty()) {
            std::ofstream out(args.trace);
            out << "elapsed_s,interval_ms,events_ms,core_ms,ui_ms,render_ms,swap_ms,wait_ms,target_ms,audio_queue_ms,audio_rate_ratio,audio_target_ms\n";
            for (const auto& t : frame_timings)
                out << t.elapsed << ',' << t.interval << ',' << t.events << ',' << t.core << ',' << t.ui
                    << ',' << t.render << ',' << t.swap << ',' << t.wait << ',' << t.target << ',' << t.audio_queue
                    << ',' << t.audio_ratio << ',' << t.audio_target << '\n';
            if (!out) throw std::runtime_error("Cannot write frame trace.");
        }
        if (!args.report.empty()) {
            int report_width = 0, report_height = 0;
            SDL_GetWindowSizeInPixels(video.window, &report_width, &report_height);
            std::sort(timings.begin(), timings.end());
            double average = timings.empty() ? 0 : std::accumulate(timings.begin(), timings.end(), 0.0) / timings.size();
            double p99 = timings.empty() ? 0 : timings[std::min(timings.size() - 1, timings.size() * 99 / 100)];
            Json phases;
            for (const auto& [name, member] : std::initializer_list<std::pair<const char*, double FrameTiming::*>>{
                     {"interval", &FrameTiming::interval}, {"events", &FrameTiming::events}, {"core", &FrameTiming::core},
                     {"ui", &FrameTiming::ui}, {"render", &FrameTiming::render}, {"swap", &FrameTiming::swap},
                     {"wait", &FrameTiming::wait}}) {
                std::vector<double> samples;
                for (const auto& t : frame_timings) samples.push_back(t.*member);
                std::sort(samples.begin(), samples.end());
                if (!samples.empty())
                    phases[name] = {{"average_ms", std::accumulate(samples.begin(), samples.end(), 0.0) / samples.size()},
                        {"p99_ms", samples[std::min(samples.size() - 1, samples.size() * 99 / 100)]},
                        {"max_ms", samples.back()}};
            }
            int swap_interval = 0;
            bool swap_known = SDL_GL_GetSwapInterval(&swap_interval);
            auto* display_mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(video.window));
            int logical_width = 0, logical_height = 0;
            SDL_GetWindowSize(video.window, &logical_width, &logical_height);
            Json presented_rect;
            if (video.presentation_program && video.texture && video.width && video.height) {
                GLfloat rect[4]{};
                glGetUniformfv(video.presentation_program, video.presentation_uniforms[0], rect);
                presented_rect = {{"x", (rect[0] + 1) * report_width / 2},
                    {"y", (1 - rect[1]) * report_height / 2},
                    {"width", rect[2] * report_width / 2}, {"height", -rect[3] * report_height / 2}};
            }
            Json geometry{{"base_width", core.av.geometry.base_width}, {"base_height", core.av.geometry.base_height},
                {"max_width", core.av.geometry.max_width}, {"max_height", core.av.geometry.max_height},
                {"aspect_ratio", core.av.geometry.aspect_ratio}, {"rotation", video.rotation},
                {"aspect_already_rotated", video.aspect_already_rotated},
                {"frame_width", video.width}, {"frame_height", video.height},
                {"texture_width", video.texture_w}, {"texture_height", video.texture_h},
                {"logical_width", logical_width}, {"logical_height", logical_height},
                {"presented_rect_px", presented_rect}};
            Json report{{"core", core.path.string()}, {"game", core.game.string()}, {"frames", core.frames},
                {"directories", {{"data", settings.root.string()}, {"games", app.game_browser_path().string()},
                    {"system", core.loaded ? core.system_dir : settings.effective_directory("system").string()}}},
                {"video_callbacks", core.video_frames}, {"hardware", video.hardware}, {"renderer", video.renderer},
                {"video_driver", SDL_GetCurrentVideoDriver()},
                {"display", SDL_GetDisplayName(SDL_GetDisplayForWindow(video.window))},
                {"window_width_px", report_width}, {"window_height_px", report_height},
                {"fullscreen", bool(SDL_GetWindowFlags(video.window) & SDL_WINDOW_FULLSCREEN)},
                {"display_refresh_hz", display_mode ? display_mode->refresh_rate : 0},
                {"swap_interval", swap_known ? Json(swap_interval) : Json()},
                {"frame_phases", phases},
                {"video_geometry", geometry},
                {"cursor_visible", SDL_CursorVisible()}, {"menu", app.diagnostics()},
                {"core_fps", core.av.timing.fps},
                {"elapsed_seconds", double(finished - started) / 1e9},
                {"core_average_ms", average}, {"core_p99_ms", p99}, {"missed_scheduler_deadlines", missed},
                {"audio_overflows", core.audio.overflows}, {"audio_frames", core.audio.submitted},
                {"audio_dropped_frames", core.audio.dropped_frames}, {"audio_queued_ms", core.audio.queued_ms()},
                {"audio_rate_ratio", core.audio.playback_ratio}, {"audio_target_ms", core.audio.target_queue_ms},
                {"audio_low_queue_events", core.audio.low_queue_events}, {"audio_primed_frames", core.audio.primed_frames},
                {"audio_device_rate", core.audio.device_rate}, {"audio_device_period_frames", core.audio.device_period_frames},
                {"unthrottled", args.unthrottled},
                {"note", "Timing does not measure compositor presentation or physical input latency. Audio queue time excludes device/hardware buffering."}};
            auto text = report.dump(2) + "\n"; atomic_write(fs::absolute(args.report), text.data(), text.size());
            std::cout << text;
        }
        // Bounded CLI runs cannot wait for interactive recovery. Report their
        // failure, but still attempt settings persistence independently.
        int status = 0;
        try { core.unload(); }
        catch (const std::exception& e) { std::cerr << "Save: " << e.what() << '\n'; status = 1; }
        try { settings.remember_browser(app.game_browser_path()); settings.write(); }
        catch (const std::exception& e) { std::cerr << "Settings: " << e.what() << '\n'; status = 1; }
        return status;
    } catch (const std::exception& e) {
        std::cerr << "Lilt: " << e.what() << '\n';
        return 1;
    }
}
