// Exercise the frontend entry point with synthetic content and private data.
#include "test_support.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <fcntl.h>
#include <iostream>
#include <sstream>
#include <sys/wait.h>
#include <vector>

namespace fs = std::filesystem;
using Json = nlohmann::json;
using test::require;

struct Image {
    int width = 0, height = 0;
    std::vector<unsigned char> pixels;
    explicit Image(const fs::path& file) {
        std::ifstream input(file, std::ios::binary);
        std::string format; int maximum = 0;
        input >> format >> width >> height >> maximum;
        require(format == "P6" && width > 0 && height > 0 && maximum == 255, "invalid screenshot format");
        input.get();
        pixels.resize(size_t(width) * height * 3);
        require(bool(input.read(reinterpret_cast<char*>(pixels.data()), pixels.size())), "truncated screenshot");
    }
    std::array<unsigned char, 3> pixel(int x, int y) const {
        require(x >= 0 && x < width && y >= 0 && y < height, "sample outside screenshot");
        auto offset = (size_t(y) * width + x) * 3;
        return {pixels[offset], pixels[offset + 1], pixels[offset + 2]};
    }
};

struct Frontend {
    fs::path executable, fixture, root;
    void run(std::vector<std::string> arguments, bool success = true,
             const std::map<std::string, std::string>& environment = {}) const {
        arguments.insert(arguments.begin(), executable.string());
        auto log = root / "child.log";
        auto pid = fork();
        require(pid >= 0, "start frontend process");
        if (pid == 0) {
            int output = open(log.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
            if (output < 0 || dup2(output, STDOUT_FILENO) < 0 || dup2(output, STDERR_FILENO) < 0) _exit(126);
            close(output);
            for (const auto& [key, value] : environment)
                if (setenv(key.c_str(), value.c_str(), 1) != 0) _exit(126);
            std::vector<char*> argv;
            for (auto& arg : arguments) argv.push_back(arg.data());
            argv.push_back(nullptr);
            alarm(30);
            execv(executable.c_str(), argv.data());
            _exit(127);
        }
        int status = 0;
        while (waitpid(pid, &status, 0) < 0) require(errno == EINTR, "wait for frontend process");
        require(WIFEXITED(status) && (success ? WEXITSTATUS(status) == 0 : WEXITSTATUS(status) != 0),
                "unexpected frontend termination:\n" + test::read(log));
    }
    Json menu(const fs::path& data = {}, const std::map<std::string, std::string>& environment = {}) const {
        auto report = root / "menu-report.json";
        std::vector<std::string> args{"--ui-frames", "3", "--hidden", "--report", report.string()};
        if (!data.empty()) args.insert(args.end(), {"--data-dir", data.string()});
        run(args, true, environment);
        return Json::parse(test::read(report));
    }
};

static void color(const Image& image, bool green) {
    for (auto [x, y] : {std::pair{image.width / 2, image.height / 2},
                       std::pair{image.width / 3, image.height / 3},
                       std::pair{image.width * 2 / 3, image.height * 2 / 3}}) {
        auto pixel = image.pixel(x, y);
        require(pixel[green ? 1 : 0] > 245 && pixel[green ? 0 : 1] < 10 && pixel[2] < 10,
                "frontend changed a synthetic frame's pixel format/color");
    }
}

static void trace(const fs::path& file, const Json& report) {
    std::istringstream input(test::read(file));
    std::string line;
    require(bool(std::getline(input, line)), "missing timing trace header");
    std::vector<std::string> fields;
    std::istringstream header(line);
    for (std::string field; std::getline(header, field, ',');) fields.push_back(field);
    unsigned rows = 0;
    double first = 0, last = 0;
    while (std::getline(input, line)) {
        std::istringstream record(line);
        std::map<std::string, double> values;
        size_t column = 0;
        for (std::string value; std::getline(record, value, ','); ++column) {
            require(column < fields.size(), "trace row has extra columns");
            auto number = std::stod(value);
            require(std::isfinite(number) && number >= 0, "invalid timing sample");
            values[fields[column]] = number;
        }
        require(column == fields.size(), "trace row is incomplete");
        require(std::abs(values.at("target_ms") - 1000 / report["core_fps"].get<double>()) < .001,
                "scheduler did not follow the core frame rate");
        if (!rows) first = values.at("elapsed_s");
        last = values.at("elapsed_s"); ++rows;
    }
    require(rows == report["frames"] && last > first, "trace did not cover the executed frames");
}

static void settling_clock_tests(const Frontend& app) {
    auto game = app.root / "boot.timing-settle.8888";
    auto report = app.root / "settling-clock.json", timing = app.root / "settling-clock.csv";
    test::write(game, "fixture");
    for (const char* name : {"dolphin-emu", "Lilt fixture"}) {
        app.run({"--core", app.fixture.string(), "--game", game.string(),
                 "--data-dir", (app.root / "settling-clock-data").string(),
                 "--frames", "12", "--hidden", "--report", report.string(), "--frame-trace", timing.string()},
                true, {{"LILT_FIXTURE_CORE_NAME", name}});
        auto stats = Json::parse(test::read(report));
        double expected = std::string_view(name) == "dolphin-emu" ? 60 : 120;
        require(stats["core_fps"] == expected, "frontend retained the transient boot clock or capped another core");
        std::istringstream input(test::read(timing));
        std::string line; std::getline(input, line);
        std::vector<std::string> fields;
        std::istringstream header(line);
        for (std::string field; std::getline(header, field, ',');) fields.push_back(field);
        auto target = std::find(fields.begin(), fields.end(), "target_ms");
        require(target != fields.end(), "missing scheduler target");
        size_t column = size_t(target - fields.begin());
        unsigned frame = 0;
        while (std::getline(input, line)) {
            std::istringstream row(line);
            std::vector<double> values;
            for (std::string value; std::getline(row, value, ',');) values.push_back(std::stod(value));
            require(values.size() == fields.size(), "incomplete settling-clock trace");
            double fps = frame < 3 ? 120 : expected;
            require(std::abs(values[column] - 1000 / fps) < .001,
                    "scheduler did not adopt the settled clock at the frame boundary");
            ++frame;
        }
        require(frame == 12, "settling-clock trace lost emulated frames");
    }
}

static void save_failure_tests(const Frontend& app) {
    auto game = app.root / "autosave.save-unavailable.8888";
    auto data = app.root / "save-failure-data", report = app.root / "save-failure-report.json";
    test::write(game, "fixture");
    test::write(data / "settings.json", Json{{"fullscreen", false}, {"core_notifications", "none"}}.dump());
    app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
             "--frames", "1801", "--unthrottled", "--hidden", "--report", report.string()}, false);
    auto stats = Json::parse(test::read(report));
    require(stats["frames"] == 1801, "autosave failure stopped frontend emulation");
    auto notes = stats["menu"]["notification_details"];
    require(std::any_of(notes.begin(), notes.end(), [](const auto& note) {
        return note.value("source", "") == "frontend" && note.value("error", false);
    }), "autosave failure did not produce a frontend alert with core messages disabled");
    auto settings = Json::parse(test::read(data / "settings.json"));
    require(settings.contains("options") && settings["options"]["fixture_color"] == "red" &&
            settings["core_notifications"] == "none",
            "bounded final-save failure skipped independent settings persistence");
}

