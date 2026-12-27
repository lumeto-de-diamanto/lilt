cmake_minimum_required(VERSION 3.24)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON CACHE BOOL "Export compiler commands for editor tooling")
project(lilt VERSION 0.1.0 LANGUAGES C CXX)
include(GNUInstallDirs)
set(lilt_app_id "io.github.lumeto_de_diamanto.Lilt")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)

# SDL's Linux hidraw backend requires libudev headers even when HIDAPI itself is
# reported as enabled. Without it, evdev input still works but RGB/player LEDs
# and controller serials are unavailable. Use the system runtime with a pinned
# header fallback; no package installation or permission changes are needed.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
  message(FATAL_ERROR "Lilt currently supports Linux only.")
endif()
find_library(UDEV_LIB NAMES udev libudev.so.1 REQUIRED)
find_path(LILT_UDEV_INCLUDE_DIR NAMES libudev.h)
if(NOT LILT_UDEV_INCLUDE_DIR)
  FetchContent_Declare(lilt_udev_header
    URL https://raw.githubusercontent.com/systemd/systemd/v257/src/libudev/libudev.h
    URL_HASH SHA256=bd5dcd4efe29f79c1c43f3b1d8cfbdb7cc359b51b3d1edeb1676f799496e159d
    DOWNLOAD_NO_EXTRACT TRUE)
  FetchContent_MakeAvailable(lilt_udev_header)
  set(LILT_UDEV_INCLUDE_DIR "${lilt_udev_header_SOURCE_DIR}")
endif()
list(APPEND SDL_CHECK_REQUIRED_INCLUDES "${LILT_UDEV_INCLUDE_DIR}")
# SDL declares this cache variable itself. Populate it before entering SDL so
# its older CMake policy cannot discard our normal variable on a fresh build.
list(REMOVE_DUPLICATES SDL_CHECK_REQUIRED_INCLUDES)
set(SDL_CHECK_REQUIRED_INCLUDES "${SDL_CHECK_REQUIRED_INCLUDES}" CACHE STRING
  "Extra includes (for CMAKE_REQUIRED_INCLUDES)" FORCE)
# Recover an existing build that cached SDL's missing-header result.
if(NOT HAVE_LIBUDEV_HEADER)
  unset(HAVE_LIBUDEV_HEADER CACHE)
endif()
set(SDL_LIBUDEV ON CACHE BOOL "" FORCE)
set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
set(SDL_HIDAPI_JOYSTICK ON CACHE BOOL "" FORCE)

# Pinned sources, built locally. No root installation is needed.
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(lilt_sdl_revision "877399b2b2cf21e67554ed9046410f268ce1d1b2")
# This archive has no Git metadata. Do not let SDL describe the parent Lilt
# repository (which may not even have its first commit yet).
if(NOT SDL_REVISION)
  set(SDL_REVISION "SDL3-3.2.10-${lilt_sdl_revision}" CACHE STRING "Pinned SDL source revision" FORCE)
