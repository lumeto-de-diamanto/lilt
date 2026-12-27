# Lilt

A small, Linux-only Libretro frontend for a personal Mint/Cinnamon Wayland setup. Licensed GPLv3.

## Build dependencies

- A Linux C/C++ toolchain with C++20 support.
- CMake 3.24 or newer, Ninja (for the commands below), and `pkg-config`.
- OpenGL development headers/libraries and an OpenGL 3.3-capable driver.
- libudev for controller support.
- SDL backend development packages for your display server and audio system.
  The recommended setup below enables Wayland, X11, ALSA, PulseAudio and PipeWire.

On recent Linux Mint / Ubuntu:

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
  libgl1-mesa-dev libegl1-mesa-dev libudev-dev \
  libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev \
  libasound2-dev libpulse-dev libpipewire-0.3-dev
```

CMake downloads pinned versions of SDL3, Dear ImGui, the Libretro headers,
nlohmann/json and GamepadMotionHelpers during the first configure, so internet
access is needed then.

## Build and run

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build -j 8
./build/lilt
```

### Desktop launcher and icon

```sh
cmake --install build --prefix "$HOME/.local"
```

### Import your existing Flatpak data

Close RetroArch first, then use the CLI:

```sh
./build/lilt --import-retroarch "$HOME/.var/app/org.libretro.RetroArch/config/retroarch"
```

This copies `system/` and `saves/` only. It does not import save states, remaps or
RetroArch settings. Sorted-by-core save folders are preserved; flat SRAM imports
are also recognized. Keep game basenames unchanged.

### Direct launch / isolated testing

```sh
./build/lilt --core "core.so" \
  --game "game.rom" --windowed
```

## Testing

For the display-dependent integration and smoke tests, install Xvfb and `xauth`
**before configuring the build**:

```sh
sudo apt install xvfb xauth
```

These tests run on disposable X11 displays and need working OpenGL there
(Mesa software rendering is sufficient). Without `xvfb-run`, CMake skips
registering these suites; reconfigure after installing it.

```sh
ctest --test-dir build --output-on-failure
# Run only the frontend smoke test:
ctest --test-dir build -R '^smoke$' --output-on-failure
```

## Caveats

- OpenGL and software video are supported; Vulkan requests are rejected honestly.
- A native core crash also terminates the frontend; there is no process sandbox.

## AI disclaimer

AI tools were used in the making of this program.