static void mixed_video_tests(const Frontend& app) {
    for (bool top_left : {false, true}) for (int frames : {2, 3, 4}) {
        auto game = app.root / ("frames.hw.mixed-video.565" + std::string(top_left ? ".top-left" : ""));
        auto report = app.root / "mixed-video.json", shot = app.root / "mixed-video.ppm";
        test::write(game, "fixture");
        app.run({"--core", app.fixture.string(), "--game", game.string(),
                 "--data-dir", (app.root / "mixed-video-data").string(),
                 "--option", "fixture_video_output=sequence", "--frames", std::to_string(frames),
                 "--hidden", "--report", report.string(), "--screenshot", shot.string()});
        auto stats = Json::parse(test::read(report));
        bool software = frames != 4;
        require(stats["hardware"].get<bool>() && stats["video_geometry"]["frame_width"] == (software ? 32 : 64) &&
                stats["video_geometry"]["frame_height"] == (software ? 24 : 48),
                "frontend lost the last mixed/duplicate frame dimensions");
        Image image(shot);
        auto rect = stats["video_geometry"]["presented_rect_px"];
        constexpr std::array<uint32_t, 4> cpu{0x000000ff, 0x00ffffff, 0x0000ff00, 0x00ff0000};
        constexpr std::array<uint32_t, 4> gpu{0x0000ff00, 0x0000ff00, 0x00ff0000, 0x00ff0000};
        for (unsigned corner = 0; corner < 4; ++corner) {
            double x = corner == 0 || corner == 3 ? .25 : .75, y = corner < 2 ? .25 : .75;
            auto pixel = image.pixel(int(rect["x"].get<double>() + rect["width"].get<double>() * x),
                                     int(rect["y"].get<double>() + rect["height"].get<double>() * y));
            auto color = (software ? cpu : gpu)[corner];
            require(pixel[0] == ((color >> 16) & 255) && pixel[1] == ((color >> 8) & 255) &&
                    pixel[2] == (color & 255), "frontend mixed-frame screenshot is stale, inverted or corrupted");
        }
    }
}