endif()
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/archive/${lilt_sdl_revision}.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(imgui
  URL https://github.com/ocornut/imgui/archive/f5befd2d29e66809cd1110a152e375a7f1981f06.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(libretro
  URL https://github.com/libretro/libretro-common/archive/0dba3604873f41c37cd166dfb700a335743cc343.tar.gz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(json
  URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_Declare(gamepad_motion
  URL https://codeload.github.com/JibbSmart/GamepadMotionHelpers/tar.gz/f1a76007ec058122a4bb6f19c816c6c0c7b7f12a
  URL_HASH SHA256=840b2e910b420a97e0394b9f3a3ff7395363bb366e3b1f298dc141279354e34b
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(SDL3 imgui libretro json gamepad_motion)
set_property(TARGET GamepadMotionHelpers PROPERTY INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${gamepad_motion_SOURCE_DIR}")
target_include_directories(SDL3-static SYSTEM PRIVATE "${LILT_UDEV_INCLUDE_DIR}")
get_directory_property(lilt_sdl_udev DIRECTORY "${sdl3_SOURCE_DIR}" DEFINITION HAVE_LIBUDEV_H)
get_directory_property(lilt_sdl_hidapi DIRECTORY "${sdl3_SOURCE_DIR}" DEFINITION SDL_JOYSTICK_HIDAPI)
if(NOT lilt_sdl_udev OR NOT lilt_sdl_hidapi)
  message(FATAL_ERROR "SDL Linux HID controller support is missing; libudev/hidraw is required for controller lighting.")
endif()
find_package(OpenGL REQUIRED)

add_executable(lilt-font-embed ${imgui_SOURCE_DIR}/misc/fonts/binary_to_compressed_c.cpp)
set(lilt_font_data "${CMAKE_CURRENT_BINARY_DIR}/generated/menu_font_data.hpp")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
configure_file(src/app_identity.hpp.in "${CMAKE_CURRENT_BINARY_DIR}/generated/app_identity.hpp" @ONLY)
set(lilt_icon_data "${CMAKE_CURRENT_BINARY_DIR}/generated/app_icon_data.hpp")
add_custom_command(OUTPUT "${lilt_icon_data}"
  COMMAND ${CMAKE_COMMAND}
    "-DENCODER=$<TARGET_FILE:lilt-font-embed>"
    "-DINPUT=${CMAKE_CURRENT_SOURCE_DIR}/assets/logo/lilt.bmp"
    "-DOUTPUT=${lilt_icon_data}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedIcon.cmake"
  DEPENDS lilt-font-embed cmake/EmbedIcon.cmake assets/logo/lilt.bmp
  VERBATIM)
add_custom_command(OUTPUT "${lilt_font_data}"
  COMMAND ${CMAKE_COMMAND}
    "-DENCODER=$<TARGET_FILE:lilt-font-embed>"
    "-DFONT_DIR=${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts"
    "-DOUTPUT=${lilt_font_data}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedFonts.cmake"
  DEPENDS lilt-font-embed cmake/EmbedFonts.cmake
    assets/fonts/Lato-Regular.ttf assets/fonts/Lato-Bold.ttf
  VERBATIM)
add_library(lilt_ui STATIC
  src/menu_fonts.cpp src/menu_icons.cpp src/app_icon.cpp "${lilt_font_data}" "${lilt_icon_data}"
  ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp)
target_include_directories(lilt_ui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_include_directories(lilt_ui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(lilt_ui PUBLIC SDL3::SDL3 OpenGL::GL GamepadMotionHelpers::GamepadMotionHelpers)
set(lilt_menu_sources
  src/menu.cpp src/menu_pages.cpp src/menu_settings.cpp
  src/menu_browser.cpp src/menu_navigation.cpp src/menu_render.cpp)
add_library(lilt_app OBJECT src/main.cpp ${lilt_menu_sources} src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
target_include_directories(lilt_app PRIVATE src ${libretro_SOURCE_DIR}/include "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_compile_definitions(lilt_app PRIVATE GL_GLEXT_PROTOTYPES)
target_compile_options(lilt_app PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(lilt_app PUBLIC lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
add_executable(lilt)
target_link_libraries(lilt PRIVATE lilt_app)
install(TARGETS lilt RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
configure_file(packaging/lilt.desktop.in "${CMAKE_CURRENT_BINARY_DIR}/${lilt_app_id}.desktop" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/${lilt_app_id}.desktop"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/applications")
install(FILES assets/logo/lilt.svg
  DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps" RENAME "${lilt_app_id}.svg")
install(FILES assets/logo/lilt.png
  DESTINATION "${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps" RENAME "${lilt_app_id}.png")
install(FILES assets/fonts/LICENSE-Lato.txt
  assets/menu-icons/LICENSE-Tabler.txt
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/lilt")
install(FILES "${gamepad_motion_SOURCE_DIR}/LICENSE"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/lilt" RENAME LICENSE-GamepadMotionHelpers.txt)

include(CTest)
if(BUILD_TESTING)
  add_executable(ticker_tests tests/ticker_tests.cpp)
  target_include_directories(ticker_tests PRIVATE src)
  target_compile_options(ticker_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME ticker COMMAND ticker_tests)
  add_executable(battery_tests tests/battery_tests.cpp)
  target_include_directories(battery_tests PRIVATE src)
  target_link_libraries(battery_tests PRIVATE SDL3::SDL3)
  target_compile_options(battery_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME battery COMMAND battery_tests)
  add_executable(pointer_tests tests/pointer_tests.cpp)
  target_include_directories(pointer_tests PRIVATE src)
  target_compile_options(pointer_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME pointer COMMAND pointer_tests)
  add_executable(motion_tests tests/motion_tests.cpp)
  target_include_directories(motion_tests PRIVATE src)
  target_link_libraries(motion_tests PRIVATE GamepadMotionHelpers::GamepadMotionHelpers)
  target_compile_options(motion_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME motion COMMAND motion_tests)
  add_executable(geometry_tests tests/geometry_tests.cpp)
  target_include_directories(geometry_tests PRIVATE src)
  target_compile_options(geometry_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME geometry COMMAND geometry_tests)
  add_executable(snow_tests tests/snow_tests.cpp)
  target_include_directories(snow_tests PRIVATE src)
  target_compile_options(snow_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME snow COMMAND snow_tests)
  add_library(test_core SHARED tests/test_core.cpp)
  target_include_directories(test_core PRIVATE ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(test_core PRIVATE GL_GLEXT_PROTOTYPES)
  target_link_libraries(test_core PRIVATE OpenGL::GL)
  set_target_properties(test_core PROPERTIES PREFIX "" OUTPUT_NAME "test_libretro")
  add_library(multitap_fixture SHARED tests/multitap_core.cpp)
  target_include_directories(multitap_fixture PRIVATE ${libretro_SOURCE_DIR}/include)
  set_target_properties(multitap_fixture PROPERTIES PREFIX "" OUTPUT_NAME "multitap_libretro")
  add_executable(storage_tests tests/storage_tests.cpp src/storage.cpp)
  target_include_directories(storage_tests PRIVATE src)
  target_link_libraries(storage_tests PRIVATE nlohmann_json::nlohmann_json)
  # Repeatable partial-write and metadata/sync failures on private test files.
  target_link_options(storage_tests PRIVATE "-Wl,--wrap=write" "-Wl,--wrap=fsync"
    "-Wl,--wrap=fchmod" "-Wl,--wrap=close")
  add_test(NAME storage COMMAND storage_tests)
  add_executable(input_tests tests/input_tests.cpp src/input.cpp src/storage.cpp)
  target_include_directories(input_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_link_libraries(input_tests PRIVATE SDL3::SDL3 nlohmann_json::nlohmann_json GamepadMotionHelpers::GamepadMotionHelpers)
  # Advance both frontend and SDL-internal rumble time without wall-clock waits.
  target_link_options(input_tests PRIVATE "-Wl,--wrap=SDL_GetTicks" "-Wl,--wrap=SDL_GetTicks_REAL")
  add_test(NAME input COMMAND input_tests)
  set_tests_properties(input PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
  add_executable(binding_tests tests/binding_tests.cpp src/input.cpp src/storage.cpp)
  target_include_directories(binding_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_link_libraries(binding_tests PRIVATE SDL3::SDL3 nlohmann_json::nlohmann_json GamepadMotionHelpers::GamepadMotionHelpers)
  target_compile_options(binding_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_test(NAME bindings COMMAND binding_tests)
  set_tests_properties(bindings PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
  add_executable(audio_tests tests/audio_tests.cpp src/input.cpp src/storage.cpp)
  target_include_directories(audio_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_link_libraries(audio_tests PRIVATE SDL3::SDL3 nlohmann_json::nlohmann_json GamepadMotionHelpers::GamepadMotionHelpers)
  target_compile_options(audio_tests PRIVATE -Wall -Wextra -Wpedantic)
  # A clocked memory stream replaces the device; no wall-clock or hardware input.
  target_link_options(audio_tests PRIVATE
    "-Wl,--wrap=SDL_OpenAudioDeviceStream" "-Wl,--wrap=SDL_GetAudioStreamDevice"
    "-Wl,--wrap=SDL_GetAudioDeviceFormat" "-Wl,--wrap=SDL_ResumeAudioStreamDevice"
    "-Wl,--wrap=SDL_PauseAudioStreamDevice" "-Wl,--wrap=SDL_GetTicksNS"
    "-Wl,--wrap=SDL_SetAudioStreamFrequencyRatio" "-Wl,--wrap=SDL_PutAudioStreamData")
  add_test(NAME audio COMMAND audio_tests)
  set_tests_properties(audio PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
  # Display-dependent suites run on disposable displays, never the user's desktop.
  add_executable(core_callback_tests tests/core_callback_tests.cpp src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
  target_include_directories(core_callback_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(core_callback_tests PRIVATE GL_GLEXT_PROTOTYPES)
  target_compile_options(core_callback_tests PRIVATE -Wall -Wextra -Wpedantic)
  target_link_libraries(core_callback_tests PRIVATE lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
  # Inject audio open/resume/submission failures without affecting production.
  target_link_options(core_callback_tests PRIVATE
    "-Wl,--wrap=SDL_OpenAudioDeviceStream" "-Wl,--wrap=SDL_ResumeAudioStreamDevice"
    "-Wl,--wrap=SDL_DestroyAudioStream" "-Wl,--wrap=SDL_PutAudioStreamData")
  add_executable(runtime_tests tests/runtime_tests.cpp src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
  target_include_directories(runtime_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(runtime_tests PRIVATE GL_GLEXT_PROTOTYPES)
  target_compile_options(runtime_tests PRIVATE -Wall -Wextra -Wpedantic)
  target_link_libraries(runtime_tests PRIVATE lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
  add_executable(pointer_runtime_tests tests/pointer_runtime_tests.cpp src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
  target_include_directories(pointer_runtime_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(pointer_runtime_tests PRIVATE GL_GLEXT_PROTOTYPES)
  target_compile_options(pointer_runtime_tests PRIVATE -Wall -Wextra -Wpedantic)
  target_link_libraries(pointer_runtime_tests PRIVATE lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
  add_executable(menu_tests tests/menu_tests.cpp ${lilt_menu_sources} src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
  target_include_directories(menu_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(menu_tests PRIVATE GL_GLEXT_PROTOTYPES)
  target_compile_options(menu_tests PRIVATE -Wall -Wextra -Wpedantic)
  target_link_libraries(menu_tests PRIVATE lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
  # Inject battery/audio failures and a deterministic notification clock in tests.
  target_link_options(menu_tests PRIVATE "-Wl,--wrap=SDL_GetGamepadPowerInfo"
    "-Wl,--wrap=SDL_ResumeAudioStreamDevice" "-Wl,--wrap=SDL_GetTicksNS")
  add_executable(multitap_tests tests/multitap_tests.cpp ${lilt_menu_sources} src/core.cpp src/video.cpp src/input.cpp src/storage.cpp)
  target_include_directories(multitap_tests PRIVATE src ${libretro_SOURCE_DIR}/include)
  target_compile_definitions(multitap_tests PRIVATE GL_GLEXT_PROTOTYPES)
  target_compile_options(multitap_tests PRIVATE -Wall -Wextra -Wpedantic)
  target_link_libraries(multitap_tests PRIVATE lilt_ui nlohmann_json::nlohmann_json ${CMAKE_DL_LIBS})
  # Share the actual frontend objects; only physical-controller access is blocked
  # in this test link. No test assertions or device wrappers enter production.
  add_executable(smoke_host)
  target_link_libraries(smoke_host PRIVATE lilt_app)
  add_executable(smoke_tests tests/smoke_tests.cpp)
  target_link_libraries(smoke_tests PRIVATE nlohmann_json::nlohmann_json)
  target_compile_options(smoke_tests PRIVATE -Wall -Wextra -Wpedantic)
  add_dependencies(smoke_tests smoke_host test_core)
  foreach(target input_tests binding_tests core_callback_tests runtime_tests
      pointer_runtime_tests menu_tests multitap_tests smoke_host)
    target_sources(${target} PRIVATE tests/test_devices.cpp)
    target_link_options(${target} PRIVATE "-Wl,--wrap=SDL_OpenGamepad")
  endforeach()

  find_program(LILT_XVFB_RUN xvfb-run)
  if(LILT_XVFB_RUN)
    function(lilt_display_test name target)
      add_test(NAME ${name} COMMAND ${CMAKE_COMMAND} -E env
        --unset=WAYLAND_DISPLAY SDL_VIDEO_DRIVER=x11 SDL_AUDIO_DRIVER=dummy LILT_TEST_ISOLATED_X11=1
        "${LILT_XVFB_RUN}" -a -s "-screen 0 1600x1200x24" $<TARGET_FILE:${target}> ${ARGN})
      set_tests_properties(${name} PROPERTIES TIMEOUT 120 LABELS "integration")
    endfunction()
    lilt_display_test(core_callbacks core_callback_tests $<TARGET_FILE:test_core>)
    lilt_display_test(runtime runtime_tests $<TARGET_FILE:test_core>)
    lilt_display_test(pointer_runtime pointer_runtime_tests $<TARGET_FILE:test_core>)
    lilt_display_test(menu menu_tests $<TARGET_FILE:test_core>)
    lilt_display_test(multitap multitap_tests $<TARGET_FILE:multitap_fixture>)
    lilt_display_test(smoke smoke_tests $<TARGET_FILE:smoke_host> $<TARGET_FILE:test_core>)
  else()
    message(STATUS "Install xvfb-run to enable the isolated integration and smoke tests.")
  endif()
endif()
