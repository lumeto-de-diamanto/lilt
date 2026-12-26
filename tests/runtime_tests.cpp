#include "runtime.hpp"
#include "test_support.hpp"
#include "cursor.hpp"
#include "geometry.hpp"
#include "fps_overlay.hpp"
#include <imgui_impl_sdl3.h>
#include <imgui_impl_opengl3.h>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <iostream>
#include <stdexcept>
#include <limits>

static void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

static void cursor_test() {
    auto frame = [](bool gameplay) {
        ImGui_ImplOpenGL3_NewFrame();
        update_gameplay_cursor(gameplay);
        ImGui_ImplSDL3_NewFrame();
        ImGui::NewFrame();
        ImGui::Render();
    };
    for (unsigned repeat = 0; repeat < 3; ++repeat) {
        SDL_ShowCursor();
        for (unsigned tick = 0; tick < 3; ++tick) {
            frame(true);
            check(!SDL_CursorVisible(), "SDL ImGui backend made the gameplay cursor visible");
            check(!ImGui::GetIO().MouseDrawCursor, "software cursor enabled during gameplay");
        }
        frame(false);
        check(SDL_CursorVisible(), "cursor not restored on returning to menu");
    }
}

static void presentation_test(Video& video) {
    // At 1:1 resolution, a half-texel inset "fix" blurs this checkerboard.
    // Verify exact native sampling as well as the black-box enlarged-FBO tests.
    constexpr unsigned w = 64, h = 48;
    std::array<uint32_t, w * h> source{};
    for (unsigned y = 0; y < h; ++y)
        for (unsigned x = 0; x < w; ++x)
            source[y * w + x] = (x + y) % 2 ? 0x00ff0000 : 0x0000ff00;
    video.format = RETRO_PIXEL_FORMAT_XRGB8888;
    video.refresh(source.data(), w, h, w * 4);
    GLuint target = 0, fbo = 0;
    glGenTextures(1, &target);
    glBindTexture(GL_TEXTURE_2D, target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "test FBO incomplete");
    auto previous_size = ImGui::GetIO().DisplaySize;
    ImGui::GetIO().DisplaySize = {w, h};
    glViewport(0, 0, w, h);
    video.draw({w, h, w, h, float(w) / h}, true);
    std::array<unsigned char, w * h * 4> result{};
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, result.data());
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            bool red = (x + h - y - 1) % 2 != 0;
            unsigned i = (y * w + x) * 4;
            check(result[i] == (red ? 255 : 0) && result[i + 1] == (red ? 0 : 255) &&
                result[i + 2] == 0, "native presentation changed or blurred a source pixel");
        }
    }
    ImGui::GetIO().DisplaySize = previous_size;
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    glDeleteTextures(1, &target);
}

static void geometry_rendering_test(Video& video) {
    constexpr int w = 320, h = 180;
    // TL red, TR green, BR white, BL blue: make orientation observable.
    constexpr std::array<uint32_t, 4> colors{0x00ff0000, 0x0000ff00, 0x00ffffff, 0x000000ff};
    std::array<uint32_t, 16> source{};
    for (unsigned y = 0; y < 4; ++y)
        for (unsigned x = 0; x < 4; ++x)
            source[y * 4 + x] = colors[y < 2 ? (x < 2 ? 0 : 1) : (x < 2 ? 3 : 2)];
    video.format = RETRO_PIXEL_FORMAT_XRGB8888;
    video.refresh(source.data(), 4, 4, 16);
    GLuint target = 0, fbo = 0;
    glGenTextures(1, &target); glBindTexture(GL_TEXTURE_2D, target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "geometry FBO incomplete");
    auto& io = ImGui::GetIO();
    auto old_size = io.DisplaySize, old_density = io.DisplayFramebufferScale;
    // Deliberately unequal axes: fitting logical dimensions would distort video.
    io.DisplaySize = {160, 120}; io.DisplayFramebufferScale = {2, 1.5f};
    glViewport(0, 0, w, h);
    const std::array<retro_game_geometry, 4> geometries{{
        {2, 3, 4, 4, 0}, {8, 3, 4, 4, -1}, {2, 3, 4, 4, 4.f / 3},
        {2, 3, 4, 4, std::numeric_limits<float>::quiet_NaN()}}};
    for (const auto& geometry : geometries)
        for (unsigned rotation = 0; rotation < 4; ++rotation)
          for (bool already_rotated : {false, true}) {
            video.rotation = rotation;
            video.aspect_already_rotated = already_rotated;
            glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            video.draw(geometry, false);
            std::array<unsigned char, w * h * 4> pixels{};
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            auto layout = fit_video(w, h, geometry.aspect_ratio, geometry.base_width, geometry.base_height,
                                    4, 4, rotation, already_rotated);
            auto pixel = [&](int x, int y) { return pixels.data() + ((h - y - 1) * w + x) * 4; };
            int left = w, right = -1, top = h, bottom = -1;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x) {
                    auto p = pixel(x, y);
                    if (p[0] || p[1] || p[2]) {
                        left = std::min(left, x); right = std::max(right, x);
                        top = std::min(top, y); bottom = std::max(bottom, y);
                    }
                }
            check(std::abs(left - layout.x) <= 1 && std::abs(top - layout.y) <= 1 &&
                  std::abs(right + 1 - layout.x - layout.width) <= 1 &&
                  std::abs(bottom + 1 - layout.y - layout.height) <= 1, "rendered fit differs from geometry");
            for (unsigned corner = 0; corner < 4; ++corner) {
                float x = corner == 0 || corner == 3 ? .25f : .75f;
                float y = corner < 2 ? .25f : .75f;
                auto p = pixel(int(layout.x + x * layout.width), int(layout.y + y * layout.height));
                auto expected = colors[(rotation + corner) % 4];
                check(p[0] == ((expected >> 16) & 255) && p[1] == ((expected >> 8) & 255) &&
                      p[2] == (expected & 255), "rotation changed image orientation incorrectly");
            }
        }
    check(glGetError() == GL_NO_ERROR, "GL error in geometry test");
    video.rotation = 0; video.aspect_already_rotated = false;
    io.DisplaySize = old_size; io.DisplayFramebufferScale = old_density;
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &target);
}