static void global_option_tests(const Frontend& app) {
    auto game = app.root / "preferences.options.8888";
    auto data = app.root / "global-option-data", shot = app.root / "global-option.ppm";
    test::write(game, "fixture");
    for (const char* preference : {"green", "unavailable"}) {
        test::write(data / "settings.json", Json{{"fullscreen", false},
            {"options", {{"fixture_color", preference}}}}.dump());
        for (unsigned launch = 0; launch < 2; ++launch) {
            app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
                     "--frames", "3", "--hidden", "--screenshot", shot.string()});
            color(Image(shot), std::string_view(preference) == "green");
            require(Json::parse(test::read(data / "settings.json"))["options"]["fixture_color"] == preference,
                    "temporary or unsupported option choices overwrote a saved global preference on launch/shutdown");
        }
    }
}

static void software_tests(const Frontend& app) {
    for (const char* extension : {"8888", "565", "1555"}) {
        auto game = app.root / (std::string("color.") + extension);
        auto data = app.root / extension;
        auto shot = app.root / "software.ppm", report = app.root / "software.json", timing = app.root / "timing.csv";
        test::write(game, "fixture");
        std::vector<std::string> command{
            "--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
            "--frames", "5", "--hidden", "--screenshot", shot.string(), "--report", report.string(),
            "--frame-trace", timing.string()};
        app.run(command);
        color(Image(shot), false);
        auto stats = Json::parse(test::read(report));
        require(stats["frames"] == 5 && stats["video_callbacks"] == stats["frames"] &&
                stats["audio_frames"].get<uint64_t>() > 0 && !stats["cursor_visible"].get<bool>(),
                "bounded gameplay did not run audio/video or hid its cursor incorrectly");
        auto geometry = stats["video_geometry"], rect = geometry["presented_rect_px"];
        require(rect["x"].get<double>() >= -.01 && rect["y"].get<double>() >= -.01 &&
                rect["x"].get<double>() + rect["width"].get<double>() <= stats["window_width_px"].get<double>() + .01 &&
                rect["y"].get<double>() + rect["height"].get<double>() <= stats["window_height_px"].get<double>() + .01 &&
                std::abs(rect["width"].get<double>() / rect["height"].get<double>() - 4. / 3) < .001,
                "presented image escaped the viewport or changed aspect");
        trace(timing, stats);
        for (const auto& phase : stats["frame_phases"])
            require(phase["max_ms"] >= phase["p99_ms"] && phase["p99_ms"].get<double>() >= 0,
                    "invalid timing diagnostics");
        std::vector<fs::path> saves;
        for (const auto& file : fs::recursive_directory_iterator(data / "saves"))
            if (file.is_regular_file() && file.path().extension() == ".srm") saves.push_back(file.path());
        require(saves.size() == 1, "fixture SRAM was not saved");
        auto memory = test::read(saves.front());
        require(memory.size() > 20 && static_cast<unsigned char>(memory[0]) == 42, "core SRAM marker missing");
        memory[20] = char(173); test::write(saves.front(), memory);
        auto green = command; green.insert(green.end(), {"--option", "fixture_color=green"});
        app.run(green); color(Image(shot), true);
        require(static_cast<unsigned char>(test::read(saves.front())[20]) == 173, "reload lost unrelated SRAM");
        std::string mismatched(23, char(91));
        test::write(saves.front(), mismatched);
        app.run(command, false);
        require(test::read(saves.front()) == mismatched, "failed load overwrote mismatched SRAM");
    }
}

