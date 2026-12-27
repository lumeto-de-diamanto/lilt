#include "runtime.hpp"
#include "geometry.hpp"
#include "app_icon.hpp"
#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>

static void sdl_check(bool ok, const char* action) {
    if (!ok) throw std::runtime_error(std::string(action) + ": " + SDL_GetError());
}

static GLuint compile_shader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);
    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled) return shader;
    char log[2048]{};
    glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
    glDeleteShader(shader);
    throw std::runtime_error(std::string("Game presentation shader: ") + log);
}

Video::Video(Settings& settings, bool hidden) {
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    window = SDL_CreateWindow("Lilt", 1280, 800,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
        (hidden ? SDL_WINDOW_HIDDEN : 0));
    if (!window) throw std::runtime_error(SDL_GetError());
    set_app_icon(window);
    frontend = SDL_GL_CreateContext(window);
    if (!frontend) { SDL_DestroyWindow(window); window = nullptr; throw std::runtime_error(SDL_GetError()); }
    // The scheduler follows the core clock. Never let a fixed 60 Hz swap slow a
    // 60.0988 Hz SNES or force PC-98's ~56.4 Hz emulation to run at 60 Hz.
    // The compositor still controls actual presentation on Wayland.
    SDL_GL_SetSwapInterval(0);
    renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    std::cerr << "Video: " << SDL_GetCurrentVideoDriver() << ", " << renderer << '\n';
    if (!hidden) fullscreen(settings.display, settings.value("fullscreen").get<bool>());
}

Video::~Video() {
    stop_hardware();
    if (presentation_vao) glDeleteVertexArrays(1, &presentation_vao);
    if (presentation_program) glDeleteProgram(presentation_program);
    if (frontend) SDL_GL_DestroyContext(frontend);
    if (window) SDL_DestroyWindow(window);
}

void Video::create_presentation() {
    // Keep the original UV mapping, but clamp samples to the ACTIVE image, not
    // the entire max-size core texture. Half-texel UV insets would prevent the
    // bleed too, but distort sampling across the whole picture at native scale.
    static const char* vertex_source = R"glsl(#version 330 core
        uniform vec4 rect;
        uniform vec2 uv_origin;
        uniform vec2 uv_dx;
        uniform vec2 uv_dy;
        out vec2 image_uv;
        void main() {
            vec2 corner = vec2(gl_VertexID & 1, gl_VertexID >> 1);
            gl_Position = vec4(rect.xy + corner * rect.zw, 0.0, 1.0);
            image_uv = uv_origin + corner.x * uv_dx + corner.y * uv_dy;
        }
    )glsl";
    static const char* fragment_source = R"glsl(#version 330 core
        uniform sampler2D image;
        uniform vec2 uv_minimum;
        uniform vec2 uv_maximum;
        in vec2 image_uv;
        out vec4 color;
        void main() {
            vec2 uv = clamp(image_uv, uv_minimum, uv_maximum);
            color = vec4(texture(image, uv).rgb, 1.0);
        }
    )glsl";
    GLuint vertex = compile_shader(GL_VERTEX_SHADER, vertex_source);
    GLuint fragment = 0, program = 0;
    try {
        fragment = compile_shader(GL_FRAGMENT_SHADER, fragment_source);
        program = glCreateProgram();
        glAttachShader(program, vertex);
        glAttachShader(program, fragment);
        glLinkProgram(program);
        GLint linked = GL_FALSE;
        glGetProgramiv(program, GL_LINK_STATUS, &linked);
        if (!linked) {
            char log[2048]{};
            glGetProgramInfoLog(program, sizeof(log), nullptr, log);
            throw std::runtime_error(std::string("Game presentation program: ") + log);
        }
        const char* names[]{"rect", "uv_origin", "uv_dx", "uv_dy", "uv_minimum", "uv_maximum"};
        for (unsigned i = 0; i < presentation_uniforms.size(); ++i)
            presentation_uniforms[i] = glGetUniformLocation(program, names[i]);
        glUseProgram(program);
        glUniform1i(glGetUniformLocation(program, "image"), 0);
        glGenVertexArrays(1, &presentation_vao);
        presentation_program = program;
    } catch (...) {
        if (program) glDeleteProgram(program);
        if (fragment) glDeleteShader(fragment);
        glDeleteShader(vertex);
        throw;
    }
    glDeleteShader(fragment);
    glDeleteShader(vertex);
}