static void mixed_video_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto previous_options = settings.options, previous_launch = settings.launch_options;
    constexpr unsigned w = 320, h = 240;
    auto& io = ImGui::GetIO();
    auto old_size = io.DisplaySize, old_density = io.DisplayFramebufferScale;
    io.DisplaySize = {w, h}; io.DisplayFramebufferScale = {1, 1};
    GLuint target = 0, fbo = 0;
    glGenTextures(1, &target); glBindTexture(GL_TEXTURE_2D, target);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target, 0);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "mixed-video output target incomplete");
    constexpr std::array<uint32_t, 4> software_colors{0x000000ff, 0x00ffffff, 0x0000ff00, 0x00ff0000};
    constexpr std::array<uint32_t, 4> hardware_colors{0x0000ff00, 0x0000ff00, 0x00ff0000, 0x00ff0000};
    auto verify = [&](const retro_game_geometry& geometry, bool software) {
        for (bool smooth : {false, true}) for (unsigned rotation = 0; rotation < 4; ++rotation) {
            video.rotation = rotation;
            glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, w, h);
            glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            video.draw(geometry, smooth);
            auto layout = fit_video(w, h, geometry.aspect_ratio, geometry.base_width, geometry.base_height,
                                    video.width, video.height, rotation, false);
            for (unsigned corner = 0; corner < 4; ++corner) {
                double x = corner == 0 || corner == 3 ? .25 : .75, y = corner < 2 ? .25 : .75;
                std::array<unsigned char, 4> pixel{};
                glReadPixels(int(layout.x + layout.width * x), int(h - 1 - layout.y - layout.height * y),
                             1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
                auto color = (software ? software_colors : hardware_colors)[(rotation + corner) % 4];
                check(pixel[0] == ((color >> 16) & 255) && pixel[1] == ((color >> 8) & 255) &&
                      pixel[2] == (color & 255) && pixel[3] == 255,
                      "mixed frame changed orientation, channels, alpha or last submitted image");
            }
        }
        video.rotation = 0;
        check(glGetError() == GL_NO_ERROR, "mixed rendering produced an OpenGL error");
    };
    Core core(settings, video, input);
    for (bool cached : {false, true}) for (bool top_left : {false, true})
      for (const char* format : {"8888", "565", "1555"}) {
        auto game = settings.root / ("mixed.hw-resize" + std::string(cached ? "-cached" : "") +
                                    ".mixed-video." + format + (top_left ? ".top-left" : ""));
        test::write(game, "fixture"); core.load(fixture, game);
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        core.change_option("fixture_hw_size", "initial");
        core.change_option("fixture_video_output", "software"); core.run();
        check(ram[11], "software-first frame damaged core-owned GL state");
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "software-large"); core.run();
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "hardware"); core.run();
        verify(core.av.geometry, false);
        core.change_option("fixture_video_output", "software-then-hardware"); core.run();
        check(ram[11], "mid-frame software callback damaged subsequent hardware rendering");
        verify(core.av.geometry, false);
        core.change_option("fixture_video_output", "software"); core.run();
        check(ram[11], "software video callback damaged the hardware core's GL bindings/unpack state");
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "duplicate"); core.run();
        check(video.width == 32 && video.height == 24, "duplicate callback replaced software frame dimensions");
        verify(core.av.geometry, true);
        // A hardware resource resize must not erase a retained software frame.
        core.change_option("fixture_hw_size", "grow"); core.run();
        check(ram[10] && ram[11], "hardware resize failed after a software frame");
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "hardware"); core.run();
        check(video.width == 160 && video.height == 120, "software frame reduced the next hardware frame's capacity");
        verify(core.av.geometry, false);
        core.change_option("fixture_video_output", "duplicate"); core.run();
        verify(core.av.geometry, false);
        core.change_option("fixture_video_output", "software-large"); core.run();
        check(ram[11], "large software upload damaged core-owned GL state");
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "duplicate");
        core.change_option("fixture_hw_size", "invalid"); core.run();
        check(!ram[10] && ram[11], "invalid hardware resize was accepted or damaged core-owned state");
        verify(core.av.geometry, true);
        core.change_option("fixture_hw_size", "shrink"); core.run();
        verify(core.av.geometry, true);
        bool rejected = false;
        try { video.refresh(RETRO_HW_FRAME_BUFFER_VALID, 65, 41, 0); }
        catch (const std::exception&) { rejected = true; }
        check(rejected, "large software frame incorrectly enlarged the negotiated hardware capacity");
        verify(core.av.geometry, true);
        core.change_option("fixture_video_output", "hardware"); core.run();
        check(video.width == 32 && video.height == 24, "hardware frame failed after independent software/hardware resizing");
        verify(core.av.geometry, false);
        if (cached) {
            core.change_option("fixture_video_output", "software"); core.run();
            verify(core.av.geometry, true);
        }
        core.unload();
        // No last frame may survive stop/reload, regardless of its source.
        glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, w, h);
        glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
        video.draw({64, 48, 96, 80, 4.f / 3}, false);
        std::array<unsigned char, 4> pixel{};
        glReadPixels(w / 2, h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel.data());
        check(pixel[0] == 0 && pixel[1] == 0 && pixel[2] == 0, "stopped game retained a software/hardware frame");
    }
    io.DisplaySize = old_size; io.DisplayFramebufferScale = old_density;
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &target);
    settings.options = std::move(previous_options); settings.launch_options = std::move(previous_launch);
}