static void hardware_test(const Frontend& app) {
    auto game = app.root / "hardware.hw", shot = app.root / "hardware.ppm", report = app.root / "hardware.json";
    test::write(game, "fixture");
    app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", (app.root / "hardware").string(),
             "--frames", "5", "--hidden", "--screenshot", shot.string(), "--report", report.string()});
    auto stats = Json::parse(test::read(report));
    require(stats["hardware"].get<bool>(), "hardware fixture did not negotiate hardware rendering");
    Image image(shot);
    auto rect = stats["video_geometry"]["presented_rect_px"];
    int left = int(std::ceil(rect["x"].get<double>() - .5));
    int right = int(std::ceil(rect["x"].get<double>() + rect["width"].get<double>() - .5)) - 1;
    int top = int(std::ceil(rect["y"].get<double>() - .5));
    int bottom = int(std::ceil(rect["y"].get<double>() + rect["height"].get<double>() - .5)) - 1;
    for (auto [x, y] : {std::pair{left, (top * 3 + bottom) / 4}, {right, (top * 3 + bottom) / 4},
                       {(left + right) / 2, top}, {(left + right) / 2, bottom}}) {
        bool green = y < (top + bottom) / 2;
        auto pixel = image.pixel(x, y);
        require(pixel[green ? 1 : 0] > 245 && pixel[green ? 0 : 1] < 10 && pixel[2] < 10,
                "hardware origin or active-frame boundary is corrupted");
    }
}

static void notification_setting_tests(const Frontend& app) {
    auto data = app.root / "notification-data", game = app.root / "startup.notice-info.8888", report = app.root / "notification.json";
    test::write(game, "fixture");
    for (bool per_game : {false, true}) for (const auto& policy : {Json(false), Json(true), Json("debug"), Json("info"),
                                                                Json("warning"), Json("error"), Json("none")}) {
        auto level = policy.is_boolean() ? (policy.get<bool>() ? "debug" : "none") : policy.get<std::string>();
        bool enabled = level == "debug" || level == "info"; // The startup fixture sends an info message.
        Json preferences{{"fullscreen", false}, {"core_notifications", policy}};
        if (per_game) preferences["profiles"][game.string()]["frontend"]["core_notifications"] = enabled ? "none" : "debug";
        test::write(data / "settings.json", preferences.dump());
        app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
                 "--frames", "3", "--hidden", "--report", report.string()});
        auto stats = Json::parse(test::read(report));
        const auto& notes = stats["menu"]["notification_details"];
        bool displayed = std::any_of(notes.begin(), notes.end(), [](const auto& note) {
            return note.value("source", "") == "core" && note.value("visible", false);
        });
        require(displayed == (per_game ? !enabled : enabled), "startup notification ignored the effective policy");
        require(Json::parse(test::read(data / "settings.json"))["core_notifications"] == level,
                "launch changed the saved notification policy");
    }
}

static void overlay_and_startup_tests(const Frontend& app) {
    auto data = app.root / "overlay-data", shot = app.root / "overlay.ppm", game = app.root / "overlay.8888";
    test::write(game, "fixture");
    std::vector<unsigned char> baseline;
    for (bool enabled : {false, true}) {
        test::write(data / "settings.json", Json{{"fps", enabled}, {"fullscreen", false}}.dump());
        app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
                 "--frames", "5", "--hidden", "--screenshot", shot.string()});
        Image image(shot);
        if (!enabled) baseline = image.pixels;
        else require(image.pixels != baseline, "enabling FPS did not change the presented output");
    }
    auto report = app.menu(app.root / "menu");
    require(!report["menu"]["ids"].empty(), "menu startup provided no controls");
    auto legacy = app.root / "old-settings";
    test::write(legacy / "settings.json", Json{{"fullscreen", false},
        {"ds_gyro_sensitivity_x", 150}, {"ds_gyro_sensitivity_y", 127}}.dump());
    app.menu(legacy);
    auto saved = Json::parse(test::read(legacy / "settings.json"));
    require(saved["ds_gyro_sensitivity_x"] == 150 && saved["ds_gyro_sensitivity_y"] == 127,
            "startup changed existing sensitivity settings");
    auto games = app.root / "game-library"; fs::create_directories(games);
    saved["game_directory"] = games.string(); saved["browse"] = app.root.string();
    test::write(legacy / "settings.json", saved.dump());
    app.menu(legacy);
    require(Json::parse(test::read(legacy / "settings.json"))["browse"] == games.string(),
            "startup ignored the configured game directory");
    fs::rename(games, app.root / "disconnected-games");
    auto fallback = app.menu(legacy);
    saved = Json::parse(test::read(legacy / "settings.json"));
    require(saved["game_directory"] == games.string() && saved["browse"] == std::getenv("HOME") &&
            fallback["menu"]["directory_warnings"].contains("games"), "missing games lost their preference or warning");
}