void Video::fullscreen(const std::string& name, bool enabled) {
    SDL_DisplayID target = SDL_GetPrimaryDisplay();
    int count = 0;
    SDL_DisplayID* displays = SDL_GetDisplays(&count);
    for (int i = 0; i < count; ++i)
        if (name == SDL_GetDisplayName(displays[i])) target = displays[i];
    SDL_free(displays);
    // Ask the window manager for real fullscreen, not a borderless maximized window.
    // SDL uses the requested display bounds to select the Wayland fullscreen output.
    sdl_check(SDL_SetWindowFullscreen(window, false), "Leave fullscreen");
    bool positioned = SDL_SetWindowPosition(window, SDL_WINDOWPOS_CENTERED_DISPLAY(target),
        SDL_WINDOWPOS_CENTERED_DISPLAY(target));
    // Wayland cannot position ordinary windows. SDL still records this pending
    // position specifically so the following fullscreen request targets the output.
    if (!positioned && std::string(SDL_GetCurrentVideoDriver()) != "wayland")
        sdl_check(false, "Select monitor");
    SDL_ClearError();
    sdl_check(SDL_SetWindowFullscreenMode(window, nullptr), "Desktop resolution");
    sdl_check(SDL_SetWindowFullscreen(window, enabled), "Fullscreen");
    sdl_check(SDL_SyncWindow(window), "Wait for window state");
}

bool Video::request_hardware(retro_hw_render_callback& request) {
    if (request.context_type != RETRO_HW_CONTEXT_OPENGL &&
        request.context_type != RETRO_HW_CONTEXT_OPENGL_CORE) {
        std::cerr << "Unsupported hardware context " << request.context_type << " (OpenGL only)\n";
        return false;
    }
    SDL_GL_MakeCurrent(window, frontend);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 1);
    unsigned major = std::max(3u, request.version_major);
    unsigned minor = request.version_major < 3 ? 3 : request.version_minor;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, int(major));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, int(minor));
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,
        request.context_type == RETRO_HW_CONTEXT_OPENGL_CORE ?
        SDL_GL_CONTEXT_PROFILE_CORE : SDL_GL_CONTEXT_PROFILE_COMPATIBILITY);
    if (core) return false;
    core = SDL_GL_CreateContext(window);
    SDL_GL_SetAttribute(SDL_GL_SHARE_WITH_CURRENT_CONTEXT, 0);
    if (!core) {
        std::cerr << "Core context failed: " << SDL_GetError() << '\n';
        SDL_GL_MakeCurrent(window, frontend);
        return false;
    }
    hardware = true;
    request.get_current_framebuffer = []() -> uintptr_t { return Core::current->video.framebuffer; };
    request.get_proc_address = [](const char* name) -> retro_proc_address_t {
        return reinterpret_cast<retro_proc_address_t>(SDL_GL_GetProcAddress(name));
    };
    hw = request;
    SDL_GL_SetSwapInterval(0);
    SDL_GL_MakeCurrent(window, frontend);
    return true;
}

void Video::start_hardware(const retro_game_geometry& geometry) {
    if (!hardware) return;
    begin_core();
    try {
        if (!resize_hardware(geometry))
            throw std::runtime_error("Core requested unsupported framebuffer dimensions.");
        if (hw.context_reset) hw.context_reset();
    } catch (...) { end_core(); throw; }
    end_core();
}

bool Video::resize_hardware(const retro_game_geometry& geometry) {
    if (!hardware) return true;
    unsigned w = std::max(geometry.max_width, geometry.base_width);
    unsigned h = std::max(geometry.max_height, geometry.base_height);
    if (!w || !h) return false;
    if (framebuffer && w == framebuffer_w && h == framebuffer_h) return true;
    bool switched = SDL_GL_GetCurrentContext() != core;
    if (switched) begin_core();
    struct ContextGuard {
        Video& video; bool switched;
        ~ContextGuard() { if (switched) video.end_core(); }
    } context{*this, switched};
    GLint maximum = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maximum);
    if (hw.depth || hw.stencil) {
        GLint renderbuffer_maximum = 0;
        glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &renderbuffer_maximum);
        maximum = std::min(maximum, renderbuffer_maximum);
    }
    if (w > unsigned(maximum) || h > unsigned(maximum)) return false;
    // AV updates occur inside retro_run. Leave the core's context and bindings
    // intact; resizing frontend attachments is not a hardware-context reset.
    struct Bindings {
        GLint draw = 0, read = 0, texture = 0, depth = 0, unpack = 0;
        Bindings() {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
            glGetIntegerv(GL_RENDERBUFFER_BINDING, &depth);
            glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &unpack);
        }
        ~Bindings() {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, GLuint(draw));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, GLuint(read));
            glBindTexture(GL_TEXTURE_2D, GLuint(texture));
            glBindRenderbuffer(GL_RENDERBUFFER, GLuint(depth));
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, GLuint(unpack));
        }
    } bindings;
    struct Buffers {
        GLuint texture = 0, depth = 0, framebuffer = 0;
        ~Buffers() {
            if (framebuffer) glDeleteFramebuffers(1, &framebuffer);
            if (depth) glDeleteRenderbuffers(1, &depth);
            if (texture) glDeleteTextures(1, &texture);
        }
    } next;
    // Build and validate replacements before touching the live framebuffer.
    glGenTextures(1, &next.texture);
    glBindTexture(GL_TEXTURE_2D, next.texture);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    glGenFramebuffers(1, &next.framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, next.framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, next.texture, 0);
    if (hw.depth || hw.stencil) {
        glGenRenderbuffers(1, &next.depth);
        glBindRenderbuffer(GL_RENDERBUFFER, next.depth);
        glRenderbufferStorage(GL_RENDERBUFFER, hw.stencil ? GL_DEPTH24_STENCIL8 : GL_DEPTH_COMPONENT24, w, h);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, hw.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
            GL_RENDERBUFFER, next.depth);
    }
    if (!next.texture || !next.framebuffer || ((hw.depth || hw.stencil) && !next.depth) ||
        glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
    if (framebuffer) {
        // Keep the FBO name stable, including when it is already bound by a core.
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, next.texture, 0);
        if (hw.depth || hw.stencil)
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, hw.stencil ? GL_DEPTH_STENCIL_ATTACHMENT : GL_DEPTH_ATTACHMENT,
                GL_RENDERBUFFER, next.depth);
    } else std::swap(framebuffer, next.framebuffer);
    if (hardware_texture && GLuint(bindings.texture) == hardware_texture) bindings.texture = GLint(next.texture);
    if (depth && GLuint(bindings.depth) == depth) bindings.depth = GLint(next.depth);
    std::swap(hardware_texture, next.texture);
    std::swap(depth, next.depth);
    framebuffer_w = w; framebuffer_h = h;
    // The old hardware image no longer exists. An independently uploaded
    // software image, however, must survive a hardware-only resize.
    if (hardware_frame) {
        texture = 0; width = height = texture_w = texture_h = 0;
        hardware_frame = false;
    }
    return true;
}

