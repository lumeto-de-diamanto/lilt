#pragma once
#include "storage.hpp"
#include "pointer.hpp"
#include "motion.hpp"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <libretro.h>
#include <array>
#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <set>

struct Video {
    SDL_Window* window = nullptr;
    SDL_GLContext frontend = nullptr, core = nullptr;
    retro_hw_render_callback hw{};
    GLuint texture = 0; // Non-owning reference to the last submitted image.
    GLuint software_texture = 0, hardware_texture = 0, framebuffer = 0, depth = 0;
    GLuint presentation_program = 0, presentation_vao = 0;
    std::array<GLint, 6> presentation_uniforms{};
    unsigned texture_w = 0, texture_h = 0, width = 0, height = 0; // Presented storage and active image.
    // Owned capacities are independent of which source supplied the last frame.
    unsigned software_w = 0, software_h = 0, framebuffer_w = 0, framebuffer_h = 0;
    retro_pixel_format format = RETRO_PIXEL_FORMAT_0RGB1555;
    unsigned rotation = 0;
    bool hardware = false;
    bool hardware_frame = false;
    bool aspect_already_rotated = false;
    std::string renderer;
    explicit Video(Settings& settings, bool hidden = false);
    ~Video();
    bool request_hardware(retro_hw_render_callback& request);
    void start_hardware(const retro_game_geometry& geometry);
    bool resize_hardware(const retro_game_geometry& geometry);
    void reset_hardware_resources();
    void stop_hardware();
    void begin_core();
    void end_core();
    void refresh(const void* data, unsigned w, unsigned h, size_t pitch);
    void draw(const retro_game_geometry& geometry, bool linear);
    void create_presentation();
    void fullscreen(const std::string& display, bool enabled);
    void clear_frame();
};

struct Input {
    struct PlayerColor { const char* name; Uint8 r, g, b; };
    static const PlayerColor& player_color(unsigned player);
    std::array<SDL_Gamepad*, 8> pads{};
    std::array<std::string, 8> identities{};
    std::array<uint16_t, 8> buttons{};
    std::array<std::array<int16_t, 16>, 8> button_strengths{};
    std::array<std::array<int16_t, 6>, 8> axes{};
    std::array<bool, RETROK_LAST> keys{};
    std::array<bool, RETROK_LAST> previous_keys{};
    std::array<unsigned, RETROK_LAST> key_pulses{};
    retro_keyboard_callback keyboard{};
    bool pc98 = false, resume_block = false;
    bool rumble_enabled = true;
    std::array<std::array<uint16_t, 2>, 8> rumble_strength{};
    float mouse_x = 0, mouse_y = 0;
    SDL_MouseButtonFlags mouse_buttons = 0;
    float absolute_x = 0, absolute_y = 0;
    bool pointer_blocked = false;
    PointerState pointer;
    DsTouchLayout ds_touch;
    bool motion_enabled = false, motion_active = false;
    SDL_Gamepad* motion_pad = nullptr;
    bool motion_accel_enabled = false;
    PlayerSpaceMotion motion_space;
    MotionPointer motion;
    bool motion_touch = false, motion_touch_block = true;
    bool motion_pending = false;
    std::array<float, 3> motion_gyro{}; // SDL pitch, yaw, roll (radians/second).
    std::array<float, 3> motion_accel{}; // SDL acceleration including gravity (m/s²).
    std::array<float, 2> motion_rates{}; // Player-space turn, local pitch (radians/second).
    std::array<float, 2> motion_sensitivity{1, 1}, motion_stick{};
    double motion_seconds = 0;
    uint64_t motion_time = 0;
    unsigned motion_layout_revision = 0;
    const Settings* binding_settings = nullptr;
    std::string binding_core;
    static unsigned key_code(const std::string& key);
    Input();
    ~Input();
    void added(SDL_JoystickID id);
    void removed(SDL_JoystickID id);
    void snapshot();
    void apply_bindings(); // Transform one fresh raw snapshot, then publish keyboard transitions.
    void update_pointer(SDL_Window* window, const retro_game_geometry& geometry, unsigned rotation,
                        bool aspect_already_rotated = false);
    int16_t state(unsigned port, unsigned device, unsigned index, unsigned id) const;
    bool rumble(unsigned port, retro_rumble_effect effect, uint16_t strength);
    void set_rumble_enabled(bool enabled);
    void stop_rumble();
    void swap_players(unsigned a, unsigned b);
    void leds();
    void release_keys();
    void set_motion_enabled(bool enabled);
    void stop_motion();
    void snapshot_motion();
    void pulse_key(unsigned key) { if (key < key_pulses.size()) key_pulses[key] = 3; }
};