static void cli_override_tests(const Frontend& app) {
    auto data = app.root / "cli-data", game = app.root / "cli.8888";
    auto saved_games = app.root / "saved-games", launch_games = app.root / "launch-games";
    auto saved_system = app.root / "saved-system", launch_system = app.root / "launch-system";
    fs::create_directories(saved_games); fs::create_directories(launch_games);
    fs::create_directories(saved_system); fs::create_directories(launch_system);
    test::write(game, "fixture");
    Json profile{{"frontend", {{"fullscreen", true}}}, {"options", {{"fixture_color", "red"}}}};
    test::write(data / "settings.json", Json{{"fullscreen", true},
        {"system", saved_system.string()}, {"game_directory", saved_games.string()}, {"browse", saved_games.string()},
        {"options", {{"fixture_color", "red"}}}, {"profiles", {{game.string(), profile}}}}.dump());
    auto before = Json::parse(test::read(data / "settings.json"));
    auto shot = app.root / "cli.ppm", report = app.root / "cli.json";
    std::vector<std::string> command{
        "--core", app.fixture.string(), "--game", game.string(), "--data-dir", data.string(),
        "--frames", "3", "--hidden", "--screenshot", shot.string(), "--report", report.string()};
    auto temporary = command;
    temporary.insert(temporary.end(), {"--windowed", "--option", "fixture_color=green",
        "--option", "launch_only_key=temporary", "--system-dir", launch_system.string(),
        "--games-dir", launch_games.string()});
    app.run(temporary);
    color(Image(shot), true);
    auto stats = Json::parse(test::read(report));
    require(!stats["fullscreen"].get<bool>(), "windowed override lost to a saved game profile");
    auto after = Json::parse(test::read(data / "settings.json"));
    for (const char* key : {"fullscreen", "system", "game_directory", "browse", "options", "profiles"})
        require(after.at(key) == before.at(key), "CLI override leaked into saved preferences");
    require(stats.at("directories").at("system") == launch_system.string() &&
            stats.at("directories").at("games") == launch_games.string(), "directory overrides were not used");

    // A later normal launch must still use the saved profile and directories.
    app.run(command); color(Image(shot), false);
    stats = Json::parse(test::read(report));
    require(stats["fullscreen"].get<bool>() && stats.at("directories").at("system") == saved_system.string() &&
            stats.at("directories").at("games") == saved_games.string(), "CLI overrides survived another process");

    // CLI wins over a conflicting profile, but must not rewrite that profile.
    before = Json::parse(test::read(data / "settings.json"));
    before["profiles"][game.string()]["options"]["fixture_color"] = "green";
    test::write(data / "settings.json", before.dump());
    auto repeated = command;
    repeated.insert(repeated.end(), {"--option", "fixture_color=green", "--option", "fixture_color=red"});
    app.run(repeated); color(Image(shot), false);
    after = Json::parse(test::read(data / "settings.json"));
    require(after["options"] == before["options"] && after["profiles"] == before["profiles"],
            "repeated option flags rewrote the saved default/profile");
    auto invalid = command; invalid.insert(invalid.end(), {"--option", "fixture_color=invalid"});
    auto stored = test::read(data / "settings.json");
    app.run(invalid, false);
    require(test::read(data / "settings.json") == stored, "rejected CLI value modified settings");

    // With no prior settings, persist real defaults, not the temporary flags.
    auto fresh = app.root / "cli-fresh";
    app.run({"--core", app.fixture.string(), "--game", game.string(), "--data-dir", fresh.string(),
        "--frames", "2", "--hidden", "--windowed", "--option", "fixture_color=green",
        "--system-dir", launch_system.string(), "--games-dir", launch_games.string()});
    auto defaults = Json::parse(test::read(fresh / "settings.json"));
    require(defaults["fullscreen"].get<bool>() && defaults["options"]["fixture_color"] == "red" &&
            defaults["game_directory"] == "" && defaults["system"] == (fresh / "system").string() &&
            defaults["browse"] != launch_games.string(), "first launch saved temporary flags as defaults");

    // The same directory policy applies to a menu-only launch and to fallbacks.
    app.run({"--data-dir", data.string(), "--ui-frames", "2", "--windowed",
        "--games-dir", launch_games.string(), "--system-dir", launch_system.string(), "--report", report.string()});
    stats = Json::parse(test::read(report));
    after = Json::parse(test::read(data / "settings.json"));
    require(!stats["fullscreen"].get<bool>() && stats["directories"]["games"] == launch_games.string() &&
            after["game_directory"] == saved_games.string() && after["browse"] == saved_games.string() &&
            after["fullscreen"].get<bool>(), "menu-only launch persisted a temporary setting");
    auto blocker = app.root / "cli-directory-blocker"; test::write(blocker, "fixture");
    auto fallback = command;
    fallback.insert(fallback.end(), {"--windowed", "--system-dir", (blocker / "system").string(),
        "--games-dir", (blocker / "games").string()});
    app.run(fallback);
    stats = Json::parse(test::read(report)); after = Json::parse(test::read(data / "settings.json"));
    require(stats["directories"]["games"] == std::getenv("HOME") &&
            stats["directories"]["system"] == (fs::path(std::getenv("HOME")) / ".local/share/lilt/system").string() &&
            after["system"] == saved_system.string() && after["game_directory"] == saved_games.string() &&
            after["browse"] == saved_games.string(), "CLI directory fallback overwrote saved paths");

    // A saved path already using a fallback must also survive a valid CLI path.
    after["system"] = (blocker / "saved-system").string();
    test::write(data / "settings.json", after.dump());
    auto valid = command; valid.insert(valid.end(), {"--system-dir", launch_system.string()});
    app.run(valid);
    stats = Json::parse(test::read(report));
    require(stats["directories"]["system"] == launch_system.string() &&
            Json::parse(test::read(data / "settings.json"))["system"] == after["system"],
            "CLI directory displaced an existing saved-path fallback");
}