void Video::reset_hardware_resources() {
    if (!hardware || !hw.context_destroy || !hw.context_reset) return;
    bool switched = SDL_GL_GetCurrentContext() != core;
    if (switched) begin_core();
    try {
        // Some cores (including SwanStation) rely on this lifecycle to rebuild
        // their own resolution-dependent resources after a maximum-size change.
        // The shared SDL context itself need not be replaced.
        hw.context_destroy();
        hw.context_reset();
    } catch (...) { if (switched) end_core(); throw; }
    if (switched) end_core();
}

void Video::begin_core() {
    if (!core) { SDL_GL_MakeCurrent(window, frontend); return; }
    if (SDL_GL_GetCurrentContext() == core) return;
    // The previous frontend draw must finish sampling before the core overwrites
    // the shared texture. The matching reverse fence is in end_core().
    GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    SDL_GL_MakeCurrent(window, core);
    if (fence) { glWaitSync(fence, 0, GL_TIMEOUT_IGNORED); glDeleteSync(fence); }
}

void Video::end_core() {
    if (core) {
        // GPU-to-GPU ordering across shared contexts; no readback or glFinish.
        GLsync fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        glFlush();
        SDL_GL_MakeCurrent(window, frontend);
        if (fence) { glWaitSync(fence, 0, GL_TIMEOUT_IGNORED); glDeleteSync(fence); }
    }
}

void Video::stop_hardware() {
    if (core) SDL_GL_MakeCurrent(window, core);
    else if (frontend) SDL_GL_MakeCurrent(window, frontend);
    if (framebuffer) glDeleteFramebuffers(1, &framebuffer);
    if (depth) glDeleteRenderbuffers(1, &depth);
    if (hardware_texture) glDeleteTextures(1, &hardware_texture);
    if (software_texture) glDeleteTextures(1, &software_texture);
    framebuffer = depth = texture = hardware_texture = software_texture = 0;
    framebuffer_w = framebuffer_h = software_w = software_h = 0;
    if (core) SDL_GL_DestroyContext(core);
    core = nullptr;
    if (frontend) SDL_GL_MakeCurrent(window, frontend);
    hardware = false; hw = {};
    clear_frame();
}

void Video::clear_frame() {
    texture = 0; hardware_frame = false;
    width = height = texture_w = texture_h = 0;
    format = RETRO_PIXEL_FORMAT_0RGB1555;
    rotation = 0;
    aspect_already_rotated = false;
}