static void geometry_callback_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto game = settings.root / "geometry.8888"; std::ofstream(game) << "fixture";
    Core core(settings, video, input);
    core.load(fixture, game);
    int w, h; SDL_GetWindowSizeInPixels(video.window, &w, &h);
    glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, w, h);
    for (auto [base_w, base_h] : {std::pair{32u, 48u}, std::pair{64u, 24u}}) {
        retro_game_geometry geometry{base_w, base_h, 96, 80, 0};
        check(core.environment(RETRO_ENVIRONMENT_SET_GEOMETRY, &geometry), "dynamic geometry rejected");
        for (unsigned rotation = 0; rotation < 4; ++rotation) {
            check(core.environment(RETRO_ENVIRONMENT_SET_ROTATION, &rotation), "rotation rejected");
            core.run(); // The fixture still emits 64×48: base geometry must win.
            glDisable(GL_SCISSOR_TEST); glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            video.draw(core.av.geometry, false);
            std::vector<unsigned char> pixels(size_t(w) * h * 4);
            glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
            int left = w, right = -1, top = h, bottom = -1;
            for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) {
                auto* pixel = pixels.data() + (size_t(y) * w + x) * 4;
                if (!pixel[0] && !pixel[1] && !pixel[2]) continue;
                left = std::min(left, x); right = std::max(right, x);
                top = std::min(top, y); bottom = std::max(bottom, y);
            }
            check(right >= left && bottom >= top, "geometry callback produced no visible frame");
            float aspect = float(right - left + 1) / (bottom - top + 1);
            float expected = rotation & 1 ? float(base_h) / base_w : float(base_w) / base_h;
            check(std::abs(aspect - expected) < .02f, "dynamic core geometry did not reach presenter");
        }
    }
    core.unload();
}

static void fps_overlay_test(const fs::path& shots) {
    auto& io = ImGui::GetIO();
    auto old_size = io.DisplaySize, old_density = io.DisplayFramebufferScale;
    GLint old_viewport[4]{}; glGetIntegerv(GL_VIEWPORT, old_viewport);
    const std::array<std::string, 3> labels{{
        "0.0 FPS  |  core 0.00 ms  |  audio 0 ms",
        "165.0 FPS  |  core 12.34 ms  |  audio 120 ms",
        std::string(150, '8') + " FPS"}};
    for (auto [width, height] : {std::pair{320, 240}, std::pair{1280, 720}, std::pair{720, 1080},
                               std::pair{720, 1280}, std::pair{2560, 1080}, std::pair{3840, 2160}}) {
        GLuint texture = 0, fbo = 0;
        glGenTextures(1, &texture); glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glGenFramebuffers(1, &fbo); glBindFramebuffer(GL_FRAMEBUFFER, fbo);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "FPS framebuffer");
        ImVec2 first_native_size{};
        for (float density : {1.f, 1.5f, 2.f}) {
            ImVec2 logical{width / density, height / density};
            float scale = MenuLayout::fit(logical.x, logical.y).scale;
            // Match the menu's DPI-sized atlas. Rendering must not use this
            // baked pixel size as a second logical-space DPI multiplier.
            ImGui_ImplOpenGL3_DestroyFontsTexture(); io.Fonts->Clear();
            ImFontConfig config; config.SizePixels = 17 * scale * density;
            io.FontDefault = io.Fonts->AddFontDefault(&config);
            for (size_t n = 0; n < labels.size(); ++n) {
                ImGui_ImplOpenGL3_NewFrame(); ImGui_ImplSDL3_NewFrame();
                io.DisplaySize = logical; io.DisplayFramebufferScale = {density, density};
                ImGui::NewFrame();
                auto layout = draw_fps_overlay(labels[n]);
                check(layout.font_size > 0 && layout.text_position.x >= layout.position.x &&
                      layout.text_position.y >= layout.position.y &&
                      layout.text_position.x + layout.text_size.x <= layout.position.x + layout.size.x &&
                      layout.text_position.y + layout.text_size.y <= layout.position.y + layout.size.y,
                      "FPS text does not fit its backdrop");
                check(layout.position.x >= 0 && layout.position.y >= 0 &&
                      layout.position.x + layout.size.x <= logical.x &&
                      layout.position.y + layout.size.y <= logical.y, "FPS backdrop outside viewport");
                if (n == 0) {
                    ImVec2 native{layout.size.x * density, layout.size.y * density};
                    if (density == 1) first_native_size = native;
                    else check(std::abs(native.x - first_native_size.x) <= 2 &&
                               std::abs(native.y - first_native_size.y) <= 2, "FPS DPI applied twice");
                }
                ImGui::Render();
                glBindFramebuffer(GL_FRAMEBUFFER, fbo); glViewport(0, 0, width, height);
                glDisable(GL_SCISSOR_TEST); glClearColor(.2f, .4f, .6f, 1); glClear(GL_COLOR_BUFFER_BIT);
                int w = std::min(width, int(std::ceil((layout.position.x + layout.size.x) * density)) + 4);
                int h = std::min(height, int(std::ceil((layout.position.y + layout.size.y) * density)) + 4);
                std::vector<unsigned char> pixels(size_t(w) * h * 4);
                std::vector<unsigned char> background(pixels.size());
                glReadPixels(0, height - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, background.data());
                ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
                glReadPixels(0, height - h, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
                check(pixels != background, "FPS overlay was not rendered");
                check(glGetError() == GL_NO_ERROR, "FPS rendering GL error");
                if (!shots.empty() && n == 1) {
                    fs::create_directories(shots);
                    auto path = shots / ("fps-" + std::to_string(width) + "x" + std::to_string(height) +
                                         "-dpi" + std::to_string(density) + ".ppm");
                    std::ofstream file(path, std::ios::binary); file << "P6\n" << w << ' ' << h << "\n255\n";
                    std::vector<unsigned char> row(size_t(w) * 3);
                    for (int y = h - 1; y >= 0; --y) {
                        for (int x = 0; x < w; ++x)
                            for (int c = 0; c < 3; ++c) row[x * 3 + c] = pixels[(size_t(y) * w + x) * 4 + c];
                        file.write(reinterpret_cast<char*>(row.data()), row.size());
                    }
                    check(bool(file), "write FPS screenshot");
                }
            }
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0); glDeleteFramebuffers(1, &fbo); glDeleteTextures(1, &texture);
    }
    ImGui_ImplOpenGL3_DestroyFontsTexture(); io.Fonts->Clear(); io.FontDefault = io.Fonts->AddFontDefault();
    io.DisplaySize = old_size; io.DisplayFramebufferScale = old_density;
    glViewport(old_viewport[0], old_viewport[1], old_viewport[2], old_viewport[3]);
}

