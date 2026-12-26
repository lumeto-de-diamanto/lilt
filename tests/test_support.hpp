#pragma once
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <utility>

namespace test {
namespace fs = std::filesystem;

inline void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

// Even a fallback to HOME must remain inside the test's disposable sandbox.
class Environment {
    std::map<std::string, std::optional<std::string>> previous;
public:
    fs::path root;
    Environment() {
        auto pattern = (fs::temp_directory_path() / "lilt-test-XXXXXX").string();
        require(mkdtemp(pattern.data()), "create test sandbox");
        root = pattern;
        fs::create_directories(root / "home");
        set("HOME", (root / "home").string());
        set("XDG_DATA_HOME", (root / "home/.local/share").string());
        set("XDG_CONFIG_HOME", (root / "home/.config").string());
        set("SDL_AUDIO_DRIVER", "dummy");
        set("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS", "1");
        // Fixture controllers have zero VID/PID; reject physical controllers.
        set("SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT", "0x0000/0x0000");
    }
    void set(const std::string& key, const std::string& value) {
        if (!previous.contains(key)) {
            const char* old = std::getenv(key.c_str());
            previous[key] = old ? std::optional<std::string>(old) : std::nullopt;
        }
        require(setenv(key.c_str(), value.c_str(), 1) == 0, "set test environment");
    }
    ~Environment() {
        for (const auto& [key, value] : previous) {
            if (value) setenv(key.c_str(), value->c_str(), 1);
            else unsetenv(key.c_str());
        }
        std::error_code error;
        fs::remove_all(root, error);
    }
    Environment(const Environment&) = delete;
    Environment& operator=(const Environment&) = delete;
};

inline std::string read(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    require(bool(input), "read test output: " + path.string());
    return {std::istreambuf_iterator<char>(input), {}};
}

inline void write(const fs::path& path, const std::string& contents) {
    fs::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(contents.data(), contents.size());
    require(bool(output), "write fixture: " + path.string());
}

// An ordinary file at the directory's old path gives repeatable write failures
// even when the test is run as root. Only use with private test directories.
class UnavailableDirectory {
    fs::path directory, backup;
    bool blocked = false;
public:
    explicit UnavailableDirectory(fs::path path) : directory(std::move(path)), backup(directory.string() + ".available") {
        require(!fs::exists(backup), "private directory backup already exists");
        fs::rename(directory, backup);
        try { write(directory, "unavailable"); blocked = true; }
        catch (...) {
            std::error_code error;
            fs::remove(directory, error);
            fs::rename(backup, directory);
            throw;
        }
    }
    void restore() {
        if (!blocked) return;
        fs::remove(directory);
        fs::rename(backup, directory);
        blocked = false;
    }
    ~UnavailableDirectory() {
        if (!blocked) return;
        std::error_code error;
        fs::remove(directory, error);
        fs::rename(backup, directory, error);
    }
    UnavailableDirectory(const UnavailableDirectory&) = delete;
    UnavailableDirectory& operator=(const UnavailableDirectory&) = delete;
};
}