struct Audio {
    static constexpr unsigned max_queue_ms = 120;
    static constexpr double max_rate_adjustment = .005;
    SDL_AudioStream* stream = nullptr;
    int rate = 0;
    bool muted = false;
    uint64_t submitted = 0, overflows = 0, dropped_frames = 0;
    uint64_t low_queue_events = 0, primed_frames = 0; // Low-queue episodes, not measured hardware underruns.
    double target_queue_ms = 0;
    float playback_ratio = 1;
    int device_rate = 0, device_period_frames = 0;
    ~Audio();
    void open(double sample_rate);
    void pause(bool paused);
    bool sample(int16_t left, int16_t right);
    bool flush();
    void discard_pending();
    void begin_frame(double fps, bool paced = true);
    // Reset bookkeeping after installing a fresh (unity-ratio) stream.
    void reset_queue_control();
    size_t push(const int16_t* samples, size_t frames);
    double queued_ms() const;
private:
    std::array<int16_t, 512> pending_samples{};
    size_t pending_frames = 0;
    uint64_t control_time_ns = 0;
    double filtered_queue_error = 0, rate_bias = 0;
    bool queue_primed = false, queue_low = false;
    size_t submit(const int16_t* samples, size_t frames);
};

struct Option {
    std::string key, title, description;
    std::vector<std::string> values;
    bool visible = true;
    std::string category, default_value;
    std::vector<std::string> labels;
};

struct OptionCategory { std::string key, title, description; };

struct CoreNotification {
    std::string text;
    unsigned duration = 0, priority = 0;
    retro_log_level level = RETRO_LOG_INFO;
    bool frame_duration = false;
    retro_message_type type = RETRO_MESSAGE_TYPE_NOTIFICATION;
    bool status_update() const { return type == RETRO_MESSAGE_TYPE_STATUS && level < RETRO_LOG_WARN; }
};

struct Core {
    static Core* current; // libretro callbacks have no userdata; one core per process.
    Settings& settings;
    Video& video;
    Input& input;
    Audio audio;
    void* handle = nullptr;
    bool initialized = false, loaded = false, options_dirty = false, saves_valid = false;
    std::atomic<bool> shutdown_requested{false};
    retro_system_info info{};
    retro_system_av_info av{};
    retro_frame_time_callback frame_time{};
    retro_audio_buffer_status_callback buffer_status{};
    retro_core_options_update_display_callback display_callback{};
    retro_disk_control_ext_callback disk{};
    fs::path path, game;
    std::string system_dir, save_dir, content_dir, core_path, game_path;
    std::string callback_error;
    std::string autosave_error, pending_autosave_error;
    std::mutex notification_mutex;
    unsigned notification_minimum = 0; // Protected by notification_mutex, including worker-thread submissions.
    std::deque<CoreNotification> pending_notifications;
    std::optional<CoreNotification> last_status_notification;
    Uint64 last_status_ns = 0; // Protected by notification_mutex.
    std::vector<char> content;
    std::vector<Option> options;
    std::vector<OptionCategory> categories;
    std::map<std::string, std::string> active_options;
    bool updating_options = false;
    bool updating_av = false;
    bool geometry_timing_dirty = false; // Dolphin's geometry-only refresh-rate changes.
    bool controllers_dirty = false; // Apply topology changes before the next core frame.
    std::map<unsigned, std::vector<std::pair<std::string, unsigned>>> controllers;
    std::map<std::array<unsigned, 4>, std::string> input_descriptors;
    std::set<unsigned> unsupported;
    uint64_t frames = 0, video_frames = 0;
    double core_ms = 0;
    uint64_t last_frame_ns = 0;

#define LILT_CORE_FUNCTIONS(X) \
    X(retro_init) X(retro_deinit) X(retro_api_version) \
    X(retro_set_environment) X(retro_set_video_refresh) X(retro_set_audio_sample) \
    X(retro_set_audio_sample_batch) X(retro_set_input_poll) X(retro_set_input_state) \
    X(retro_get_system_info) X(retro_get_system_av_info) X(retro_load_game) \
    X(retro_unload_game) X(retro_run) X(retro_reset) X(retro_set_controller_port_device) \
    X(retro_get_memory_data) X(retro_get_memory_size)
#define LILT_DECLARE(name) decltype(&::name) name = nullptr;
    LILT_CORE_FUNCTIONS(LILT_DECLARE)
#undef LILT_DECLARE

    Core(Settings& settings, Video& video, Input& input);
    ~Core();
    void load(const fs::path& core, const fs::path& content_path);
    void unload(bool discard_save = false);
    void reset();
    void run(bool paced = true);
    void configure_controllers();
    void set_ps1_analog(unsigned port, bool enabled);
    void save_memory(bool restore = false);
    std::string take_autosave_error();
    void change_option(const std::string& key, const std::string& value, bool per_game = false, bool temporary = false);
    void refresh_options();
    // Validate without changing saved preferences. false resolves only global;
    // true also applies the current game/launch selection.
    std::string resolved_option(const Option& option, bool per_game = true) const;
    void poll_pointer();
    std::string input_label(unsigned input) const;
    void register_options(std::vector<Option> definitions, std::vector<OptionCategory> groups = {});
    void post_notification(CoreNotification notification);
    void set_notification_level(const std::string& level);
    std::deque<CoreNotification> take_notifications();
    bool environment(unsigned command, void* data);
    static bool environment_cb(unsigned command, void* data) noexcept;
    static void log(retro_log_level level, const char* format, ...);
};