static void hardware_resize_test(Settings& settings, Video& video, Input& input, const fs::path& fixture, bool cached) {
    auto game = settings.root / (cached ? "dynamic.hw-resize-cached" : "dynamic.hw-resize");
    std::ofstream(game) << "fixture";
    Core core(settings, video, input);
    core.load(fixture, game);
    auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
    unsigned resets = 1;
    check(ram[8] == 1 && ram[9] == 0, "hardware fixture initial context lifecycle");
    auto verify = [&](unsigned w, unsigned h, unsigned max_w, unsigned max_h) {
        check(video.width == w && video.height == h && video.texture_w >= max_w && video.texture_h >= max_h &&
              core.av.geometry.base_width == w && core.av.geometry.base_height == h &&
              core.av.geometry.max_width == max_w && core.av.geometry.max_height == max_h,
              "dynamic hardware dimensions not applied synchronously");
        check(ram[8] >= resets && ram[9] < ram[8] &&
              !ram[15] && SDL_GL_GetCurrentContext() == video.frontend,
              "resize context/FBO, resource lifecycle, nested update or context restoration");
        glBindTexture(GL_TEXTURE_2D, video.texture);
        GLint tw = 0, th = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
        check(tw >= int(max_w) && th >= int(max_h), "color attachment cannot hold the negotiated frames");
        std::vector<unsigned char> pixels(size_t(tw) * th * 4);
        glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        for (unsigned y : {h / 4, h * 3 / 4}) for (unsigned x : {0u, w - 1}) {
            auto* p = pixels.data() + (size_t(y) * tw + x) * 4;
            bool green = y >= h / 2;
            check(p[0] == (green ? 0 : 255) && p[1] == (green ? 255 : 0) && p[2] == 0,
                  "same-frame resized hardware output clipped or corrupted");
        }
        video.begin_core();
        GLint old_depth = 0, dw = 0, dh = 0;
        glGetIntegerv(GL_RENDERBUFFER_BINDING, &old_depth);
        glBindRenderbuffer(GL_RENDERBUFFER, video.depth);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &dw);
        glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &dh);
        glBindRenderbuffer(GL_RENDERBUFFER, GLuint(old_depth));
        video.end_core();
        check(dw >= int(max_w) && dh >= int(max_h), "depth/stencil attachment cannot hold the negotiated frames");
        check(glGetError() == GL_NO_ERROR && core.callback_error.empty(), "hardware resize GL/callback error");
    };
    core.run(); verify(64, 48, 96, 80);
    for (const char* mode : {"grow", "same", "shrink", "geometry", "invalid", "grow", "initial", "timing"}) {
        core.change_option("fixture_hw_size", mode);
        core.run(); // AV update and the larger video submission occur inside this call.
        if (!cached && (std::string_view(mode) == "grow" || std::string_view(mode) == "shrink" ||
                        std::string_view(mode) == "initial")) ++resets;
        bool invalid = std::string_view(mode) == "invalid";
        check(bool(ram[10]) != invalid && ram[11], "resize rejection or core GL state preservation");
        if (std::string_view(mode) == "grow" || std::string_view(mode) == "same") verify(160, 120, 192, 160);
        else if (std::string_view(mode) == "shrink") verify(32, 24, 48, 40);
        else if (std::string_view(mode) == "initial" || std::string_view(mode) == "timing") verify(64, 48, 96, 80);
        else verify(40, 30, 48, 40);
    }
    check(core.av.timing.fps == 50 && core.av.timing.sample_rate == 48000 && core.audio.rate == 48000,
          "timing-only AV update did not reach scheduler/audio");
    auto previous = core.av;
    for (double fps : {0., -1., std::numeric_limits<double>::infinity(),
                       std::numeric_limits<double>::quiet_NaN()}) {
        auto invalid = previous; invalid.timing.fps = fps;
        check(!core.environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &invalid) &&
              core.av.timing.fps == previous.timing.fps, "invalid AV timing changed live state");
    }
    for (double rate : {0., 7999., 384001., std::numeric_limits<double>::infinity(),
                        std::numeric_limits<double>::quiet_NaN()}) {
        auto invalid = previous; invalid.timing.sample_rate = rate;
        check(!core.environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, &invalid) &&
              core.av.timing.sample_rate == previous.timing.sample_rate, "invalid AV sample rate changed live state");
    }
    check(!core.environment(RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO, nullptr), "null AV update accepted");
    core.unload();
}