static void data_override_tests(const Frontend& app) {
    auto home = app.root / "data-override-home", xdg = app.root / "data-override-xdg";
    auto anchor = xdg / "lilt", target = app.root / "data-override-target";
    std::map<std::string, std::string> environment{{"HOME", home.string()}, {"XDG_DATA_HOME", xdg.string()}};
    fs::create_directories(home);
    test::write(anchor / "settings.json", Json{{"fps", true}, {"fullscreen", false}}.dump());
    test::write(target / "settings.json", Json{{"fps", false}, {"fullscreen", false}}.dump());
    auto location = anchor / "data-location.json";
    auto redirect = Json{{"directory", target.string()}}.dump();
    test::write(location, redirect);

    require(app.menu({}, environment)["directories"]["data"] == target.string(),
            "normal launch ignored the saved data location");
    auto target_settings = test::read(target / "settings.json");
    for (const auto& contents : {redirect,
            Json{{"directory", (app.root / "unused-data-target").string()}}.dump(),
            std::string("{broken JSON"), Json{{"directory", 42}}.dump()}) {
        test::write(location, contents);
        auto stats = app.menu(anchor, environment);
        require(stats["directories"]["data"] == anchor.string() &&
                Json::parse(test::read(anchor / "settings.json"))["fps"].get<bool>(),
                "explicit data directory was redirected or loaded another directory's settings");
        require(test::read(location) == contents && test::read(target / "settings.json") == target_settings &&
                !fs::exists(app.root / "unused-data-target"),
                "explicit data launch modified the redirect or its target");
    }
    test::write(location, redirect);
    auto relative = fs::relative(anchor) / ".";
    auto stats = app.menu(relative, environment);
    require(fs::equivalent(stats["directories"]["data"].get<std::string>(), anchor),
            "relative explicit data directory was redirected");
    require(app.menu({}, environment)["directories"]["data"] == target.string() &&
            test::read(location) == redirect, "explicit launch changed the next normal launch's data location");
}