void Video::refresh(const void* data, unsigned w, unsigned h, size_t pitch) {
    if (!data) return; // Duplicate frame: keep the previous texture.
    if (data == RETRO_HW_FRAME_BUFFER_VALID) {
        if (!hardware || !framebuffer || w > framebuffer_w || h > framebuffer_h)
            throw std::runtime_error("Hardware frame exceeds the negotiated framebuffer.");
        texture = hardware_texture;
        texture_w = framebuffer_w; texture_h = framebuffer_h;
        hardware_frame = true;
        width = w; height = h;
        return;
    }
    if (!w || !h || w > 16384 || h > 16384) throw std::runtime_error("Invalid software frame size.");
    unsigned bpp = format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
    if (pitch < size_t(w) * bpp) throw std::runtime_error("Invalid software frame pitch.");
    GLenum layout = GL_BGRA, type = GL_UNSIGNED_SHORT_1_5_5_5_REV;
    if (format == RETRO_PIXEL_FORMAT_XRGB8888) type = GL_UNSIGNED_INT_8_8_8_8_REV;
    if (format == RETRO_PIXEL_FORMAT_RGB565) { layout = GL_RGB; type = GL_UNSIGNED_SHORT_5_6_5; }
    // This callback may occur in the middle of a hardware core's retro_run.
    // Keep its GL bindings and unpack interpretation intact, including when it
    // has a PBO bound or non-default row skips / byte order.
    struct UploadState {
        std::array<GLint, 7> values{};
        const std::array<GLenum, 7> names{GL_TEXTURE_BINDING_2D, GL_PIXEL_UNPACK_BUFFER_BINDING,
            GL_UNPACK_ALIGNMENT, GL_UNPACK_ROW_LENGTH, GL_UNPACK_SKIP_ROWS,
            GL_UNPACK_SKIP_PIXELS, GL_UNPACK_SWAP_BYTES};
        UploadState() {
            for (unsigned i = 0; i < values.size(); ++i) glGetIntegerv(names[i], &values[i]);
        }
        ~UploadState() {
            glBindTexture(GL_TEXTURE_2D, GLuint(values[0]));
            glBindBuffer(GL_PIXEL_UNPACK_BUFFER, GLuint(values[1]));
            for (unsigned i = 2; i < values.size(); ++i) glPixelStorei(names[i], values[i]);
        }
    } upload;
    if (!software_texture) glGenTextures(1, &software_texture);
    glBindTexture(GL_TEXTURE_2D, software_texture);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glPixelStorei(GL_UNPACK_SKIP_ROWS, 0); glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
    glPixelStorei(GL_UNPACK_SWAP_BYTES, GL_FALSE);
    if (software_w != w || software_h != h) {
        software_w = w; software_h = h;
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_SWIZZLE_A, GL_ONE);
    }
    if (pitch % bpp == 0) {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, GLint(pitch / bpp));
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, layout, type, data);
    } else {
        glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
        for (unsigned y = 0; y < h; ++y)
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y, w, 1, layout, type,
                static_cast<const char*>(data) + y * pitch);
    }
    texture = software_texture; texture_w = software_w; texture_h = software_h;
    hardware_frame = false;
    width = w; height = h;
}

void Video::draw(const retro_game_geometry& geometry, bool linear) {
    if (!texture || !width || !height) return;
    if (!presentation_program) create_presentation();
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, linear ? GL_LINEAR : GL_NEAREST);
    const auto& io = ImGui::GetIO();
    // Fit in physical pixels so fractional/mixed-density scaling cannot change
    // the game's aspect ratio. The resulting rectangle is normalized for GL.
    ImVec2 size{io.DisplaySize.x * io.DisplayFramebufferScale.x,
                io.DisplaySize.y * io.DisplayFramebufferScale.y};
    if (size.x <= 0 || size.y <= 0) return;
    auto layout = fit_video(size.x, size.y, geometry.aspect_ratio, geometry.base_width, geometry.base_height,
                            width, height, rotation, aspect_already_rotated);
    if (!(layout.width > 0 && layout.height > 0)) return;
    float u = float(width) / texture_w, v = float(height) / texture_h;
    std::array<ImVec2, 4> uv{{{0, 0}, {u, 0}, {u, v}, {0, v}}};
    if (hardware_frame && hw.bottom_left_origin) uv = {{{0, v}, {u, v}, {u, 0}, {0, 0}}};
    unsigned r = rotation % 4;
    glUseProgram(presentation_program);
    glUniform4f(presentation_uniforms[0], 2 * layout.x / size.x - 1, 1 - 2 * layout.y / size.y,
        2 * layout.width / size.x, -2 * layout.height / size.y);
    glUniform2f(presentation_uniforms[1], uv[r].x, uv[r].y);
    glUniform2f(presentation_uniforms[2], uv[(r + 1) % 4].x - uv[r].x, uv[(r + 1) % 4].y - uv[r].y);
    glUniform2f(presentation_uniforms[3], uv[(r + 3) % 4].x - uv[r].x, uv[(r + 3) % 4].y - uv[r].y);
    glUniform2f(presentation_uniforms[4], .5f / texture_w, .5f / texture_h);
    glUniform2f(presentation_uniforms[5], (width - .5f) / texture_w, (height - .5f) / texture_h);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glBindVertexArray(presentation_vao);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