static void reset_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto contents = [](const fs::path& path) {
        std::ifstream stream(path, std::ios::binary);
        check(bool(stream), "read reset save fixture");
        return std::string(std::istreambuf_iterator<char>(stream), {});
    };
    for (bool hardware : {false, true}) {
        auto game = settings.root / (hardware ? "reset-hardware.hw" : "reset-software.8888");
        std::ofstream(game) << "fixture";
        Core core(settings, video, input);
        core.reset(); // Harmless without loaded content.
        core.load(fixture, game); core.run(); core.run();
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[25] == 1, "reset fixture did not advance");
        ram[20] = 173; core.save_memory();
        auto save = fs::path(core.save_dir) / (game.stem().string() + ".srm");
        auto before = contents(save);
        auto frames = core.frames;
        input.pointer = {12, 34, true, false};
        input.buttons[0] = 1;
        input.pulse_key(RETROK_1);
        core.reset();
        check(core.loaded, "reset unloaded the game");
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[24] == 1 && ram[25] == 0 && ram[20] == 173 && contents(save) == before,
              "reset did not restart emulation while preserving SRAM/save file");
        check(!hardware || ram[29] == 1, "hardware reset ran in the wrong GL context");
        check(SDL_GL_GetCurrentContext() == video.frontend, "reset did not restore frontend GL context");
        check(core.frames == frames && core.last_frame_ns == 0, "reset broke diagnostic counters/frame timing");
        check(input.resume_block && !input.pointer.pressed && !input.buttons[0] && !input.key_pulses[RETROK_1] &&
              !core.audio.muted && core.audio.queued_ms() == 0, "reset did not clear stale input/audio");
        core.run();
        check(ram[25] == 0 && ram[1] == 0 && core.frames == frames + 1, "first post-reset frame/input");
        core.audio.pause(true);
        core.reset();
        check(core.audio.muted && ram[24] == 2 && ram[20] == 173, "paused reset resumed audio or cleared SRAM");
        core.unload();
        check(static_cast<unsigned char>(contents(save)[20]) == 173, "reset lost saved data on teardown");
    }
}

static void controller_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    // The core's advertised devices, not a copied/hardcoded device number, are
    // the contract. Run the fixture under the SwanStation filename.
    auto path = settings.root / "swanstation_libretro.so";
    fs::create_symlink(fs::absolute(fixture), path);
    auto game = settings.root / "controller.test";
    std::ofstream(game) << "fixture";

    SDL_VirtualJoystickDesc desc{};
    SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    desc.naxes = SDL_GAMEPAD_AXIS_COUNT; desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.name = "Lilt PS1 test pad";
    auto id = SDL_AttachVirtualJoystick(&desc);
    check(id != 0, "could not attach virtual controller");
    SDL_UpdateGamepads(); input.added(id);
    unsigned slot = 0;
    while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
    check(slot < input.pads.size(), "virtual controller not opened");
    input.swap_players(slot, 0);
    auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
    check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, -20000), "virtual axis failed");
    SDL_UpdateGamepads();
    {
        Core core(settings, video, input);
        core.load(path, game);
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        auto device = [&](unsigned p) { return unsigned(ram[2 + 2 * p]) | (unsigned(ram[3 + 2 * p]) << 8); };
        auto analog_x = [&]() { return int16_t(unsigned(ram[6]) | (unsigned(ram[7]) << 8)); };
        core.run();
        check(device(0) == RETRO_DEVICE_JOYPAD && device(1) == RETRO_DEVICE_JOYPAD, "digital default changed");
        check(analog_x() == 0, "digital controller unexpectedly sent an analog packet");
        core.set_ps1_analog(0, true); core.run();
        check(device(0) == RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0), "P1 DualShock not selected");
        check(analog_x() == -20000, "analog stick did not reach the selected PS1 controller");
        core.set_ps1_analog(1, true); core.run();
        check(device(1) == RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0), "P2 DualShock not selected");
        core.set_ps1_analog(0, false); core.run();
        check(device(0) == RETRO_DEVICE_JOYPAD, "could not return to digital PS1 controller");
        check(device(1) == RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0), "P1 change disturbed P2");
        settings.write();
        Settings saved(settings.root);
        check(!saved.ps1_analog[0] && saved.ps1_analog[1], "PS1 controller selection not persisted");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "reset activation held");
        SDL_UpdateGamepads(); core.reset(); core.run();
        check(ram[1] == 0 && input.resume_block, "reset activation leaked into gameplay");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false) &&
              SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, 0), "release reset activation");
        SDL_UpdateGamepads(); core.run();
        check(!input.resume_block, "reset input did not unblock after release");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, true), "new post-reset press");
        SDL_UpdateGamepads(); core.run();
        check(ram[1] == 1, "new post-reset controller input was lost");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_SOUTH, false), "release post-reset press");
        SDL_UpdateGamepads();
        core.unload();
        core.load(path, game); core.run();
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(device(0) == RETRO_DEVICE_JOYPAD &&
            device(1) == RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 0), "PS1 selection not restored on reload");
        core.unload();
    }
    input.removed(id); SDL_DetachVirtualJoystick(id);
}

