# Lilt

A small, Linux-only Libretro frontend for a personal Mint/Cinnamon Wayland setup. Licensed GPLv3.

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

```sh
ctest --test-dir build --output-on-failure
# Run only the frontend smoke test:
ctest --test-dir build -R '^smoke$' --output-on-failure
```

All tests are written in C++. With `xvfb-run` installed when configuring the
build, CTest also registers the isolated OpenGL/runtime, menu, pointer, multitap,
and frontend smoke suites. They use private data directories, dummy audio, and
virtual controllers; the smoke host uses the frontend's real entry point with
physical-controller access blocked only in the test build.

## Caveats

- OpenGL and software video are supported; Vulkan requests are rejected honestly.
- A native core crash also terminates the frontend; there is no process sandbox.

## AI disclaimer

AI tools were used in the making of this program.