static void directory_tests(const Frontend& app) {
    auto home = app.root / "directory-home"; fs::create_directories(home);
    auto defaults = home / ".local/share/lilt";
    std::map<std::string, std::string> environment{{"HOME", home.string()}, {"XDG_DATA_HOME", (home / ".local/share").string()}};
    auto first = app.menu({}, environment);
    require(first["menu"]["directory_warnings"].empty() && first["menu"]["notification_details"].empty(),
            "blank installation warned");
    for (const char* folder : {"cores", "system", "saves"})
        require(fs::is_directory(defaults / folder), "blank installation did not create default directories");
    auto blocker = app.root / "directory-blocker", anchor = app.root / "recovery-xdg/lilt";
    environment["XDG_DATA_HOME"] = anchor.parent_path().string();
    test::write(blocker, "fixture data");
    test::write(anchor / "settings.json", Json{{"fps", true}}.dump());
    auto requested = blocker / "data";
    test::write(anchor / "data-location.json", Json{{"directory", requested.string()}}.dump());
    auto redirect = test::read(anchor / "data-location.json"), original = test::read(anchor / "settings.json");
    auto config = Json::parse(test::read(defaults / "settings.json"));
    Json paths{{"cores", (blocker / "cores").string()}, {"system", (blocker / "firmware").string()},
               {"saves", (blocker / "saves").string()}, {"game_directory", (app.root / "missing-games").string()}};
    config.update(paths); test::write(defaults / "settings.json", config.dump());
    auto stats = app.menu({}, environment);
    auto warnings = stats["menu"]["directory_warnings"], notices = stats["menu"]["notification_details"];
    for (const char* key : {"games", "cores", "data", "system", "saves"})
        require(warnings.contains(key), "unavailable directory did not warn");
    require(std::any_of(notices.begin(), notices.end(), [](const auto& notice) { return notice["error"].template get<bool>(); }),
            "directory warnings were not visible");
    auto saved = Json::parse(test::read(defaults / "settings.json"));
    for (auto item = paths.begin(); item != paths.end(); ++item)
        require(saved.at(item.key()) == item.value(), "fallback overwrote a configured path");
    require(test::read(anchor / "data-location.json") == redirect && test::read(anchor / "settings.json") == original,
            "fallback overwrote the redirect or original settings");
    auto recreated = app.root / "recreated-data";
    test::write(anchor / "data-location.json", Json{{"directory", recreated.string()}}.dump());
    stats = app.menu({}, environment);
    require(fs::is_directory(recreated) && stats["menu"]["directory_warnings"].contains("data"),
            "missing configured data was not recreated");
    require(app.menu({}, environment)["menu"]["directory_warnings"].empty(), "recreated directory warned repeatedly");
    test::write(anchor / "data-location.json", redirect);
    auto other_home = app.root / "new-default-home"; fs::create_directories(other_home);
    environment["HOME"] = other_home.string();
    app.menu({}, environment);
    require(fs::is_regular_file(other_home / ".local/share/lilt/settings.json"), "default fallback was not created");
    auto final_home = app.root / "last-resort-home"; fs::create_directories(final_home);
    test::write(final_home / ".local", "fixture blocker");
    environment["HOME"] = final_home.string();
    app.menu({}, environment);
    require(fs::is_regular_file(final_home / "settings.json") && test::read(anchor / "data-location.json") == redirect,
            "HOME fallback failed or rewrote the configured target");
}

int main(int argc, char** argv) {
    try {
        require(argc == 3, "usage: smoke_tests frontend fixture.so");
        test::Environment environment;
        Frontend app{fs::absolute(argv[1]), fs::absolute(argv[2]), environment.root};
        software_tests(app);
        global_option_tests(app);
        settling_clock_tests(app);
        save_failure_tests(app);
        hardware_test(app);
        mixed_video_tests(app);
        cli_override_tests(app);
        overlay_and_startup_tests(app);
        notification_setting_tests(app);
        data_override_tests(app);
        directory_tests(app);
        std::cout << "PASS: frontend startup, video/audio, SRAM, timing reports, FPS visibility and directory recovery\n";
    } catch (const std::exception& error) {
        std::cerr << "Smoke test: " << error.what() << '\n'; return 1;
    }
}