static void lightbar_startup_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    struct Light {
        Uint8 r = 0, g = 0, b = 0;
        unsigned calls = 0;
        bool reject = false;
    };
    std::array<Light, 4> lights{};
    std::array<SDL_JoystickID, 4> ids{};
    constexpr std::array<unsigned, 4> slots{0, 3, 6, 7};
    std::array<std::array<Uint8, 3>, 3> assigned{};
    for (unsigned n = 0; n < ids.size(); ++n) {
        SDL_VirtualJoystickDesc desc{};
        SDL_INIT_INTERFACE(&desc);
        desc.type = SDL_JOYSTICK_TYPE_GAMEPAD;
        desc.naxes = SDL_GAMEPAD_AXIS_COUNT; desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
        desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
        desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
        desc.name = "Lilt startup lightbar test pad";
        desc.userdata = &lights[n];
        if (n < 3) desc.SetLED = [](void* data, Uint8 r, Uint8 g, Uint8 b) {
            auto& light = *static_cast<Light*>(data);
            light.r = r; light.g = g; light.b = b; ++light.calls;
            return light.reject ? SDL_SetError("Fixture LED write rejected") : true;
        };
        ids[n] = SDL_AttachVirtualJoystick(&desc);
        check(ids[n] != 0, "attach startup lightbar pad");
        SDL_UpdateGamepads(); input.added(ids[n]);
        unsigned found = 0;
        while (found < input.pads.size() && (!input.pads[found] ||
               SDL_GetGamepadID(input.pads[found]) != ids[n])) ++found;
        check(found < input.pads.size(), "open startup lightbar pad");
        input.swap_players(found, slots[n]);
        if (n < assigned.size()) assigned[n] = {lights[n].r, lights[n].g, lights[n].b};
    }
    auto pads = input.pads;
    auto identities = input.identities;
    auto profiles = settings.profiles;
    auto first = settings.root / "lightbar-first.8888", second = settings.root / "lightbar-second.8888";
    std::ofstream(first) << "fixture"; std::ofstream(second) << "fixture";
    auto desync = [&] {
        for (unsigned n = 0; n < 3; ++n) {
            lights[n].reject = false;
            // Use the public SDL path to simulate another color request. This
            // also avoids mistaking SDL's duplicate-write coalescing for a
            // missing startup request.
            check(SDL_SetGamepadLED(input.pads[slots[n]], 9, 8, 7), "desync fixture lightbar");
            lights[n].calls = 0;
        }
    };
    {
        Core core(settings, video, input);
        for (unsigned attempt = 0; attempt < 4; ++attempt) {
            if (attempt == 1) core.unload(); // Stop/reopen; later loads switch directly.
            desync();
            lights[1].reject = attempt == 3;
            core.load(fixture, attempt < 2 ? first : second);
            check(core.loaded && input.pads == pads && input.identities == identities &&
                  settings.profiles == profiles, "startup lighting changed assignment/profile or blocked loading");
            for (unsigned n = 0; n < 3; ++n) {
                const auto& light = lights[n];
                check(light.calls > 0 && light.r == assigned[n][0] &&
                      light.g == assigned[n][1] && light.b == assigned[n][2],
                      "startup did not reapply the assigned lightbar color");
            }
            check(lights[3].calls == 0, "RGB write attempted on a controller without LED capability");
            for (unsigned n = 0; n < ids.size(); ++n)
                check(SDL_GetGamepadPlayerIndex(input.pads[slots[n]]) == int(slots[n]),
                      "startup changed SDL player indices");
            auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
            check(ram[20] == (attempt == 1 ? 173 : attempt == 3 ? 55 : 0), "startup lighting disturbed save loading");
            for (unsigned frame = 0; frame < 3; ++frame) core.run();
            ram[20] = attempt < 2 ? 173 : 55;
            core.save_memory();
        }
        desync();
        bool failed = false;
        try { core.load(fixture, settings.root / "missing-lightbar-game.8888"); }
        catch (const std::exception&) { failed = true; }
        check(failed && !core.loaded, "missing lightbar test content unexpectedly loaded");
        for (unsigned n = 0; n < 3; ++n)
            check(lights[n].calls == 0, "failed startup reapplied lightbars");
    }
    for (auto id : ids) { input.removed(id); SDL_DetachVirtualJoystick(id); }
}

static void teardown_rumble() {
    retro_rumble_interface rumble{};
    check(Core::environment_cb(RETRO_ENVIRONMENT_GET_RUMBLE_INTERFACE, &rumble) &&
          rumble.set_rumble_state &&
          rumble.set_rumble_state(0, RETRO_RUMBLE_STRONG, 12000) &&
          rumble.set_rumble_state(0, RETRO_RUMBLE_WEAK, 6000), "teardown rumble request failed");
}

static void rumble_teardown_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    struct Motors { Uint16 strong = 0, weak = 0; bool activated = false; } motors;
    SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "Lilt teardown rumble test pad";
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    desc.userdata = &motors;
    desc.Rumble = [](void* data, Uint16 strong, Uint16 weak) {
        auto& motors = *static_cast<Motors*>(data);
        motors.strong = strong; motors.weak = weak;
        motors.activated |= strong || weak;
        return true;
    };
    auto id = SDL_AttachVirtualJoystick(&desc); check(id, "attach teardown rumble pad");
    SDL_UpdateGamepads(); input.added(id);
    unsigned slot = 0;
    while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
    check(slot < input.pads.size(), "open teardown rumble pad"); input.swap_players(slot, 0);
    auto game = settings.root / "rumble-teardown.8888"; std::ofstream(game) << "fixture";
    {
        Core core(settings, video, input);
        for (bool during_deinit : {false, true}) {
            core.load(fixture, game); core.run();
            motors.activated = false;
            // Simulate a core submitting a late output from either teardown entry.
            static decltype(core.retro_unload_game) unload;
            static decltype(core.retro_deinit) deinit;
            unload = core.retro_unload_game; deinit = core.retro_deinit;
            if (during_deinit) core.retro_deinit = [] { deinit(); teardown_rumble(); };
            else core.retro_unload_game = [] { unload(); teardown_rumble(); };
            core.unload();
            check(motors.activated && !motors.strong && !motors.weak,
                  "teardown callback left a controller motor active");
            input.snapshot();
            check(!motors.strong && !motors.weak, "stopped core's rumble was replayed");
            core.load(fixture, game); core.run();
            check(!motors.strong && !motors.weak, "next game inherited teardown rumble");
            core.unload();
        }
    }
    input.removed(id); SDL_DetachVirtualJoystick(id);
}

static void binding_runtime_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto old_core = settings.core_bindings, old_keys = settings.keyboard_bindings, old_profiles = settings.profiles;
    auto core_id = lower(fixture.filename().string());
    auto game = settings.root / "remapping.8888"; std::ofstream(game) << "fixture";
    SDL_VirtualJoystickDesc desc{}; SDL_INIT_INTERFACE(&desc);
    desc.type = SDL_JOYSTICK_TYPE_GAMEPAD; desc.name = "Lilt mapping test pad";
    desc.nbuttons = SDL_GAMEPAD_BUTTON_COUNT; desc.naxes = SDL_GAMEPAD_AXIS_COUNT;
    desc.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1; desc.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    auto id = SDL_AttachVirtualJoystick(&desc); check(id, "mapping pad");
    SDL_UpdateGamepads(); input.added(id);
    unsigned slot = 0;
    while (slot < input.pads.size() && (!input.pads[slot] || SDL_GetGamepadID(input.pads[slot]) != id)) ++slot;
    check(slot < input.pads.size(), "mapping pad slot"); input.swap_players(slot, 0);
    auto joystick = SDL_GetGamepadJoystick(input.pads[0]);
    {
        Core core(settings, video, input);
        settings.set_core_binding(core_id, 0, "none"); settings.set_core_binding(core_id, 1, "south");
        core.load(fixture, game);
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, true), "mapped press");
        SDL_UpdateGamepads(); core.run();
        auto ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[1] == 1, "remapping did not reach actual core callback");
        settings.set_core_binding(core_id, 1, "none", true); core.run();
        check(!ram[1] && !input.buttons[0], "game Unmapped did not mask global mapping");
        settings.set_core_binding(core_id, 1, "south", true, true); core.run();
        check(ram[1] == 1, "live inherited mapping not restored");
        core.reset(); core.run();
        check(!ram[1] && input.resume_block, "mapped held input bypassed reset release guard");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, false), "release mapping pad");
        SDL_UpdateGamepads(); core.run(); check(!input.resume_block, "mapping release did not unblock");
        auto pc98 = settings.root / "np2kai_libretro.so"; fs::create_symlink(fs::absolute(fixture), pc98);
        settings.set_core_binding("np2kai_libretro.so", 1, "c");
        core.load(pc98, game);
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, true), "PC98 mapped press");
        SDL_UpdateGamepads(); core.run();
        ram = static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
        check(ram[30] == 1 && !ram[1], "PC98 keyboard destination did not reach core or leaked joypad input");
        check(SDL_SetJoystickVirtualButton(joystick, SDL_GAMEPAD_BUTTON_WEST, false), "PC98 key release");
        SDL_UpdateGamepads(); core.run(); check(!ram[30], "PC98 mapped key stuck");
        for (int value : {-16383, -16384, -32768}) {
            check(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, int16_t(value)), "PC98 mapped axis");
            SDL_UpdateGamepads(); core.run();
            check(bool(ram[21]) == (value <= -16384), "PC98 threshold through core callback");
        }
        SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTY, 0); SDL_UpdateGamepads();
        core.unload();
        check(!input.binding_settings && input.binding_core.empty(), "unload retained core binding context");
    }
    input.removed(id); SDL_DetachVirtualJoystick(id);
    settings.core_bindings = old_core; settings.keyboard_bindings = old_keys; settings.profiles = old_profiles;
}

static void save_failure_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto game = settings.root / "save-retry.8888", other = settings.root / "save-switch.8888";
    test::write(game, "fixture"); test::write(other, "fixture");
    Core core(settings, video, input);
    core.load(fixture, game);
    auto ram = [&] { return static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM)); };
    ram()[20] = 17; core.save_memory();
    ram()[20] = 173;
    auto save = fs::path(core.save_dir) / "save-retry.srm";
    test::UnavailableDirectory unavailable(core.save_dir);
    bool failed = false;
    try { core.unload(); } catch (const std::exception&) { failed = true; }
    check(failed && core.loaded && ram()[20] == 173 &&
          settings.active_game == Settings::game_identity(game),
          "failed final save destroyed the game or unsaved SRAM");
    failed = false;
    try { core.load(fixture, other); } catch (const std::exception&) { failed = true; }
    check(failed && core.loaded && core.game == fs::absolute(game) && ram()[20] == 173,
          "failed save during game switch replaced the running game");
    core.audio.pause(true); // No physical output or wall-clock waits.
    for (unsigned n = 0; n < 1800; ++n) core.run();
    check(!core.take_autosave_error().empty(), "autosave failure was not reported");
    for (unsigned n = 0; n < 1800; ++n) core.run();
    check(core.loaded && ram()[20] == 173 && core.frames == 3600 &&
          core.take_autosave_error().empty(),
          "autosave failure interrupted emulation or lost SRAM");
    unavailable.restore();
    for (unsigned n = 0; n < 1800; ++n) core.run();
    check(static_cast<unsigned char>(test::read(save)[20]) == 173 && core.take_autosave_error().empty(),
          "autosave did not recover after storage returned");
    {
        test::UnavailableDirectory failed_again(core.save_dir);
        for (unsigned n = 0; n < 1800; ++n) core.run();
        check(!core.take_autosave_error().empty(), "a new storage outage did not rearm the warning");
    }
    core.save_memory();
    check(static_cast<unsigned char>(test::read(save)[20]) == 173, "manual save retry did not persist retained SRAM");
    core.unload();
    core.load(fixture, game);
    check(ram()[20] == 173, "successful final-save retry did not survive reload");
    // A later RTC write may fail after SRAM succeeded. The still-loaded core
    // must retain both memories so the complete save can be retried.
    static std::array<unsigned char, 16> rtc;
    rtc.fill(91);
    static decltype(core.retro_get_memory_data) memory_data;
    static decltype(core.retro_get_memory_size) memory_size;
    memory_data = core.retro_get_memory_data; memory_size = core.retro_get_memory_size;
    core.retro_get_memory_data = [](unsigned type) -> void* {
        return type == RETRO_MEMORY_RTC ? rtc.data() : memory_data(type);
    };
    core.retro_get_memory_size = [](unsigned type) -> size_t {
        return type == RETRO_MEMORY_RTC ? rtc.size() : memory_size(type);
    };
    auto rtc_file = fs::path(core.save_dir) / "save-retry.rtc";
    fs::create_directory(rtc_file);
    ram()[20] = 211;
    failed = false;
    try { core.unload(); } catch (...) { failed = true; }
    check(failed && core.loaded && ram()[20] == 211 && rtc.front() == 91,
          "failed RTC save discarded the game after saving SRAM");
    fs::remove(rtc_file);
    core.unload();
    check(test::read(rtc_file) == std::string(rtc.size(), char(91)) &&
          static_cast<unsigned char>(test::read(save)[20]) == 211, "RTC/SRAM retry did not persist both memories");
    auto hardware_game = settings.root / "save-hardware.hw";
    test::write(hardware_game, "fixture");
    core.load(fixture, hardware_game); core.run();
    ram()[20] = 99;
    {
        test::UnavailableDirectory unavailable(core.save_dir);
        failed = false;
        try { core.unload(); } catch (...) { failed = true; }
        auto frames = core.video_frames;
        core.run();
        check(failed && core.loaded && core.video_frames > frames && ram()[20] == 99 &&
              core.callback_error.empty() && SDL_GL_GetCurrentContext() == video.frontend,
              "failed save broke the retained hardware core's next frame");
    }
    core.unload();
}

static void linked_save_test(Settings& settings, Video& video, Input& input, const fs::path& fixture) {
    auto game = settings.root / "linked-save.8888";
    test::write(game, "fixture");
    Core core(settings, video, input); core.load(fixture, game);
    auto ram = [&] { return static_cast<unsigned char*>(core.retro_get_memory_data(RETRO_MEMORY_SAVE_RAM)); };
    ram()[20] = 17; core.save_memory();
    auto save = fs::path(core.save_dir) / "linked-save.srm";
    auto synced = settings.root / "synced-saves", target = synced / "linked-save.srm";
    fs::create_directories(synced); fs::rename(save, target);
    fs::permissions(target, fs::perms(0640));
    auto relative = fs::relative(target, save.parent_path());
    fs::create_symlink(relative, save);
    ram()[20] = 173; core.save_memory();
    check(fs::is_symlink(save) && fs::read_symlink(save) == relative &&
          static_cast<unsigned char>(test::read(target)[20]) == 173 &&
          (fs::status(target).permissions() & fs::perms::mask) == fs::perms(0640),
          "core save replaced its symlink or failed to update the configured target");
    ram()[20] = 211;
    {
        test::UnavailableDirectory unavailable(synced);
        bool failed = false;
        try { core.unload(); } catch (...) { failed = true; }
        check(failed && core.loaded && ram()[20] == 211 && fs::is_symlink(save) &&
              fs::read_symlink(save) == relative, "unavailable linked storage discarded progress or replaced the link");
    }
    check(static_cast<unsigned char>(test::read(target)[20]) == 173, "failed linked save overwrote previous progress");
    core.unload();
    core.load(fixture, game);
    check(ram()[20] == 211 && fs::is_symlink(save), "linked final-save retry did not survive core reload");
    core.unload();
}

int main(int argc, char** argv) {
    try {
        test::Environment environment;
        check(argc == 2 || argc == 3, "usage: runtime_tests path/to/test_libretro.so [FPS-screenshot-directory]");
        auto name = (fs::temp_directory_path() / "lilt-runtime-XXXXXX").string();
        char* directory = mkdtemp(name.data());
        check(directory != nullptr, "could not create test directory");
        struct DirectoryGuard {
            fs::path path;
            ~DirectoryGuard() { std::error_code error; fs::remove_all(path, error); }
        } temporary{directory};
        if (std::getenv("WAYLAND_DISPLAY")) SDL_SetHint(SDL_HINT_VIDEO_DRIVER, "wayland,x11");
        SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
        check(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD), SDL_GetError());
        struct SDLGuard { ~SDLGuard() { SDL_Quit(); } } sdl;
        Settings settings(temporary.path); settings.fullscreen = false;
        Video video(settings, true);
        Input input;
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().Fonts->AddFontDefault();
        check(ImGui_ImplSDL3_InitForOpenGL(video.window, video.frontend), "SDL UI backend failed");
        check(ImGui_ImplOpenGL3_Init("#version 330 core"), "GL UI backend failed");
        struct UIGuard {
            ~UIGuard() { ImGui_ImplOpenGL3_Shutdown(); ImGui_ImplSDL3_Shutdown(); ImGui::DestroyContext(); }
        } ui;
        cursor_test();
        check(!SDL_GetWindowMouseGrab(video.window) && !SDL_GetWindowRelativeMouseMode(video.window),
            "cursor handling captured the mouse");
        presentation_test(video);
        geometry_rendering_test(video);
        fps_overlay_test(argc == 3 ? fs::path(argv[2]) : fs::path{});
        video.stop_hardware();
        controller_test(settings, video, input, argv[1]);
        lightbar_startup_test(settings, video, input, argv[1]);
        rumble_teardown_test(settings, video, input, argv[1]);
        binding_runtime_test(settings, video, input, argv[1]);
        geometry_callback_test(settings, video, input, argv[1]);
        mixed_video_test(settings, video, input, argv[1]);
        for (bool cached : {true, false}) hardware_resize_test(settings, video, input, argv[1], cached);
        reset_test(settings, video, input, argv[1]);
        save_failure_test(settings, video, input, argv[1]);
        linked_save_test(settings, video, input, argv[1]);
        std::cout << "PASS: native pixels, geometry/rotation/DPI, hardware resizing/lifecycle, fitted FPS overlay, startup lightbar resync, core startup/reload/reset, cursor and PS1 analog input\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Runtime test: " << e.what() << '\n';
        return 1;
    }
}
